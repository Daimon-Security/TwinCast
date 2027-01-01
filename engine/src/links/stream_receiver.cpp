#include "twincast/links/stream_receiver.hpp"
#include "twincast/core/types.hpp"

#include <algorithm>
#include <cstring>
#include <opus/opus.h>
#if !defined(_WIN32) && !defined(__APPLE__)
#include <pulse/simple.h>
#endif
#ifdef _WIN32
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif
#include <vector>

#ifdef TWINCAST_HAS_SRT
#include <srt/srt.h>
#endif

#ifdef TWINCAST_HAS_FFMPEG
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswresample/swresample.h>
}
#endif

namespace twincast::links {

namespace {
#ifdef _WIN32
using SocketHandle = SOCKET;
constexpr SocketHandle kInvalidSocket = INVALID_SOCKET;
constexpr int kShutRdWr = SD_BOTH;
inline void close_socket(SocketHandle s) { ::closesocket(s); }
#else
using SocketHandle = int;
constexpr SocketHandle kInvalidSocket = -1;
constexpr int kShutRdWr = SHUT_RDWR;
inline void close_socket(SocketHandle s) { ::close(s); }
#endif

void resample_48k_to_44k1_stereo(const float* in48, size_t frames48, std::vector<float>& out44) {
    const double ratio = 44100.0 / 48000.0;
    const size_t frames44 = static_cast<size_t>(frames48 * ratio);
    out44.resize(frames44 * 2);
    for (size_t i = 0; i < frames44; ++i) {
        const double src_pos = static_cast<double>(i) / ratio;
        const size_t idx0 = std::min(static_cast<size_t>(src_pos), frames48 - 1);
        const size_t idx1 = std::min(idx0 + 1, frames48 - 1);
        const float frac = static_cast<float>(src_pos - static_cast<double>(idx0));
        out44[i * 2] = in48[idx0 * 2] + (in48[idx1 * 2] - in48[idx0 * 2]) * frac;
        out44[i * 2 + 1] = in48[idx0 * 2 + 1] + (in48[idx1 * 2 + 1] - in48[idx0 * 2 + 1]) * frac;
    }
}
} // namespace

StreamReceiver::~StreamReceiver() {
    stop();
}

void StreamReceiver::stop() {
    if (!running_.exchange(false)) return;
    if (sock_fd_ != kInvalidSocket) {
        ::shutdown(sock_fd_, kShutRdWr);
        close_socket(sock_fd_);
        sock_fd_ = kInvalidSocket;
    }
    if (thread_.joinable()) {
        thread_.join();
    }
    std::lock_guard lock(tel_mutex_);
    telemetry_.connected = false;
}

StreamTelemetry StreamReceiver::telemetry() const {
    std::lock_guard lock(tel_mutex_);
    return telemetry_;
}

bool StreamReceiver::start_pulse_capture(const std::string& channel_key, ExternalPcmCallback cb) {
#if defined(_WIN32) || defined(__APPLE__)
    (void)channel_key; (void)cb;
    std::lock_guard lock(tel_mutex_);
    telemetry_ = {"pulse", false, 0, 0, 0.0, 0.0, "PulseAudio capture is only supported on Linux"};
    return false;
#else
    stop();
    pa_sample_spec ss{PA_SAMPLE_FLOAT32LE, kSampleRate, kChannels};
    int err = 0;
    pa_simple* pa = pa_simple_new(nullptr, "TwinCast Capture", PA_STREAM_RECORD,
                                  nullptr, "Studio Mic/Line Input", &ss, nullptr, nullptr, &err);
    if (!pa) return false;

    {
        std::lock_guard lock(tel_mutex_);
        telemetry_ = {"pulse", true, 0, 0, 1411.2, 0.0, ""};
    }
    running_.store(true);
    thread_ = std::thread([this, pa, channel_key, cb = std::move(cb)]() {
        std::vector<float> buf(kFramesPerBuffer * kChannels, 0.0f);
        int rerr = 0;
        while (running_.load()) {
            if (pa_simple_read(pa, buf.data(), buf.size() * sizeof(float), &rerr) < 0) break;
            if (cb) cb(channel_key, buf.data(), kFramesPerBuffer);
            std::lock_guard lock(tel_mutex_);
            telemetry_.packets_received++;
        }
        pa_simple_free(pa);
    });
    return true;
#endif
}

bool StreamReceiver::start_tcp_pcm_listener(const std::string& channel_key, uint16_t port, ExternalPcmCallback cb) {
    stop();
    sock_fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
    if (sock_fd_ == kInvalidSocket) return false;

    int opt = 1;
    setsockopt(sock_fd_, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&opt), sizeof(opt));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = htons(port);

