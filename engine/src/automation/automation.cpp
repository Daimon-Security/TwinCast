#include "twincast/automation/automation.hpp"

#include <algorithm>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace twincast::automation {

namespace {
std::string format_clock_time(int offset_sec) {
    auto now = std::chrono::system_clock::now() + std::chrono::seconds(offset_sec);
    std::time_t t = std::chrono::system_clock::to_time_t(now);
    std::tm tm_buf{};
#ifdef _WIN32
    localtime_s(&tm_buf, &t);
#else
    localtime_r(&t, &tm_buf);
#endif
    char buf[16];
    std::strftime(buf, sizeof(buf), "%H:%M:%S", &tm_buf);
    return std::string(buf);
}

std::string extract_json_string(const std::string& json, const std::string& key) {
    std::string pat = "\"" + key + "\"";
    auto pos = json.find(pat);
    if (pos == std::string::npos) return "";
    pos = json.find(':', pos + pat.size());
    if (pos == std::string::npos) return "";
    pos = json.find('"', pos + 1);
    if (pos == std::string::npos) return "";
    auto end = json.find('"', pos + 1);
    if (end == std::string::npos) return "";
    return json.substr(pos + 1, end - pos - 1);
}
} // namespace

BroadcastController::BroadcastController(db::DatabaseService& db,
                                         audio::AudioEngine& audio,
                                         recording::RecorderService& recorder)
    : db_(db), audio_(audio), recorder_(recorder) {}

BroadcastController::~BroadcastController() {
    stop();
}

void BroadcastController::start(const std::string& active_station_id) {
    active_station_id_ = active_station_id;

    audio_.set_on_track_finished([this](const std::string& deck_id, const std::string& media_id) {
        on_audio_track_finished(deck_id, media_id);
    });
    audio_.set_air_audio_tap([this](const float* pcm, size_t frames) {
        recorder_.write_frames(pcm, frames);
    });
    audio_.set_on_silence_state([this](bool silent, int64_t ms) {
        on_silence_changed(silent, ms);
    });

    // Restore persisted mixer channel faders/mutes/PFL and loudness normalization
    for (const auto& ch : db_.get_mixer_channels(active_station_id_)) {
        audio_.set_channel_fader(ch.key, ch.fader_db);
        audio_.set_channel_mute(ch.key, ch.muted);
        audio_.set_channel_pfl(ch.key, ch.pfl);
    }
    audio_.set_normalize_loudness(db_.get_rotation_settings(active_station_id_).normalize_loudness);

    // Load Aux Decks A & B with real media if available
    auto media = db_.get_media_items(active_station_id_);
    std::string err;
    for (const auto& m : media) {
        if (m.id == "m_wakemeup") audio_.load_deck("deck_a", m.id, m.title, m.artist, m.file_path, err);
        if (m.id == "m_titanium") audio_.load_deck("deck_b", m.id, m.title, m.artist, m.file_path, err);
    }

    // Continuity recovery: prepare or resume first valid playlist item
    auto pl = db_.get_playlist(active_station_id_);
    for (const auto& item : pl) {
        if (item.status == "playing" || item.status == "queued") {
            db_.update_playlist_item_status(item.id, "queued");
            audio_.load_deck("main", item.media_id, item.title, item.artist, item.file_path, err);
            current_playlist_item_id_ = item.id;
            break;
        }
    }

    running_.store(true);
    shared_folder_thread_ = std::thread([this]() { shared_folder_loop(); });
}

void BroadcastController::stop() {
    running_.store(false);
    if (shared_folder_thread_.joinable()) {
        shared_folder_thread_.join();
    }
}

void BroadcastController::set_event_callback(EventBroadcastCallback cb) {
    std::lock_guard lock(mutex_);
    event_cb_ = std::move(cb);
}

void BroadcastController::emit_event(const std::string& name, const std::string& payload_json) {
    EventBroadcastCallback cb;
    {
        std::lock_guard lock(mutex_);
        cb = event_cb_;
    }
    if (cb) cb(name, payload_json);
}

std::string BroadcastController::active_station_id() const {
    std::lock_guard lock(mutex_);
    return active_station_id_;
}

bool BroadcastController::switch_station(const std::string& station_id, std::string& out_error) {
    auto st = db_.get_station(station_id);
    if (st.id.empty()) {
        out_error = "Station not found";
        return false;
    }
    {
        std::lock_guard lock(mutex_);
        active_station_id_ = station_id;
    }
    db_.add_audit_log(station_id, "Operador", "SWITCH_STATION", "Contexto cambiado a " + st.name);
    emit_event("station.status.changed", "{\"station_id\":\"" + json_escape(station_id) + "\"}");
    return true;
}

db::StationRecord BroadcastController::get_active_station() const {
    return db_.get_station(active_station_id());
}

