# Guía de Instalación y Despliegue — TwinCast Radio Suite Pro

## Requisitos de Hardware
- **Estudio / Emisión 24/7:** CPU x64 o ARM64 (4+ núcleos), 8 GB RAM mínimo, SSD NVMe, interfaz de audio compatible con WASAPI/ASIO (Windows), PulseAudio/ALSA (Linux) o CoreAudio (macOS).
- **Hardware Satelital QPSK (Opcional):** Demodulador DVB-S/S2 con salida IP/UDP o ASI-to-IP.

## Instalación
- **Windows:** Ejecutar `TwinCast-Setup.exe` o descomprimir `TwinCast-Windows-x64.zip`.
- **Linux:** Instalar `TwinCast.deb` (`sudo apt install ./TwinCast.deb`) o ejecutar `TwinCast.AppImage`.
- **macOS:** Abrir `TwinCast-macOS-ARM64.dmg` o `TwinCast-macOS-x64.dmg` y arrastrar a Aplicaciones.

## Secretos de GitHub requeridos para firma de producción
- Windows Authenticode: `WINDOWS_CERT_PFX_BASE64`, `WINDOWS_CERT_PASSWORD`
- macOS Notarization: `MACOS_CERT_P12_BASE64`, `MACOS_CERT_PASSWORD`, `APPLE_ID`, `APPLE_APP_PASSWORD`, `APPLE_TEAM_ID`
