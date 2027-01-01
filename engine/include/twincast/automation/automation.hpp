#pragma once

#include "twincast/audio/mixer.hpp"
#include "twincast/db/database.hpp"
#include "twincast/recording/recorder.hpp"

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace twincast::automation {

struct PlaylistDiagnostic {
    std::string media_id;
    std::string title;
    std::string artist;
    bool selected = false;
    std::string reason;
};

struct PlaylistGenResult {
    bool ok = false;
    std::string mode;
    int64_t total_duration_ms = 0;
    std::vector<db::PlaylistItemRecord> items;
    std::vector<PlaylistDiagnostic> diagnostics;
    std::string error;
};

using EventBroadcastCallback = std::function<void(const std::string& event_name, const std::string& json_payload)>;

class BroadcastController {
public:
    BroadcastController(db::DatabaseService& db,
                        audio::AudioEngine& audio,
                        recording::RecorderService& recorder);
    ~BroadcastController();

    void start(const std::string& active_station_id = "twin_fm_969");
    void stop();

    void set_event_callback(EventBroadcastCallback cb);

    // Station context
    std::string active_station_id() const;
    bool switch_station(const std::string& station_id, std::string& out_error);
    db::StationRecord get_active_station() const;

    // Playback & Continuity
    bool play(const std::string& actor = "Operador");
    bool pause(const std::string& actor = "Operador");
    bool stop_playback(const std::string& actor = "Operador");
    bool next_track(const std::string& actor = "Operador");
    bool play_playlist_item_now(const std::string& item_id, const std::string& actor = "Operador");
    bool fade_out(const std::string& actor = "Operador");
    bool segue(const std::string& actor = "Operador");
    void set_stop_after_current(bool enabled, const std::string& actor = "Operador");
    bool set_automation_mode(const std::string& mode, const std::string& actor = "Operador");

    // Aux Decks (deck_a, deck_b)
    bool deck_load(const std::string& deck_id, const std::string& media_id, std::string& out_error);
    bool deck_play(const std::string& deck_id);
    bool deck_pause(const std::string& deck_id);
    bool deck_stop(const std::string& deck_id);
    void deck_cue(const std::string& deck_id, bool pfl);

    // Cartuchera
    bool trigger_cart(const std::string& pad_id, std::string& out_error);
    void stop_cart(const std::string& pad_id);
    void stop_all_cart();

    // Links / Sources
    bool cue_source(const std::string& source_id, const std::string& actor, std::string& out_error);
    bool swap_to_air(const std::string& source_id, const std::string& actor, std::string& out_error);
    bool to_air(const std::string& source_id, const std::string& actor, std::string& out_error);
    bool standby_source(const std::string& source_id, const std::string& actor);
    bool set_source_failover(const std::string& source_id, bool enabled);
    bool execute_auto_failover(const std::string& reason);

    // Playlist Maker
    PlaylistGenResult generate_playlist(const std::string& mode,
                                        const std::string& genre_or_category,
                                        const std::string& clock_id,
                                        int target_minutes,
                                        bool apply_to_continuity,
                                        const std::string& actor = "Operador");

    // Recording
    bool start_recording(const std::string& format, const std::string& actor, std::string& out_error);
    void pause_recording(bool paused);
    recording::RecordingStatus stop_recording(const std::string& actor);

    // HTH (ZaraRadio time announcement), NowPlaying.txt & Commercial Traffic
    bool announce_hth_hour(std::string& out_error);
    int insert_commercial_block(std::string& out_error);
    void write_nowplaying_txt(const std::string& artist, const std::string& title);

    // Shared Folder Control
    void process_shared_folder_commands(const std::string& control_root);

private:
    void on_audio_track_finished(const std::string& deck_id, const std::string& media_id);
    void on_silence_changed(bool silent, int64_t silent_ms);
    bool load_and_play_playlist_item(const db::PlaylistItemRecord& item, const std::string& trigger_mode);
    void emit_event(const std::string& name, const std::string& payload_json);
    void shared_folder_loop();

    db::DatabaseService& db_;
    audio::AudioEngine& audio_;
    recording::RecorderService& recorder_;

    mutable std::mutex mutex_;
    std::string active_station_id_ = "twin_fm_969";
    std::string current_playlist_item_id_;
    bool stop_after_current_ = false;

    EventBroadcastCallback event_cb_;
    std::atomic<bool> running_{false};
    std::thread shared_folder_thread_;
    int last_hth_hour_ = -1;
    int last_schedule_minute_ = -1;
    std::string last_schedule_block_id_;
};

} // namespace twincast::automation
