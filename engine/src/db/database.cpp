#include "twincast/db/database.hpp"
#include "twincast/audio/decoder.hpp"

#include <algorithm>
#include <filesystem>

namespace twincast::db {

DatabaseService::~DatabaseService() {
    close();
}

bool DatabaseService::open(const std::string& db_path, std::string& out_error) {
    std::lock_guard lock(mutex_);
    if (db_) return true;

    std::error_code ec;
    auto parent = std::filesystem::path(db_path).parent_path();
    if (!parent.empty()) {
        std::filesystem::create_directories(parent, ec);
    }
    if (sqlite3_open(db_path.c_str(), &db_) != SQLITE_OK) {
        out_error = db_ ? sqlite3_errmsg(db_) : "sqlite3_open failed";
        if (db_) {
            sqlite3_close(db_);
            db_ = nullptr;
        }
        return false;
    }

    if (!exec_sql("PRAGMA journal_mode=WAL; PRAGMA synchronous=NORMAL; PRAGMA foreign_keys=ON;", out_error)) {
        return false;
    }
    return migrate(out_error);
}

void DatabaseService::close() {
    std::lock_guard lock(mutex_);
    if (db_) {
        sqlite3_close(db_);
        db_ = nullptr;
    }
}

bool DatabaseService::exec_sql(const std::string& sql, std::string& out_error) {
    char* err = nullptr;
    if (sqlite3_exec(db_, sql.c_str(), nullptr, nullptr, &err) != SQLITE_OK) {
        out_error = err ? err : "SQL error";
        if (err) sqlite3_free(err);
        return false;
    }
    return true;
}

bool DatabaseService::migrate(std::string& out_error) {
    const char* schema = R"SQL(
        CREATE TABLE IF NOT EXISTS stations (
            id TEXT PRIMARY KEY,
            name TEXT NOT NULL,
            frequency TEXT NOT NULL,
            network_name TEXT NOT NULL,
            studio_name TEXT NOT NULL,
            timezone TEXT NOT NULL,
            automation_mode TEXT NOT NULL DEFAULT 'AUTO',
            active_source_id TEXT DEFAULT ''
        );

        CREATE TABLE IF NOT EXISTS app_config (
            key TEXT PRIMARY KEY,
            value TEXT NOT NULL
        );

        CREATE TABLE IF NOT EXISTS media_items (
            id TEXT PRIMARY KEY,
            station_id TEXT NOT NULL,
            file_path TEXT NOT NULL,
            title TEXT NOT NULL,
            artist TEXT NOT NULL,
            album TEXT DEFAULT '',
            genre TEXT DEFAULT 'Pop Internacional',
            category TEXT DEFAULT 'Música A',
            content_type TEXT NOT NULL DEFAULT 'music',
            duration_ms INTEGER NOT NULL DEFAULT 0,
            bitrate INTEGER DEFAULT 320,
            sample_rate INTEGER DEFAULT 44100,
            channels INTEGER DEFAULT 2,
            file_status TEXT NOT NULL DEFAULT 'ok',
            last_played_ms INTEGER DEFAULT 0,
            is_new_release INTEGER DEFAULT 0
        );

        CREATE TABLE IF NOT EXISTS playlist_items (
            id TEXT PRIMARY KEY,
            station_id TEXT NOT NULL,
            position INTEGER NOT NULL,
            scheduled_time TEXT NOT NULL,
            media_id TEXT NOT NULL,
            content_type TEXT NOT NULL,
            title TEXT NOT NULL,
            artist TEXT NOT NULL,
            category TEXT NOT NULL,
            duration_ms INTEGER NOT NULL,
            status TEXT NOT NULL DEFAULT 'queued',
            source_origin TEXT NOT NULL DEFAULT 'clock',
            is_locked INTEGER NOT NULL DEFAULT 0,
            error_detail TEXT DEFAULT '',
            file_path TEXT NOT NULL
        );

        CREATE TABLE IF NOT EXISTS cart_pads (
            id TEXT PRIMARY KEY,
            station_id TEXT NOT NULL,
            bank_index INTEGER NOT NULL DEFAULT 0,
            slot_index INTEGER NOT NULL DEFAULT 0,
            label TEXT NOT NULL,
            category TEXT NOT NULL,
            media_id TEXT NOT NULL,
            file_path TEXT NOT NULL,
            color_hex TEXT NOT NULL,
            shortcut_key TEXT DEFAULT '',
            gain_db REAL DEFAULT 0.0
        );

        CREATE TABLE IF NOT EXISTS audio_sources (
            id TEXT PRIMARY KEY,
            station_id TEXT NOT NULL,
            name TEXT NOT NULL,
            type TEXT NOT NULL,
            endpoint TEXT NOT NULL,
            channel_key TEXT NOT NULL,
            status TEXT NOT NULL DEFAULT 'standby',
            latency_ms INTEGER DEFAULT 0,
            bitrate_kbps INTEGER DEFAULT 160,
            auto_failover INTEGER DEFAULT 0
        );

        CREATE TABLE IF NOT EXISTS clocks (
            id TEXT PRIMARY KEY,
            station_id TEXT NOT NULL,
            name TEXT NOT NULL,
            time_range TEXT NOT NULL,
            genre_desc TEXT NOT NULL,
            target_duration_ms INTEGER NOT NULL DEFAULT 3600000
        );

        CREATE TABLE IF NOT EXISTS clock_slots (
            id TEXT PRIMARY KEY,
            clock_id TEXT NOT NULL,
            position INTEGER NOT NULL,
            content_type TEXT NOT NULL,
            category TEXT NOT NULL,
            label TEXT NOT NULL,
            estimated_duration_ms INTEGER NOT NULL,
            tolerance_ms INTEGER DEFAULT 15000,
            fallback_action TEXT DEFAULT 'skip'
        );

        CREATE TABLE IF NOT EXISTS schedule_blocks (
            id TEXT PRIMARY KEY,
            station_id TEXT NOT NULL,
            clock_id TEXT NOT NULL,
            start_time TEXT NOT NULL,
            end_time TEXT NOT NULL,
            name TEXT NOT NULL,
            mode TEXT NOT NULL,
            host_name TEXT DEFAULT ''
        );

        CREATE TABLE IF NOT EXISTS rotation_settings (
            station_id TEXT PRIMARY KEY,
            rotate_by_category INTEGER DEFAULT 1,
            repeat_avoid_hours INTEGER DEFAULT 4,
            artist_separation_tracks INTEGER DEFAULT 2,
            normalize_loudness INTEGER DEFAULT 1,
            auto_insert_id INTEGER DEFAULT 1,
            include_new_releases INTEGER DEFAULT 1
        );

        CREATE TABLE IF NOT EXISTS commercial_spots (
            id TEXT PRIMARY KEY,
            station_id TEXT NOT NULL,
            client_name TEXT NOT NULL,
            campaign_name TEXT NOT NULL,
            title TEXT NOT NULL,
            media_id TEXT NOT NULL,
            priority INTEGER DEFAULT 1,
            plays_scheduled INTEGER DEFAULT 10,
            plays_confirmed INTEGER DEFAULT 0,
            status TEXT DEFAULT 'active'
        );

        CREATE TABLE IF NOT EXISTS play_history (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            station_id TEXT NOT NULL,
            media_id TEXT NOT NULL,
            title TEXT NOT NULL,
            artist TEXT NOT NULL,
            category TEXT NOT NULL,
            content_type TEXT NOT NULL,
            duration_ms INTEGER NOT NULL,
            trigger_mode TEXT NOT NULL,
            played_at_ms INTEGER NOT NULL
        );

        CREATE TABLE IF NOT EXISTS recordings (
            id TEXT PRIMARY KEY,
            station_id TEXT NOT NULL,
            file_path TEXT NOT NULL,
            format TEXT NOT NULL,
            duration_ms INTEGER NOT NULL,
            size_bytes INTEGER NOT NULL,
            status TEXT NOT NULL,
            created_ms INTEGER NOT NULL
        );

        CREATE TABLE IF NOT EXISTS audit_log (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            station_id TEXT NOT NULL,
            actor TEXT NOT NULL,
            action TEXT NOT NULL,
            detail TEXT NOT NULL,
            created_ms INTEGER NOT NULL
        );

        CREATE TABLE IF NOT EXISTS gateway_commands (
            id TEXT PRIMARY KEY,
            idempotency_key TEXT UNIQUE NOT NULL,
            station_id TEXT NOT NULL,
            action TEXT NOT NULL,
            status TEXT NOT NULL,
            response_json TEXT NOT NULL,
            created_ms INTEGER NOT NULL
        );

        CREATE TABLE IF NOT EXISTS mixer_channels (
            station_id TEXT NOT NULL,
            channel_key TEXT NOT NULL,
            fader_db REAL DEFAULT 0.0,
            muted INTEGER DEFAULT 0,
            pfl INTEGER DEFAULT 0,
            PRIMARY KEY (station_id, channel_key)
        );

        CREATE TABLE IF NOT EXISTS api_tokens (
            id TEXT PRIMARY KEY,
            name TEXT NOT NULL,
            role TEXT NOT NULL,
            token_hash TEXT UNIQUE NOT NULL,
            created_ms INTEGER NOT NULL,
            revoked INTEGER DEFAULT 0
        );
    )SQL";
    if (!exec_sql(schema, out_error)) return false;
    // Safe migration for existing DBs created before is_new_release was added
    std::string ignore_err;
    exec_sql("ALTER TABLE media_items ADD COLUMN is_new_release INTEGER DEFAULT 0;", ignore_err);
    return true;
}

