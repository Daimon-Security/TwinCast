#include "twincast/audio/decoder.hpp"
#include "twincast/audio/mixer.hpp"

#include <cassert>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <numeric>
#include <thread>

int main() {
    std::cout << "[Phase 1] Running Audio Engine unit tests...\n";
    std::filesystem::create_directories("build/test_fixtures");

    const std::string track_wav = "build/test_fixtures/track1.wav";
    const std::string jingle_wav = "build/test_fixtures/jingle1.wav";

    assert(twincast::audio::AudioDecoder::generate_musical_wav(track_wav, 2.0, 261.63, 1.25, 1.5, 0.5f));
    assert(twincast::audio::AudioDecoder::generate_musical_wav(jingle_wav, 0.5, 523.25, 1.25, 1.5, 0.4f));

    auto probe = twincast::audio::AudioDecoder::probe_file(track_wav);
    assert(probe.ok);
    assert(probe.duration_ms >= 1950 && probe.duration_ms <= 2050);

    auto decoded = twincast::audio::AudioDecoder::decode_file(track_wav, 128);
    assert(decoded.ok);
    assert(decoded.waveform_peaks.size() == 128);
    float wf_sum = std::accumulate(decoded.waveform_peaks.begin(), decoded.waveform_peaks.end(), 0.0f);
    assert(wf_sum > 10.0f);

    twincast::audio::AudioEngine engine;
    assert(engine.start(false)); // Realtime PCM sink for deterministic test

    std::atomic<bool> finished_fired{false};
    engine.set_on_track_finished([&](const std::string& deck_id, const std::string& media_id) {
        if (deck_id == "main" && media_id == "m1") {
            finished_fired.store(true);
        }
    });

    std::string err;
    assert(engine.load_deck("main", "m1", "Test Track", "Test Artist", track_wav, err));
    assert(engine.play_deck("main"));
    assert(engine.is_air_emitting());

    // Trigger cartuchera simultaneously
    assert(engine.trigger_cart_pad("pad_1", "Jingle Test", jingle_wav, 0.0f, err));

    std::this_thread::sleep_for(std::chrono::milliseconds(150));

    auto meters = engine.get_air_meters();
    std::cout << "  AIR Peak L=" << meters.peak_l_db << " dB, R=" << meters.peak_r_db
              << " dB, RMS L=" << meters.rms_l_db << " dB\n";
    assert(meters.peak_l_db > -30.0f);
    assert(meters.peak_r_db > -30.0f);

    float spec_sum = std::accumulate(meters.spectrum.begin(), meters.spectrum.end(), 0.0f);
    std::cout << "  FFTW3 Spectrum energy sum=" << spec_sum << "\n";
    assert(spec_sum > 0.1f);

    // Mute AIR master and verify real silence on meters
    engine.set_channel_mute("air", true);
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    auto muted_meters = engine.get_air_meters();
    assert(muted_meters.peak_l_db <= -90.0f);

    engine.set_channel_mute("air", false);
    assert(engine.fade_out_deck("main", 180));
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    assert(finished_fired.load());

    engine.stop();
    std::cout << "[Phase 1] ALL TESTS PASSED!\n";
    return 0;
}
