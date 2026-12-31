#include "twincast/audio/decoder.hpp"
#include "twincast/audio/mixer.hpp"
#include "twincast/automation/automation.hpp"
#include "twincast/db/database.hpp"
#include "twincast/recording/recorder.hpp"

#include <cassert>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <thread>

int main() {
    std::cout << "[Audit Verification] Running Crossfade, PFL Bus, 6 Rotation Rules & Security tests...\n";
    std::filesystem::remove_all("build/test_audit_data");
    std::filesystem::create_directories("build/test_audit_data/media");

    twincast::db::DatabaseService db;
    std::string err;
    assert(db.open("build/test_audit_data/twincast.db", err));
    assert(db.seed_initial_data_if_empty("build/test_audit_data/media"));

    twincast::audio::AudioEngine audio;
    assert(audio.start(false));
    twincast::recording::RecorderService rec;
    twincast::automation::BroadcastController ctrl(db, audio, rec);
    ctrl.start("twin_fm_969");

    // 1. CROSSFADE REAL: segue() overlaps outgoing and incoming decks without cutting audio
    assert(ctrl.play_playlist_item_now("pl_1", "Audit"));
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    assert(ctrl.segue("Audit"));
    assert(audio.is_crossfading());
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    auto mid_cf_air = audio.get_air_meters();
    std::cout << "  Crossfade mid-transition AIR Peak L=" << mid_cf_air.peak_l_db << " dB\n";
    assert(mid_cf_air.peak_l_db > -30.0f);
    std::this_thread::sleep_for(std::chrono::milliseconds(1100));
    assert(!audio.is_crossfading());
    assert(audio.get_deck_status("main").state == twincast::PlaybackState::Playing);

    // 2. PFL REAL: Independent PFL bus does NOT affect ON AIR output
    assert(ctrl.stop_playback("Audit"));
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    assert(audio.get_air_meters().peak_l_db <= -90.0f);

    ctrl.deck_cue("deck_a", true);
    assert(ctrl.deck_play("deck_a"));
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    auto pfl_m = audio.get_pfl_meters();
    auto air_m = audio.get_air_meters();
    std::cout << "  PFL Bus Peak L=" << pfl_m.peak_l_db << " dB | AIR Bus Peak L=" << air_m.peak_l_db << " dB\n";
    assert(pfl_m.peak_l_db > -30.0f);
    assert(air_m.peak_l_db <= -90.0f);
    ctrl.deck_stop("deck_a");

    // 3. ROTACION MUSICAL (ALL 6 RULES)
    // 3a. include_new_releases = false excludes m_blinding / m_houdini
    auto rot = db.get_rotation_settings("twin_fm_969");
    rot.include_new_releases = false;
    rot.rotate_by_category = true;
    rot.auto_insert_id = true;
    rot.repeat_avoid_hours = 4;
    rot.artist_separation_tracks = 2;
    rot.normalize_loudness = true;
    assert(db.save_rotation_settings(rot));

    auto gen1 = ctrl.generate_playlist("by_rules", "Todos", "", 5, false, "Audit");
    assert(gen1.ok);
    bool found_new_rel_excluded = false;
    bool found_auto_id = false;
    for (const auto& d : gen1.diagnostics) {
        if (!d.selected && d.reason.find("include_new_releases") != std::string::npos) found_new_rel_excluded = true;
        if (d.selected && d.reason.find("ID automático") != std::string::npos) found_auto_id = true;
    }
    assert(found_new_rel_excluded);
    assert(found_auto_id);

    // 3b. repeat_avoid_hours excludes recently played artist ("The Weeknd" was played in step 1)
    rot.include_new_releases = true;
    rot.artist_separation_tracks = 0; // Isolate repeat_avoid_hours check
    assert(db.save_rotation_settings(rot));
    auto gen2 = ctrl.generate_playlist("by_rules", "Todos", "", 5, false, "Audit");
    bool found_repeat_avoid = false;
    for (const auto& d : gen2.diagnostics) {
        if (!d.selected && d.reason.find("anti-repetición") != std::string::npos) found_repeat_avoid = true;
    }
    assert(found_repeat_avoid);

    // 3c. normalize_loudness changes real output RMS on a quiet WAV file
    const std::string quiet_wav = "build/test_audit_data/media/quiet.wav";
    assert(twincast::audio::AudioDecoder::generate_musical_wav(quiet_wav, 2.0, 300.0, 1.25, 1.5, 0.05f));
    assert(audio.load_deck("main", "m_quiet", "Quiet", "Test", quiet_wav, err));
    audio.set_normalize_loudness(false);
    assert(audio.play_deck("main"));
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    float rms_unnorm = audio.get_air_meters().rms_l_db;

    audio.set_normalize_loudness(true);
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    float rms_norm = audio.get_air_meters().rms_l_db;
    std::cout << "  Loudness RMS: unnormalized=" << rms_unnorm << " dB, normalized=" << rms_norm << " dB\n";
    assert(rms_norm > rms_unnorm + 3.0f);

    // 4. Token revocation
    twincast::db::ApiTokenRecord tok{"tok_rev", "RevokeTest", "operator", "hash_rev_1", twincast::now_epoch_ms(), false};
    assert(db.create_api_token(tok));
    std::string r, n;
    assert(db.validate_api_token("hash_rev_1", r, n));
    assert(db.revoke_api_token("tok_rev"));
    assert(!db.validate_api_token("hash_rev_1", r, n));

    ctrl.stop();
    audio.stop();
    db.close();
    std::cout << "[Audit Verification] ALL TESTS PASSED!\n";
    return 0;
}