bool DatabaseService::seed_initial_data_if_empty(const std::string& media_dir) {
    if (!get_stations().empty()) return true;

    std::filesystem::create_directories(media_dir);
    std::string err;

    // 1. Stations (Multi-station ready)
    exec_sql(R"SQL(
        INSERT INTO stations (id, name, frequency, network_name, studio_name, timezone, automation_mode, active_source_id) VALUES
        ('twin_fm_969', 'Twin FM 96.9', '96.9 MHz', 'Cadena Twin Radio Network', 'Studio Central', 'GMT -03:00 (Buenos Aires)', 'AUTO', 'src_sat_main'),
        ('twin_rock_1015', 'Twin Rock 101.5', '101.5 MHz', 'Cadena Twin Radio Network', 'Studio B', 'GMT -03:00 (Buenos Aires)', 'AUTO', '');
    )SQL", err);

    // 2. Generate REAL WAV audio files on disk for broadcast library & cartuchera
    struct SeedTrack {
        std::string id, filename, title, artist, album, genre, category, type;
        double dur_sec, freq, r1, r2;
    };
    std::vector<SeedTrack> tracks = {
        {"m_blinding", "blinding_lights.wav", "Blinding Lights", "The Weeknd", "Universal Music", "Pop Internacional", "Música A", "music", 18.0, 261.63, 1.25, 1.5},
        {"m_houdini", "houdini.wav", "Houdini", "Dua Lipa", "Radical Optimism", "Pop Internacional", "Música A", "music", 16.0, 293.66, 1.2, 1.5},
        {"m_believer", "believer.wav", "Believer", "Imagine Dragons", "Evolve", "Rock", "Música B", "music", 17.0, 220.00, 1.2, 1.5},
        {"m_vivalavida", "viva_la_vida.wav", "Viva La Vida", "Coldplay", "Prospekt", "Pop Internacional", "Música B", "music", 19.0, 329.63, 1.25, 1.5},
        {"m_wakemeup", "wake_me_up.wav", "Wake Me Up", "Avicii", "True", "Electrónica", "Música A", "music", 16.0, 349.23, 1.25, 1.5},
        {"m_titanium", "titanium.wav", "Titanium", "David Guetta", "Nothing But the Beat", "Electrónica", "Música C", "music", 15.0, 392.00, 1.25, 1.5},
        {"m_spot_banco", "spot_banco_twin.wav", "Spot Comercial — Banco Twin", "Banco Twin", "Pauta 2026", "Comercial", "Comercial", "commercial", 6.0, 440.00, 1.25, 1.5},
        {"m_promo_app", "promo_app_twin.wav", "Promo — App Twin Radio", "TwinCast Promo", "Institucional", "Promo", "Promo", "promo", 5.0, 493.88, 1.25, 1.5},
        {"m_jingle_siempre", "jingle_siempre_contigo.wav", "Jingle — Twin FM ¡Siempre Contigo!", "Twin FM 96.9", "IDs", "Jingle", "Jingle / ID", "jingle", 3.5, 523.25, 1.25, 1.5},
        {"m_cortina_regreso", "cortina_regreso.wav", "Cortina — Regreso de Corte", "TwinCast SFX", "Cortinas", "Cortina", "Cortina", "cortina", 4.0, 246.94, 1.25, 1.5},
        // Cartuchera SFX
        {"sfx_aplausos", "sfx_aplausos.wav", "Aplausos", "SFX", "Cart", "SFX", "Efectos", "effect", 2.0, 587.33, 1.2, 1.5},
        {"sfx_risa", "sfx_risa.wav", "Risa", "SFX", "Cart", "SFX", "Efectos", "effect", 1.8, 659.25, 1.25, 1.5},
        {"sfx_impacto", "sfx_impacto.wav", "Impacto", "SFX", "Cart", "SFX", "Efectos", "effect", 1.2, 110.00, 1.5, 2.0},
        {"sfx_wow", "sfx_wow.wav", "Wow", "SFX", "Cart", "SFX", "Efectos", "effect", 1.5, 698.46, 1.25, 1.5},
        {"sfx_corte", "sfx_corte.wav", "Corte", "SFX", "Cart", "SFX", "Transición", "jingle", 1.4, 392.00, 1.5, 2.0},
        {"sfx_trans1", "sfx_trans1.wav", "Transición 1", "SFX", "Cart", "SFX", "Transición", "jingle", 2.2, 440.00, 1.25, 1.5},
        {"sfx_trans2", "sfx_trans2.wav", "Transición 2", "SFX", "Cart", "SFX", "Transición", "jingle", 2.2, 493.88, 1.25, 1.5},
        {"sfx_sweep", "sfx_sweep.wav", "Sweep", "SFX", "Cart", "SFX", "Transición", "jingle", 1.6, 523.25, 1.5, 2.0},
        {"sfx_id", "sfx_id_estacion.wav", "ID Estación", "Twin FM", "Cart", "ID", "IDs", "id", 2.5, 554.37, 1.25, 1.5},
        {"sfx_sintoniza", "sfx_sintoniza.wav", "Sintoniza", "Twin FM", "Cart", "Promo", "Promociones", "promo", 2.0, 587.33, 1.25, 1.5},
        {"sfx_redes", "sfx_redes.wav", "Redes", "Twin FM", "Cart", "Promo", "Promociones", "promo", 2.0, 622.25, 1.25, 1.5},
        {"sfx_promo", "sfx_promo.wav", "Promo", "Twin FM", "Cart", "Promo", "Promociones", "promo", 2.2, 659.25, 1.25, 1.5}
    };

    for (const auto& t : tracks) {
        std::string fpath = media_dir + "/" + t.filename;
        if (!std::filesystem::exists(fpath)) {
            audio::AudioDecoder::generate_musical_wav(fpath, t.dur_sec, t.freq, t.r1, t.r2, 0.42f);
        }
        MediaItemRecord rec;
        rec.id = t.id;
        rec.station_id = "twin_fm_969";
        rec.file_path = fpath;
        rec.title = t.title;
        rec.artist = t.artist;
        rec.album = t.album;
        rec.genre = t.genre;
        rec.category = t.category;
        rec.content_type = t.type;
        rec.duration_ms = static_cast<int64_t>(t.dur_sec * 1000.0);
        rec.bitrate = 320;
        rec.sample_rate = 44100;
        rec.channels = 2;
        rec.file_status = "ok";
        rec.is_new_release = (t.id == "m_blinding" || t.id == "m_houdini" || t.id == "m_wakemeup");
        upsert_media_item(rec);
    }

    // 3. Initial Playlist
    struct SeedPl { std::string id, time, media_id, status; };
    std::vector<SeedPl> pls = {
        {"pl_1", "16:40:07", "m_blinding", "queued"},
        {"pl_2", "16:43:27", "m_spot_banco", "queued"},
        {"pl_3", "16:43:57", "m_houdini", "queued"},
        {"pl_4", "16:47:02", "m_jingle_siempre", "queued"},
        {"pl_5", "16:47:09", "m_believer", "queued"},
        {"pl_6", "16:50:33", "m_promo_app", "queued"},
        {"pl_7", "16:50:53", "m_vivalavida", "queued"},
        {"pl_8", "16:54:54", "m_cortina_regreso", "queued"}
    };
    int pos = 1;
    for (const auto& p : pls) {
        auto m = get_media_item(p.media_id);
        PlaylistItemRecord item;
        item.id = p.id;
        item.station_id = "twin_fm_969";
        item.position = pos++;
        item.scheduled_time = p.time;
        item.media_id = m.id;
        item.content_type = m.content_type;
        item.title = m.title + (m.content_type == "music" ? " — " + m.artist : "");
        item.artist = m.artist;
        item.category = m.category;
        item.duration_ms = m.duration_ms;
        item.status = p.status;
        item.source_origin = "clock";
        item.file_path = m.file_path;
        insert_playlist_item(item);
    }

    // 4. Cartuchera Pads (12 pads matching maquetacion.png)
    struct SeedPad { int slot; std::string id, label, cat, media_id, color, key; };
    std::vector<SeedPad> pads = {
        {0, "pad_aplausos", "Aplausos", "Efectos", "sfx_aplausos", "#EF4444", "F1"},
        {1, "pad_risa", "Risa", "Efectos", "sfx_risa", "#F59E0B", "F2"},
        {2, "pad_impacto", "Impacto", "Efectos", "sfx_impacto", "#F59E0B", "F3"},
        {3, "pad_wow", "Wow", "Efectos", "sfx_wow", "#22C55E", "F4"},
        {4, "pad_corte", "Corte", "Transición", "sfx_corte", "#0EA5E9", "F5"},
        {5, "pad_trans1", "Transición 1", "Transición", "sfx_trans1", "#3B82F6", "F6"},
        {6, "pad_trans2", "Transición 2", "Transición", "sfx_trans2", "#3B82F6", "F7"},
        {7, "pad_sweep", "Sweep", "Transición", "sfx_sweep", "#6366F1", "F8"},
        {8, "pad_id", "ID Estación", "IDs", "sfx_id", "#EC4899", "F9"},
        {9, "pad_sintoniza", "Sintoniza", "Promociones", "sfx_sintoniza", "#EC4899", "F10"},
        {10, "pad_redes", "Redes", "Promociones", "sfx_redes", "#A855F7", "F11"},
        {11, "pad_promo", "Promo", "Promociones", "sfx_promo", "#8B5CF6", "F12"}
    };
    for (const auto& sp : pads) {
        auto m = get_media_item(sp.media_id);
        sqlite3_stmt* stmt = nullptr;
        const char* sql = "INSERT INTO cart_pads (id, station_id, bank_index, slot_index, label, category, media_id, file_path, color_hex, shortcut_key, gain_db) VALUES (?,?,0,?,?,?,?,?,?,?,0.0)";
        if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) == SQLITE_OK) {
            sqlite3_bind_text(stmt, 1, sp.id.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(stmt, 2, "twin_fm_969", -1, SQLITE_STATIC);
            sqlite3_bind_int(stmt, 3, sp.slot);
            sqlite3_bind_text(stmt, 4, sp.label.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(stmt, 5, sp.cat.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(stmt, 6, sp.media_id.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(stmt, 7, m.file_path.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(stmt, 8, sp.color.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(stmt, 9, sp.key.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_step(stmt);
            sqlite3_finalize(stmt);
        }
    }
    // Bank 1 (Noticias / Emergencias)
    std::vector<SeedPad> bank1 = {
        {0, "pad_b1_flash", "Flash Info", "IDs", "sfx_id", "#3B82F6", ""},
        {1, "pad_b1_cortina", "Cortina News", "Transición", "m_cortina_regreso", "#0EA5E9", ""},
        {2, "pad_b1_emerg", "Emergencia", "Efectos", "sfx_impacto", "#EF4444", ""},
        {3, "pad_b1_hora", "Hora Twin", "IDs", "sfx_sintoniza", "#8B5CF6", ""}
    };
    for (const auto& sp : bank1) {
        auto m = get_media_item(sp.media_id);
        sqlite3_stmt* stmt = nullptr;
        const char* sql = "INSERT INTO cart_pads (id, station_id, bank_index, slot_index, label, category, media_id, file_path, color_hex, shortcut_key, gain_db) VALUES (?,?,1,?,?,?,?,?,?,?,0.0)";
        if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) == SQLITE_OK) {
            sqlite3_bind_text(stmt, 1, sp.id.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(stmt, 2, "twin_fm_969", -1, SQLITE_STATIC);
            sqlite3_bind_int(stmt, 3, sp.slot);
            sqlite3_bind_text(stmt, 4, sp.label.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(stmt, 5, sp.cat.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(stmt, 6, sp.media_id.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(stmt, 7, m.file_path.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(stmt, 8, sp.color.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(stmt, 9, sp.key.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_step(stmt);
            sqlite3_finalize(stmt);
        }
    }

    // 5. External Sources
    exec_sql(R"SQL(
        INSERT INTO audio_sources (id, station_id, name, type, endpoint, channel_key, status, latency_ms, bitrate_kbps, auto_failover) VALUES
        ('src_sat_main', 'twin_fm_969', 'Satélite Principal', 'satellite', 'Intelsat 21 • Rx/Tx • QPSK', 'sat', 'standby', 240, 256, 0),
        ('src_ip_studio2', 'twin_fm_969', 'Enlace IP — Estudio 2', 'ip_srt', 'SRT • 160 kbps • Estéreo', 'ip1', 'standby', 38, 160, 0),
        ('src_mobile_rep', 'twin_fm_969', 'Móvil — Reportero', 'remote_mobile', '4G/5G • Opus • 128 kbps', 'ip2', 'available', 65, 128, 0),
        ('src_failover', 'twin_fm_969', 'Respaldo Automático', 'ip_rtmp', 'Failover • RTMP', 'pc', 'standby', 45, 192, 1);
    )SQL", err);

    // 6. Clocks & Slots
    exec_sql(R"SQL(
        INSERT INTO clocks (id, station_id, name, time_range, genre_desc, target_duration_ms) VALUES
        ('clk_morning', 'twin_fm_969', 'Reloj Mañana', '06:00 - 09:00', 'Magazine / Variedades', 3600000),
        ('clk_musical', 'twin_fm_969', 'Reloj Musical', '09:00 - 12:00', 'Música / Hits', 3600000),
        ('clk_afternoon', 'twin_fm_969', 'Reloj Tarde', '16:00 - 18:00', 'Musical / Éxitos', 3600000),
        ('clk_night', 'twin_fm_969', 'Reloj Nocturno', '22:00 - 06:00', 'Música Continua', 3600000);

        INSERT INTO clock_slots (id, clock_id, position, content_type, category, label, estimated_duration_ms) VALUES
        ('cs_1', 'clk_afternoon', 1, 'music', 'Música A', 'Música (A)', 600000),
        ('cs_2', 'clk_afternoon', 2, 'jingle', 'Jingle / ID', 'Jingle / ID', 10000),
        ('cs_3', 'clk_afternoon', 3, 'commercial', 'Comercial', 'Comercial (Bloque)', 180000),
        ('cs_4', 'clk_afternoon', 4, 'music', 'Música B', 'Música (B)', 720000),
        ('cs_5', 'clk_afternoon', 5, 'cortina', 'Cortina', 'Cortina / Transición', 8000),
        ('cs_6', 'clk_afternoon', 6, 'music', 'Música C', 'Música (C)', 600000);
    )SQL", err);

    // 7. Schedule
    exec_sql(R"SQL(
        INSERT INTO schedule_blocks (id, station_id, clock_id, start_time, end_time, name, mode, host_name) VALUES
        ('sch_1', 'twin_fm_969', 'clk_morning', '06:00', '09:00', 'Despierta Twin', 'AUTO', 'Locutor Mañana'),
        ('sch_2', 'twin_fm_969', 'clk_musical', '09:00', '12:00', 'Música sin Límites', 'AUTO', 'Automatizado'),
        ('sch_3', 'twin_fm_969', 'clk_morning', '12:00', '13:00', 'Noticiero Twin', 'MANUAL', 'Prensa Twin'),
        ('sch_4', 'twin_fm_969', 'clk_musical', '13:00', '16:00', 'La Tarde Twin', 'AUTO', 'Automatizado'),
        ('sch_5', 'twin_fm_969', 'clk_afternoon', '16:00', '18:00', 'Tarde Twin', 'AUTO', 'Operador'),
        ('sch_6', 'twin_fm_969', 'clk_night', '18:00', '20:00', 'Top 40', 'AUTO', 'Automatizado');
    )SQL", err);

    // 8. Rotation settings & Commercials
    exec_sql(R"SQL(
        INSERT INTO rotation_settings (station_id, rotate_by_category, repeat_avoid_hours, artist_separation_tracks, normalize_loudness, auto_insert_id, include_new_releases)
        VALUES ('twin_fm_969', 1, 4, 2, 1, 1, 1);

        INSERT INTO commercial_spots (id, station_id, client_name, campaign_name, title, media_id, priority, plays_scheduled, plays_confirmed, status) VALUES
        ('com_1', 'twin_fm_969', 'Banco Twin', 'Cuenta Digital 2026', 'Spot Comercial — Banco Twin', 'm_spot_banco', 1, 24, 0, 'active'),
        ('com_2', 'twin_fm_969', 'Twin Radio', 'Descarga la App', 'Promo — App Twin Radio', 'm_promo_app', 2, 16, 0, 'active');
    )SQL", err);

    add_audit_log("twin_fm_969", "system", "DB_SEED", "Base de datos inicializada con biblioteca WAV real");
    return true;
}

std::vector<StationRecord> DatabaseService::get_stations() {
    std::lock_guard lock(mutex_);
    std::vector<StationRecord> out;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "SELECT id, name, frequency, network_name, studio_name, timezone, automation_mode, active_source_id FROM stations", -1, &stmt, nullptr) == SQLITE_OK) {
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            StationRecord r;
            r.id = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
            r.name = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1));
            r.frequency = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 2));
            r.network_name = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 3));
            r.studio_name = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 4));
            r.timezone = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 5));
            r.automation_mode = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 6));
            const unsigned char* src = sqlite3_column_text(stmt, 7);
            r.active_source_id = src ? reinterpret_cast<const char*>(src) : "";
            out.push_back(std::move(r));
        }
        sqlite3_finalize(stmt);
    }
    return out;
}