bool BroadcastController::load_and_play_playlist_item(const db::PlaylistItemRecord& item, const std::string& trigger_mode) {
    std::string err;
    if (!audio_.load_deck("main", item.media_id, item.title, item.artist, item.file_path, err)) {
        db_.update_playlist_item_status(item.id, "error", err);
        emit_event("engine.error", "{\"item_id\":\"" + json_escape(item.id) + "\",\"error\":\"" + json_escape(err) + "\"}");
        return false;
    }
    if (!audio_.play_deck("main")) return false;

    {
        std::lock_guard lock(mutex_);
        if (!current_playlist_item_id_.empty() && current_playlist_item_id_ != item.id) {
            db_.update_playlist_item_status(current_playlist_item_id_, "played");
        }
        current_playlist_item_id_ = item.id;
    }

    db_.update_playlist_item_status(item.id, "playing");
    db_.mark_media_played(item.media_id, now_epoch_ms());
    db_.add_play_history(active_station_id_, item.media_id, item.title, item.artist,
                         item.category, item.content_type, item.duration_ms, trigger_mode);

    if (item.content_type == "commercial") {
        db_.record_commercial_proof(active_station_id_, item.media_id, "main");
        emit_event("commercial.started", "{\"media_id\":\"" + json_escape(item.media_id) + "\",\"title\":\"" + json_escape(item.title) + "\"}");
    }

    emit_event("playback.started", "{\"item_id\":\"" + json_escape(item.id) + "\",\"title\":\"" + json_escape(item.title) + "\"}");
    emit_event("playlist.updated", "{\"station_id\":\"" + json_escape(active_station_id_) + "\"}");
    write_nowplaying_txt(item.artist, item.title);
    return true;
}

bool BroadcastController::play(const std::string& actor) {
    auto st = audio_.get_deck_status("main");
    if (st.state == PlaybackState::Paused) {
        if (audio_.play_deck("main")) {
            db_.add_audit_log(active_station_id_, actor, "PLAYBACK_RESUME", st.title);
            emit_event("playback.started", "{\"title\":\"" + json_escape(st.title) + "\"}");
            return true;
        }
    }
    if (st.state == PlaybackState::Stopped && !st.file_path.empty()) {
        if (audio_.play_deck("main")) {
            if (!current_playlist_item_id_.empty()) {
                db_.update_playlist_item_status(current_playlist_item_id_, "playing");
            }
            db_.add_audit_log(active_station_id_, actor, "PLAYBACK_START", st.title);
            emit_event("playback.started", "{\"title\":\"" + json_escape(st.title) + "\"}");
            emit_event("playlist.updated", "{}");
            write_nowplaying_txt(st.artist, st.title);
            return true;
        }
    }
    return next_track(actor);
}

bool BroadcastController::pause(const std::string& actor) {
    if (audio_.pause_deck("main")) {
        db_.add_audit_log(active_station_id_, actor, "PLAYBACK_PAUSE", "Reproducción pausada");
        emit_event("playback.paused", "{}");
        return true;
    }
    return false;
}

bool BroadcastController::stop_playback(const std::string& actor) {
    if (audio_.stop_deck("main")) {
        if (!current_playlist_item_id_.empty()) {
            db_.update_playlist_item_status(current_playlist_item_id_, "queued");
        }
        write_nowplaying_txt("", "");
        db_.add_audit_log(active_station_id_, actor, "PLAYBACK_STOP", "Emisión detenida por operador");
        emit_event("playback.stopped", "{}");
        emit_event("playlist.updated", "{}");
        return true;
    }
    return false;
}

bool BroadcastController::next_track(const std::string& actor) {
    auto pl = db_.get_playlist(active_station_id_);
    bool found_current = current_playlist_item_id_.empty();
    for (const auto& item : pl) {
        if (!found_current) {
            if (item.id == current_playlist_item_id_) found_current = true;
            continue;
        }
        if (item.status == "queued" || item.status == "prepared" || item.status == "locked") {
            if (load_and_play_playlist_item(item, "manual")) {
                db_.add_audit_log(active_station_id_, actor, "PLAYBACK_NEXT", item.title);
                return true;
            }
        }
    }
    // Wrap around to first queued/played if needed in continuous 24/7 mode
    for (const auto& item : pl) {
        if (item.status == "queued" || item.status == "prepared") {
            if (load_and_play_playlist_item(item, "manual")) {
                db_.add_audit_log(active_station_id_, actor, "PLAYBACK_NEXT", item.title);
                return true;
            }
        }
    }
    return false;
}

