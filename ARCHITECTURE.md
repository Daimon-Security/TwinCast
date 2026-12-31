# Arquitectura del Sistema — TwinCast Radio Suite Pro

## 1. Visión general

TwinCast se diseña como una plataforma modular desacoplada en **dos planos**:

1. **Plano de Servicio / Tiempo Real (`twincast-engine`, C++23):**  
   Proceso autónomo que aloja el Audio Engine, Automation Engine, Scheduling Engine, Link Manager, Recording Service, Database Service (SQLite) y Command Gateway (HTTP/REST + WebSocket + Shared Folder Watcher).
2. **Plano de Presentación (Consola de Operación / Clientes):**  
   Interfaz fiel a `uxui.md` y `maquetacion.png`. Se comunica exclusivamente con el Command Gateway mediante REST y WebSocket. Nunca accede directamente a dispositivos de audio ni escribe directo en tablas operativas.

---

## 2. Diagrama de componentes

```mermaid
flowchart TD
    subgraph UI["Plano de Presentación (Consola Local / LAN / WAN)"]
        Console["Consola Principal (Web/Desktop o Qt6/QML)"]
        Remote["Remote Control Center"]
    end

    subgraph GW["Command Gateway & Seguridad"]
        REST["REST API /api/v1"]
        WS["WebSocket Event Bus"]
        SFC["Shared Folder Control (SMB/Local)"]
        Auth["Auth, RBAC, Rate Limit & Auditoría"]
    end

    subgraph Core["Servicios de Dominio (twincast-engine)"]
        Auto["Automation Engine"]
        Sched["Scheduling & Clock Engine"]
        PM["Playlist Maker & Rotación"]
        Links["Link Manager (CUE / SWAP / Failover)"]
        Comm["Commercials & Proof of Play"]
        Rec["Recording Service"]
        Plug["Plugin Manager"]
        DB["Database Service (SQLite / PostgreSQL)"]
    end

    subgraph RT["Motor de Audio Tiempo Real (C++23)"]
        Mixer["Mixer Multicanal (Aire, Decks, Cart, Sat, IP, Mic)"]
        DSP["Crossfade, Gain, Peak/RMS, FFT, Silence Detector"]
        Dec["Decodificadores (mpg123, sndfile, flac, vorbis, opus)"]
        Out["Audio Backend (PulseAudio / ALSA / WASAPI / ASIO / PCM Sink)"]
    end

    Console <-->|HTTP + WS| REST
    Console <-->|Tiempo Real| WS
    Remote <-->|TLS + Token| REST
    SFC --> Auth
    REST --> Auth
    WS --> Auth
    Auth --> Auto
    Auth --> Sched
    Auth --> PM
    Auth --> Links
    Auth --> Comm
    Auth --> Rec
    Auth --> Plug
    Auto --> DB
    Sched --> DB
    PM --> DB
    Comm --> DB
    Auto -->|Lock-free Commands| Mixer
    Links -->|Stream / Input| Mixer
    Mixer --> DSP
    Dec -->|Ring Buffers| Mixer
    DSP --> Out
    DSP -->|Metrics & Events| WS
```

---

## 3. Estructura de directorios propuesta

```text
twincast/
├── Makefile                    # Compilación nativa en Termux/Linux (clang++ C++23)
├── CMakeLists.txt              # Compilación portable (Windows/Linux/macOS)
├── README.md
├── ARCHITECTURE.md
├── DATABASE.md
├── AUDIO_ENGINE.md
├── API_REFERENCE.md
├── ROADMAP.md
├── engine/                     # Servicio principal C++23 (twincast-engine)
│   ├── include/
│   │   ├── twincast/
│   │   │   ├── core/           # Config, Logger, UUID, Time, RingBuffer
│   │   │   ├── audio/          # AudioEngine, Mixer, Deck, Cart, DSP, Backends
│   │   │   ├── db/             # DatabaseService, SQLiteWrapper, Migrations
│   │   │   ├── automation/     # AutomationEngine, PlaylistMaker, ClockScheduler
│   │   │   ├── links/          # LinkManager, SourceMonitor, Failover
│   │   │   ├── commercials/    # AdScheduler, ProofOfPlay
│   │   │   ├── recording/      # RecorderService (WAV/MP3)
│   │   │   ├── gateway/        # CommandGateway, HttpServer, WebSocket, SharedFolder
│   │   │   └── plugins/        # PluginManager, PluginAPI
│   ├── src/                    # Implementaciones separadas por módulo
│   └── main.cpp                # Punto de entrada del daemon
├── ui/                         # Consola Broadcast (fiel a maquetacion.png y uxui.md)
│   ├── index.html
│   ├── styles/                 # Design tokens (#090B10, #141824, #8B5CF6, etc.)
│   └── src/                    # Componentes: TopBar, NowPlaying, Playlist, Cart, Mixer, Links, etc.
├── tests/                      # Pruebas unitarias, integración y estrés C++ / Python
│   ├── unit/
│   ├── integration/
│   └── fixtures/               # Audio de prueba generado (WAV/MP3 reales)
├── data/                       # Base de datos SQLite, media local, grabaciones y logs
└── shared_control/             # Estructura TwinCast/Control/{Commands,Responses,Pending,Failed}
```

