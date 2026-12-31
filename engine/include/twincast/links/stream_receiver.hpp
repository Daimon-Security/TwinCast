#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#endif

namespace twincast::links {

using ExternalPcmCallback = std::function<void(const std::string& channel_key, const float* stereo_pcm, size_t frames)>;

struct StreamTelemetry {
    std::string protocol; // pulse | tcp_pcm | rtp_opus | rtp_pcm | srt | rtmp | qpsk
    bool connected = false;
    uint64_t packets_received = 0;
    uint64_t packets_lost = 0;
    double bitrate_kbps = 0.0;
    double snr_db = 0.0; // For QPSK satellite
    std::string last_error;
};

class StreamReceiver {
public:
    StreamReceiver() = default;
    ~StreamReceiver();

    // Captures live audio from PulseAudio input (microphone / line-in)
    bool start_pulse_capture(const std::string& channel_key, ExternalPcmCallback cb);

    // Receives raw 44.1kHz stereo float32 PCM over TCP socket
    bool start_tcp_pcm_listener(const std::string& channel_key, uint16_t port, ExternalPcmCallback cb);

    // Receives real RTP (RFC 3550) UDP packets with Opus (libopus) or PCM payload
    bool start_rtp_listener(const std::string& channel_key, uint16_t port, bool opus_codec, ExternalPcmCallback cb);

    // Receives SRT stream (libsrt when compiled with TWINCAST_HAS_SRT)
    bool start_srt_listener(const std::string& channel_key, const std::string& srt_uri, ExternalPcmCallback cb);

    // Receives RTMP / Icecast / RTSP stream (FFmpeg when compiled with TWINCAST_HAS_FFMPEG)
    bool start_ffmpeg_stream(const std::string& channel_key, const std::string& url, ExternalPcmCallback cb);

    // QPSK Satellite Hardware Tuner interface + UDP MPEG-TS/PCM feed
    bool start_qpsk_receiver(const std::string& channel_key, uint16_t udp_port,
                             double freq_mhz, int symbol_rate, ExternalPcmCallback cb);

    void stop();
    bool is_running() const { return running_.load(); }
    StreamTelemetry telemetry() const;

private:
    std::atomic<bool> running_{false};
    std::thread thread_;
#ifdef _WIN32
    SOCKET sock_fd_ = INVALID_SOCKET;
#else
    int sock_fd_ = -1;
#endif
    mutable std::mutex tel_mutex_;
    StreamTelemetry telemetry_;
};

} // namespace twincast::links