bool BroadcastController::play_playlist_item_now(const std::string& item_id, const std::string& actor) {
    auto pl = db_.get_playlist(active_station_id_);
    for (const auto& item : pl) {
        if (item.id == item_id) {
            if (load_and_play_playlist_item(item, "manual")) {
                db_.add_audit_log(active_station_id_, actor, "PLAYLIST_JUMP", item.title);
                return true;
            }
            return false;
        }
    }
    return false;
}

bool BroadcastController::fade_out(const std::string& actor) {
    if (audio_.fade_out_deck("main", 1800)) {
        db_.add_audit_log(active_station_id_, actor, "PLAYBACK_FADE", "Fade out 1.8s");
        return true;
    }
    return false;
}

bool BroadcastController::segue(const std::string& actor) {
    auto pl = db_.get_playlist(active_station_id_);
    bool found_current = current_playlist_item_id_.empty();
    db::PlaylistItemRecord next_item;
    for (const auto& item : pl) {
        if (!found_current) {
            if (item.id == current_playlist_item_id_) found_current = true;
            continue;
        }
        if (item.status == "queued" || item.status == "prepared" || item.status == "locked") {
            next_item = item;
            break;
        }
    }
    if (next_item.id.empty()) {
        for (const auto& item : pl) {
            if (item.status == "queued" || item.status == "prepared") {
                next_item = item;
                break;
            }
        }
    }
    if (next_item.id.empty()) return false;

    std::string err;
    if (!audio_.segue_to_main(next_item.media_id, next_item.title, next_item.artist, next_item.file_path, 1200, err)) {
        db_.update_playlist_item_status(next_item.id, "error", err);
        return false;
    }

    {
        std::lock_guard lock(mutex_);
        if (!current_playlist_item_id_.empty() && current_playlist_item_id_ != next_item.id) {
            db_.update_playlist_item_status(current_playlist_item_id_, "played");
        }
        current_playlist_item_id_ = next_item.id;
    }
    db_.update_playlist_item_status(next_item.id, "playing");
    db_.mark_media_played(next_item.media_id, now_epoch_ms());
    db_.add_play_history(active_station_id_, next_item.media_id, next_item.title, next_item.artist,
                         next_item.category, next_item.content_type, next_item.duration_ms, "segue");
    if (next_item.content_type == "commercial") {
        db_.record_commercial_proof(active_station_id_, next_item.media_id, "main");
        emit_event("commercial.started", "{\"media_id\":\"" + json_escape(next_item.media_id) + "\",\"title\":\"" + json_escape(next_item.title) + "\"}");
    }
    db_.add_audit_log(active_station_id_, actor, "PLAYBACK_SEGUE", "Crossfade real 1.2s -> " + next_item.title);
    emit_event("playback.started", "{\"item_id\":\"" + json_escape(next_item.id) + "\",\"title\":\"" + json_escape(next_item.title) + "\"}");
    emit_event("playlist.updated", "{\"segue\":true}");
    write_nowplaying_txt(next_item.artist, next_item.title);
    return true;
}

void BroadcastController::set_stop_after_current(bool enabled, const std::string& actor) {
    stop_after_current_ = enabled;
    audio_.set_stop_after_current(enabled);
    db_.add_audit_log(active_station_id_, actor, "STOP_AFTER_CURRENT", enabled ? "Activado" : "Desactivado");
}

bool BroadcastController::set_automation_mode(const std::string& mode, const std::string& actor) {
    if (mode != "AUTO" && mode != "MANUAL") return false;
    // CRITICAL RULE: Never stop or cut the currently playing item when switching AUTO <-> MANUAL
    db_.update_station_mode(active_station_id_, mode);
    db_.add_audit_log(active_station_id_, actor, "AUTOMATION_MODE", "Modo cambiado a " + mode + " sin cortar audio");
    emit_event("station.status.changed", "{\"automation_mode\":\"" + mode + "\"}");
    return true;
}

void BroadcastController::on_audio_track_finished(const std::string& deck_id, const std::string& media_id) {
    if (deck_id != "main") return;
    emit_event("playback.finished", "{\"media_id\":\"" + json_escape(media_id) + "\"}");

    if (!current_playlist_item_id_.empty()) {
        db_.update_playlist_item_status(current_playlist_item_id_, "played");
    }

    if (stop_after_current_) {
        stop_after_current_ = false;
        audio_.set_stop_after_current(false);
        emit_event("playlist.updated", "{}");
        return;
    }

    auto st = db_.get_station(active_station_id_);
    if (st.automation_mode == "AUTO") {
        auto pl = db_.get_playlist(active_station_id_);
        bool found_current = current_playlist_item_id_.empty();
        for (const auto& item : pl) {
            if (!found_current) {
                if (item.id == current_playlist_item_id_) found_current = true;
                continue;
            }
            if (item.status == "queued" || item.status == "prepared" || item.status == "locked") {
                if (load_and_play_playlist_item(item, "auto")) return;
            }
        }
    }
    emit_event("playlist.updated", "{}");
}