---

## 4. Flujos operativos críticos

### 4.1. Flujo de emisión y cambio AUTO / MANUAL
1. En modo **AUTO**, `AutomationEngine` consulta la cola de continuidad (`playlist_items`) y el reloj activo (`clocks`).
2. Precarga el siguiente elemento en el deck inactivo (Deck A / Deck B alternados) antes de finalizar el actual.
3. Al alcanzar el *mix point* o fin de pista, ejecuta crossfade real en el `Mixer`.
4. Al cambiar **AUTO ↔ MANUAL**, el elemento actual **nunca se detiene ni corta**. Se suspende el disparo automático futuro, se registra el cambio en `audit_log` y al volver a AUTO se reconcilia la siguiente posición válida respetando bloques bloqueados (`is_locked = 1`) y pautas comerciales obligatorias.

### 4.2. Flujo de Playlist Maker y Relojes
1. `ClockScheduler` define slots horarios (Música A/B/C, Jingle/ID, Comercial, Cortina) con duración estimada, tolerancia y política de fallback.
2. `PlaylistMaker` evalúa la biblioteca (`media_items`) filtrando por categoría/género, historial real (`play_history`), separación de artista (N canciones / N horas), separación de canción y reglas de horario.
3. Genera un **diagnóstico explícito** por cada elemento seleccionado o descartado (nunca inventa archivos ni apunta a rutas inexistentes).

### 4.3. Flujo CUE / SWAP TO AIR / AUTO FAILOVER
- **CUE:** Enruta la fuente externa seleccionada únicamente al bus de preescucha (`PFL/CUE`). Nunca altera el bus `AIR`.
- **SWAP TO AIR:** Valida que la fuente destino tenga señal activa (nivel > umbral de silencio y conexión saludable). Ejecuta crossfade o corte al bus `AIR`, pasa la fuente anterior a `STANDBY` y registra la transición. Si la fuente destino no tiene señal, bloquea la operación (salvo override explícito autorizado).
- **AUTO FAILOVER:** Si la fuente al aire cae por debajo del umbral de silencio durante `silence_timeout_ms`, conmuta automáticamente a la fuente de respaldo configurada y emite alerta `audio.silence.detected` + `source.on_air`.

### 4.4. Command Gateway y Seguridad
- Toda acción llega como `CommandRequest { id, station_id, action, payload, actor, role, timestamp, idempotency_key }`.
- Pipeline: **Autenticación → Autorización RBAC → Validación de esquema y estado → Idempotencia → Ejecución en dominio → Auditoría → Respuesta**.
- Roles: `admin`, `program_director`, `operator`, `announcer`, `producer`, `technician`, `auditor`.

---

## 5. Estrategia de continuidad y recuperación

- **Persistencia de estado:** Cada cambio de pista, posición de playlist, modo (`AUTO`/`MANUAL`) y fuente activa se persiste en SQLite (WAL mode).
- **Recuperación tras reinicio:** Al arrancar, `twincast-engine` lee el último estado válido de continuidad, verifica la existencia física de los archivos en disco y reanuda o prepara la siguiente posición válida.
- **Watchdog / Supervisión:** Supervisión externa del proceso del motor sin bloquear el hilo de audio.

---

## 6. Riesgos técnicos identificados

| Riesgo | Impacto | Mitigación |
| :--- | :--- | :--- |
| Ausencia de Qt 6 / CMake en el host Termux actual | No se puede compilar UI Qt/QML localmente | Usar consola Web/Desktop desacoplada sobre el mismo Gateway REST+WS y proveer `CMakeLists.txt` para builds Windows/Qt6 |
| Acceso a hardware de audio en contenedor/Termux sin servidor PulseAudio activo | Fallo al abrir dispositivo físico | Backend dual: `PulseAudio`/`ALSA` real + `Null/File PCM Sink` con reloj de tiempo real preciso para pruebas automatizadas y entornos headless |
| Bloqueo del hilo de audio por SQLite o decodificación | Cortes/clicks en emisión | Decodificación en hilos trabajadores + ring buffers lock-free SPSC hacia el callback de audio |
| Corrupción de archivos multimedia en disco | Parada de playlist | Verificación previa de existencia y cabecera al encolar + salto seguro con registro de error |
