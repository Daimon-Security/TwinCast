#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace twincast::audio {

struct DecodedAudioInfo {
    bool ok = false;
    std::string error;
    uint32_t sample_rate = 44100;
    uint32_t channels = 2;
    int64_t duration_ms = 0;
    std::string title;
    std::string artist;
    std::string album;
    std::string genre;
    std::vector<float> pcm_interleaved; // Stereo 44100 Hz float32
    std::vector<float> waveform_peaks;  // Normalized [0..1] envelope (e.g. 128 bins)
};

class AudioDecoder {
public:
    static bool init_global();
    static void shutdown_global();

    // Decodes WAV/FLAC/OGG (via libsndfile) or MP3 (via libmpg123) into 44.1kHz stereo float32.
    static DecodedAudioInfo decode_file(const std::string& path, size_t waveform_bins = 128);

    // Fast metadata/duration probe without keeping full PCM in memory.
    static DecodedAudioInfo probe_file(const std::string& path);

    // Generates a real musical WAV file on disk (used for test fixtures & initial broadcast library).
    static bool generate_musical_wav(const std::string& path,
                                     double duration_sec,
                                     double base_freq_hz,
                                     double chord_ratio1 = 1.25,
                                     double chord_ratio2 = 1.5,
                                     float amplitude = 0.45f);
};

} // namespace twincast::audio
