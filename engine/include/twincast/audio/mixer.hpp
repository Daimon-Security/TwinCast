#pragma once

#include "twincast/audio/backend.hpp"
#include "twincast/audio/decoder.hpp"
#include "twincast/audio/dsp.hpp"
#include "twincast/core/ring_buffer.hpp"
#include "twincast/core/types.hpp"

#include <array>
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace twincast::audio {

struct ChannelState {
    std::string key;
    std::string label;
    float fader_db = 0.0f;
    float gain_db = 0.0f;
    bool muted = false;
    bool pfl = false;
    bool solo = false;
    std::string route_bus = "AIR"; // AIR | PFL | BOTH
    float peak_l_db = -96.0f;
    float peak_r_db = -96.0f;
    float rms_l_db = -96.0f;
    float rms_r_db = -96.0f;
};

struct DeckStatus {
    std::string deck_id; // "main", "deck_a", "deck_b"
    std::string media_id;
    std::string title;
    std::string artist;
    std::string file_path;
    PlaybackState state = PlaybackState::Stopped;
    int64_t position_ms = 0;
    int64_t duration_ms = 0;
    std::vector<float> waveform;
    bool stop_after_current = false;
    bool cued_pfl = false;
    std::string error;
};

struct ActiveCartVoice {
    std::string pad_id;
    std::string label;
    std::vector<float> pcm;
    size_t cursor_frames = 0;
    float gain_linear = 1.0f;
    bool active = false;
};

using TrackFinishedCallback = std::function<void(const std::string& deck_id, const std::string& media_id)>;
using AirAudioTapCallback = std::function<void(const float* stereo_pcm, size_t frames)>;
using SilenceStateCallback = std::function<void(bool silent, int64_t silent_duration_ms)>;

class AudioEngine {
public:
    AudioEngine();
    ~AudioEngine();

    bool start(bool prefer_pulse = true);
    void stop();

    // Main deck & Aux decks (deck_a, deck_b)
    bool load_deck(const std::string& deck_id,
                   const std::string& media_id,
                   const std::string& title,
                   const std::string& artist,
                   const std::string& file_path,
                   std::string& out_error);
    bool play_deck(const std::string& deck_id);
    bool pause_deck(const std::string& deck_id);
    bool stop_deck(const std::string& deck_id);
    bool fade_out_deck(const std::string& deck_id, int duration_ms = 1800);
    bool segue_to_main(const std::string& media_id,
                       const std::string& title,
                       const std::string& artist,
                       const std::string& file_path,
                       int crossfade_ms,
                       std::string& out_error);
    void set_normalize_loudness(bool enabled);
    bool is_crossfading() const;
    bool seek_deck(const std::string& deck_id, int64_t position_ms);
    void set_deck_cue_pfl(const std::string& deck_id, bool pfl);
    void set_stop_after_current(bool enabled);
    DeckStatus get_deck_status(const std::string& deck_id) const;

    // Cartuchera (polyphonic instant fire)
    bool trigger_cart_pad(const std::string& pad_id,
                          const std::string& label,
                          const std::string& file_path,
                          float gain_db,
                          std::string& out_error);
    void stop_cart_pad(const std::string& pad_id);
    void stop_all_cart_pads();
    std::vector<std::string> active_cart_pads() const;

    // Mixer channels
    void set_channel_fader(const std::string& key, float fader_db);
    void set_channel_mute(const std::string& key, bool muted);
    void set_channel_pfl(const std::string& key, bool pfl);
    void set_channel_route(const std::string& key, const std::string& route_bus);
    std::vector<ChannelState> get_mixer_channels() const;

    // External source signal injection / live status
    void set_source_feed(const std::string& channel_key, bool active, bool on_air, bool cued);
    void push_external_pcm(const std::string& channel_key, const float* stereo_pcm, size_t frames);
    void set_silence_threshold(float threshold_db, int64_t timeout_ms);

    // Telemetry
    MeterSnapshot get_air_meters() const;
    MeterSnapshot get_pfl_meters() const;
    AudioDeviceInfo get_device_info() const;
    uint64_t get_underruns() const;
    bool is_air_emitting() const;

    void set_on_track_finished(TrackFinishedCallback cb);
    void set_air_audio_tap(AirAudioTapCallback cb);
    void set_on_silence_state(SilenceStateCallback cb);

private:
    struct InternalDeck {
        std::string id;
        std::string media_id;
        std::string title;
        std::string artist;
        std::string file_path;
        std::vector<float> pcm;
        std::vector<float> waveform;
        size_t cursor_frames = 0;
        size_t total_frames = 0;
        PlaybackState state = PlaybackState::Stopped;
        bool cued_pfl = false;
        bool fade_active = false;
        float fade_gain = 1.0f;
        float fade_step_per_frame = 0.0f;
        bool fade_in_active = false;
        float fade_in_gain = 1.0f;
        float fade_in_step_per_frame = 0.0f;
        float loudness_gain = 1.0f;
        std::string error;
    };

    void render_audio(float* stereo_out, size_t frames);
    void analysis_loop();
    void init_default_channels();

    std::unique_ptr<IAudioBackend> backend_;
    mutable std::mutex state_mutex_;

    std::map<std::string, InternalDeck> decks_;
    InternalDeck crossfade_out_;
    std::vector<ActiveCartVoice> cart_voices_;
    std::map<std::string, ChannelState> channels_;
    std::vector<float> ch_buf_;
    std::vector<float> pfl_buf_;

    // External source generator phase & live PCM ring buffer
    struct ExternalFeed {
        bool active = false;
        bool on_air = false;
        bool cued = false;
        double phase = 0.0;
        std::unique_ptr<core::LockFreeRingBuffer<float>> rb;
    };
    std::map<std::string, ExternalFeed> ext_feeds_;

    std::atomic<bool> stop_after_current_{false};
    std::atomic<bool> normalize_loudness_{true};
    std::atomic<bool> running_{false};

    // Ring buffers for FFT, PFL meters & recording tap (written by RT callback, read by analysis thread)
    core::LockFreeRingBuffer<float> air_tap_rb_{65536};
    core::LockFreeRingBuffer<float> pfl_tap_rb_{65536};
    std::thread analysis_thread_;
    DspAnalyzer dsp_;

    mutable std::mutex meter_mutex_;
    MeterSnapshot air_meters_;
    MeterSnapshot pfl_meters_;
    std::atomic<float> silence_threshold_db_{-54.0f};
    std::atomic<int64_t> silence_timeout_ms_{5000};
    std::atomic<int64_t> current_silence_ms_{0};
    std::atomic<bool> silence_reported_{false};

    TrackFinishedCallback on_track_finished_;
    AirAudioTapCallback air_audio_tap_;
    SilenceStateCallback on_silence_state_;
    std::vector<std::pair<std::string, std::string>> pending_finished_;
};

} // namespace twincast::audio