void BroadcastController::on_silence_changed(bool silent, int64_t silent_ms) {
    if (silent) {
        emit_event("audio.silence.detected", "{\"silent_ms\":" + std::to_string(silent_ms) + "}");
        db_.add_audit_log(active_station_id_, "watchdog", "SILENCE_DETECTED", "Silencio detectado en AIR (" + std::to_string(silent_ms) + " ms)");
        execute_auto_failover("Silencio en AIR (" + std::to_string(silent_ms) + " ms)");
    }
}

bool BroadcastController::deck_load(const std::string& deck_id, const std::string& media_id, std::string& out_error) {
    auto m = db_.get_media_item(media_id);
    if (m.id.empty()) {
        out_error = "Media not found";
        return false;
    }
    return audio_.load_deck(deck_id, m.id, m.title, m.artist, m.file_path, out_error);
}

bool BroadcastController::deck_play(const std::string& deck_id) { return audio_.play_deck(deck_id); }
bool BroadcastController::deck_pause(const std::string& deck_id) { return audio_.pause_deck(deck_id); }
bool BroadcastController::deck_stop(const std::string& deck_id) { return audio_.stop_deck(deck_id); }
void BroadcastController::deck_cue(const std::string& deck_id, bool pfl) { audio_.set_deck_cue_pfl(deck_id, pfl); }

bool BroadcastController::trigger_cart(const std::string& pad_id, std::string& out_error) {
    auto pad = db_.get_cart_pad(pad_id);
    if (pad.id.empty()) {
        out_error = "Cart pad not found";
        return false;
    }
    if (!audio_.trigger_cart_pad(pad.id, pad.label, pad.file_path, pad.gain_db, out_error)) {
        return false;
    }
    db_.add_play_history(active_station_id_, pad.media_id, pad.label, "Cartuchera", pad.category, "effect", 2000, "cart");
    return true;
}

void BroadcastController::stop_cart(const std::string& pad_id) { audio_.stop_cart_pad(pad_id); }
void BroadcastController::stop_all_cart() { audio_.stop_all_cart_pads(); }

bool BroadcastController::cue_source(const std::string& source_id, const std::string& actor, std::string& out_error) {
    auto src = db_.get_source(source_id);
    if (src.id.empty()) {
        out_error = "Source not found";
        return false;
    }
    // CUE never changes the on-air source
    if (src.status != "on_air") {
        db_.update_source_status(source_id, "cued");
    }
    audio_.set_source_feed(src.channel_key, true, src.status == "on_air", true);
    db_.add_audit_log(active_station_id_, actor, "SOURCE_CUE", "Preescucha CUE en " + src.name);
    emit_event("source.cued", "{\"source_id\":\"" + json_escape(source_id) + "\"}");
    return true;
}

bool BroadcastController::swap_to_air(const std::string& source_id, const std::string& actor, std::string& out_error) {
    auto target = db_.get_source(source_id);
    if (target.id.empty()) {
        out_error = "Source not found";
        return false;
    }
    if (target.status == "no_signal" || target.status == "disconnected") {
        out_error = "Cannot SWAP TO AIR: target source has no valid signal";
        return false;
    }

    auto sources = db_.get_sources(active_station_id_);
    for (const auto& s : sources) {
        if (s.status == "on_air" && s.id != source_id) {
            db_.update_source_status(s.id, "standby");
            audio_.set_source_feed(s.channel_key, false, false, false);
        }
    }

    db_.update_source_status(source_id, "on_air");
    db_.update_station_source(active_station_id_, source_id);
    audio_.set_source_feed(target.channel_key, true, true, false);
    db_.add_audit_log(active_station_id_, actor, "SWAP_TO_AIR", "Conmutado al aire: " + target.name);
    emit_event("source.on_air", "{\"source_id\":\"" + json_escape(source_id) + "\",\"name\":\"" + json_escape(target.name) + "\"}");
    return true;
}

bool BroadcastController::to_air(const std::string& source_id, const std::string& actor, std::string& out_error) {
    return swap_to_air(source_id, actor, out_error);
}

bool BroadcastController::standby_source(const std::string& source_id, const std::string& actor) {
    auto src = db_.get_source(source_id);
    if (src.id.empty()) return false;
    db_.update_source_status(source_id, "standby");
    audio_.set_source_feed(src.channel_key, false, false, false);
    db_.add_audit_log(active_station_id_, actor, "SOURCE_STANDBY", src.name);
    return true;
}

bool BroadcastController::set_source_failover(const std::string& source_id, bool enabled) {
    return db_.set_source_failover(source_id, enabled);
}