StationRecord DatabaseService::get_station(const std::string& id) {
    for (const auto& s : get_stations()) {
        if (s.id == id) return s;
    }
    return {};
}

bool DatabaseService::create_station(const StationRecord& st) {
    std::lock_guard lock(mutex_);
    sqlite3_stmt* stmt = nullptr;
    const char* sql = R"SQL(
        INSERT INTO stations (id, name, frequency, network_name, studio_name, timezone, automation_mode, active_source_id)
        VALUES (?,?,?,?,?,?,?,?)
        ON CONFLICT(id) DO UPDATE SET
            name=excluded.name,
            frequency=excluded.frequency,
            network_name=excluded.network_name,
            studio_name=excluded.studio_name,
            timezone=excluded.timezone,
            automation_mode=excluded.automation_mode
    )SQL";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, st.id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, st.name.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, st.frequency.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 4, st.network_name.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 5, st.studio_name.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 6, st.timezone.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 7, st.automation_mode.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 8, st.active_source_id.c_str(), -1, SQLITE_TRANSIENT);
    bool ok = sqlite3_step(stmt) == SQLITE_DONE;
    sqlite3_finalize(stmt);
    if (ok) {
        sqlite3_stmt* rstmt = nullptr;
        if (sqlite3_prepare_v2(db_, "INSERT OR IGNORE INTO rotation_settings (station_id) VALUES (?);", -1, &rstmt, nullptr) == SQLITE_OK) {
            sqlite3_bind_text(rstmt, 1, st.id.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_step(rstmt);
            sqlite3_finalize(rstmt);
        }
    }
    return ok;
}

bool DatabaseService::update_station_mode(const std::string& station_id, const std::string& mode) {
    std::lock_guard lock(mutex_);
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "UPDATE stations SET automation_mode=? WHERE id=?", -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, mode.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, station_id.c_str(), -1, SQLITE_TRANSIENT);
    bool ok = sqlite3_step(stmt) == SQLITE_DONE;
    sqlite3_finalize(stmt);
    return ok;
}

bool DatabaseService::update_station_source(const std::string& station_id, const std::string& source_id) {
    std::lock_guard lock(mutex_);
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "UPDATE stations SET active_source_id=? WHERE id=?", -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, source_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, station_id.c_str(), -1, SQLITE_TRANSIENT);
    bool ok = sqlite3_step(stmt) == SQLITE_DONE;
    sqlite3_finalize(stmt);
    return ok;
}

