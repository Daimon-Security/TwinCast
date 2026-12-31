#include "twincast/audio/mixer.hpp"
#include "twincast/links/stream_receiver.hpp"

#include <arpa/inet.h>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstring>
#include <iostream>
#include <netinet/in.h>
#include <opus/opus.h>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>
#include <vector>

int main() {
    std::cout << "[Protocols Test] Running real RTP + Opus UDP streaming test...\n";

    twincast::audio::AudioEngine audio;
    assert(audio.start(false));
    audio.set_source_feed("ip1", false, true, false); // Route ip1 to AIR (no sine fallback)

    twincast::links::StreamReceiver recv;
    const uint16_t rtp_port = 15004;
    assert(recv.start_rtp_listener("ip1", rtp_port, true, [&](const std::string& key, const float* pcm, size_t frames) {
        audio.push_external_pcm(key, pcm, frames);
    }));

    // Create real Opus encoder (48kHz stereo, 20ms frames = 960 samples)
    int err = OPUS_OK;
    OpusEncoder* enc = opus_encoder_create(48000, 2, OPUS_APPLICATION_AUDIO, &err);
    assert(enc && err == OPUS_OK);

    int udp = ::socket(AF_INET, SOCK_DGRAM, 0);
    assert(udp >= 0);
    sockaddr_in dst{};
    dst.sin_family = AF_INET;
    dst.sin_port = htons(rtp_port);
    dst.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    std::vector<float> pcm48(960 * 2, 0.0f);
    std::vector<unsigned char> pkt(12 + 1024);
    double phase = 0.0;
    constexpr double two_pi = 6.28318530717958647692;

    float max_peak_l = -96.0f;
    for (uint16_t seq = 1; seq <= 35; ++seq) {
        for (int i = 0; i < 960; ++i) {
            float s = static_cast<float>(0.45 * std::sin(phase));
            phase += (two_pi * 440.0) / 48000.0;
            pcm48[i * 2] = s;
            pcm48[i * 2 + 1] = s;
        }
        int enc_bytes = opus_encode_float(enc, pcm48.data(), 960, pkt.data() + 12, 1024);
        assert(enc_bytes > 0);

        // Build RFC 3550 12-byte RTP header
        std::memset(pkt.data(), 0, 12);
        pkt[0] = 0x80; // V=2
        pkt[1] = 96;   // Dynamic PT 96 (Opus)
        pkt[2] = static_cast<unsigned char>((seq >> 8) & 0xFF);
        pkt[3] = static_cast<unsigned char>(seq & 0xFF);

        ::sendto(udp, pkt.data(), static_cast<size_t>(12 + enc_bytes), 0,
                 reinterpret_cast<sockaddr*>(&dst), sizeof(dst));
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
        if (seq >= 10) {
            max_peak_l = std::max(max_peak_l, audio.get_air_meters().peak_l_db);
        }
    }

    auto tel = recv.telemetry();
    std::cout << "  RTP/Opus packets_received=" << tel.packets_received
              << " | AIR Peak L=" << max_peak_l << " dB\n";

    assert(tel.packets_received >= 25);
    assert(max_peak_l > -25.0f);

    ::close(udp);
    opus_encoder_destroy(enc);
    recv.stop();
    audio.stop();
    std::cout << "[Protocols Test] ALL TESTS PASSED!\n";
    return 0;
}