bool BroadcastController::execute_auto_failover(const std::string& reason) {
    auto sources = db_.get_sources(active_station_id_);
    for (const auto& s : sources) {
        if (s.auto_failover) {
            std::string err;
            if (swap_to_air(s.id, "auto_failover", err)) {
                db_.add_audit_log(active_station_id_, "auto_failover", "AUTO_FAILOVER", reason + " -> " + s.name);
                return true;
            }
        }
    }
    return false;
}

PlaylistGenResult BroadcastController::generate_playlist(const std::string& mode,
                                                         const std::string& genre_or_category,
                                                         const std::string& clock_id,
                                                         int target_minutes,
                                                         bool apply_to_continuity,
                                                         const std::string& actor) {
    PlaylistGenResult res;
    res.mode = mode;

    auto media = db_.get_media_items(active_station_id_);
    auto rules = db_.get_rotation_settings(active_station_id_);
    audio_.set_normalize_loudness(rules.normalize_loudness);
    auto recent_artists = db_.get_recent_artists(active_station_id_, rules.artist_separation_tracks);

    if (media.empty()) {
        res.error = "No media items in library";
        return res;
    }

    // Apply rotate_by_category round-robin ordering when enabled
    if (rules.rotate_by_category && mode != "by_category") {
        std::vector<std::string> cats;
        for (const auto& m : media) {
            if (m.content_type == "music" && std::find(cats.begin(), cats.end(), m.category) == cats.end()) {
                cats.push_back(m.category);
            }
        }
        if (cats.size() > 1) {
            std::vector<db::MediaItemRecord> rotated;
            std::vector<bool> used(media.size(), false);
            bool progress = true;
            while (progress) {
                progress = false;
                for (const auto& c : cats) {
                    for (size_t i = 0; i < media.size(); ++i) {
                        if (!used[i] && media[i].content_type == "music" && media[i].category == c) {
                            rotated.push_back(media[i]);
                            used[i] = true;
                            progress = true;
                            break;
                        }
                    }
                }
            }
            for (size_t i = 0; i < media.size(); ++i) {
                if (!used[i]) rotated.push_back(media[i]);
            }
            media = std::move(rotated);
        }
    }

    int64_t target_ms = static_cast<int64_t>(std::max(1, target_minutes)) * 60000LL;
    int64_t accumulated_ms = 0;
    int pos = 1;

    auto is_artist_separated = [&](const std::string& artist) -> bool {
        for (const auto& ra : recent_artists) {
            if (ra == artist) return false;
        }
        return true;
    };

    auto append_candidate = [&](const db::MediaItemRecord& m, const std::string& origin) {
        db::PlaylistItemRecord item;
        item.id = "gen_" + std::to_string(now_epoch_ms()) + "_" + std::to_string(pos);
        item.station_id = active_station_id_;
        item.position = pos++;
        item.scheduled_time = format_clock_time(static_cast<int>(accumulated_ms / 1000));
        item.media_id = m.id;
        item.content_type = m.content_type;
        item.title = m.title + (m.content_type == "music" ? " — " + m.artist : "");
        item.artist = m.artist;
        item.category = m.category;
        item.duration_ms = m.duration_ms;
        item.status = "queued";
        item.source_origin = origin;
        item.file_path = m.file_path;
        res.items.push_back(item);
        accumulated_ms += m.duration_ms;
        recent_artists.insert(recent_artists.begin(), m.artist);
        if (static_cast<int>(recent_artists.size()) > rules.artist_separation_tracks) {
            recent_artists.pop_back();
        }
    };

    if (mode == "by_clock" && !clock_id.empty()) {
        auto clk = db_.get_clock(clock_id);
        for (const auto& slot : clk.slots) {
            bool matched = false;
            for (const auto& m : media) {
                if (m.file_status != "ok") continue;
                if (m.category == slot.category || m.content_type == slot.content_type) {
                    if (m.content_type == "music" && !is_artist_separated(m.artist)) {
                        res.diagnostics.push_back({m.id, m.title, m.artist, false, "Descartado por separación de artista"});
                        continue;
                    }
                    append_candidate(m, "clock");
                    res.diagnostics.push_back({m.id, m.title, m.artist, true, "Seleccionado para slot: " + slot.label});
                    matched = true;
                    break;
                }
            }
            if (!matched) {
                res.diagnostics.push_back({"", slot.label, "", false, "Sin contenido compatible en categoría " + slot.category});
            }
        }
    } else {
        // by_genre, by_category, by_rules, manual
        int safety_iter = 0;
        while (accumulated_ms < target_ms && safety_iter < 64) {
            safety_iter++;
            bool added_any = false;
            for (const auto& m : media) {
                if (m.file_status != "ok") {
                    res.diagnostics.push_back({m.id, m.title, m.artist, false, "Archivo faltante o dañado"});
                    continue;
                }
                if (m.content_type == "effect") continue; // Skip SFX in music generator
                if (m.content_type == "music" && !rules.include_new_releases && m.is_new_release) {
                    res.diagnostics.push_back({m.id, m.title, m.artist, false, "Excluido por regla include_new_releases=false"});
                    continue;
                }
                if (!genre_or_category.empty() && genre_or_category != "Todos") {
                    if (mode == "by_genre" && m.genre != genre_or_category && m.content_type == "music") {
                        continue;
                    }
                    if (mode == "by_category" && m.category != genre_or_category) {
                        continue;
                    }
                }
                if (m.content_type == "music" && !is_artist_separated(m.artist)) {
                    res.diagnostics.push_back({m.id, m.title, m.artist, false, "Separación de artista (" + std::to_string(rules.artist_separation_tracks) + " pistas)"});
                    continue;
                }
                if (m.content_type == "music" && rules.repeat_avoid_hours > 0 &&
                    db_.was_artist_played_recently(active_station_id_, m.artist, rules.repeat_avoid_hours)) {
                    res.diagnostics.push_back({m.id, m.title, m.artist, false, "Ventana anti-repetición (" + std::to_string(rules.repeat_avoid_hours) + "h)"});
                    continue;
                }
                append_candidate(m, mode);
                res.diagnostics.push_back({m.id, m.title, m.artist, true, "Cumple género/categoría y reglas de rotación"});
                added_any = true;
                if (rules.auto_insert_id && (pos % 4 == 0)) {
                    for (const auto& j : media) {
                        if (j.file_status == "ok" && (j.content_type == "jingle" || j.content_type == "id")) {
                            append_candidate(j, "auto_id");
                            res.diagnostics.push_back({j.id, j.title, j.artist, true, "ID automático insertado por regla de rotación"});
                            break;
                        }
                    }
                }
                if (accumulated_ms >= target_ms) break;
            }
            if (!added_any) break;
        }
    }

    res.total_duration_ms = accumulated_ms;
    res.ok = !res.items.empty();

    if (res.ok && apply_to_continuity) {
        db_.replace_playlist(active_station_id_, res.items);
        db_.add_audit_log(active_station_id_, actor, "PLAYLIST_GENERATED",
                          "Modo=" + mode + ", elementos=" + std::to_string(res.items.size()));
        emit_event("playlist.updated", "{\"generated\":true}");
    }
    return res;
}