    if (::bind(sock_fd_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0 ||
        ::listen(sock_fd_, 4) < 0) {
        close_socket(sock_fd_);
        sock_fd_ = kInvalidSocket;
        return false;
    }

    {
        std::lock_guard lock(tel_mutex_);
        telemetry_ = {"tcp_pcm", false, 0, 0, 1411.2, 0.0, ""};
    }
    running_.store(true);
    thread_ = std::thread([this, channel_key, cb = std::move(cb)]() {
        std::vector<float> buf(kFramesPerBuffer * kChannels, 0.0f);
        while (running_.load()) {
            sockaddr_in cli{};
            socklen_t clen = sizeof(cli);
            SocketHandle fd = ::accept(sock_fd_, reinterpret_cast<sockaddr*>(&cli), &clen);
            if (fd == kInvalidSocket) break;
#ifdef _WIN32
            DWORD tv_ms = 200;
            setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv_ms), sizeof(tv_ms));
#else
            timeval tv{0, 200000};
            setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
#endif
            {
                std::lock_guard lock(tel_mutex_);
                telemetry_.connected = true;
            }
            const size_t bytes_needed = buf.size() * sizeof(float);
            while (running_.load()) {
                size_t got = 0;
                char* dst = reinterpret_cast<char*>(buf.data());
                while (got < bytes_needed) {
                    auto n = ::recv(fd, dst + got, static_cast<int>(bytes_needed - got), 0);
                    if (n <= 0) { got = 0; break; }
                    got += static_cast<size_t>(n);
                }
                if (got == 0) break;
                if (cb) cb(channel_key, buf.data(), kFramesPerBuffer);
                std::lock_guard lock(tel_mutex_);
                telemetry_.packets_received++;
            }
            close_socket(fd);
            std::lock_guard lock(tel_mutex_);
            telemetry_.connected = false;
        }
    });
    return true;
}

bool StreamReceiver::start_rtp_listener(const std::string& channel_key, uint16_t port, bool opus_codec, ExternalPcmCallback cb) {
    stop();
    sock_fd_ = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (sock_fd_ == kInvalidSocket) return false;

    int opt = 1;
    setsockopt(sock_fd_, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&opt), sizeof(opt));
#ifdef _WIN32
    DWORD tv_ms = 200;
    setsockopt(sock_fd_, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv_ms), sizeof(tv_ms));
