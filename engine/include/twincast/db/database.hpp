#pragma once

#include "twincast/core/types.hpp"
#include <mutex>
#include <sqlite3.h>
#include <string>
#include <vector>

namespace twincast::db {

struct StationRecord {
    std::string id;
    std::string name;
    std::string frequency;
    std::string network_name;
    std::string studio_name;
    std::string timezone;
    std::string automation_mode = "AUTO";
    std::string active_source_id;
};

struct MediaItemRecord {
    std::string id;
    std::string station_id;
    std::string file_path;
    std::string title;
    std::string artist;
    std::string album;
    std::string genre;
    std::string category;
    std::string content_type; // music | jingle | id | commercial | cortina | effect | promo
    int64_t duration_ms = 0;
    int bitrate = 320;
    int sample_rate = 44100;
    int channels = 2;
    std::string file_status = "ok";
    int64_t last_played_ms = 0;
    bool is_new_release = false;
};

struct PlaylistItemRecord {
    std::string id;
    std::string station_id;
    int position = 0;
    std::string scheduled_time;
    std::string media_id;
    std::string content_type;
    std::string title;
    std::string artist;
    std::string category;
    int64_t duration_ms = 0;
    std::string status = "queued"; // playing | queued | prepared | skipped | error | locked
    std::string source_origin = "clock";
    bool is_locked = false;
    std::string error_detail;
    std::string file_path;
};

struct CartPadRecord {
    std::string id;
    std::string station_id;
    int bank_index = 0;
    int slot_index = 0;
    std::string label;
    std::string category;
    std::string media_id;
    std::string file_path;
    std::string color_hex;
    std::string shortcut_key;
    float gain_db = 0.0f;
};

struct AudioSourceRecord {
    std::string id;
    std::string station_id;
    std::string name;
    std::string type;
    std::string endpoint;
    std::string channel_key;
    std::string status; // on_air | cued | standby | available | no_signal | disconnected
    int latency_ms = 0;
    int bitrate_kbps = 0;
    bool auto_failover = false;
};

struct ClockSlotRecord {
    std::string id;
    std::string clock_id;
    int position = 0;
    std::string content_type;
    std::string category;
    std::string label;
    int64_t estimated_duration_ms = 0;
    int64_t tolerance_ms = 15000;
    std::string fallback_action = "skip";
};

struct ClockRecord {
    std::string id;
    std::string station_id;
    std::string name;
    std::string time_range;
    std::string genre_desc;
    int64_t target_duration_ms = 3600000;
    std::vector<ClockSlotRecord> slots;
};

struct ScheduleBlockRecord {
    std::string id;
    std::string station_id;
    std::string clock_id;
    std::string start_time;
    std::string end_time;
    std::string name;
    std::string mode; // AUTO | MANUAL | LIVE | RECORDED
    std::string host_name;
};

struct RotationSettingsRecord {
    std::string station_id;
    bool rotate_by_category = true;
    int repeat_avoid_hours = 4;
    int artist_separation_tracks = 2;
    bool normalize_loudness = true;
    bool auto_insert_id = true;
    bool include_new_releases = true;
};

struct CommercialSpotRecord {
    std::string id;
    std::string station_id;
    std::string client_name;
    std::string campaign_name;
    std::string title;
    std::string media_id;
    int priority = 1;
    int plays_scheduled = 0;
    int plays_confirmed = 0;
    std::string status = "active";
};

struct AuditLogRecord {
    int64_t id = 0;
    std::string station_id;
    std::string actor;
    std::string action;
    std::string detail;
    int64_t created_ms = 0;
};

struct RecordingRecord {
    std::string id;
    std::string station_id;
    std::string file_path;
    std::string format;
    int64_t duration_ms = 0;
    int64_t size_bytes = 0;
    std::string status;
    int64_t created_ms = 0;
};

struct MixerChannelPersist {
    std::string key;
    float fader_db = 0.0f;
    bool muted = false;
    bool pfl = false;
};

struct ApiTokenRecord {
    std::string id;
    std::string name;
    std::string role; // admin | operator | auditor
    std::string token_hash;
    int64_t created_ms = 0;
    bool revoked = false;
};

class DatabaseService {
public:
    DatabaseService() = default;
    ~DatabaseService();

    bool open(const std::string& db_path, std::string& out_error);
    void close();

    // Seeds initial station, real WAV media library, playlist, clocks, schedule, cart, sources
    bool seed_initial_data_if_empty(const std::string& media_dir);

    // Stations
    std::vector<StationRecord> get_stations();
    StationRecord get_station(const std::string& id);
    bool create_station(const StationRecord& st);
    bool update_station_mode(const std::string& station_id, const std::string& mode);
    bool update_station_source(const std::string& station_id, const std::string& source_id);