bool BroadcastController::start_recording(const std::string& format, const std::string& actor, std::string& out_error) {
    std::string id = "rec_" + std::to_string(now_epoch_ms());
    std::string ext = (format == "mp3") ? "mp3" : "wav";
    std::string data_dir = db_.get_config("data_dir", "data");
    std::string path = (std::filesystem::path(data_dir) / "recordings" / (active_station_id_ + "_" + id + "." + ext)).string();
    if (!recorder_.start(id, path, ext, out_error)) {
        return false;
    }
    db_.add_recording_record(id, active_station_id_, path, ext, 0, 0, "recording");
    db_.add_audit_log(active_station_id_, actor, "RECORDING_START", path);
    emit_event("recording.started", "{\"id\":\"" + id + "\",\"file_path\":\"" + json_escape(path) + "\"}");
    return true;
}

void BroadcastController::pause_recording(bool paused) {
    recorder_.pause(paused);
}

recording::RecordingStatus BroadcastController::stop_recording(const std::string& actor) {
    auto st = recorder_.stop();
    if (!st.id.empty()) {
        db_.add_recording_record(st.id, active_station_id_, st.file_path, st.format,
                                 st.duration_ms, st.bytes_written, "completed");
        db_.add_audit_log(active_station_id_, actor, "RECORDING_STOP", st.file_path);
        emit_event("recording.stopped", "{\"id\":\"" + json_escape(st.id) + "\",\"bytes\":" + std::to_string(st.bytes_written) + "}");
    }
    return st;
}

