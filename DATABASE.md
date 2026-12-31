# Modelo de Datos — TwinCast Radio Suite Pro

Persistencia local en **SQLite 3** (`PRAGMA journal_mode=WAL; PRAGMA foreign_keys=ON;`) para operación autónoma 24/7 sin conexión, con esquema compatible para sincronización con **PostgreSQL** en cadena.

## Entidades principales

1. **`stations`**: `id`, `name`, `frequency`, `network_name`, `studio_name`, `timezone`, `status`, `automation_mode` (`AUTO`|`MANUAL`), `active_source_id`, `updated_at`.
2. **`media_items`**: `id`, `station_id`, `file_path` (UNIQUE por estación), `file_hash`, `title`, `artist`, `album`, `genre`, `category`, `content_type` (`music`|`jingle`|`id`|`commercial`|`cortina`|`effect`|`promo`), `duration_ms`, `bpm`, `bitrate`, `sample_rate`, `channels`, `cue_in_ms`, `cue_out_ms`, `mix_point_ms`, `gain_db`, `file_status` (`ok`|`missing`|`corrupt`), `last_played_at`, `created_at`.
3. **`rotation_rules`**: `id`, `station_id`, `category`, `priority`, `weight`, `artist_separation_tracks`, `artist_separation_minutes`, `title_separation_minutes`, `max_plays_per_day`, `normalize_loudness`, `auto_insert_id`, `include_new_releases`.
4. **`play_history`**: `id`, `station_id`, `media_id`, `title`, `artist`, `category`, `content_type`, `started_at`, `ended_at`, `duration_played_ms`, `deck_id`, `trigger_mode` (`auto`|`manual`|`cart`), `verified_on_air`.
5. **`playlists` & `playlist_items`**:
   - `playlists`: `id`, `station_id`, `name`, `generation_mode`, `target_duration_ms`, `created_at`.
   - `playlist_items`: `id`, `station_id`, `playlist_id`, `position`, `scheduled_time`, `media_id`, `content_type`, `title`, `artist`, `category`, `duration_ms`, `status` (`playing`|`queued`|`prepared`|`skipped`|`error`|`locked`), `source_origin` (`clock`|`manual`|`commercial`|`event`|`remote`), `is_locked`, `error_detail`.
6. **`clocks` & `clock_slots`**:
   - `clocks`: `id`, `station_id`, `name`, `description`, `target_duration_ms`, `created_at`.
   - `clock_slots`: `id`, `clock_id`, `position`, `content_type`, `category`, `estimated_duration_ms`, `tolerance_ms`, `selection_method`, `fallback_action`.
7. **`schedule_blocks`**: `id`, `station_id`, `clock_id`, `name`, `day_of_week` (`0-6` o `*`), `start_time`, `end_time`, `mode` (`AUTO`|`MANUAL`|`LIVE`|`RECORDED`), `host_name`, `is_exception`, `exception_date`.
8. **`cart_pads`**: `id`, `station_id`, `bank_index`, `slot_index`, `label`, `category`, `media_id`, `color_hex`, `shortcut_key`, `gain_db`, `loop_enabled`, `output_bus`.
9. **`audio_sources`**: `id`, `station_id`, `name`, `type` (`satellite`|`ip_srt`|`ip_rtp`|`ip_rtmp`|`line_in`|`remote_mobile`), `endpoint_or_device`, `status` (`on_air`|`cued`|`standby`|`available`|`no_signal`|`disconnected`), `latency_ms`, `bitrate_kbps`, `auto_failover_enabled`, `silence_threshold_db`, `silence_timeout_ms`, `last_connected_at`.
10. **`mixer_channels`**: `id`, `station_id`, `channel_key` (`air`|`deck_a`|`deck_b`|`sat`|`ip1`|`ip2`|`mic1`|`mic2`|`pc`|`cart`), `label`, `fader_db`, `gain_db`, `muted`, `pfl`, `solo`, `route_bus`.
11. **`commercial_clients`, `commercial_campaigns`, `commercial_spots`, `commercial_proof_of_play`**: gestión de anunciantes, vigencia, separación de anunciantes y registro verificable de emisión real.
12. **`recordings`**: `id`, `station_id`, `file_path`, `format` (`wav`|`mp3`), `source_bus`, `started_at`, `ended_at`, `duration_ms`, `size_bytes`, `status` (`recording`|`completed`|`error`).
13. **`users`, `api_tokens`, `audit_log`, `gateway_commands`**: control de acceso RBAC, idempotencia de comandos y trazabilidad completa.