std::vector<MediaItemRecord> DatabaseService::get_media_items(const std::string& station_id,
                                                              const std::string& search,
                                                              const std::string& category) {
    std::lock_guard lock(mutex_);
    std::vector<MediaItemRecord> out;
    std::string sql = "SELECT id, station_id, file_path, title, artist, album, genre, category, content_type, duration_ms, bitrate, sample_rate, channels, file_status, last_played_ms, is_new_release FROM media_items WHERE station_id=?";
    if (!category.empty() && category != "Todos") sql += " AND category=?";
    if (!search.empty()) sql += " AND (title LIKE ? OR artist LIKE ? OR genre LIKE ?)";
    sql += " ORDER BY title ASC";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &stmt, nullptr) == SQLITE_OK) {
        int idx = 1;
        sqlite3_bind_text(stmt, idx++, station_id.c_str(), -1, SQLITE_TRANSIENT);
        if (!category.empty() && category != "Todos") {
            sqlite3_bind_text(stmt, idx++, category.c_str(), -1, SQLITE_TRANSIENT);
        }
        if (!search.empty()) {
            std::string pat = "%" + search + "%";
            sqlite3_bind_text(stmt, idx++, pat.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(stmt, idx++, pat.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(stmt, idx++, pat.c_str(), -1, SQLITE_TRANSIENT);
        }
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            MediaItemRecord r;
            r.id = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
            r.station_id = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1));
            r.file_path = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 2));
            r.title = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 3));
            r.artist = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 4));
            r.album = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 5));
            r.genre = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 6));
            r.category = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 7));
            r.content_type = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 8));
            r.duration_ms = sqlite3_column_int64(stmt, 9);
            r.bitrate = sqlite3_column_int(stmt, 10);
            r.sample_rate = sqlite3_column_int(stmt, 11);
            r.channels = sqlite3_column_int(stmt, 12);
            r.file_status = std::filesystem::exists(r.file_path) ? "ok" : "missing";
            r.last_played_ms = sqlite3_column_int64(stmt, 14);
            r.is_new_release = sqlite3_column_int(stmt, 15) != 0;
            out.push_back(std::move(r));
        }
        sqlite3_finalize(stmt);
    }
    return out;
}

MediaItemRecord DatabaseService::get_media_item(const std::string& id) {
    std::lock_guard lock(mutex_);
    MediaItemRecord r;
    sqlite3_stmt* stmt = nullptr;
    const char* sql = "SELECT id, station_id, file_path, title, artist, album, genre, category, content_type, duration_ms, bitrate, sample_rate, channels, file_status, last_played_ms, is_new_release FROM media_items WHERE id=?";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, id.c_str(), -1, SQLITE_TRANSIENT);
        if (sqlite3_step(stmt) == SQLITE_ROW) {
            auto col = [&](int c) -> std::string {
                const unsigned char* p = sqlite3_column_text(stmt, c);
                return p ? reinterpret_cast<const char*>(p) : "";
            };
            r.id = col(0);
            r.station_id = col(1);
            r.file_path = col(2);
            r.title = col(3);
            r.artist = col(4);
            r.album = col(5);
            r.genre = col(6);
            r.category = col(7);
            r.content_type = col(8);
            r.duration_ms = sqlite3_column_int64(stmt, 9);
            r.bitrate = sqlite3_column_int(stmt, 10);
            r.sample_rate = sqlite3_column_int(stmt, 11);
            r.channels = sqlite3_column_int(stmt, 12);
            std::error_code ec;
            r.file_status = std::filesystem::exists(r.file_path, ec) ? "ok" : "missing";
            r.last_played_ms = sqlite3_column_int64(stmt, 14);
            r.is_new_release = sqlite3_column_int(stmt, 15) != 0;
        }
        sqlite3_finalize(stmt);
    }
    return r;
}

bool DatabaseService::upsert_media_item(const MediaItemRecord& item) {
    std::lock_guard lock(mutex_);
    sqlite3_stmt* stmt = nullptr;
    const char* sql = R"SQL(
        INSERT INTO media_items (id, station_id, file_path, title, artist, album, genre, category, content_type, duration_ms, bitrate, sample_rate, channels, file_status, last_played_ms, is_new_release)
        VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)
        ON CONFLICT(id) DO UPDATE SET
            file_path=excluded.file_path, title=excluded.title, artist=excluded.artist,
            album=excluded.album, genre=excluded.genre, category=excluded.category,
            content_type=excluded.content_type, duration_ms=excluded.duration_ms,
            file_status=excluded.file_status, is_new_release=excluded.is_new_release
    )SQL";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, item.id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, item.station_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, item.file_path.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 4, item.title.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 5, item.artist.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 6, item.album.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 7, item.genre.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 8, item.category.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 9, item.content_type.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 10, item.duration_ms);
    sqlite3_bind_int(stmt, 11, item.bitrate);
    sqlite3_bind_int(stmt, 12, item.sample_rate);
    sqlite3_bind_int(stmt, 13, item.channels);
    sqlite3_bind_text(stmt, 14, item.file_status.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 15, item.last_played_ms);
    sqlite3_bind_int(stmt, 16, item.is_new_release ? 1 : 0);
    bool ok = sqlite3_step(stmt) == SQLITE_DONE;
    sqlite3_finalize(stmt);
    return ok;
}

bool DatabaseService::mark_media_played(const std::string& media_id, int64_t played_ms) {
    std::lock_guard lock(mutex_);
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "UPDATE media_items SET last_played_ms=? WHERE id=?", -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_int64(stmt, 1, played_ms);
    sqlite3_bind_text(stmt, 2, media_id.c_str(), -1, SQLITE_TRANSIENT);
    bool ok = sqlite3_step(stmt) == SQLITE_DONE;
    sqlite3_finalize(stmt);
    return ok;
}

bool DatabaseService::delete_media_item(const std::string& id) {
    std::lock_guard lock(mutex_);
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "DELETE FROM media_items WHERE id=?", -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, id.c_str(), -1, SQLITE_TRANSIENT);
    bool ok = sqlite3_step(stmt) == SQLITE_DONE;
    sqlite3_finalize(stmt);
    return ok;
}

int DatabaseService::verify_media_files(const std::string& station_id) {
    auto items = get_media_items(station_id);
    int missing = 0;
    std::lock_guard lock(mutex_);
    for (const auto& m : items) {
        std::string st = std::filesystem::exists(m.file_path) ? "ok" : "missing";
        if (st == "missing") missing++;
        sqlite3_stmt* stmt = nullptr;
        if (sqlite3_prepare_v2(db_, "UPDATE media_items SET file_status=? WHERE id=?", -1, &stmt, nullptr) == SQLITE_OK) {
            sqlite3_bind_text(stmt, 1, st.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(stmt, 2, m.id.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_step(stmt);
            sqlite3_finalize(stmt);
        }
    }
    return missing;
}

int DatabaseService::scan_media_directory(const std::string& station_id, const std::string& dir_path, const std::string& default_category) {
    std::string norm_path = dir_path;
#ifdef _WIN32
    if (norm_path.rfind("file:///", 0) == 0) norm_path = norm_path.substr(8);
    else if (norm_path.rfind("file://", 0) == 0) norm_path = norm_path.substr(7);
#else
    if (norm_path.rfind("file://", 0) == 0) norm_path = norm_path.substr(7);
    std::replace(norm_path.begin(), norm_path.end(), '\\', '/');
#endif
    std::error_code ec;
    std::filesystem::path base_p(norm_path);
    if (!std::filesystem::exists(base_p, ec)) return 0;

    auto to_lower_ascii = [](std::string s) {
        std::transform(s.begin(), s.end(), s.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return s;
    };

    int imported = 0;
    for (std::filesystem::recursive_directory_iterator it(base_p, std::filesystem::directory_options::skip_permission_denied, ec), end;
         it != end; it.increment(ec)) {
        if (ec) continue;
        const auto& entry = *it;
        if (!entry.is_regular_file(ec)) continue;
        std::string ext = to_lower_ascii(entry.path().extension().string());
        if (ext != ".wav" && ext != ".mp3" && ext != ".flac" && ext != ".ogg") continue;

        auto probe = audio::AudioDecoder::probe_file(entry.path().string());
        if (!probe.ok) continue;

        // Separate by subfolder category automatically (e.g. Base/Rock/song.mp3 -> "Rock")
        std::string cat = default_category;
        std::filesystem::path rel = std::filesystem::relative(entry.path(), base_p, ec);
        if (!ec && rel.has_parent_path()) {
            auto first_sub = rel.begin()->string();
            if (!first_sub.empty() && first_sub != ".") cat = first_sub;
        }

        std::string ctype = "music";
        std::string cat_lower = to_lower_ascii(cat);
        if (cat_lower.find("jingle") != std::string::npos || cat_lower == "id" || cat_lower == "ids") ctype = "jingle";
        else if (cat_lower.find("comercial") != std::string::npos || cat_lower.find("spot") != std::string::npos || cat_lower.find("pauta") != std::string::npos) ctype = "commercial";
        else if (cat_lower.find("promo") != std::string::npos) ctype = "promo";
        else if (cat_lower.find("sfx") != std::string::npos || cat_lower.find("efecto") != std::string::npos) ctype = "sfx";

        MediaItemRecord rec;
        rec.id = "scan_" + std::to_string(std::hash<std::string>{}(entry.path().string()));
        rec.station_id = station_id;
        rec.file_path = entry.path().string();
        rec.title = probe.title.empty() ? entry.path().stem().string() : probe.title;
        rec.artist = probe.artist.empty() ? "Desconocido" : probe.artist;
        rec.album = probe.album;
        rec.genre = probe.genre.empty() ? cat : probe.genre;
        rec.category = cat;
        rec.content_type = ctype;
        rec.duration_ms = probe.duration_ms;
        rec.sample_rate = static_cast<int>(probe.sample_rate);
        rec.channels = static_cast<int>(probe.channels);
        rec.file_status = "ok";
        if (upsert_media_item(rec)) imported++;
    }
    return imported;
}

std::vector<PlaylistItemRecord> DatabaseService::get_playlist(const std::string& station_id) {
    std::lock_guard lock(mutex_);
    std::vector<PlaylistItemRecord> out;
    sqlite3_stmt* stmt = nullptr;
    const char* sql = "SELECT id, station_id, position, scheduled_time, media_id, content_type, title, artist, category, duration_ms, status, source_origin, is_locked, error_detail, file_path FROM playlist_items WHERE station_id=? ORDER BY position ASC";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, station_id.c_str(), -1, SQLITE_TRANSIENT);
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            PlaylistItemRecord r;
            r.id = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
            r.station_id = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1));
            r.position = sqlite3_column_int(stmt, 2);
            r.scheduled_time = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 3));
            r.media_id = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 4));
            r.content_type = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 5));
            r.title = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 6));
            r.artist = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 7));
            r.category = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 8));
            r.duration_ms = sqlite3_column_int64(stmt, 9);
            r.status = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 10));
            r.source_origin = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 11));
            r.is_locked = sqlite3_column_int(stmt, 12) != 0;
            const unsigned char* ed = sqlite3_column_text(stmt, 13);
            r.error_detail = ed ? reinterpret_cast<const char*>(ed) : "";
            r.file_path = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 14));
            out.push_back(std::move(r));
        }
        sqlite3_finalize(stmt);
    }
    return out;
}