void BroadcastController::process_shared_folder_commands(const std::string& control_root) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path cmd_dir = fs::path(control_root) / "Commands";
    fs::path resp_dir = fs::path(control_root) / "Responses";
    fs::path failed_dir = fs::path(control_root) / "Failed";
    if (!fs::exists(cmd_dir, ec)) return;
    fs::create_directories(resp_dir, ec);
    fs::create_directories(failed_dir, ec);

    for (fs::directory_iterator it(cmd_dir, ec), end; it != end; it.increment(ec)) {
        if (ec) continue;
        const auto& entry = *it;
        if (!entry.is_regular_file(ec) || entry.path().extension() != ".json") continue;
        // Prevent path traversal
        std::string fname = entry.path().filename().string();
        if (fname.find("..") != std::string::npos) continue;

        std::ifstream ifs(entry.path());
        std::string content((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        ifs.close();

        std::string id = extract_json_string(content, "id");
        std::string idem = extract_json_string(content, "idempotency_key");
        if (idem.empty()) idem = id;
        std::string action = extract_json_string(content, "action");
        std::string actor = extract_json_string(content, "actor");
        if (actor.empty()) actor = "shared_folder";

        if (id.empty() || action.empty()) {
            fs::rename(entry.path(), failed_dir / fname, ec);
            continue;
        }
        if (db_.has_gateway_command(idem)) {
            fs::remove(entry.path(), ec);
            continue;
        }

        bool ok = false;
        std::string msg = "Executed";
        if (action == "playback.next") ok = next_track(actor);
        else if (action == "playback.play") ok = play(actor);
        else if (action == "playback.pause") ok = pause(actor);
        else if (action == "automation.auto") ok = set_automation_mode("AUTO", actor);
        else if (action == "automation.manual") ok = set_automation_mode("MANUAL", actor);
        else msg = "Unknown action: " + action;

        std::string resp_json = "{\"id\":\"" + json_escape(id) + "\",\"status\":\"" + (ok ? "COMPLETED" : "REJECTED") + "\",\"message\":\"" + json_escape(msg) + "\"}";
        db_.save_gateway_command(id, idem, active_station_id_, action, ok ? "COMPLETED" : "REJECTED", resp_json);

        // Atomic write to Responses
        fs::path tmp_resp = resp_dir / (fname + ".tmp");
        fs::path final_resp = resp_dir / fname;
        std::ofstream ofs(tmp_resp);
        ofs << resp_json;
        ofs.close();
        fs::rename(tmp_resp, final_resp, ec);
        fs::remove(entry.path(), ec);
    }
}

void BroadcastController::write_nowplaying_txt(const std::string& artist, const std::string& title) {
    std::string data_dir = db_.get_config("data_dir", "data");
    std::string def_np = (std::filesystem::path(data_dir) / "nowplaying.txt").string();
    std::string np_path = db_.get_config("nowplaying_path", def_np);
    if (np_path.empty()) return;
    std::error_code ec;
    auto parent = std::filesystem::path(np_path).parent_path();
    if (!parent.empty()) std::filesystem::create_directories(parent, ec);
    std::filesystem::path tmp = np_path + ".tmp";
    std::ofstream ofs(tmp, std::ios::trunc);
    if (!ofs.is_open()) return;
    std::string clean_title = title;
    if (!artist.empty()) {
        std::string suffix = " — " + artist;
        if (clean_title.size() > suffix.size() &&
            clean_title.compare(clean_title.size() - suffix.size(), suffix.size(), suffix) == 0) {
            clean_title.erase(clean_title.size() - suffix.size());
        }
    }
    if (clean_title.empty()) {
        ofs << "Offline\n";
    } else if (artist.empty() || artist == "Desconocido" || artist == "--") {
        ofs << clean_title << "\n";
    } else {
        ofs << artist << " - " << clean_title << "\n";
    }
    ofs.close();
    std::filesystem::rename(tmp, np_path, ec);
}

bool BroadcastController::announce_hth_hour(std::string& out_error) {
    std::string folder = db_.get_config("hth_folder");
    if (folder.empty()) {
        out_error = "HTH folder not configured";
        return false;
    }
#ifndef _WIN32
    std::replace(folder.begin(), folder.end(), '\\', '/');
#endif
    std::time_t t = std::time(nullptr);
    std::tm tm_buf{};
#ifdef _WIN32
    localtime_s(&tm_buf, &t);
#else
    localtime_r(&t, &tm_buf);
#endif
    char hh[4];
    std::snprintf(hh, sizeof(hh), "%02d", tm_buf.tm_hour);
    std::string hh_str(hh);

    // ZaraRadio HTH naming conventions (case-insensitive): HRS00..HRS23 or 00..23 (.mp3/.wav/.flac/.ogg)
    auto to_lower_ascii = [](std::string s) {
        std::transform(s.begin(), s.end(), s.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return s;
    };
    const std::string target_hrs = "hrs" + hh_str;
    std::filesystem::path found;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(folder, ec), end; it != end; it.increment(ec)) {
        if (ec || !it->is_regular_file(ec)) continue;
        std::string ext = to_lower_ascii(it->path().extension().string());
        if (ext != ".mp3" && ext != ".wav" && ext != ".flac" && ext != ".ogg") continue;
        std::string stem = to_lower_ascii(it->path().stem().string());
        if (stem == target_hrs || stem == hh_str) {
            found = it->path();
            if (stem == target_hrs) break;
        }
    }
    if (found.empty()) {
        out_error = "No HTH audio found for hour " + hh_str + " in " + folder;
        return false;
    }
    if (!audio_.trigger_cart_pad("hth_hour", "HTH " + hh_str + ":00", found.string(), 0.0f, out_error)) {
        return false;
    }
    db_.add_audit_log(active_station_id_, "HTH", "HTH_ANNOUNCE", found.filename().string());
    emit_event("hth.announced", "{\"hour\":\"" + hh_str + "\",\"file\":\"" + json_escape(found.filename().string()) + "\"}");
    return true;
}

int BroadcastController::insert_commercial_block(std::string& out_error) {
    auto spots = db_.get_commercials(active_station_id_);
    if (spots.empty()) {
        out_error = "No commercial spots configured";
        return 0;
    }
    auto pl = db_.get_playlist(active_station_id_);
    size_t insert_idx = pl.size();
    for (size_t i = 0; i < pl.size(); ++i) {
        if (pl[i].status == "playing") {
            insert_idx = i + 1;
            break;
        }
    }
    std::vector<db::PlaylistItemRecord> spot_items;
    for (const auto& s : spots) {
        if (s.status != "active" && !s.status.empty()) continue;
        if (s.plays_confirmed >= s.plays_scheduled) continue;
        auto m = db_.get_media_item(s.media_id);
        if (m.id.empty()) continue;
        db::PlaylistItemRecord item;
        item.id = "com_pl_" + std::to_string(now_epoch_ms()) + "_" + std::to_string(spot_items.size());
        item.station_id = active_station_id_;
        item.scheduled_time = format_clock_time(static_cast<int>(spot_items.size()) * 30);
        item.media_id = m.id;
        item.content_type = "commercial";
        item.title = s.title.empty() ? m.title : s.title;
        item.artist = s.client_name.empty() ? "Pauta" : s.client_name;
        item.category = "Comerciales";
        item.duration_ms = m.duration_ms;
        item.status = "queued";
        item.source_origin = "traffic";
        item.file_path = m.file_path;
        spot_items.push_back(std::move(item));
    }
    if (spot_items.empty()) {
        out_error = "No active spots with valid media and remaining plays";
        return 0;
    }
    pl.insert(pl.begin() + static_cast<std::ptrdiff_t>(insert_idx), spot_items.begin(), spot_items.end());
    for (size_t i = 0; i < pl.size(); ++i) {
        pl[i].position = static_cast<int>(i) + 1;
    }
    if (!db_.replace_playlist(active_station_id_, pl)) {
        out_error = "Failed to update playlist with commercial block";
        return 0;
    }
    emit_event("playlist.updated", "{\"station_id\":\"" + json_escape(active_station_id_) + "\"}");
    return static_cast<int>(spot_items.size());
}

void BroadcastController::shared_folder_loop() {
    while (running_.load()) {
        std::string data_dir = db_.get_config("data_dir", "data");
        std::string ctrl_root = (std::filesystem::path(data_dir) / "shared_control" / "TwinCast" / "Control").string();
        process_shared_folder_commands(ctrl_root);

        std::time_t t = std::time(nullptr);
        std::tm tm_buf{};
#ifdef _WIN32
        localtime_s(&tm_buf, &t);
#else
        localtime_r(&t, &tm_buf);
#endif
        if (db_.get_config("hth_enabled", "0") == "1" &&
            tm_buf.tm_min == 0 && tm_buf.tm_sec <= 5 && last_hth_hour_ != tm_buf.tm_hour) {
            last_hth_hour_ = tm_buf.tm_hour;
            std::string herr;
            if (!announce_hth_hour(herr)) {
                db_.add_audit_log(active_station_id_, "HTH", "HTH_ERROR", herr);
            }
        }
        if (last_schedule_minute_ != tm_buf.tm_min) {
            last_schedule_minute_ = tm_buf.tm_min;
            char hhmm[8];
            std::snprintf(hhmm, sizeof(hhmm), "%02d:%02d", tm_buf.tm_hour, tm_buf.tm_min);
            std::string now_hm(hhmm);
            for (const auto& blk : db_.get_schedule(active_station_id_)) {
                if (now_hm >= blk.start_time && now_hm < blk.end_time) {
                    if (last_schedule_block_id_ != blk.id) {
                        bool initial_boot = last_schedule_block_id_.empty();
                        last_schedule_block_id_ = blk.id;
                        if (!initial_boot) {
                            set_automation_mode(blk.mode, "Schedule");
                            db_.add_audit_log(active_station_id_, "Schedule", "BLOCK_START", blk.name + " (" + blk.mode + ")");
                            if (blk.mode == "AUTO" && db_.get_playlist(active_station_id_).empty() && !blk.clock_id.empty()) {
                                generate_playlist("by_clock", "", blk.clock_id, 60, true, "Schedule");
                            }
                        }
                    }
                    break;
                }
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
    }
}

} // namespace twincast::automation
