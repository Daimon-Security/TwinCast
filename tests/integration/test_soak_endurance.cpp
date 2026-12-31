#include "twincast/audio/mixer.hpp"
#include "twincast/automation/automation.hpp"
#include "twincast/db/database.hpp"
#include "twincast/links/stream_receiver.hpp"
#include "twincast/recording/recorder.hpp"

#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <thread>
#include <vector>

int main(int argc, char** argv) {
    int duration_sec = 2;
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--duration-sec" && i + 1 < argc) {
            duration_sec = std::max(1, std::atoi(argv[++i]));
        }
    }

    std::cout << "[Soak Test] Running continuous broadcast endurance test (" << duration_sec << "s)...\n";
    std::filesystem::remove_all("build/test_soak_data");
    std::filesystem::create_directories("build/test_soak_data/media");

    twincast::db::DatabaseService db;
    std::string err;
    assert(db.open("build/test_soak_data/twincast.db", err));
    assert(db.seed_initial_data_if_empty("build/test_soak_data/media"));

    twincast::audio::AudioEngine audio;
    assert(audio.start(false));
    twincast::recording::RecorderService rec;
    twincast::automation::BroadcastController ctrl(db, audio, rec);
    ctrl.start("twin_fm_969");

    // Verify external PCM ring buffer push into mic1
    audio.set_source_feed("mic1", true, true, false);
    std::vector<float> ext_pcm(twincast::kFramesPerBuffer * 2, 0.25f);
    for (int k = 0; k < 4; ++k) {
        audio.push_external_pcm("mic1", ext_pcm.data(), twincast::kFramesPerBuffer);
    }

    assert(ctrl.play("SoakRunner"));

    auto start = std::chrono::steady_clock::now();
    int ticks = 0;
    while (std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - start).count() < duration_sec) {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        ticks++;
        if (ticks % 5 == 0) {
            ctrl.trigger_cart("pad_aplausos", err);
        }
        auto m = audio.get_air_meters();
        assert(m.peak_l_db > -60.0f);
    }

    assert(audio.get_underruns() == 0);
    ctrl.stop();
    audio.stop();
    db.close();
    std::cout << "[Soak Test] PASSED (" << duration_sec << "s continuous, 0 underruns)!\n";
    return 0;
}
