# SDK Guide — TwinCast Radio Suite Pro

## 1. Autenticación
Genera un Bearer Token desde la consola (`Configuración -> Tokens API`) o vía `POST /api/v1/auth/tokens` (requiere rol `admin`).

Roles RBAC:
- `admin`: control total, gestión de tokens y configuración.
- `operator`: emisión, playlists, cartuchera, fuentes y grabación.
- `auditor`: solo lectura (`GET`). Cualquier `POST` devuelve `403 Forbidden`.

## 2. Ejemplo de cliente REST (`sdk/examples/rest_client.py`)
```python
import urllib.request, json

TOKEN = "tc_..."
req = urllib.request.Request(
    "http://127.0.0.1:8080/api/v1/status",
    headers={"Authorization": f"Bearer {TOKEN}"}
)
print(json.loads(urllib.request.urlopen(req).read().decode()))
```

## 3. Eventos WebSocket (`/ws`)
Conecta a `ws://127.0.0.1:8080/ws` para recibir frames JSON `{ "event": "...", "data": { ... } }`:
- `engine.telemetry` (~15 Hz: Peak/RMS, espectro FFTW3, posiciones, CPU/RAM/Disco)
- `playback.started`, `playback.finished`, `playback.paused`, `playback.stopped`
- `playlist.updated`, `source.on_air`, `source.cued`, `audio.silence.detected`
- `recording.started`, `recording.stopped`
