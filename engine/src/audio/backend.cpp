#include "twincast/audio/backend.hpp"
#include "twincast/core/types.hpp"

#include <chrono>
#ifdef _WIN32
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#pragma comment(lib, "ole32.lib")
#elif defined(__APPLE__)
#include <AudioToolbox/AudioToolbox.h>
#else
#include <pulse/error.h>
#include <pulse/simple.h>
#endif
#include <vector>

namespace twincast::audio {

namespace {

#ifdef _WIN32
class WasapiBackend final : public IAudioBackend {
public:
    bool start(AudioRenderCallback cb) override {
        cb_ = std::move(cb);
        running_.store(true);
        thread_ = std::thread([this]() { run_loop(); });
        return true;
    }

    void stop() override {
        running_.store(false);
        if (thread_.joinable()) thread_.join();
    }

    AudioDeviceInfo info() const override {
        return {
            "WASAPI",
            "Windows Core Audio Default Endpoint",
            kSampleRate,
            kChannels,
            10.0,
            running_.load()
        };
    }

    uint64_t underruns() const override { return underruns_.load(); }
    ~WasapiBackend() override { stop(); }

private:
    void run_loop() {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        IMMDeviceEnumerator* enumerator = nullptr;
        IMMDevice* device = nullptr;
        IAudioClient* client = nullptr;
        IAudioRenderClient* render = nullptr;

        if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator))) &&
            SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device)) &&
            SUCCEEDED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client)))) {
            WAVEFORMATEX wf{};
            wf.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
            wf.nChannels = kChannels;
            wf.nSamplesPerSec = kSampleRate;
            wf.wBitsPerSample = 32;
            wf.nBlockAlign = (wf.nChannels * wf.wBitsPerSample) / 8;
            wf.nAvgBytesPerSec = wf.nSamplesPerSec * wf.nBlockAlign;

            REFERENCE_TIME dur = 200000; // 20 ms
            const DWORD stream_flags = AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
            if (SUCCEEDED(client->Initialize(AUDCLNT_SHAREMODE_SHARED, stream_flags, dur, 0, &wf, nullptr)) &&
                SUCCEEDED(client->GetService(IID_PPV_ARGS(&render)))) {
                UINT32 buf_frames = 0;
                client->GetBufferSize(&buf_frames);
                client->Start();
                std::vector<float> tmp(buf_frames * kChannels, 0.0f);
                while (running_.load()) {
                    UINT32 padding = 0;
                    client->GetCurrentPadding(&padding);
                    UINT32 avail = buf_frames - padding;
                    if (avail >= kFramesPerBuffer) {
                        BYTE* data = nullptr;
                        if (SUCCEEDED(render->GetBuffer(kFramesPerBuffer, &data))) {
                            cb_(reinterpret_cast<float*>(data), kFramesPerBuffer);
                            render->ReleaseBuffer(kFramesPerBuffer, 0);
                        }
                    } else {
                        std::this_thread::sleep_for(std::chrono::milliseconds(2));
                    }
                }
                client->Stop();
            }
        }
        if (render) render->Release();
        if (client) client->Release();
        if (device) device->Release();
        if (enumerator) enumerator->Release();
        CoUninitialize();
    }

    AudioRenderCallback cb_;
    std::atomic<bool> running_{false};
    std::atomic<uint64_t> underruns_{0};
    std::thread thread_;
};
#elif defined(__APPLE__)
class CoreAudioBackend final : public IAudioBackend {
public:
    bool start(AudioRenderCallback cb) override {
        cb_ = std::move(cb);
        AudioComponentDescription desc{};
        desc.componentType = kAudioUnitType_Output;
        desc.componentSubType = kAudioUnitSubType_DefaultOutput;
        desc.componentManufacturer = kAudioUnitManufacturer_Apple;
        AudioComponent comp = AudioComponentFindNext(nullptr, &desc);
        if (!comp || AudioComponentInstanceNew(comp, &unit_) != noErr) return false;

        AudioStreamBasicDescription fmt{};
        fmt.mSampleRate = kSampleRate;
        fmt.mFormatID = kAudioFormatLinearPCM;
        fmt.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked;
        fmt.mFramesPerPacket = 1;
        fmt.mChannelsPerFrame = kChannels;
        fmt.mBitsPerChannel = 32;
        fmt.mBytesPerFrame = sizeof(float) * kChannels;
        fmt.mBytesPerPacket = fmt.mBytesPerFrame;
        AudioUnitSetProperty(unit_, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0, &fmt, sizeof(fmt));

        AURenderCallbackStruct rcb{};
        rcb.inputProc = &CoreAudioBackend::render_cb;
        rcb.inputProcRefCon = this;
        AudioUnitSetProperty(unit_, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, 0, &rcb, sizeof(rcb));
        if (AudioUnitInitialize(unit_) != noErr || AudioOutputUnitStart(unit_) != noErr) return false;
        running_.store(true);
        return true;
    }

    void stop() override {
        running_.store(false);
        if (unit_) {
            AudioOutputUnitStop(unit_);
            AudioUnitUninitialize(unit_);
            AudioComponentInstanceDispose(unit_);
            unit_ = nullptr;
        }
    }

    AudioDeviceInfo info() const override {
        return {"CoreAudio", "macOS Default Output", kSampleRate, kChannels, 10.0, running_.load()};
    }
    uint64_t underruns() const override { return underruns_.load(); }
    ~CoreAudioBackend() override { stop(); }

private:
    static OSStatus render_cb(void* ref, AudioUnitRenderActionFlags*, const AudioTimeStamp*,
                              UInt32, UInt32 frames, AudioBufferList* data) {
        auto* self = static_cast<CoreAudioBackend*>(ref);
        if (data->mNumberBuffers > 0 && self->cb_) {
            self->cb_(static_cast<float*>(data->mBuffers[0].mData), frames);
        }
        return noErr;
    }