bool DatabaseService::replace_playlist(const std::string& station_id, const std::vector<PlaylistItemRecord>& items) {
    {
        std::lock_guard lock(mutex_);
        sqlite3_stmt* stmt = nullptr;
        if (sqlite3_prepare_v2(db_, "DELETE FROM playlist_items WHERE station_id=? AND is_locked=0 AND status!='playing'", -1, &stmt, nullptr) == SQLITE_OK) {
            sqlite3_bind_text(stmt, 1, station_id.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_step(stmt);
            sqlite3_finalize(stmt);
        }
    }
    for (const auto& item : items) {
        insert_playlist_item(item);
    }
    return true;
}

bool DatabaseService::insert_playlist_item(const PlaylistItemRecord& item) {
    std::lock_guard lock(mutex_);
    sqlite3_stmt* stmt = nullptr;
    const char* sql = R"SQL(
        INSERT INTO playlist_items (id, station_id, position, scheduled_time, media_id, content_type, title, artist, category, duration_ms, status, source_origin, is_locked, error_detail, file_path)
        VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)
        ON CONFLICT(id) DO UPDATE SET position=excluded.position, status=excluded.status, is_locked=excluded.is_locked
    )SQL";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, item.id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, item.station_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 3, item.position);
    sqlite3_bind_text(stmt, 4, item.scheduled_time.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 5, item.media_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 6, item.content_type.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 7, item.title.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 8, item.artist.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 9, item.category.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 10, item.duration_ms);
    sqlite3_bind_text(stmt, 11, item.status.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 12, item.source_origin.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 13, item.is_locked ? 1 : 0);
    sqlite3_bind_text(stmt, 14, item.error_detail.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 15, item.file_path.c_str(), -1, SQLITE_TRANSIENT);
    bool ok = sqlite3_step(stmt) == SQLITE_DONE;
    sqlite3_finalize(stmt);
    return ok;
}

bool DatabaseService::update_playlist_item_status(const std::string& item_id, const std::string& status, const std::string& error_detail) {
    std::lock_guard lock(mutex_);
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "UPDATE playlist_items SET status=?, error_detail=? WHERE id=?", -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, status.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, error_detail.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, item_id.c_str(), -1, SQLITE_TRANSIENT);
    bool ok = sqlite3_step(stmt) == SQLITE_DONE;
    sqlite3_finalize(stmt);
    return ok;
}

bool DatabaseService::toggle_playlist_item_lock(const std::string& item_id, bool locked) {
    std::lock_guard lock(mutex_);
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "UPDATE playlist_items SET is_locked=? WHERE id=?", -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_int(stmt, 1, locked ? 1 : 0);
    sqlite3_bind_text(stmt, 2, item_id.c_str(), -1, SQLITE_TRANSIENT);
    bool ok = sqlite3_step(stmt) == SQLITE_DONE;
    sqlite3_finalize(stmt);
    return ok;
}

bool DatabaseService::delete_playlist_item(const std::string& item_id) {
    std::lock_guard lock(mutex_);
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "DELETE FROM playlist_items WHERE id=? AND is_locked=0", -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, item_id.c_str(), -1, SQLITE_TRANSIENT);
    bool ok = sqlite3_step(stmt) == SQLITE_DONE;
    sqlite3_finalize(stmt);
    return ok && sqlite3_changes(db_) > 0;
}

bool DatabaseService::move_playlist_item(const std::string& station_id, const std::string& item_id, int new_position) {
    auto list = get_playlist(station_id);
    int old_idx = -1;
    for (int i = 0; i < static_cast<int>(list.size()); ++i) {
        if (list[i].id == item_id) { old_idx = i; break; }
    }
    if (old_idx < 0 || list[old_idx].is_locked) return false;
    int target_idx = std::clamp(new_position - 1, 0, static_cast<int>(list.size()) - 1);
    auto moved = list[old_idx];
    list.erase(list.begin() + old_idx);
    list.insert(list.begin() + target_idx, moved);

    std::lock_guard lock(mutex_);
    for (int i = 0; i < static_cast<int>(list.size()); ++i) {
        sqlite3_stmt* stmt = nullptr;
        if (sqlite3_prepare_v2(db_, "UPDATE playlist_items SET position=? WHERE id=?", -1, &stmt, nullptr) == SQLITE_OK) {
            sqlite3_bind_int(stmt, 1, i + 1);
            sqlite3_bind_text(stmt, 2, list[i].id.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_step(stmt);
            sqlite3_finalize(stmt);
        }
    }
    return true;
}

std::vector<CartPadRecord> DatabaseService::get_cart_pads(const std::string& station_id, int bank_index) {
    std::lock_guard lock(mutex_);
    std::vector<CartPadRecord> out;
    std::string sql = "SELECT id, station_id, bank_index, slot_index, label, category, media_id, file_path, color_hex, shortcut_key, gain_db FROM cart_pads WHERE station_id=?";
    if (bank_index >= 0) sql += " AND bank_index=?";
    sql += " ORDER BY bank_index ASC, slot_index ASC";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &stmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, station_id.c_str(), -1, SQLITE_TRANSIENT);
        if (bank_index >= 0) sqlite3_bind_int(stmt, 2, bank_index);
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            CartPadRecord r;
            r.id = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
            r.station_id = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1));
            r.bank_index = sqlite3_column_int(stmt, 2);
            r.slot_index = sqlite3_column_int(stmt, 3);
            r.label = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 4));
            r.category = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 5));
            r.media_id = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 6));
            r.file_path = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 7));
            r.color_hex = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 8));
            r.shortcut_key = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 9));
            r.gain_db = static_cast<float>(sqlite3_column_double(stmt, 10));
            out.push_back(std::move(r));
        }
        sqlite3_finalize(stmt);
    }
    return out;
}

CartPadRecord DatabaseService::get_cart_pad(const std::string& pad_id) {
    std::lock_guard lock(mutex_);
    CartPadRecord r;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "SELECT id, station_id, bank_index, slot_index, label, category, media_id, file_path, color_hex, shortcut_key, gain_db FROM cart_pads WHERE id=?", -1, &stmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, pad_id.c_str(), -1, SQLITE_TRANSIENT);
        if (sqlite3_step(stmt) == SQLITE_ROW) {
            r.id = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
            r.station_id = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1));
            r.bank_index = sqlite3_column_int(stmt, 2);
            r.slot_index = sqlite3_column_int(stmt, 3);
            r.label = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 4));
            r.category = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 5));
            r.media_id = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 6));
            r.file_path = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 7));
            r.color_hex = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 8));
            r.shortcut_key = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 9));
            r.gain_db = static_cast<float>(sqlite3_column_double(stmt, 10));
        }
        sqlite3_finalize(stmt);
    }
    return r;
}

bool DatabaseService::upsert_cart_pad(const CartPadRecord& pad) {
    std::lock_guard lock(mutex_);
    sqlite3_stmt* stmt = nullptr;
    const char* sql = "INSERT OR REPLACE INTO cart_pads (id, station_id, bank_index, slot_index, label, category, media_id, file_path, color_hex, shortcut_key, gain_db) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, pad.id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, pad.station_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 3, pad.bank_index);
    sqlite3_bind_int(stmt, 4, pad.slot_index);
    sqlite3_bind_text(stmt, 5, pad.label.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 6, pad.category.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 7, pad.media_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 8, pad.file_path.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 9, pad.color_hex.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 10, pad.shortcut_key.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_double(stmt, 11, pad.gain_db);
    bool ok = sqlite3_step(stmt) == SQLITE_DONE;
    sqlite3_finalize(stmt);
    return ok;
}

bool DatabaseService::delete_cart_pad(const std::string& pad_id) {
    std::lock_guard lock(mutex_);
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "DELETE FROM cart_pads WHERE id=?", -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, pad_id.c_str(), -1, SQLITE_TRANSIENT);
    bool ok = sqlite3_step(stmt) == SQLITE_DONE;
    sqlite3_finalize(stmt);
    return ok;
}

std::vector<AudioSourceRecord> DatabaseService::get_sources(const std::string& station_id) {
    std::lock_guard lock(mutex_);
    std::vector<AudioSourceRecord> out;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "SELECT id, station_id, name, type, endpoint, channel_key, status, latency_ms, bitrate_kbps, auto_failover FROM audio_sources WHERE station_id=?", -1, &stmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, station_id.c_str(), -1, SQLITE_TRANSIENT);
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            AudioSourceRecord r;
            r.id = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
            r.station_id = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1));
            r.name = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 2));
            r.type = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 3));
            r.endpoint = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 4));
            r.channel_key = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 5));
            r.status = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 6));
            r.latency_ms = sqlite3_column_int(stmt, 7);
            r.bitrate_kbps = sqlite3_column_int(stmt, 8);
            r.auto_failover = sqlite3_column_int(stmt, 9) != 0;
            out.push_back(std::move(r));
        }
        sqlite3_finalize(stmt);
    }
    return out;
}

