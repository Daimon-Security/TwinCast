#include "twincast/audio/mixer.hpp"
#include "twincast/automation/automation.hpp"
#include "twincast/db/database.hpp"
#include "twincast/plugins/plugin_manager.hpp"
#include "twincast/recording/recorder.hpp"

#include <cassert>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <thread>
#include <vector>

int main() {
    std::cout << "[Phase 9-11] Running Plugins, Multi-station, Recovery & Concurrency Stress tests...\n";
    std::filesystem::remove_all("build/test_p911_data");
    std::filesystem::create_directories("build/test_p911_data/media");
    std::filesystem::create_directories("build/test_p911_data/plugins/good");
    std::filesystem::create_directories("build/test_p911_data/plugins/bad");

    // 1. PluginManager permission validation
    {
        std::ofstream f1("build/test_p911_data/plugins/good/plugin.json");
        f1 << R"({"id":"p.good","name":"Good","version":"1.0","author":"Test","permissions":["read:status","subscribe:events"]})";
        std::ofstream f2("build/test_p911_data/plugins/bad/plugin.json");
        f2 << R"({"id":"p.bad","name":"Bad","version":"1.0","author":"Test","permissions":["exec:arbitrary_shell"]})";
    }
    twincast::plugins::PluginManager pm("build/test_p911_data/plugins");
    assert(pm.scan_plugins() == 2);
    std::string perr;
    assert(pm.set_plugin_enabled("p.good", false, perr));
    assert(pm.set_plugin_enabled("p.good", true, perr));
    assert(!pm.set_plugin_enabled("p.bad", true, perr)); // Must reject disallowed permission

    // 2. Multi-station & Crash/Restart Recovery
    {
        twincast::db::DatabaseService db;
        std::string err;
        assert(db.open("build/test_p911_data/twincast.db", err));
        assert(db.seed_initial_data_if_empty("build/test_p911_data/media"));

        twincast::db::StationRecord new_st;
        new_st.id = "twin_hits_99";
        new_st.name = "Twin Hits 99.1";
        new_st.frequency = "99.1 MHz";
        new_st.network_name = "Cadena Twin";
        new_st.studio_name = "Studio C";
        new_st.timezone = "GMT -03:00";
        new_st.automation_mode = "AUTO";
        assert(db.create_station(new_st));
        assert(db.get_stations().size() >= 3);

        twincast::audio::AudioEngine audio;
        assert(audio.start(false));
        twincast::recording::RecorderService rec;
        twincast::automation::BroadcastController ctrl(db, audio, rec);
        ctrl.start("twin_fm_969");

        assert(ctrl.play("RecoveryTest"));
        assert(ctrl.set_automation_mode("MANUAL", "RecoveryTest"));
        ctrl.stop();
        audio.stop();
        db.close();
    }

    // Re-open on same DB to verify state recovery + concurrent stress
    {
        twincast::db::DatabaseService db;
        std::string err;
        assert(db.open("build/test_p911_data/twincast.db", err));
        assert(db.get_station("twin_fm_969").automation_mode == "MANUAL");

        twincast::audio::AudioEngine audio;
        assert(audio.start(false));
        twincast::recording::RecorderService rec;
        twincast::automation::BroadcastController ctrl(db, audio, rec);
        ctrl.start("twin_fm_969");

        std::vector<std::thread> workers;
        for (int t = 0; t < 4; ++t) {
            workers.emplace_back([&, t]() {
                for (int i = 0; i < 50; ++i) {
                    auto pl = db.get_playlist("twin_fm_969");
                    assert(!pl.empty());
                    auto m = audio.get_air_meters();
                    (void)m;
                    db.add_audit_log("twin_fm_969", "stress_" + std::to_string(t), "PING", "iter_" + std::to_string(i));
                }
            });
        }
        for (auto& w : workers) w.join();

        ctrl.stop();
        audio.stop();
        db.close();
    }

    std::cout << "[Phase 9-11] ALL TESTS PASSED!\n";
    return 0;
}
