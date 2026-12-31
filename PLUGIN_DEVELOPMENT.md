# Guía de Desarrollo de Plugins — TwinCast Radio Suite Pro

## 1. Modelo de Seguridad
- Los plugins se declaran mediante un manifiesto `plugins/<id>/plugin.json`.
- El motor **no ejecuta código arbitrario** desde la carpeta de plugins; toda integración externa se comunica mediante contratos versionados (REST `/api/v1/*` + WebSocket `/ws`) bajo permisos explícitos.

## 2. Permisos permitidos (`permissions`)
- `read:status` — Consultar estado de emisión, medidores y estación activa.
- `read:playlist` — Leer cola de continuidad.
- `write:playlist` — Insertar, reordenar o generar playlists.
- `trigger:cart` — Disparar pads de cartuchera.
- `control:playback` — Play, pause, next, segue, cambio de modo.
- `subscribe:events` — Suscripción al bus WebSocket en tiempo real.

Cualquier permiso fuera de esta lista es rechazado automáticamente por `PluginManager`.