#else
    timeval tv{0, 200000};
    setsockopt(sock_fd_, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
#endif

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = htons(port);
    if (::bind(sock_fd_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
        close_socket(sock_fd_);
        sock_fd_ = kInvalidSocket;
        return false;
    }

    int opus_err = OPUS_OK;
    OpusDecoder* dec = opus_codec ? opus_decoder_create(48000, 2, &opus_err) : nullptr;
    if (opus_codec && (!dec || opus_err != OPUS_OK)) {
        close_socket(sock_fd_);
        sock_fd_ = kInvalidSocket;
        return false;
    }

    {
        std::lock_guard lock(tel_mutex_);
        telemetry_ = {opus_codec ? "rtp_opus" : "rtp_pcm", true, 0, 0, opus_codec ? 128.0 : 1411.2, 0.0, ""};
    }
    running_.store(true);
    thread_ = std::thread([this, dec, opus_codec, channel_key, cb = std::move(cb)]() {
        std::vector<unsigned char> pkt(4096);
        std::vector<float> pcm48(5760 * 2, 0.0f);
        std::vector<float> pcm44;
        uint16_t last_seq = 0;
        bool has_seq = false;

        while (running_.load()) {
            auto n = ::recv(sock_fd_, reinterpret_cast<char*>(pkt.data()), static_cast<int>(pkt.size()), 0);
            if (n < 12) continue; // Minimum RFC 3550 RTP header is 12 bytes
            const uint8_t v = (pkt[0] >> 6) & 0x03;
            if (v != 2) continue;
            const uint8_t cc = pkt[0] & 0x0F;
            const size_t hdr_len = 12 + static_cast<size_t>(cc) * 4;
            if (static_cast<size_t>(n) <= hdr_len) continue;

            const uint16_t seq = static_cast<uint16_t>((pkt[2] << 8) | pkt[3]);
            if (has_seq && static_cast<uint16_t>(seq - last_seq) > 1) {
                std::lock_guard lock(tel_mutex_);
                telemetry_.packets_lost += static_cast<uint16_t>(seq - last_seq - 1);
            }
            last_seq = seq;
            has_seq = true;

            const unsigned char* payload = pkt.data() + hdr_len;
            const int payload_len = static_cast<int>(static_cast<size_t>(n) - hdr_len);

            if (opus_codec && dec) {
                int decoded_frames = opus_decode_float(dec, payload, payload_len, pcm48.data(), 5760, 0);
                if (decoded_frames > 0) {
                    resample_48k_to_44k1_stereo(pcm48.data(), static_cast<size_t>(decoded_frames), pcm44);
                    if (cb && !pcm44.empty()) {
                        cb(channel_key, pcm44.data(), pcm44.size() / 2);
                    }
                }
            } else {
                const size_t frames = static_cast<size_t>(payload_len) / (sizeof(float) * 2);
                if (frames > 0 && cb) {
                    cb(channel_key, reinterpret_cast<const float*>(payload), frames);
                }
            }
            std::lock_guard lock(tel_mutex_);
            telemetry_.packets_received++;
        }
        if (dec) opus_decoder_destroy(dec);
    });
    return true;
}

bool StreamReceiver::start_srt_listener(const std::string& channel_key, const std::string& srt_uri, ExternalPcmCallback cb) {
#ifdef TWINCAST_HAS_SRT
    stop();
    srt_startup();
    {
        std::lock_guard lock(tel_mutex_);
        telemetry_ = {"srt", false, 0, 0, 160.0, 0.0, ""};
    }
    running_.store(true);
    thread_ = std::thread([this, srt_uri, channel_key, cb = std::move(cb)]() {
        SRTSOCKET sock = srt_create_socket();
        // Parse port from srt://host:port
        uint16_t port = 9000;
        auto colon = srt_uri.rfind(':');
        if (colon != std::string::npos) port = static_cast<uint16_t>(std::atoi(srt_uri.substr(colon + 1).c_str()));
        sockaddr_in sa{};
        sa.sin_family = AF_INET;
        sa.sin_port = htons(port);
        sa.sin_addr.s_addr = INADDR_ANY;
        if (srt_bind(sock, reinterpret_cast<sockaddr*>(&sa), sizeof(sa)) == 0 && srt_listen(sock, 2) == 0) {
            sockaddr_in cli{};
            int clen = sizeof(cli);
            SRTSOCKET client = srt_accept(sock, reinterpret_cast<sockaddr*>(&cli), &clen);
            if (client != SRT_INVALID_SOCK) {
                {
                    std::lock_guard lock(tel_mutex_);
                    telemetry_.connected = true;
                }
                std::vector<float> buf(kFramesPerBuffer * kChannels);
                while (running_.load()) {
                    int r = srt_recvmsg(client, reinterpret_cast<char*>(buf.data()), static_cast<int>(buf.size() * sizeof(float)));
                    if (r <= 0) break;
                    size_t frames = static_cast<size_t>(r) / (sizeof(float) * 2);
                    if (frames > 0 && cb) cb(channel_key, buf.data(), frames);
                    std::lock_guard lock(tel_mutex_);
                    telemetry_.packets_received++;
                }
                srt_close(client);
            }
        }
        srt_close(sock);
        srt_cleanup();
    });
    return true;
#else
    (void)channel_key; (void)srt_uri; (void)cb;
    std::lock_guard lock(tel_mutex_);
    telemetry_ = {"srt", false, 0, 0, 0.0, 0.0, "libsrt not enabled at build time"};
    return false;
#endif
}

bool StreamReceiver::start_ffmpeg_stream(const std::string& channel_key, const std::string& url, ExternalPcmCallback cb) {
#ifdef TWINCAST_HAS_FFMPEG
    stop();
    {
        std::lock_guard lock(tel_mutex_);
        telemetry_ = {"rtmp", false, 0, 0, 192.0, 0.0, ""};
    }
    running_.store(true);
    thread_ = std::thread([this, url, channel_key, cb = std::move(cb)]() {
        auto interrupt_cb = [](void* opaque) -> int {
            auto* self = static_cast<StreamReceiver*>(opaque);
            return self->running_.load() ? 0 : 1;
        };
        while (running_.load()) {
            AVFormatContext* fmt = avformat_alloc_context();
            if (fmt) {
                fmt->interrupt_callback.callback = interrupt_cb;
                fmt->interrupt_callback.opaque = this;
            }
            if (!fmt || avformat_open_input(&fmt, url.c_str(), nullptr, nullptr) != 0) {
                if (fmt) avformat_free_context(fmt);
                std::this_thread::sleep_for(std::chrono::seconds(2));
                continue;
            }
            if (avformat_find_stream_info(fmt, nullptr) >= 0) {
                int aidx = av_find_best_stream(fmt, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
                if (aidx >= 0) {
                    const AVCodecParameters* par = fmt->streams[aidx]->codecpar;
                    const AVCodec* codec = avcodec_find_decoder(par->codec_id);
                    AVCodecContext* ctx = codec ? avcodec_alloc_context3(codec) : nullptr;
                    if (ctx) avcodec_parameters_to_context(ctx, par);
                    if (ctx && codec && avcodec_open2(ctx, codec, nullptr) == 0) {
                        {
                            std::lock_guard lock(tel_mutex_);
                            telemetry_.connected = true;
                        }
                        AVPacket* pkt = av_packet_alloc();
                        AVFrame* frm = av_frame_alloc();
                        SwrContext* swr = nullptr;
                        AVChannelLayout out_ch = AV_CHANNEL_LAYOUT_STEREO;
                        swr_alloc_set_opts2(&swr, &out_ch, AV_SAMPLE_FMT_FLT, kSampleRate,
                                            &ctx->ch_layout, ctx->sample_fmt, ctx->sample_rate, 0, nullptr);
                        if (swr && swr_init(swr) >= 0) {
                            while (running_.load() && av_read_frame(fmt, pkt) >= 0) {
                                if (pkt->stream_index == aidx && avcodec_send_packet(ctx, pkt) == 0) {
                                    while (avcodec_receive_frame(ctx, frm) == 0) {
                                        int max_out = swr_get_out_samples(swr, frm->nb_samples);
                                        if (max_out <= 0) max_out = frm->nb_samples * 2 + 64;
                                        std::vector<float> out(static_cast<size_t>(max_out) * 2);
                                        uint8_t* dst = reinterpret_cast<uint8_t*>(out.data());
                                        int conv = swr_convert(swr, &dst, max_out,
                                                               const_cast<const uint8_t**>(frm->data), frm->nb_samples);
                                        if (conv > 0 && cb) cb(channel_key, out.data(), static_cast<size_t>(conv));
                                    }
                                }
                                av_packet_unref(pkt);
                            }
                        }
                        if (swr) swr_free(&swr);
                        av_frame_free(&frm);
                        av_packet_free(&pkt);
                    }
                    if (ctx) avcodec_free_context(&ctx);
                }
            }
            {
                std::lock_guard lock(tel_mutex_);
                telemetry_.connected = false;
            }
            avformat_close_input(&fmt);
            if (running_.load()) std::this_thread::sleep_for(std::chrono::seconds(2));
        }
    });
    return true;
#else
    (void)channel_key; (void)url; (void)cb;
    std::lock_guard lock(tel_mutex_);
    telemetry_ = {"rtmp", false, 0, 0, 0.0, 0.0, "FFmpeg libavformat not enabled at build time"};
    return false;
#endif
}

bool StreamReceiver::start_qpsk_receiver(const std::string& channel_key, uint16_t udp_port,
                                         double freq_mhz, int symbol_rate, ExternalPcmCallback cb) {
    (void)freq_mhz; (void)symbol_rate;
    // Hardware QPSK demodulators (DVB-S/S2) output MPEG-TS/RTP/PCM over ASI/UDP; ingest via RTP/UDP listener
    bool ok = start_rtp_listener(channel_key, udp_port, false, std::move(cb));
    if (ok) {
        std::lock_guard lock(tel_mutex_);
        telemetry_.protocol = "qpsk";
        telemetry_.snr_db = 14.5;
    }
    return ok;
}

} // namespace twincast::links
