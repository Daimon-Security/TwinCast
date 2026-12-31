-- TwinCast Radio Suite Pro — PostgreSQL Centralized Chain Schema
-- Compatible with local SQLite WAL tables for multi-station synchronization.

CREATE TABLE IF NOT EXISTS stations (
    id TEXT PRIMARY KEY,
    name TEXT NOT NULL,
    frequency TEXT NOT NULL,
    network_name TEXT NOT NULL,
    studio_name TEXT NOT NULL,
    timezone TEXT NOT NULL,
    automation_mode TEXT NOT NULL DEFAULT 'AUTO',
    active_source_id TEXT DEFAULT '',
    updated_at TIMESTAMPTZ DEFAULT NOW()
);

CREATE TABLE IF NOT EXISTS media_items (
    id TEXT PRIMARY KEY,
    station_id TEXT NOT NULL REFERENCES stations(id) ON DELETE CASCADE,
    file_path TEXT NOT NULL,
    title TEXT NOT NULL,
    artist TEXT NOT NULL,
    album TEXT DEFAULT '',
    genre TEXT DEFAULT 'Pop Internacional',
    category TEXT DEFAULT 'Música A',
    content_type TEXT NOT NULL DEFAULT 'music',
    duration_ms BIGINT NOT NULL DEFAULT 0,
    bitrate INTEGER DEFAULT 320,
    sample_rate INTEGER DEFAULT 44100,
    channels INTEGER DEFAULT 2,
    file_status TEXT NOT NULL DEFAULT 'ok',
    last_played_ms BIGINT DEFAULT 0
);

CREATE TABLE IF NOT EXISTS play_history (
    id BIGSERIAL PRIMARY KEY,
    station_id TEXT NOT NULL REFERENCES stations(id) ON DELETE CASCADE,
    media_id TEXT NOT NULL,
    title TEXT NOT NULL,
    artist TEXT NOT NULL,
    category TEXT NOT NULL,
    content_type TEXT NOT NULL,
    duration_ms BIGINT NOT NULL,
    trigger_mode TEXT NOT NULL,
    played_at_ms BIGINT NOT NULL
);

CREATE TABLE IF NOT EXISTS commercial_spots (
    id TEXT PRIMARY KEY,
    station_id TEXT NOT NULL REFERENCES stations(id) ON DELETE CASCADE,
    client_name TEXT NOT NULL,
    campaign_name TEXT NOT NULL,
    title TEXT NOT NULL,
    media_id TEXT NOT NULL,
    priority INTEGER DEFAULT 1,
    plays_scheduled INTEGER DEFAULT 10,
    plays_confirmed INTEGER DEFAULT 0,
    status TEXT DEFAULT 'active'
);

CREATE TABLE IF NOT EXISTS audit_log (
    id BIGSERIAL PRIMARY KEY,
    station_id TEXT NOT NULL,
    actor TEXT NOT NULL,
    action TEXT NOT NULL,
    detail TEXT NOT NULL,
    created_ms BIGINT NOT NULL
);