AudioSourceRecord DatabaseService::get_source(const std::string& source_id) {
    std::lock_guard lock(mutex_);
    AudioSourceRecord r;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "SELECT id, station_id, name, type, endpoint, channel_key, status, latency_ms, bitrate_kbps, auto_failover FROM audio_sources WHERE id=?", -1, &stmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, source_id.c_str(), -1, SQLITE_TRANSIENT);
        if (sqlite3_step(stmt) == SQLITE_ROW) {
            r.id = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
            r.station_id = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1));
            r.name = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 2));
            r.type = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 3));
            r.endpoint = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 4));
            r.channel_key = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 5));
            r.status = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 6));
            r.latency_ms = sqlite3_column_int(stmt, 7);
            r.bitrate_kbps = sqlite3_column_int(stmt, 8);
            r.auto_failover = sqlite3_column_int(stmt, 9) != 0;
        }
        sqlite3_finalize(stmt);
    }
    return r;
}

bool DatabaseService::upsert_source(const AudioSourceRecord& src) {
    std::lock_guard lock(mutex_);
    sqlite3_stmt* stmt = nullptr;
    const char* sql = "INSERT OR REPLACE INTO audio_sources (id, station_id, name, type, channel_key, endpoint, status, latency_ms, bitrate_kbps, auto_failover) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?)";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, src.id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, src.station_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, src.name.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 4, src.type.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 5, src.channel_key.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 6, src.endpoint.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 7, src.status.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 8, src.latency_ms);
    sqlite3_bind_int(stmt, 9, src.bitrate_kbps);
    sqlite3_bind_int(stmt, 10, src.auto_failover ? 1 : 0);
    bool ok = sqlite3_step(stmt) == SQLITE_DONE;
    sqlite3_finalize(stmt);
    return ok;
}

bool DatabaseService::update_source_status(const std::string& source_id, const std::string& status) {
    std::lock_guard lock(mutex_);
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "UPDATE audio_sources SET status=? WHERE id=?", -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, status.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, source_id.c_str(), -1, SQLITE_TRANSIENT);
    bool ok = sqlite3_step(stmt) == SQLITE_DONE;
    sqlite3_finalize(stmt);
    return ok;
}

bool DatabaseService::set_source_failover(const std::string& source_id, bool enabled) {
    std::lock_guard lock(mutex_);
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "UPDATE audio_sources SET auto_failover=? WHERE id=?", -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_int(stmt, 1, enabled ? 1 : 0);
    sqlite3_bind_text(stmt, 2, source_id.c_str(), -1, SQLITE_TRANSIENT);
    bool ok = sqlite3_step(stmt) == SQLITE_DONE;
    sqlite3_finalize(stmt);
    return ok;
}

std::vector<ClockRecord> DatabaseService::get_clocks(const std::string& station_id) {
    std::lock_guard lock(mutex_);
    std::vector<ClockRecord> out;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "SELECT id, station_id, name, time_range, genre_desc, target_duration_ms FROM clocks WHERE station_id=?", -1, &stmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, station_id.c_str(), -1, SQLITE_TRANSIENT);
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            ClockRecord c;
            c.id = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
            c.station_id = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1));
            c.name = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 2));
            c.time_range = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 3));
            c.genre_desc = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 4));
            c.target_duration_ms = sqlite3_column_int64(stmt, 5);
            out.push_back(std::move(c));
        }
        sqlite3_finalize(stmt);
    }
    for (auto& c : out) {
        sqlite3_stmt* s2 = nullptr;
        if (sqlite3_prepare_v2(db_, "SELECT id, clock_id, position, content_type, category, label, estimated_duration_ms, tolerance_ms, fallback_action FROM clock_slots WHERE clock_id=? ORDER BY position ASC", -1, &s2, nullptr) == SQLITE_OK) {
            sqlite3_bind_text(s2, 1, c.id.c_str(), -1, SQLITE_TRANSIENT);
            while (sqlite3_step(s2) == SQLITE_ROW) {
                ClockSlotRecord sl;
                sl.id = reinterpret_cast<const char*>(sqlite3_column_text(s2, 0));
                sl.clock_id = reinterpret_cast<const char*>(sqlite3_column_text(s2, 1));
                sl.position = sqlite3_column_int(s2, 2);
                sl.content_type = reinterpret_cast<const char*>(sqlite3_column_text(s2, 3));
                sl.category = reinterpret_cast<const char*>(sqlite3_column_text(s2, 4));
                sl.label = reinterpret_cast<const char*>(sqlite3_column_text(s2, 5));
                sl.estimated_duration_ms = sqlite3_column_int64(s2, 6);
                sl.tolerance_ms = sqlite3_column_int64(s2, 7);
                sl.fallback_action = reinterpret_cast<const char*>(sqlite3_column_text(s2, 8));
                c.slots.push_back(std::move(sl));
            }
            sqlite3_finalize(s2);
        }
    }
    return out;
}

ClockRecord DatabaseService::get_clock(const std::string& clock_id) {
    // Search across all stations
    std::lock_guard lock(mutex_);
    ClockRecord c;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "SELECT id, station_id, name, time_range, genre_desc, target_duration_ms FROM clocks WHERE id=?", -1, &stmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, clock_id.c_str(), -1, SQLITE_TRANSIENT);
        if (sqlite3_step(stmt) == SQLITE_ROW) {
            c.id = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
            c.station_id = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1));
            c.name = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 2));
            c.time_range = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 3));
            c.genre_desc = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 4));
            c.target_duration_ms = sqlite3_column_int64(stmt, 5);
        }
        sqlite3_finalize(stmt);
    }
    if (!c.id.empty()) {
        sqlite3_stmt* s2 = nullptr;
        if (sqlite3_prepare_v2(db_, "SELECT id, clock_id, position, content_type, category, label, estimated_duration_ms, tolerance_ms, fallback_action FROM clock_slots WHERE clock_id=? ORDER BY position ASC", -1, &s2, nullptr) == SQLITE_OK) {
            sqlite3_bind_text(s2, 1, c.id.c_str(), -1, SQLITE_TRANSIENT);
            while (sqlite3_step(s2) == SQLITE_ROW) {
                ClockSlotRecord sl;
                sl.id = reinterpret_cast<const char*>(sqlite3_column_text(s2, 0));
                sl.clock_id = reinterpret_cast<const char*>(sqlite3_column_text(s2, 1));
                sl.position = sqlite3_column_int(s2, 2);
                sl.content_type = reinterpret_cast<const char*>(sqlite3_column_text(s2, 3));
                sl.category = reinterpret_cast<const char*>(sqlite3_column_text(s2, 4));
                sl.label = reinterpret_cast<const char*>(sqlite3_column_text(s2, 5));
                sl.estimated_duration_ms = sqlite3_column_int64(s2, 6);
                sl.tolerance_ms = sqlite3_column_int64(s2, 7);
                sl.fallback_action = reinterpret_cast<const char*>(sqlite3_column_text(s2, 8));
                c.slots.push_back(std::move(sl));
            }
            sqlite3_finalize(s2);
        }
    }
    return c;
}

bool DatabaseService::upsert_clock(const ClockRecord& clk) {
    std::lock_guard lock(mutex_);
    sqlite3_stmt* stmt = nullptr;
    const char* sql = "INSERT INTO clocks (id, station_id, name, time_range, genre_desc, target_duration_ms) VALUES (?,?,?,?,?,?) ON CONFLICT(id) DO UPDATE SET name=excluded.name, time_range=excluded.time_range, genre_desc=excluded.genre_desc, target_duration_ms=excluded.target_duration_ms";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, clk.id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, clk.station_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, clk.name.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 4, clk.time_range.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 5, clk.genre_desc.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 6, clk.target_duration_ms);
    bool ok = sqlite3_step(stmt) == SQLITE_DONE;
    sqlite3_finalize(stmt);
    return ok;
}

bool DatabaseService::add_clock_slot(const ClockSlotRecord& slot) {
    std::lock_guard lock(mutex_);
    sqlite3_stmt* stmt = nullptr;
    const char* sql = "INSERT INTO clock_slots (id, clock_id, position, content_type, category, label, estimated_duration_ms, tolerance_ms, fallback_action) VALUES (?,?,?,?,?,?,?,?,?)";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, slot.id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, slot.clock_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 3, slot.position);
    sqlite3_bind_text(stmt, 4, slot.content_type.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 5, slot.category.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 6, slot.label.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 7, slot.estimated_duration_ms);
    sqlite3_bind_int64(stmt, 8, slot.tolerance_ms);
    sqlite3_bind_text(stmt, 9, slot.fallback_action.c_str(), -1, SQLITE_TRANSIENT);
    bool ok = sqlite3_step(stmt) == SQLITE_DONE;
    sqlite3_finalize(stmt);
    return ok;
}

bool DatabaseService::delete_clock_slot(const std::string& slot_id) {
    std::lock_guard lock(mutex_);
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "DELETE FROM clock_slots WHERE id=?", -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, slot_id.c_str(), -1, SQLITE_TRANSIENT);
    bool ok = sqlite3_step(stmt) == SQLITE_DONE;
    sqlite3_finalize(stmt);
    return ok;
}

