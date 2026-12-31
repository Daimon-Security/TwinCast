#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <thread>

namespace twincast::audio {

using AudioRenderCallback = std::function<void(float* stereo_out, size_t frames)>;

struct AudioDeviceInfo {
    std::string backend_name;
    std::string device_name;
    uint32_t sample_rate = 44100;
    uint32_t channels = 2;
    double latency_ms = 11.6;
    bool active = false;
};

class IAudioBackend {
public:
    virtual ~IAudioBackend() = default;
    virtual bool start(AudioRenderCallback cb) = 0;
    virtual void stop() = 0;
    virtual AudioDeviceInfo info() const = 0;
    virtual uint64_t underruns() const = 0;
};

std::unique_ptr<IAudioBackend> create_best_audio_backend(bool prefer_pulse = true);

} // namespace twincast::audio
