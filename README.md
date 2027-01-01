<div align="center">
  <img src="assets/icons/twincast.svg" alt="TwinCast Radio Suite Pro" width="110" height="110" />
  <h1>TwinCast Radio Suite Pro</h1>
  <p><strong>Plataforma Profesional Open Source de Automatización Radial y Continuidad Broadcast 24/7</strong></p>

  <p>
    <img src="https://img.shields.io/badge/License-MIT-22C55E?style=for-the-badge" alt="License: MIT" />
    <img src="https://img.shields.io/badge/C%2B%2B-23-8B5CF6?style=for-the-badge&logo=cplusplus" alt="C++23" />
    <img src="https://img.shields.io/badge/Qt-6%20%2F%20QML-22D3EE?style=for-the-badge&logo=qt" alt="Qt 6 / QML" />
    <img src="https://img.shields.io/badge/CMake-3.22%2B-3B82F6?style=for-the-badge&logo=cmake" alt="CMake" />
    <img src="https://img.shields.io/badge/Audio-WASAPI%20%7C%20PulseAudio%20%7C%20CoreAudio-F59E0B?style=for-the-badge" alt="Audio Backends" />
    <img src="https://img.shields.io/badge/Protocols-RTP%20%7C%20Opus%20%7C%20SRT%20%7C%20RTMP-A78BFA?style=for-the-badge" alt="Broadcast Protocols" />
    <img src="https://img.shields.io/badge/Database-SQLite%20WAL%20%7C%20PostgreSQL-0EA5E9?style=for-the-badge" alt="Database" />
  </p>
</div>

---

## Descripción General

**TwinCast Radio Suite Pro** es una suite open source de automatización radial, playout y continuidad broadcast diseñada para operación ininterrumpida 24/7 en emisoras locales, cadenas multiestación y estudios remotos.

El motor de audio (`twincast-engine`) funciona como un servicio autónomo en **C++23** completamente desacoplado de la interfaz gráfica (**Qt 6 / QML** de escritorio y consola web remota vía **REST + WebSocket**). Un cierre de interfaz o caída de red nunca detiene la emisión al aire.

---

## Características Principales

- **Motor de Audio Tiempo Real (C++23):**
  - Decodificación multi-formato (`WAV`, `MP3`, `FLAC`, `OGG`) con extracción real de envolvente *waveform*.
  - **Crossfade real de 2 decks (`SEGUE`)** con mezcla simultánea sin cortes.
  - **Bus PFL / CUE independiente** aislado de la salida `ON AIR`.
  - Medición **Peak / RMS dBFS**, analizador espectral **FFT de 24 bandas (`FFTW3f`)** y detección automática de silencio.
  - Backends nativos: **WASAPI** (Windows), **CoreAudio** (macOS), **PulseAudio** (Linux) y **RealtimePCM** (headless).
- **Automatización & Programación:**
  - Cambio seguro **AUTO ↔ MANUAL** sin cortar el elemento al aire.
  - **Playlist Maker** con 5 modos y **6 reglas activas** (rotación por categoría, ventana anti-repetición, separación de artista, ID automático, nuevos lanzamientos y normalización *loudness*).
  - **Clock Scheduler** con editor de slots y grilla horaria con validación de solapamientos.
- **Cartuchera, Decks Auxiliares & Mezclador:**
  - Cartuchera multi-banco de disparo instantáneo (8 voces polifónicas simultáneas y atajos `F1`–`F12`).
  - Decks auxiliares `A` y `B` con preescucha `CUE` y mezclador de 10 canales con faders persistentes en SQLite.
- **Enlaces, Satélite & Grabación:**
  - `CUE`, `SWAP TO AIR`, `TO AIR`, `STANDBY` y **Auto-Failover** automático ante silencio prolongado.
  - Recepción **RTP + Opus (`libopus`)**, **TCP PCM**, **PulseAudio Capture**, **SRT (`libsrt`)**, **RTMP/Icecast (`FFmpeg`)** e interfaz para hardware satelital **QPSK**.
  - Grabación directa del bus `AIR` a **WAV** y **MP3 (`LAME`)**.
- **Comerciales, Multiestación, Seguridad & Plugins:**
  - Gestión de pautas con **Proof of Play** verificable.
  - Seguridad **RBAC** (`admin`, `operator`, `auditor`) con tokens **SHA-256**, revocación, *Shared Folder Control* con idempotencia y `PluginManager` basado en manifiestos y permisos.

---

## Compilación y Ejecución Rápida

### Con Make (Linux / Termux)
```bash
make all
make test
./build/twincast-engine --port 8080
```

### Con CMake (Windows / Linux / macOS)
```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_DESKTOP_QT=ON -DBUILD_TESTS=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

---

## Documentación Técnica

- [ARCHITECTURE.md](ARCHITECTURE.md) — Arquitectura de componentes y flujos críticos.
- [AUDIO_ENGINE.md](AUDIO_ENGINE.md) — Motor de audio tiempo real, DSP y backends.
- [DATABASE.md](DATABASE.md) — Esquema SQLite WAL y [PostgreSQL](deploy/postgres_schema.sql).
- [API_REFERENCE.md](API_REFERENCE.md) — Endpoints REST `/api/v1/*`, eventos WebSocket y *Shared Folder Control*.
- [SDK_GUIDE.md](SDK_GUIDE.md) & [PLUGIN_DEVELOPMENT.md](PLUGIN_DEVELOPMENT.md) — Desarrollo de integraciones y plugins.
- [docs/INSTALL.md](docs/INSTALL.md) — Instalación, requisitos de hardware y secretos de firma CI/CD.

---

## Donaciones y Apoyo al Proyecto

Si **TwinCast Radio Suite Pro** es útil para tu emisora o proyecto, puedes apoyar su desarrollo continuo:

| Método | Dirección / Enlace |
| :--- | :--- |
| **PayPal** | [paypal.me/xtrematelco](https://paypal.me/xtrematelco) |
| **Bitcoin (BTC)** | `154rkHQWSQd8z7SvggYqH6MoMyZSEM46Xw` |
| **Ethereum (ETH / EVM)** | `0xa6675ae84224b28dbcc7ec1cff65fab497b7a360` |
| **Solana (SOL)** | `BAf6qx9wf9Qsx8rqb2tgfxwLB8SpUPtBN6W9NJstTEeq` |

---

## Licencia

Distribuido bajo la licencia **MIT**. Consulta [LICENSE](LICENSE) para más información.