std::vector<ScheduleBlockRecord> DatabaseService::get_schedule(const std::string& station_id) {
    std::lock_guard lock(mutex_);
    std::vector<ScheduleBlockRecord> out;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "SELECT id, station_id, clock_id, start_time, end_time, name, mode, host_name FROM schedule_blocks WHERE station_id=? ORDER BY start_time ASC", -1, &stmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, station_id.c_str(), -1, SQLITE_TRANSIENT);
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            ScheduleBlockRecord b;
            b.id = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
            b.station_id = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1));
            b.clock_id = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 2));
            b.start_time = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 3));
            b.end_time = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 4));
            b.name = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 5));
            b.mode = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 6));
            b.host_name = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 7));
            out.push_back(std::move(b));
        }
        sqlite3_finalize(stmt);
    }
    return out;
}

bool DatabaseService::has_schedule_overlap(const std::string& station_id, const std::string& exclude_id,
                                             const std::string& start_time, const std::string& end_time) {
    std::lock_guard lock(mutex_);
    sqlite3_stmt* stmt = nullptr;
    // Overlap condition for HH:MM strings: existing.start < new.end AND existing.end > new.start
    const char* sql = "SELECT 1 FROM schedule_blocks WHERE station_id=? AND id!=? AND start_time < ? AND end_time > ? LIMIT 1";
    bool overlap = false;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, station_id.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 2, exclude_id.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 3, end_time.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 4, start_time.c_str(), -1, SQLITE_TRANSIENT);
        overlap = (sqlite3_step(stmt) == SQLITE_ROW);
        sqlite3_finalize(stmt);
    }
    return overlap;
}

bool DatabaseService::upsert_schedule_block(const ScheduleBlockRecord& blk) {
    std::lock_guard lock(mutex_);
    sqlite3_stmt* stmt = nullptr;
    const char* sql = R"SQL(
        INSERT INTO schedule_blocks (id, station_id, clock_id, start_time, end_time, name, mode, host_name)
        VALUES (?,?,?,?,?,?,?,?)
        ON CONFLICT(id) DO UPDATE SET clock_id=excluded.clock_id, start_time=excluded.start_time, end_time=excluded.end_time, name=excluded.name, mode=excluded.mode, host_name=excluded.host_name
    )SQL";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, blk.id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, blk.station_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, blk.clock_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 4, blk.start_time.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 5, blk.end_time.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 6, blk.name.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 7, blk.mode.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 8, blk.host_name.c_str(), -1, SQLITE_TRANSIENT);
    bool ok = sqlite3_step(stmt) == SQLITE_DONE;
    sqlite3_finalize(stmt);
    return ok;
}

bool DatabaseService::delete_schedule_block(const std::string& id) {
    std::lock_guard lock(mutex_);
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "DELETE FROM schedule_blocks WHERE id=?", -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, id.c_str(), -1, SQLITE_TRANSIENT);
    bool ok = sqlite3_step(stmt) == SQLITE_DONE;
    sqlite3_finalize(stmt);
    return ok;
}

RotationSettingsRecord DatabaseService::get_rotation_settings(const std::string& station_id) {
    std::lock_guard lock(mutex_);
    RotationSettingsRecord r;
    r.station_id = station_id;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "SELECT rotate_by_category, repeat_avoid_hours, artist_separation_tracks, normalize_loudness, auto_insert_id, include_new_releases FROM rotation_settings WHERE station_id=?", -1, &stmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, station_id.c_str(), -1, SQLITE_TRANSIENT);
        if (sqlite3_step(stmt) == SQLITE_ROW) {
            r.rotate_by_category = sqlite3_column_int(stmt, 0) != 0;
            r.repeat_avoid_hours = sqlite3_column_int(stmt, 1);
            r.artist_separation_tracks = sqlite3_column_int(stmt, 2);
            r.normalize_loudness = sqlite3_column_int(stmt, 3) != 0;
            r.auto_insert_id = sqlite3_column_int(stmt, 4) != 0;
            r.include_new_releases = sqlite3_column_int(stmt, 5) != 0;
        }
        sqlite3_finalize(stmt);
    }
    return r;
}

bool DatabaseService::save_rotation_settings(const RotationSettingsRecord& r) {
    std::lock_guard lock(mutex_);
    sqlite3_stmt* stmt = nullptr;
    const char* sql = R"SQL(
        INSERT INTO rotation_settings (station_id, rotate_by_category, repeat_avoid_hours, artist_separation_tracks, normalize_loudness, auto_insert_id, include_new_releases)
        VALUES (?,?,?,?,?,?,?)
        ON CONFLICT(station_id) DO UPDATE SET
            rotate_by_category=excluded.rotate_by_category,
            repeat_avoid_hours=excluded.repeat_avoid_hours,
            artist_separation_tracks=excluded.artist_separation_tracks,
            normalize_loudness=excluded.normalize_loudness,
            auto_insert_id=excluded.auto_insert_id,
            include_new_releases=excluded.include_new_releases
    )SQL";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, r.station_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 2, r.rotate_by_category ? 1 : 0);
    sqlite3_bind_int(stmt, 3, r.repeat_avoid_hours);
    sqlite3_bind_int(stmt, 4, r.artist_separation_tracks);
    sqlite3_bind_int(stmt, 5, r.normalize_loudness ? 1 : 0);
    sqlite3_bind_int(stmt, 6, r.auto_insert_id ? 1 : 0);
    sqlite3_bind_int(stmt, 7, r.include_new_releases ? 1 : 0);
    bool ok = sqlite3_step(stmt) == SQLITE_DONE;
    sqlite3_finalize(stmt);
    return ok;
}

std::vector<CommercialSpotRecord> DatabaseService::get_commercials(const std::string& station_id) {
    std::lock_guard lock(mutex_);
    std::vector<CommercialSpotRecord> out;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "SELECT id, station_id, client_name, campaign_name, title, media_id, priority, plays_scheduled, plays_confirmed, status FROM commercial_spots WHERE station_id=?", -1, &stmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, station_id.c_str(), -1, SQLITE_TRANSIENT);
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            CommercialSpotRecord c;
            c.id = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
            c.station_id = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1));
            c.client_name = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 2));
            c.campaign_name = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 3));
            c.title = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 4));
            c.media_id = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 5));
            c.priority = sqlite3_column_int(stmt, 6);
            c.plays_scheduled = sqlite3_column_int(stmt, 7);
            c.plays_confirmed = sqlite3_column_int(stmt, 8);
            c.status = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 9));
            out.push_back(std::move(c));
        }
        sqlite3_finalize(stmt);
    }
    return out;
}

bool DatabaseService::record_commercial_proof(const std::string& station_id, const std::string& media_id, const std::string& deck_id) {
    std::lock_guard lock(mutex_);
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "UPDATE commercial_spots SET plays_confirmed = plays_confirmed + 1 WHERE station_id=? AND media_id=?", -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, station_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, media_id.c_str(), -1, SQLITE_TRANSIENT);
    bool ok = sqlite3_step(stmt) == SQLITE_DONE;
    sqlite3_finalize(stmt);
    (void)deck_id;
    return ok;
}

bool DatabaseService::delete_commercial(const std::string& id) {
    std::lock_guard lock(mutex_);
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "DELETE FROM commercial_spots WHERE id=?", -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, id.c_str(), -1, SQLITE_TRANSIENT);
    bool ok = sqlite3_step(stmt) == SQLITE_DONE && sqlite3_changes(db_) > 0;
    sqlite3_finalize(stmt);
    return ok;
}

bool DatabaseService::set_config(const std::string& key, const std::string& value) {
    std::lock_guard lock(mutex_);
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "INSERT OR REPLACE INTO app_config (key, value) VALUES (?, ?)", -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, key.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, value.c_str(), -1, SQLITE_TRANSIENT);
    bool ok = sqlite3_step(stmt) == SQLITE_DONE;
    sqlite3_finalize(stmt);
    return ok;
}

std::string DatabaseService::get_config(const std::string& key, const std::string& default_value) {
    std::lock_guard lock(mutex_);
    std::string val = default_value;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "SELECT value FROM app_config WHERE key=?", -1, &stmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, key.c_str(), -1, SQLITE_TRANSIENT);
        if (sqlite3_step(stmt) == SQLITE_ROW) {
            const char* txt = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
            if (txt) val = txt;
        }
        sqlite3_finalize(stmt);
    }
    return val;
}

bool DatabaseService::add_play_history(const std::string& station_id, const std::string& media_id,
                                       const std::string& title, const std::string& artist,
                                       const std::string& category, const std::string& content_type,
                                       int64_t duration_ms, const std::string& trigger_mode) {
    std::lock_guard lock(mutex_);
    sqlite3_stmt* stmt = nullptr;
    const char* sql = "INSERT INTO play_history (station_id, media_id, title, artist, category, content_type, duration_ms, trigger_mode, played_at_ms) VALUES (?,?,?,?,?,?,?,?,?)";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, station_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, media_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, title.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 4, artist.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 5, category.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 6, content_type.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 7, duration_ms);
    sqlite3_bind_text(stmt, 8, trigger_mode.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 9, now_epoch_ms());
    bool ok = sqlite3_step(stmt) == SQLITE_DONE;
    sqlite3_finalize(stmt);
    return ok;
}

bool DatabaseService::was_artist_played_recently(const std::string& station_id, const std::string& artist, int hours) {
    if (hours <= 0 || artist.empty()) return false;
    std::lock_guard lock(mutex_);
    int64_t cutoff = now_epoch_ms() - static_cast<int64_t>(hours) * 3600LL * 1000LL;
    sqlite3_stmt* stmt = nullptr;
    bool found = false;
    if (sqlite3_prepare_v2(db_, "SELECT 1 FROM play_history WHERE station_id=? AND artist=? AND played_at_ms>? LIMIT 1", -1, &stmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, station_id.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 2, artist.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int64(stmt, 3, cutoff);
        found = (sqlite3_step(stmt) == SQLITE_ROW);
        sqlite3_finalize(stmt);
    }
    return found;
}

std::vector<std::string> DatabaseService::get_recent_artists(const std::string& station_id, int limit) {
    std::lock_guard lock(mutex_);
    std::vector<std::string> out;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "SELECT artist FROM play_history WHERE station_id=? ORDER BY played_at_ms DESC LIMIT ?", -1, &stmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, station_id.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(stmt, 2, limit);
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            out.emplace_back(reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0)));
        }
        sqlite3_finalize(stmt);
    }
    return out;
}

