#include "twincast/audio/mixer.hpp"
#include "twincast/automation/automation.hpp"
#include "twincast/db/database.hpp"
#include "twincast/recording/recorder.hpp"

#include <cassert>
#include <filesystem>
#include <iostream>

int main() {
    std::cout << "[Phase 3 & 4] Running Library, PlaylistMaker, Clock & Schedule tests...\n";
    std::filesystem::remove_all("build/test_p34_data");
    std::filesystem::create_directories("build/test_p34_data/media");

    twincast::db::DatabaseService db;
    std::string err;
    assert(db.open("build/test_p34_data/twincast.db", err));
    assert(db.seed_initial_data_if_empty("build/test_p34_data/media"));

    // 1. Media verification: delete a physical file and verify verify_media_files detects it
    std::filesystem::remove("build/test_p34_data/media/titanium.wav");
    int missing = db.verify_media_files("twin_fm_969");
    assert(missing == 1);
    auto m = db.get_media_item("m_titanium");
    assert(m.file_status == "missing");

    // 2. Playlist lock protection on delete & move
    assert(db.toggle_playlist_item_lock("pl_2", true));
    assert(!db.delete_playlist_item("pl_2")); // Locked item MUST NOT be deleted and MUST return false
    auto pl = db.get_playlist("twin_fm_969");
    bool still_there = false;
    for (const auto& item : pl) {
        if (item.id == "pl_2") still_there = true;
    }
    assert(still_there);
    assert(!db.move_playlist_item("twin_fm_969", "pl_2", 5));

    // 3. Clock slot creation & deletion
    twincast::db::ClockSlotRecord sl;
    sl.id = "cs_test_1";
    sl.clock_id = "clk_afternoon";
    sl.position = 99;
    sl.content_type = "music";
    sl.category = "Música A";
    sl.label = "Música Test";
    sl.estimated_duration_ms = 180000;
    assert(db.add_clock_slot(sl));
    auto clk = db.get_clock("clk_afternoon");
    assert(clk.slots.size() >= 7);
    assert(db.delete_clock_slot("cs_test_1"));

    // 4. Schedule overlap detection
    // Seeded schedule has 16:00-18:00 (Tarde Twin). 17:00-19:00 MUST overlap!
    assert(db.has_schedule_overlap("twin_fm_969", "new_blk", "17:00", "19:00"));
    // 20:00-22:00 must NOT overlap
    assert(!db.has_schedule_overlap("twin_fm_969", "new_blk", "20:00", "22:00"));

    // 5. PlaylistMaker with by_clock & repeat_avoid_hours
    twincast::audio::AudioEngine audio;
    assert(audio.start(false));
    twincast::recording::RecorderService rec;
    twincast::automation::BroadcastController ctrl(db, audio, rec);
    ctrl.start("twin_fm_969");

    auto gen_clk = ctrl.generate_playlist("by_clock", "", "clk_afternoon", 60, false, "Tester");
    assert(gen_clk.ok);
    assert(!gen_clk.items.empty());

    ctrl.stop();
    audio.stop();
    db.close();
    std::cout << "[Phase 3 & 4] ALL TESTS PASSED!\n";
    return 0;
}
