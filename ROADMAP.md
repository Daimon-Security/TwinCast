# Roadmap de Implementación — TwinCast Radio Suite Pro

Cada fase se considera completada únicamente cuando su código compila sin errores y sus pruebas automatizadas pasan.

## Fase 0 — Auditoría y planificación ✅ (En curso / Entregables base)
- Auditoría de entorno, compiladores y librerías reales.
- Documentación de arquitectura, modelo de datos, motor de audio, API y roadmap.

## Fase 1 — Core y Motor de Audio (C++23)
- Estructura base `Makefile` + `CMakeLists.txt`.
- `RingBuffer` lock-free, `AudioBackend` (PulseAudio + Real-time PCM Sink para pruebas/headless + abstracción WASAPI/ASIO).
- Decodificadores reales (`libsndfile` para WAV/FLAC/OGG, `libmpg123` para MP3).
- `Mixer` multicanal (Aire, Deck A, Deck B, Cart, Sat, IP 1/2, Mic 1/2, Master L/R) con ganancia real, mute, PFL/solo y crossfade.
- Medición real Peak/RMS + espectro `fftw3f` + detección de silencio.
- Pruebas unitarias y de continuidad del motor.

## Fase 2 — Persistencia SQLite, Emisión y Consola Principal
- `DatabaseService` con SQLite3 (WAL mode) y migraciones automáticas.
- `AutomationEngine` (modos `AUTO` / `MANUAL`, cambio seguro sin cortar audio, stop-after-current, recuperación tras reinicio).
- `CommandGateway` (HTTP/REST + WebSocket en C++23 con OpenSSL/sockets POSIX).
- Consola Principal UI fiel a `maquetacion.png` y `uxui.md` conectada 100% por REST/WS.

## Fase 3 — Biblioteca Multimedia y Playlist Maker
- Escáner real de carpetas, extracción de metadatos y duración, detección de duplicados y archivos rotos.
- `PlaylistMaker` con 5 modos (Género, Categoría, Reglas, Reloj, Manual) y diagnóstico de selección/descarte.

## Fase 4 — Clock Scheduler y Programación General
- Relojes editables con slots, tolerancias y duración objetivo.
- Grilla horaria por estación, validación de solapamientos y excepciones.

## Fase 5 — Cartuchera y Mezclador Avanzado
- Múltiples bancos/páginas de cartuchera con reproducción simultánea real, atajos y enrutamiento independiente.
- Controles completos de mezclador y monitorización PFL.

## Fase 6 — Enlaces, Satélite y Fuentes Externas
- Gestión de fuentes, `CUE` aislado, `SWAP TO AIR` validado, `TO AIR`, `STANDBY` y `AUTO FAILOVER` por silencio/pérdida de señal.

## Fase 7 — Comerciales y Grabación
- Clientes, campañas, spots, contratos, pautas y **Proof of Play** verificable.
- Grabación real a disco (WAV via `libsndfile` / MP3 via `lame`) con división automática y logs.

## Fase 8 — Control Remoto, Seguridad y Shared Folder Control
- RBAC completo, tokens con expiración, auditoría y rate limiting.
- Módulo `Shared Folder Control` con idempotencia, escrituras atómicas y prevención de path traversal.

## Fase 9 — Plugins y SDK
- `PluginManager` con manifiestos, permisos y contratos versionados.

## Fase 10 — Multiestación
- Aislamiento operativo por estación (`Twin FM 96.9`, etc.) y administración centralizada.

## Fase 11 — Hardening y Producción
- Pruebas de estrés prolongadas, recuperación ante fallos simulados y optimización.