    AudioUnit unit_ = nullptr;
    AudioRenderCallback cb_;
    std::atomic<bool> running_{false};
    std::atomic<uint64_t> underruns_{0};
};
#else
class PulseAudioBackend final : public IAudioBackend {
public:
    bool start(AudioRenderCallback cb) override {
        pa_sample_spec ss{};
        ss.format = PA_SAMPLE_FLOAT32LE;
        ss.rate = kSampleRate;
        ss.channels = kChannels;

        pa_buffer_attr attr{};
        attr.maxlength = static_cast<uint32_t>(-1);
        attr.tlength = kFramesPerBuffer * kChannels * sizeof(float) * 4;
        attr.prebuf = static_cast<uint32_t>(-1);
        attr.minreq = static_cast<uint32_t>(-1);

        int err = 0;
        pa_ = pa_simple_new(nullptr, "TwinCast Radio Suite Pro", PA_STREAM_PLAYBACK,
                            nullptr, "Broadcast Air Bus", &ss, nullptr, &attr, &err);
        if (!pa_) {
            return false;
        }

        cb_ = std::move(cb);
        running_.store(true);
        thread_ = std::thread([this]() { run_loop(); });
        return true;
    }

    void stop() override {
        running_.store(false);
        if (thread_.joinable()) thread_.join();
        if (pa_) {
            pa_simple_drain(pa_, nullptr);
            pa_simple_free(pa_);
            pa_ = nullptr;
        }
    }

    AudioDeviceInfo info() const override {
        return {
            "PulseAudio",
            "Default PulseAudio Sink",
            kSampleRate,
            kChannels,
            (static_cast<double>(kFramesPerBuffer * 2) * 1000.0) / kSampleRate,
            running_.load()
        };
    }

    uint64_t underruns() const override { return underruns_.load(); }

    ~PulseAudioBackend() override { stop(); }

private:
    void run_loop() {
        std::vector<float> buf(kFramesPerBuffer * kChannels, 0.0f);
        int err = 0;
        while (running_.load()) {
            cb_(buf.data(), kFramesPerBuffer);
            if (pa_simple_write(pa_, buf.data(), buf.size() * sizeof(float), &err) < 0) {
                underruns_.fetch_add(1);
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
        }
    }

    pa_simple* pa_ = nullptr;
    AudioRenderCallback cb_;
    std::atomic<bool> running_{false};
    std::atomic<uint64_t> underruns_{0};
    std::thread thread_;
};
#endif

// Real-time wall-clock paced PCM sink (runs everywhere, including headless servers & Termux without PulseAudio).
class RealtimePcmSinkBackend final : public IAudioBackend {
public:
    bool start(AudioRenderCallback cb) override {
        cb_ = std::move(cb);
        running_.store(true);
        thread_ = std::thread([this]() { run_loop(); });
        return true;
    }

    void stop() override {
        running_.store(false);
        if (thread_.joinable()) thread_.join();
    }

    AudioDeviceInfo info() const override {
        return {
            "RealtimePCM",
            "Broadcast Master PCM Bus (Headless/Local)",
            kSampleRate,
            kChannels,
            (static_cast<double>(kFramesPerBuffer) * 1000.0) / kSampleRate,
            running_.load()
        };
    }

    uint64_t underruns() const override { return underruns_.load(); }

    ~RealtimePcmSinkBackend() override { stop(); }

private:
    void run_loop() {
        std::vector<float> buf(kFramesPerBuffer * kChannels, 0.0f);
        const auto frame_period = std::chrono::microseconds(
            (static_cast<int64_t>(kFramesPerBuffer) * 1'000'000LL) / kSampleRate);
        auto next_tick = std::chrono::steady_clock::now();

        while (running_.load()) {
            cb_(buf.data(), kFramesPerBuffer);
            next_tick += frame_period;
            auto now = std::chrono::steady_clock::now();
            if (now > next_tick + frame_period * 4) {
                underruns_.fetch_add(1);
                next_tick = now;
            } else {
                std::this_thread::sleep_until(next_tick);
            }
        }
    }

    AudioRenderCallback cb_;
    std::atomic<bool> running_{false};
    std::atomic<uint64_t> underruns_{0};
    std::thread thread_;
};

} // namespace

std::unique_ptr<IAudioBackend> create_best_audio_backend(bool prefer_pulse) {
#ifdef _WIN32
    if (prefer_pulse) {
        return std::make_unique<WasapiBackend>();
    }
#elif defined(__APPLE__)
    if (prefer_pulse) {
        auto ca = std::make_unique<CoreAudioBackend>();
        return ca;
    }
#else
    if (prefer_pulse) {
        auto pa = std::make_unique<PulseAudioBackend>();
        // Probe if PulseAudio daemon is reachable
        pa_sample_spec ss{PA_SAMPLE_FLOAT32LE, kSampleRate, kChannels};
        int err = 0;
        pa_simple* test = pa_simple_new(nullptr, "TwinCastProbe", PA_STREAM_PLAYBACK,
                                        nullptr, "probe", &ss, nullptr, nullptr, &err);
        if (test) {
            pa_simple_free(test);
            return pa;
        }
    }
#endif
    return std::make_unique<RealtimePcmSinkBackend>();
}

} // namespace twincast::audio
