#include "twincast/audio/mixer.hpp"
#include "twincast/automation/automation.hpp"
#include "twincast/db/database.hpp"
#include "twincast/gateway/http_ws_server.hpp"
#include "twincast/recording/recorder.hpp"

#include <cassert>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <thread>

int main() {
    std::cout << "[Phase 2] Running full integration tests...\n";
    std::filesystem::remove_all("build/test_p2_data");
    std::filesystem::create_directories("build/test_p2_data/media");
    std::filesystem::create_directories("build/test_p2_data/shared/Commands");
    std::filesystem::create_directories("build/test_p2_data/shared/Responses");
    std::filesystem::create_directories("build/test_p2_data/shared/Failed");

    twincast::db::DatabaseService db;
    std::string err;
    assert(db.open("build/test_p2_data/twincast.db", err));
    assert(db.seed_initial_data_if_empty("build/test_p2_data/media"));

    twincast::audio::AudioEngine audio;
    assert(audio.start(false));

    twincast::recording::RecorderService recorder;
    twincast::automation::BroadcastController ctrl(db, audio, recorder);
    ctrl.start("twin_fm_969");

    // 1. Play & verify ON AIR
    assert(ctrl.play("TestOperator"));
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    assert(audio.is_air_emitting());

    // 2. Switch AUTO -> MANUAL without cutting current audio
    assert(ctrl.set_automation_mode("MANUAL", "TestOperator"));
    assert(ctrl.get_active_station().automation_mode == "MANUAL");
    assert(audio.get_deck_status("main").state == twincast::PlaybackState::Playing);
    assert(ctrl.set_automation_mode("AUTO", "TestOperator"));

    // 3. CUE source must NOT put it ON AIR
    assert(ctrl.cue_source("src_ip_studio2", "TestOperator", err));
    assert(db.get_source("src_ip_studio2").status == "cued");

    // 4. SWAP TO AIR
    assert(ctrl.swap_to_air("src_ip_studio2", "TestOperator", err));
    assert(db.get_source("src_ip_studio2").status == "on_air");

    // 5. Playlist Maker with real diagnostics
    auto gen = ctrl.generate_playlist("by_genre", "Pop Internacional", "", 5, false, "TestOperator");
    assert(gen.ok);
    assert(!gen.items.empty());
    assert(!gen.diagnostics.empty());

    // 6. Real WAV recording from AIR bus
    assert(ctrl.start_recording("wav", "TestOperator", err));
    std::this_thread::sleep_for(std::chrono::milliseconds(250));
    auto rec_st = ctrl.stop_recording("TestOperator");
    assert(!rec_st.active);
    assert(rec_st.bytes_written > 1000);
    assert(std::filesystem::exists(rec_st.file_path));

    // 7. Shared Folder Control idempotency
    {
        std::ofstream ofs("build/test_p2_data/shared/Commands/cmd1.json");
        ofs << "{\"id\":\"cmd_100\",\"idempotency_key\":\"idem_100\",\"action\":\"playback.next\",\"actor\":\"smb_test\"}";
    }
    ctrl.process_shared_folder_commands("build/test_p2_data/shared");
    assert(std::filesystem::exists("build/test_p2_data/shared/Responses/cmd1.json"));
    assert(db.has_gateway_command("idem_100"));

    // 8. HTTP/WS Server bind & stop
    twincast::gateway::HttpWsServer server(db, audio, recorder, ctrl, "ui");
    assert(server.start(18089));
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    server.stop();

    ctrl.stop();
    audio.stop();
    db.close();
    std::cout << "[Phase 2] ALL INTEGRATION TESTS PASSED!\n";
    return 0;
}