bool DatabaseService::add_recording_record(const std::string& id, const std::string& station_id,
                                           const std::string& file_path, const std::string& format,
                                           int64_t duration_ms, int64_t size_bytes, const std::string& status) {
    std::lock_guard lock(mutex_);
    sqlite3_stmt* stmt = nullptr;
    const char* sql = "INSERT INTO recordings (id, station_id, file_path, format, duration_ms, size_bytes, status, created_ms) VALUES (?,?,?,?,?,?,?,?) ON CONFLICT(id) DO UPDATE SET duration_ms=excluded.duration_ms, size_bytes=excluded.size_bytes, status=excluded.status";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, station_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, file_path.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 4, format.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 5, duration_ms);
    sqlite3_bind_int64(stmt, 6, size_bytes);
    sqlite3_bind_text(stmt, 7, status.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 8, now_epoch_ms());
    bool ok = sqlite3_step(stmt) == SQLITE_DONE;
    sqlite3_finalize(stmt);
    return ok;
}

bool DatabaseService::add_audit_log(const std::string& station_id, const std::string& actor,
                                    const std::string& action, const std::string& detail) {
    std::lock_guard lock(mutex_);
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "INSERT INTO audit_log (station_id, actor, action, detail, created_ms) VALUES (?,?,?,?,?)", -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, station_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, actor.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, action.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 4, detail.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 5, now_epoch_ms());
    bool ok = sqlite3_step(stmt) == SQLITE_DONE;
    sqlite3_finalize(stmt);
    return ok;
}

std::vector<AuditLogRecord> DatabaseService::get_audit_logs(const std::string& station_id, int limit) {
    std::lock_guard lock(mutex_);
    std::vector<AuditLogRecord> out;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "SELECT id, station_id, actor, action, detail, created_ms FROM audit_log WHERE station_id=? ORDER BY id DESC LIMIT ?", -1, &stmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, station_id.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(stmt, 2, limit);
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            AuditLogRecord r;
            r.id = sqlite3_column_int64(stmt, 0);
            r.station_id = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1));
            r.actor = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 2));
            r.action = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 3));
            r.detail = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 4));
            r.created_ms = sqlite3_column_int64(stmt, 5);
            out.push_back(std::move(r));
        }
        sqlite3_finalize(stmt);
    }
    return out;
}

bool DatabaseService::has_gateway_command(const std::string& idempotency_key) {
    std::lock_guard lock(mutex_);
    sqlite3_stmt* stmt = nullptr;
    bool found = false;
    if (sqlite3_prepare_v2(db_, "SELECT 1 FROM gateway_commands WHERE idempotency_key=? LIMIT 1", -1, &stmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, idempotency_key.c_str(), -1, SQLITE_TRANSIENT);
        found = (sqlite3_step(stmt) == SQLITE_ROW);
        sqlite3_finalize(stmt);
    }
    return found;
}

bool DatabaseService::save_gateway_command(const std::string& id, const std::string& idempotency_key,
                                           const std::string& station_id, const std::string& action,
                                           const std::string& status, const std::string& response_json) {
    std::lock_guard lock(mutex_);
    sqlite3_stmt* stmt = nullptr;
    const char* sql = "INSERT OR IGNORE INTO gateway_commands (id, idempotency_key, station_id, action, status, response_json, created_ms) VALUES (?,?,?,?,?,?,?)";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, idempotency_key.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, station_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 4, action.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 5, status.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 6, response_json.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 7, now_epoch_ms());
    bool ok = sqlite3_step(stmt) == SQLITE_DONE;
    sqlite3_finalize(stmt);
    return ok;
}

bool DatabaseService::upsert_commercial(const CommercialSpotRecord& spot) {
    std::lock_guard lock(mutex_);
    sqlite3_stmt* stmt = nullptr;
    const char* sql = R"SQL(
        INSERT INTO commercial_spots (id, station_id, client_name, campaign_name, title, media_id, priority, plays_scheduled, plays_confirmed, status)
        VALUES (?,?,?,?,?,?,?,?,?,?)
        ON CONFLICT(id) DO UPDATE SET client_name=excluded.client_name, campaign_name=excluded.campaign_name, title=excluded.title, plays_scheduled=excluded.plays_scheduled
    )SQL";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, spot.id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, spot.station_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, spot.client_name.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 4, spot.campaign_name.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 5, spot.title.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 6, spot.media_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 7, spot.priority);
    sqlite3_bind_int(stmt, 8, spot.plays_scheduled);
    sqlite3_bind_int(stmt, 9, spot.plays_confirmed);
    sqlite3_bind_text(stmt, 10, spot.status.c_str(), -1, SQLITE_TRANSIENT);
    bool ok = sqlite3_step(stmt) == SQLITE_DONE;
    sqlite3_finalize(stmt);
    return ok;
}

bool DatabaseService::save_mixer_channel(const std::string& station_id, const std::string& key,
                                         float fader_db, bool muted, bool pfl) {
    std::lock_guard lock(mutex_);
    sqlite3_stmt* stmt = nullptr;
    const char* sql = R"SQL(
        INSERT INTO mixer_channels (station_id, channel_key, fader_db, muted, pfl) VALUES (?,?,?,?,?)
        ON CONFLICT(station_id, channel_key) DO UPDATE SET fader_db=excluded.fader_db, muted=excluded.muted, pfl=excluded.pfl
    )SQL";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, station_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, key.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_double(stmt, 3, fader_db);
    sqlite3_bind_int(stmt, 4, muted ? 1 : 0);
    sqlite3_bind_int(stmt, 5, pfl ? 1 : 0);
    bool ok = sqlite3_step(stmt) == SQLITE_DONE;
    sqlite3_finalize(stmt);
    return ok;
}

std::vector<MixerChannelPersist> DatabaseService::get_mixer_channels(const std::string& station_id) {
    std::lock_guard lock(mutex_);
    std::vector<MixerChannelPersist> out;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "SELECT channel_key, fader_db, muted, pfl FROM mixer_channels WHERE station_id=?", -1, &stmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, station_id.c_str(), -1, SQLITE_TRANSIENT);
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            MixerChannelPersist p;
            p.key = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
            p.fader_db = static_cast<float>(sqlite3_column_double(stmt, 1));
            p.muted = sqlite3_column_int(stmt, 2) != 0;
            p.pfl = sqlite3_column_int(stmt, 3) != 0;
            out.push_back(std::move(p));
        }
        sqlite3_finalize(stmt);
    }
    return out;
}

std::vector<RecordingRecord> DatabaseService::get_recordings(const std::string& station_id) {
    std::lock_guard lock(mutex_);
    std::vector<RecordingRecord> out;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "SELECT id, station_id, file_path, format, duration_ms, size_bytes, status, created_ms FROM recordings WHERE station_id=? ORDER BY created_ms DESC", -1, &stmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, station_id.c_str(), -1, SQLITE_TRANSIENT);
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            RecordingRecord r;
            r.id = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
            r.station_id = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1));
            r.file_path = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 2));
            r.format = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 3));
            r.duration_ms = sqlite3_column_int64(stmt, 4);
            r.size_bytes = sqlite3_column_int64(stmt, 5);
            r.status = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 6));
            r.created_ms = sqlite3_column_int64(stmt, 7);
            out.push_back(std::move(r));
        }
        sqlite3_finalize(stmt);
    }
    return out;
}

bool DatabaseService::create_api_token(const ApiTokenRecord& tok) {
    std::lock_guard lock(mutex_);
    sqlite3_stmt* stmt = nullptr;
    const char* sql = "INSERT INTO api_tokens (id, name, role, token_hash, created_ms, revoked) VALUES (?,?,?,?,?,0)";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, tok.id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, tok.name.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, tok.role.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 4, tok.token_hash.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 5, tok.created_ms);
    bool ok = sqlite3_step(stmt) == SQLITE_DONE;
    sqlite3_finalize(stmt);
    return ok;
}

bool DatabaseService::validate_api_token(const std::string& token_hash, std::string& out_role, std::string& out_name) {
    std::lock_guard lock(mutex_);
    sqlite3_stmt* stmt = nullptr;
    bool valid = false;
    if (sqlite3_prepare_v2(db_, "SELECT role, name FROM api_tokens WHERE token_hash=? AND revoked=0 LIMIT 1", -1, &stmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, token_hash.c_str(), -1, SQLITE_TRANSIENT);
        if (sqlite3_step(stmt) == SQLITE_ROW) {
            out_role = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
            out_name = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1));
            valid = true;
        }
        sqlite3_finalize(stmt);
    }
    return valid;
}

bool DatabaseService::revoke_api_token(const std::string& token_id) {
    std::lock_guard lock(mutex_);
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "UPDATE api_tokens SET revoked=1 WHERE id=?", -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, token_id.c_str(), -1, SQLITE_TRANSIENT);
    bool ok = sqlite3_step(stmt) == SQLITE_DONE;
    sqlite3_finalize(stmt);
    return ok && sqlite3_changes(db_) > 0;
}

std::vector<ApiTokenRecord> DatabaseService::list_api_tokens() {
    std::lock_guard lock(mutex_);
    std::vector<ApiTokenRecord> out;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "SELECT id, name, role, created_ms, revoked FROM api_tokens ORDER BY created_ms DESC", -1, &stmt, nullptr) == SQLITE_OK) {
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            ApiTokenRecord t;
            t.id = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
            t.name = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1));
            t.role = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 2));
            t.created_ms = sqlite3_column_int64(stmt, 3);
            t.revoked = sqlite3_column_int(stmt, 4) != 0;
            out.push_back(std::move(t));
        }
        sqlite3_finalize(stmt);
    }
    return out;
}

} // namespace twincast::db
