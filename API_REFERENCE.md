# API Reference & Command Gateway — TwinCast Radio Suite Pro

Toda operación local, LAN, WAN o por carpeta compartida pasa por el **Command Gateway**.

## 1. Endpoints REST (`/api/v1`)

### Estado y Estaciones
- `GET /api/v1/health` — Estado del motor, versión, uptime, latencia de audio y métricas de sistema reales (CPU/RAM/Disco).
- `GET /api/v1/stations` — Lista de estaciones y estado actual.
- `GET /api/v1/stations/{id}/status` — Estado detallado (EN AIRE, modo AUTO/MANUAL, fuente activa, grabación, reloj activo).

### Reproducción y Transporte
- `GET /api/v1/stations/{id}/now-playing` — Elemento actual, waveform real, tiempos, próximo elemento.
- `POST /api/v1/stations/{id}/playback/play`
- `POST /api/v1/stations/{id}/playback/pause`
- `POST /api/v1/stations/{id}/playback/stop`
- `POST /api/v1/stations/{id}/playback/next`
- `POST /api/v1/stations/{id}/playback/fade`
- `POST /api/v1/stations/{id}/playback/segue`
- `POST /api/v1/stations/{id}/playback/stop-after-current`
- `POST /api/v1/stations/{id}/playback/seek`
- `POST /api/v1/stations/{id}/automation/mode` — `{ "mode": "AUTO" | "MANUAL" }`

### Playlist y Generador
- `GET /api/v1/stations/{id}/playlist`
- `POST /api/v1/stations/{id}/playlist/insert`
- `POST /api/v1/stations/{id}/playlist/reorder`
- `DELETE /api/v1/stations/{id}/playlist/{item_id}`
- `POST /api/v1/stations/{id}/playlist/{item_id}/lock`
- `POST /api/v1/stations/{id}/playlist/generate` — Ejecuta `PlaylistMaker` con diagnóstico completo.

### Decks Auxiliares, Cartuchera y Mezclador
- `POST /api/v1/stations/{id}/decks/{deck_id}/load|play|pause|stop|cue`
- `GET /api/v1/stations/{id}/cart`
- `POST /api/v1/stations/{id}/cart/{pad_id}/trigger|stop`
- `GET /api/v1/stations/{id}/mixer`
- `POST /api/v1/stations/{id}/mixer/{channel_key}` — `{ "fader_db": ..., "muted": ..., "pfl": ... }`

### Enlaces, Satélite y Fuentes Externas
- `GET /api/v1/stations/{id}/sources`
- `POST /api/v1/stations/{id}/sources/{source_id}/cue`
- `POST /api/v1/stations/{id}/sources/{source_id}/swap-to-air`
- `POST /api/v1/stations/{id}/sources/{source_id}/to-air`
- `POST /api/v1/stations/{id}/sources/{source_id}/standby`
- `POST /api/v1/stations/{id}/sources/failover`

### Relojes, Programación, Biblioteca, Comerciales y Grabación
- `GET|POST /api/v1/stations/{id}/clocks`
- `GET|POST /api/v1/stations/{id}/schedule`
- `GET|POST /api/v1/stations/{id}/media` (incluye escaneo de carpeta local)
- `GET|POST /api/v1/stations/{id}/commercials`
- `POST /api/v1/stations/{id}/recording/start|pause|stop`
- `GET /api/v1/stations/{id}/logs`

---

## 2. Eventos WebSocket (`/ws`)

Eventos publicados en tiempo real desde el motor:
- `engine.telemetry` (Peak/RMS L/R, espectro FFT, posición de reproducción, CPU/RAM)
- `station.status.changed`
- `playback.started` / `playback.finished` / `playback.paused` / `playback.stopped`
- `playlist.updated`
- `clock.started`
- `commercial.started` / `commercial.proof_recorded`
- `source.connected` / `source.disconnected` / `source.on_air` / `source.cued`
- `audio.silence.detected`
- `recording.started` / `recording.stopped`
- `engine.error`

---

## 3. Shared Folder Control

Estructura vigilada por `SharedFolderWatcher`:
`shared_control/TwinCast/Control/{Commands,Responses,Pending,Failed}`  
Cada archivo `.json` en `Commands/` requiere `{ "id", "station_id", "action", "payload", "actor", "timestamp", "idempotency_key" }`. Se valida esquema, se previene path traversal y duplicados, y se escribe respuesta atómica en `Responses/`.
