# Motor de Audio Tiempo Real — TwinCast Radio Suite Pro

## 1. Arquitectura de hilos (Real-Time Safe)

El motor C++23 (`twincast::audio`) separa estrictamente el hilo de tiempo real de cualquier operación bloqueante:

- **Hilo de Audio (Callback RT):**
  - Lee muestras `float32` estéreo (44.1 kHz / 48 kHz) desde `LockFreeRingBuffer` por cada canal activo.
  - Aplica ganancia de canal (fader en dB → factor lineal suavizado anti-zipper), mute, PFL/Solo y crossfade.
  - Mezcla hacia dos buses independientes:
    1. **Bus `AIR` (Emisión principal):** alimenta la salida al aire y el grabador.
    2. **Bus `CUE / PFL` (Preescucha):** monitorización aislada sin afectar `AIR`.
  - Calcula **Peak L/R**, **RMS L/R** y detecta silencio continuo en `AIR` y fuentes activas.
  - Copia bloques de muestras a un buffer de análisis para que un hilo secundario ejecute **FFTW3f** (espectro de frecuencias) y alimente el `RecorderService` sin bloquear el callback.
- **Hilos Decodificadores (Worker Pool):**
  - Decodifican archivos locales (`libsndfile` para WAV/FLAC/OGG, `libmpg123` para MP3) y rellenan los ring buffers de Deck Principal, Deck A, Deck B y Cartuchera.
  - Calculan la **waveform real** (envolvente de picos) al cargar una pista.
- **Hilo de Supervisión / Métricas:**
  - Publica telemetría real (Peak/RMS, espectro FFT, posición de reproducción, underruns, latencia, estado de silencio) cada ~50 ms hacia el WebSocket Event Bus.

---

## 2. Backends de audio (`IAudioBackend`)

| Backend | Plataforma | Estado |
| :--- | :--- | :--- |
| `PulseAudioBackend` | Linux / Termux | Implementación real vía `libpulse-simple` |
| `PcmFileSinkBackend` / `RealtimeNullBackend` | Multiplataforma | Reloj de tiempo real preciso + volcado opcional PCM/WAV para pruebas headless y CI |
| `WasapiBackend` / `AsioBackend` | Windows | Interfaz abstracta definida para compilación en Windows |

---

## 3. Reglas de continuidad

- Un fallo de decodificación en un archivo nunca detiene el hilo de mezcla: el deck reporta `error` y `AutomationEngine` avanza al siguiente elemento válido.
- Si `AIR` queda sin señal por encima del umbral configurado durante `silence_timeout_ms`, se dispara `audio.silence.detected` y `LinkManager` puede ejecutar `AUTO FAILOVER`.
