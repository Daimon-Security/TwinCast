#include "twincast/audio/mixer.hpp"
#include "twincast/automation/automation.hpp"
#include "twincast/db/database.hpp"
#include "twincast/gateway/http_ws_server.hpp"
#include "twincast/recording/recorder.hpp"

#include <cassert>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <thread>

int main() {
    std::cout << "[Phase 5-8] Running Cartuchera, Mixer, Auto-Failover, MP3 Rec, Commercials & RBAC tests...\n";
    std::filesystem::remove_all("build/test_p58_data");
    std::filesystem::create_directories("build/test_p58_data/media");

    twincast::db::DatabaseService db;
    std::string err;
    assert(db.open("build/test_p58_data/twincast.db", err));
    assert(db.seed_initial_data_if_empty("build/test_p58_data/media"));

    // 1. Multi-bank Cartuchera
    auto bank0 = db.get_cart_pads("twin_fm_969", 0);
    auto bank1 = db.get_cart_pads("twin_fm_969", 1);
    assert(bank0.size() == 12);
    assert(bank1.size() == 4);

    // 2. Mixer channel persistence
    assert(db.save_mixer_channel("twin_fm_969", "mic1", -8.5f, true, false));

    twincast::audio::AudioEngine audio;
    assert(audio.start(false));
    twincast::recording::RecorderService rec;
    twincast::automation::BroadcastController ctrl(db, audio, rec);
    ctrl.start("twin_fm_969");

    // Verify mixer restored persisted fader & mute
    bool mic1_restored = false;
    for (const auto& ch : audio.get_mixer_channels()) {
        if (ch.key == "mic1") {
            assert(ch.fader_db < -8.0f && ch.fader_db > -9.0f);
            assert(ch.muted == true);
            mic1_restored = true;
        }
    }
    assert(mic1_restored);

    // 3. Trigger Cartuchera Bank 1 pad
    assert(ctrl.trigger_cart("pad_b1_flash", err));

    // 4. Commercial creation + Proof of Play
    twincast::db::CommercialSpotRecord spot;
    spot.id = "com_test_99";
    spot.station_id = "twin_fm_969";
    spot.client_name = "TestClient";
    spot.campaign_name = "TestCamp";
    spot.title = "Spot Test";
    spot.media_id = "m_spot_banco";
    spot.plays_scheduled = 5;
    assert(db.upsert_commercial(spot));
    assert(db.record_commercial_proof("twin_fm_969", "m_spot_banco", "main"));

    // 5. Real MP3 recording via LAME
    assert(ctrl.play("Tester"));
    assert(ctrl.start_recording("mp3", "Tester", err));
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    auto rec_st = ctrl.stop_recording("Tester");
    assert(rec_st.format == "mp3");
    assert(rec_st.bytes_written > 500);
    assert(std::filesystem::exists(rec_st.file_path));
    assert(!db.get_recordings("twin_fm_969").empty());

    // 6. Real Auto-Failover on silence detection
    ctrl.stop_all_cart();
    ctrl.stop_playback("Tester");
    audio.set_silence_threshold(-40.0f, 150);
    std::this_thread::sleep_for(std::chrono::milliseconds(400));
    assert(db.get_source("src_failover").status == "on_air");

    // 7. RBAC API Token creation & validation
    twincast::db::ApiTokenRecord tok;
    tok.id = "tok_1";
    tok.name = "Auditor Bot";
    tok.role = "auditor";
    tok.token_hash = "deadbeef1234";
    tok.created_ms = twincast::now_epoch_ms();
    assert(db.create_api_token(tok));
    std::string out_role, out_name;
    assert(db.validate_api_token("deadbeef1234", out_role, out_name));
    assert(out_role == "auditor");

    ctrl.stop();
    audio.stop();
    db.close();
    std::cout << "[Phase 5-8] ALL TESTS PASSED!\n";
    return 0;
}