    // Media Library
    std::vector<MediaItemRecord> get_media_items(const std::string& station_id, const std::string& search = "", const std::string& category = "");
    MediaItemRecord get_media_item(const std::string& id);
    bool upsert_media_item(const MediaItemRecord& item);
    bool delete_media_item(const std::string& id);
    int verify_media_files(const std::string& station_id);
    bool mark_media_played(const std::string& media_id, int64_t played_ms);
    int scan_media_directory(const std::string& station_id, const std::string& dir_path, const std::string& default_category = "General");

    // Playlist
    std::vector<PlaylistItemRecord> get_playlist(const std::string& station_id);
    bool replace_playlist(const std::string& station_id, const std::vector<PlaylistItemRecord>& items);
    bool insert_playlist_item(const PlaylistItemRecord& item);
    bool update_playlist_item_status(const std::string& item_id, const std::string& status, const std::string& error_detail = "");
    bool toggle_playlist_item_lock(const std::string& item_id, bool locked);
    bool delete_playlist_item(const std::string& item_id);
    bool move_playlist_item(const std::string& station_id, const std::string& item_id, int new_position);

    // Cartuchera
    std::vector<CartPadRecord> get_cart_pads(const std::string& station_id, int bank_index = -1);
    CartPadRecord get_cart_pad(const std::string& pad_id);
    bool upsert_cart_pad(const CartPadRecord& pad);
    bool delete_cart_pad(const std::string& pad_id);

    // Sources
    std::vector<AudioSourceRecord> get_sources(const std::string& station_id);
    AudioSourceRecord get_source(const std::string& source_id);
    bool upsert_source(const AudioSourceRecord& src);
    bool update_source_status(const std::string& source_id, const std::string& status);
    bool set_source_failover(const std::string& source_id, bool enabled);

    // Clocks & Schedule
    std::vector<ClockRecord> get_clocks(const std::string& station_id);
    ClockRecord get_clock(const std::string& clock_id);
    bool upsert_clock(const ClockRecord& clk);
    bool add_clock_slot(const ClockSlotRecord& slot);
    bool delete_clock_slot(const std::string& slot_id);
    std::vector<ScheduleBlockRecord> get_schedule(const std::string& station_id);
    bool has_schedule_overlap(const std::string& station_id, const std::string& exclude_id,
                              const std::string& start_time, const std::string& end_time);
    bool upsert_schedule_block(const ScheduleBlockRecord& blk);
    bool delete_schedule_block(const std::string& id);

    // Rotation rules
    RotationSettingsRecord get_rotation_settings(const std::string& station_id);
    bool save_rotation_settings(const RotationSettingsRecord& r);

    // Commercials & Proof of Play
    std::vector<CommercialSpotRecord> get_commercials(const std::string& station_id);
    bool upsert_commercial(const CommercialSpotRecord& spot);
    bool delete_commercial(const std::string& id);
    bool record_commercial_proof(const std::string& station_id, const std::string& media_id, const std::string& deck_id);

    // Key-Value Station/App Configuration
    bool set_config(const std::string& key, const std::string& value);
    std::string get_config(const std::string& key, const std::string& default_value = "");

    // Mixer persistence
    bool save_mixer_channel(const std::string& station_id, const std::string& key, float fader_db, bool muted, bool pfl);
    std::vector<MixerChannelPersist> get_mixer_channels(const std::string& station_id);

    // RBAC API Tokens
    bool create_api_token(const ApiTokenRecord& tok);
    bool validate_api_token(const std::string& token_hash, std::string& out_role, std::string& out_name);
    bool revoke_api_token(const std::string& token_id);
    std::vector<ApiTokenRecord> list_api_tokens();

    // Play History, Recordings & Audit Log
    bool add_play_history(const std::string& station_id, const std::string& media_id,
                          const std::string& title, const std::string& artist,
                          const std::string& category, const std::string& content_type,
                          int64_t duration_ms, const std::string& trigger_mode);
    bool was_artist_played_recently(const std::string& station_id, const std::string& artist, int hours);
    std::vector<std::string> get_recent_artists(const std::string& station_id, int limit);

    bool add_recording_record(const std::string& id, const std::string& station_id,
                              const std::string& file_path, const std::string& format,
                              int64_t duration_ms, int64_t size_bytes, const std::string& status);
    std::vector<RecordingRecord> get_recordings(const std::string& station_id);

    bool add_audit_log(const std::string& station_id, const std::string& actor,
                       const std::string& action, const std::string& detail);
    std::vector<AuditLogRecord> get_audit_logs(const std::string& station_id, int limit = 100);

    // Command Idempotency
    bool has_gateway_command(const std::string& idempotency_key);
    bool save_gateway_command(const std::string& id, const std::string& idempotency_key,
                              const std::string& station_id, const std::string& action,
                              const std::string& status, const std::string& response_json);

private:
    bool exec_sql(const std::string& sql, std::string& out_error);
    bool migrate(std::string& out_error);

    mutable std::mutex mutex_;
    sqlite3* db_ = nullptr;
};

} // namespace twincast::db
