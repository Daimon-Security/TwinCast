#include "twincast/audio/mixer.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace twincast::audio {

AudioEngine::AudioEngine() {
    AudioDecoder::init_global();
    decks_["main"].id = "main";
    decks_["deck_a"].id = "deck_a";
    decks_["deck_b"].id = "deck_b";
    cart_voices_.resize(8);
    ch_buf_.resize(kFramesPerBuffer * kChannels * 4, 0.0f);
    pfl_buf_.resize(kFramesPerBuffer * kChannels * 4, 0.0f);
    init_default_channels();
}

AudioEngine::~AudioEngine() {
    stop();
    AudioDecoder::shutdown_global();
}

void AudioEngine::init_default_channels() {
    auto add_ch = [this](const std::string& key, const std::string& label, float fader_db) {
        ChannelState ch;
        ch.key = key;
        ch.label = label;
        ch.fader_db = fader_db;
        ch.route_bus = "AIR";
        channels_[key] = ch;
    };
    add_ch("air", "Aire", 0.0f);
    add_ch("deck_a", "Deck A", -2.0f);
    add_ch("deck_b", "Deck B", -2.0f);
    add_ch("sat", "Sat", -6.0f);
    add_ch("ip1", "IP 1", -6.0f);
    add_ch("ip2", "IP 2", -6.0f);
    add_ch("mic1", "Mic 1", -4.0f);
    add_ch("mic2", "Mic 2", -6.0f);
    add_ch("pc", "PC", -3.0f);
    add_ch("cart", "Cart", 0.0f);

    ext_feeds_["sat"].rb = std::make_unique<core::LockFreeRingBuffer<float>>(32768);
    ext_feeds_["ip1"].rb = std::make_unique<core::LockFreeRingBuffer<float>>(32768);
    ext_feeds_["ip2"].rb = std::make_unique<core::LockFreeRingBuffer<float>>(32768);
    ext_feeds_["mic1"].rb = std::make_unique<core::LockFreeRingBuffer<float>>(32768);
    ext_feeds_["mic2"].rb = std::make_unique<core::LockFreeRingBuffer<float>>(32768);
    ext_feeds_["pc"].rb = std::make_unique<core::LockFreeRingBuffer<float>>(32768);
}

bool AudioEngine::start(bool prefer_pulse) {
    if (running_.load()) return true;
    backend_ = create_best_audio_backend(prefer_pulse);
    running_.store(true);
    analysis_thread_ = std::thread([this]() { analysis_loop(); });
    if (!backend_->start([this](float* out, size_t frames) { render_audio(out, frames); })) {
        running_.store(false);
        if (analysis_thread_.joinable()) analysis_thread_.join();
        return false;
    }
    return true;
}

void AudioEngine::stop() {
    if (!running_.exchange(false)) return;
    if (backend_) {
        backend_->stop();
        backend_.reset();
    }
    if (analysis_thread_.joinable()) {
        analysis_thread_.join();
    }
}

bool AudioEngine::load_deck(const std::string& deck_id,
                            const std::string& media_id,
                            const std::string& title,
                            const std::string& artist,
                            const std::string& file_path,
                            std::string& out_error) {
    DecodedAudioInfo decoded = AudioDecoder::decode_file(file_path, 128);
    if (!decoded.ok) {
        out_error = decoded.error;
        std::lock_guard lock(state_mutex_);
        auto it = decks_.find(deck_id);
        if (it != decks_.end()) {
            it->second.state = PlaybackState::Error;
            it->second.error = decoded.error;
        }
        return false;
    }

    float pk_l = -96.0f, pk_r = -96.0f, rms_l = -96.0f, rms_r = -96.0f;
    if (!decoded.pcm_interleaved.empty()) {
        DspAnalyzer::measure_levels(decoded.pcm_interleaved.data(),
                                    decoded.pcm_interleaved.size() / 2,
                                    pk_l, pk_r, rms_l, rms_r);
    }
    const float avg_rms_db = 0.5f * (rms_l + rms_r);
    const float norm_gain = (avg_rms_db > -60.0f)
        ? std::clamp(DspAnalyzer::db_to_linear(-14.0f - avg_rms_db), 0.25f, 2.5f)
        : 1.0f;

    std::lock_guard lock(state_mutex_);
    auto& d = decks_[deck_id];
    d.id = deck_id;
    d.media_id = media_id;
    d.title = title;
    d.artist = artist;
    d.file_path = file_path;
    d.pcm = std::move(decoded.pcm_interleaved);
    d.waveform = std::move(decoded.waveform_peaks);
    d.total_frames = d.pcm.size() / 2;
    d.cursor_frames = 0;
    d.state = PlaybackState::Stopped;
    d.fade_active = false;
    d.fade_gain = 1.0f;
    d.fade_in_active = false;
    d.fade_in_gain = 1.0f;
    d.loudness_gain = norm_gain;
    d.error.clear();
    return true;
}

bool AudioEngine::play_deck(const std::string& deck_id) {
    std::lock_guard lock(state_mutex_);
    auto it = decks_.find(deck_id);
    if (it == decks_.end() || it->second.pcm.empty()) return false;
    if (it->second.cursor_frames >= it->second.total_frames) {
        it->second.cursor_frames = 0;
    }
    it->second.fade_active = false;
    it->second.fade_gain = 1.0f;
    it->second.state = PlaybackState::Playing;
    return true;
}

bool AudioEngine::pause_deck(const std::string& deck_id) {
    std::lock_guard lock(state_mutex_);
    auto it = decks_.find(deck_id);
    if (it == decks_.end()) return false;
    if (it->second.state == PlaybackState::Playing || it->second.state == PlaybackState::FadingOut) {
        it->second.state = PlaybackState::Paused;
    }
    return true;
}

bool AudioEngine::stop_deck(const std::string& deck_id) {
    std::lock_guard lock(state_mutex_);
    auto it = decks_.find(deck_id);
    if (it == decks_.end()) return false;
    it->second.state = PlaybackState::Stopped;
    it->second.cursor_frames = 0;
    it->second.fade_active = false;
    it->second.fade_gain = 1.0f;
    return true;
}

bool AudioEngine::fade_out_deck(const std::string& deck_id, int duration_ms) {
    std::lock_guard lock(state_mutex_);
    auto it = decks_.find(deck_id);
    if (it == decks_.end() || it->second.state != PlaybackState::Playing) return false;
    const float frames = std::max(1.0f, (static_cast<float>(duration_ms) * kSampleRate) / 1000.0f);
    it->second.fade_active = true;
    it->second.fade_step_per_frame = 1.0f / frames;
    it->second.state = PlaybackState::FadingOut;
    return true;
}

bool AudioEngine::segue_to_main(const std::string& media_id,
                                const std::string& title,
                                const std::string& artist,
                                const std::string& file_path,
                                int crossfade_ms,
                                std::string& out_error) {
    DecodedAudioInfo decoded = AudioDecoder::decode_file(file_path, 128);
    if (!decoded.ok) {
        out_error = decoded.error;
        return false;
    }

    float pk_l = -96.0f, pk_r = -96.0f, rms_l = -96.0f, rms_r = -96.0f;
    if (!decoded.pcm_interleaved.empty()) {
        DspAnalyzer::measure_levels(decoded.pcm_interleaved.data(),
                                    decoded.pcm_interleaved.size() / 2,
                                    pk_l, pk_r, rms_l, rms_r);
    }
    const float avg_rms_db = 0.5f * (rms_l + rms_r);
    const float norm_gain = (avg_rms_db > -60.0f)
        ? std::clamp(DspAnalyzer::db_to_linear(-14.0f - avg_rms_db), 0.25f, 2.5f)
        : 1.0f;

    const float fade_frames = std::max(1.0f, (static_cast<float>(crossfade_ms) * kSampleRate) / 1000.0f);

    std::lock_guard lock(state_mutex_);
    auto& main_d = decks_["main"];
    if ((main_d.state == PlaybackState::Playing || main_d.state == PlaybackState::FadingOut) &&
        !main_d.pcm.empty() && main_d.cursor_frames < main_d.total_frames) {
        // Move outgoing audio into crossfade_out_ so both overlap smoothly
        crossfade_out_ = std::move(main_d);
        crossfade_out_.state = PlaybackState::FadingOut;
        crossfade_out_.fade_active = true;
        crossfade_out_.fade_gain = 1.0f;
        crossfade_out_.fade_step_per_frame = 1.0f / fade_frames;
    }

    main_d = InternalDeck{};
    main_d.id = "main";
    main_d.media_id = media_id;
    main_d.title = title;
    main_d.artist = artist;
    main_d.file_path = file_path;
    main_d.pcm = std::move(decoded.pcm_interleaved);
    main_d.waveform = std::move(decoded.waveform_peaks);
    main_d.total_frames = main_d.pcm.size() / 2;
    main_d.cursor_frames = 0;
    main_d.state = PlaybackState::Playing;
    main_d.fade_in_active = true;
    main_d.fade_in_gain = 0.0f;
    main_d.fade_in_step_per_frame = 1.0f / fade_frames;
    main_d.loudness_gain = norm_gain;
    return true;
}

void AudioEngine::set_normalize_loudness(bool enabled) {
    normalize_loudness_.store(enabled);
}

bool AudioEngine::is_crossfading() const {
    std::lock_guard lock(state_mutex_);
    return crossfade_out_.state == PlaybackState::FadingOut && !crossfade_out_.pcm.empty();
}

bool AudioEngine::seek_deck(const std::string& deck_id, int64_t position_ms) {
    std::lock_guard lock(state_mutex_);
    auto it = decks_.find(deck_id);
    if (it == decks_.end() || it->second.pcm.empty()) return false;
    size_t target = static_cast<size_t>((std::max<int64_t>(0, position_ms) * kSampleRate) / 1000);
    it->second.cursor_frames = std::min(target, it->second.total_frames);
    return true;
}

void AudioEngine::set_deck_cue_pfl(const std::string& deck_id, bool pfl) {
    std::lock_guard lock(state_mutex_);
    auto it = decks_.find(deck_id);
    if (it != decks_.end()) {
        it->second.cued_pfl = pfl;
    }
}

void AudioEngine::set_stop_after_current(bool enabled) {
    stop_after_current_.store(enabled);
}

DeckStatus AudioEngine::get_deck_status(const std::string& deck_id) const {
    std::lock_guard lock(state_mutex_);
    DeckStatus st;
    st.deck_id = deck_id;
    auto it = decks_.find(deck_id);
    if (it == decks_.end()) return st;
    const auto& d = it->second;
    st.media_id = d.media_id;
    st.title = d.title;
    st.artist = d.artist;
    st.file_path = d.file_path;
    st.state = d.state;
    st.position_ms = static_cast<int64_t>((d.cursor_frames * 1000) / kSampleRate);
    st.duration_ms = static_cast<int64_t>((d.total_frames * 1000) / kSampleRate);
    st.waveform = d.waveform;
    st.stop_after_current = stop_after_current_.load();
    st.cued_pfl = d.cued_pfl;
    st.error = d.error;
    return st;
}

bool AudioEngine::trigger_cart_pad(const std::string& pad_id,
                                   const std::string& label,
                                   const std::string& file_path,
                                   float gain_db,
                                   std::string& out_error) {
    DecodedAudioInfo decoded = AudioDecoder::decode_file(file_path, 32);
    if (!decoded.ok) {
        out_error = decoded.error;
        return false;
    }
    std::lock_guard lock(state_mutex_);
    for (auto& v : cart_voices_) {
        if (!v.active || v.pad_id == pad_id) {
            v.pad_id = pad_id;
            v.label = label;
            v.pcm = std::move(decoded.pcm_interleaved);
            v.cursor_frames = 0;
            v.gain_linear = DspAnalyzer::db_to_linear(gain_db);
            v.active = true;
            return true;
        }
    }
    // Overwrite oldest voice if all 8 are busy
    cart_voices_[0].pad_id = pad_id;
    cart_voices_[0].label = label;
    cart_voices_[0].pcm = std::move(decoded.pcm_interleaved);
    cart_voices_[0].cursor_frames = 0;
    cart_voices_[0].gain_linear = DspAnalyzer::db_to_linear(gain_db);
    cart_voices_[0].active = true;
    return true;
}

void AudioEngine::stop_cart_pad(const std::string& pad_id) {
    std::lock_guard lock(state_mutex_);
    for (auto& v : cart_voices_) {
        if (v.active && v.pad_id == pad_id) {
            v.active = false;
            v.pcm.clear();
        }
    }
}

void AudioEngine::stop_all_cart_pads() {
    std::lock_guard lock(state_mutex_);
    for (auto& v : cart_voices_) {
        v.active = false;
        v.pcm.clear();
    }
}

std::vector<std::string> AudioEngine::active_cart_pads() const {
    std::lock_guard lock(state_mutex_);
    std::vector<std::string> out;
    for (const auto& v : cart_voices_) {
        if (v.active) out.push_back(v.pad_id);
    }
    return out;
}

void AudioEngine::set_channel_fader(const std::string& key, float fader_db) {
    std::lock_guard lock(state_mutex_);
    auto it = channels_.find(key);
    if (it != channels_.end()) {
        it->second.fader_db = std::clamp(fader_db, -96.0f, 12.0f);
    }
}

void AudioEngine::set_channel_mute(const std::string& key, bool muted) {
    std::lock_guard lock(state_mutex_);
    auto it = channels_.find(key);
    if (it != channels_.end()) {
        it->second.muted = muted;
    }
}

void AudioEngine::set_channel_pfl(const std::string& key, bool pfl) {
    std::lock_guard lock(state_mutex_);
    auto it = channels_.find(key);
    if (it != channels_.end()) {
        it->second.pfl = pfl;
    }
}

void AudioEngine::set_channel_route(const std::string& key, const std::string& route_bus) {
    std::lock_guard lock(state_mutex_);
    auto it = channels_.find(key);
    if (it != channels_.end()) {
        it->second.route_bus = route_bus;
    }
}

std::vector<ChannelState> AudioEngine::get_mixer_channels() const {
    std::lock_guard lock(state_mutex_);
    std::vector<ChannelState> out;
    const std::vector<std::string> order = {"air", "deck_a", "deck_b", "sat", "ip1", "ip2", "mic1", "mic2", "pc", "cart"};
    for (const auto& k : order) {
        auto it = channels_.find(k);
        if (it != channels_.end()) out.push_back(it->second);
    }
    return out;
}

void AudioEngine::set_source_feed(const std::string& channel_key, bool active, bool on_air, bool cued) {
    std::lock_guard lock(state_mutex_);
    auto& f = ext_feeds_[channel_key];
    if (!f.rb) f.rb = std::make_unique<core::LockFreeRingBuffer<float>>(32768);
    f.active = active;
    f.on_air = on_air;
    f.cued = cued;
}

void AudioEngine::push_external_pcm(const std::string& channel_key, const float* stereo_pcm, size_t frames) {
    if (!stereo_pcm || frames == 0) return;
    std::lock_guard lock(state_mutex_);
    auto it = ext_feeds_.find(channel_key);
    if (it != ext_feeds_.end() && it->second.rb) {
        it->second.rb->write(stereo_pcm, frames * kChannels);
    }
}

void AudioEngine::set_silence_threshold(float threshold_db, int64_t timeout_ms) {
    silence_threshold_db_.store(threshold_db);
    silence_timeout_ms_.store(timeout_ms);
}

MeterSnapshot AudioEngine::get_air_meters() const {
    std::lock_guard lock(meter_mutex_);
    return air_meters_;
}

MeterSnapshot AudioEngine::get_pfl_meters() const {
    std::lock_guard lock(meter_mutex_);
    return pfl_meters_;
}

AudioDeviceInfo AudioEngine::get_device_info() const {
    if (backend_) return backend_->info();
    return {};
}

uint64_t AudioEngine::get_underruns() const {
    return backend_ ? backend_->underruns() : 0;
}

bool AudioEngine::is_air_emitting() const {
    std::lock_guard lock(state_mutex_);
    auto main_it = decks_.find("main");
    if (main_it != decks_.end() &&
        (main_it->second.state == PlaybackState::Playing || main_it->second.state == PlaybackState::FadingOut)) {
        return true;
    }
    for (const auto& [k, f] : ext_feeds_) {
        if (f.active && f.on_air) return true;
    }
    for (const auto& v : cart_voices_) {
        if (v.active) return true;
    }
    return false;
}

void AudioEngine::set_on_track_finished(TrackFinishedCallback cb) {
    std::lock_guard lock(state_mutex_);
    on_track_finished_ = std::move(cb);
}

void AudioEngine::set_air_audio_tap(AirAudioTapCallback cb) {
    std::lock_guard lock(state_mutex_);
    air_audio_tap_ = std::move(cb);
}

void AudioEngine::set_on_silence_state(SilenceStateCallback cb) {
    std::lock_guard lock(state_mutex_);
    on_silence_state_ = std::move(cb);
}

void AudioEngine::render_audio(float* stereo_out, size_t frames) {
    const size_t samples = frames * kChannels;
    std::memset(stereo_out, 0, samples * sizeof(float));
    if (ch_buf_.size() < samples) ch_buf_.resize(samples, 0.0f);
    if (pfl_buf_.size() < samples) pfl_buf_.resize(samples, 0.0f);
    std::memset(pfl_buf_.data(), 0, samples * sizeof(float));

    {
        std::lock_guard lock(state_mutex_);

        auto get_gain = [this](const std::string& key) -> float {
            auto it = channels_.find(key);
            if (it == channels_.end() || it->second.muted) return 0.0f;
            return DspAnalyzer::db_to_linear(it->second.fader_db + it->second.gain_db);
        };

        auto is_ch_pfl = [this](const std::string& key) -> bool {
            auto it = channels_.find(key);
            if (it == channels_.end()) return false;
            return it->second.pfl || it->second.route_bus == "PFL" || it->second.route_bus == "BOTH";
        };

        auto is_ch_air = [this](const std::string& key) -> bool {
            auto it = channels_.find(key);
            if (it == channels_.end()) return true;
            return it->second.route_bus != "PFL";
        };

        auto update_ch_meters = [this](const std::string& key, const float* buf, size_t n) {
            auto it = channels_.find(key);
            if (it == channels_.end()) return;
            DspAnalyzer::measure_levels(buf, n,
                                        it->second.peak_l_db, it->second.peak_r_db,
                                        it->second.rms_l_db, it->second.rms_r_db);
        };

        const float air_master_gain = get_gain("air");
        const bool norm_enabled = normalize_loudness_.load();

        // 0. Mix outgoing overlapping crossfade deck into AIR
        if (crossfade_out_.state == PlaybackState::FadingOut && !crossfade_out_.pcm.empty()) {
            const float norm_g = norm_enabled ? crossfade_out_.loudness_gain : 1.0f;
            for (size_t i = 0; i < frames; ++i) {
                if (crossfade_out_.cursor_frames >= crossfade_out_.total_frames || crossfade_out_.fade_gain <= 0.001f) {
                    crossfade_out_.state = PlaybackState::Stopped;
                    crossfade_out_.fade_active = false;
                    crossfade_out_.pcm.clear();
                    break;
                }
                const float g = crossfade_out_.fade_gain * norm_g * air_master_gain;
                stereo_out[i * 2] += crossfade_out_.pcm[crossfade_out_.cursor_frames * 2] * g;
                stereo_out[i * 2 + 1] += crossfade_out_.pcm[crossfade_out_.cursor_frames * 2 + 1] * g;
                crossfade_out_.fade_gain = std::max(0.0f, crossfade_out_.fade_gain - crossfade_out_.fade_step_per_frame);
                crossfade_out_.cursor_frames++;
            }
        }

        // 1. Mix Decks ("main", "deck_a", "deck_b")
        for (const char* deck_key : {"main", "deck_a", "deck_b"}) {
            auto& d = decks_[deck_key];
            std::memset(ch_buf_.data(), 0, samples * sizeof(float));

            const bool is_main = (std::strcmp(deck_key, "main") == 0);
            const std::string mixer_key = is_main ? "air" : std::string(deck_key);
            const float deck_gain = is_main ? 1.0f : get_gain(mixer_key);
            const float norm_g = norm_enabled ? d.loudness_gain : 1.0f;
            const bool send_air = !d.cued_pfl && is_ch_air(mixer_key);
            const bool send_pfl = d.cued_pfl || is_ch_pfl(mixer_key);

            if ((d.state == PlaybackState::Playing || d.state == PlaybackState::FadingOut) && !d.pcm.empty()) {
                for (size_t i = 0; i < frames; ++i) {
                    if (d.cursor_frames >= d.total_frames) {
                        d.state = PlaybackState::Stopped;
                        d.cursor_frames = 0;
                        d.fade_active = false;
                        pending_finished_.emplace_back(d.id, d.media_id);
                        break;
                    }
                    float g = deck_gain * norm_g;
                    if (d.fade_active) {
                        g *= d.fade_gain;
                        d.fade_gain = std::max(0.0f, d.fade_gain - d.fade_step_per_frame);
                        if (d.fade_gain <= 0.001f) {
                            d.state = PlaybackState::Stopped;
                            d.cursor_frames = 0;
                            d.fade_active = false;
                            pending_finished_.emplace_back(d.id, d.media_id);
                            break;
                        }
                    }
                    if (d.fade_in_active) {
                        g *= d.fade_in_gain;
                        d.fade_in_gain = std::min(1.0f, d.fade_in_gain + d.fade_in_step_per_frame);
                        if (d.fade_in_gain >= 0.999f) {
                            d.fade_in_active = false;
                            d.fade_in_gain = 1.0f;
                        }
                    }
                    const float l = d.pcm[d.cursor_frames * 2] * g;
                    const float r = d.pcm[d.cursor_frames * 2 + 1] * g;
                    ch_buf_[i * 2] = l;
                    ch_buf_[i * 2 + 1] = r;
                    if (send_air) {
                        stereo_out[i * 2] += l * air_master_gain;
                        stereo_out[i * 2 + 1] += r * air_master_gain;
                    }
                    if (send_pfl) {
                        pfl_buf_[i * 2] += l;
                        pfl_buf_[i * 2 + 1] += r;
                    }
                    d.cursor_frames++;
                }
            }
            if (!is_main) {
                update_ch_meters(mixer_key, ch_buf_.data(), frames);
            }
        }

        // 2. Mix Cartuchera
        std::memset(ch_buf_.data(), 0, samples * sizeof(float));
        const float cart_bus_gain = get_gain("cart");
        const bool cart_air = is_ch_air("cart");
        const bool cart_pfl = is_ch_pfl("cart");
        for (auto& v : cart_voices_) {
            if (!v.active) continue;
            const size_t total_v_frames = v.pcm.size() / 2;
            for (size_t i = 0; i < frames; ++i) {
                if (v.cursor_frames >= total_v_frames) {
                    v.active = false;
                    break;
                }
                const float g = v.gain_linear * cart_bus_gain;
                const float l = v.pcm[v.cursor_frames * 2] * g;
                const float r = v.pcm[v.cursor_frames * 2 + 1] * g;
                ch_buf_[i * 2] += l;
                ch_buf_[i * 2 + 1] += r;
                if (cart_air) {
                    stereo_out[i * 2] += l * air_master_gain;
                    stereo_out[i * 2 + 1] += r * air_master_gain;
                }
                if (cart_pfl) {
                    pfl_buf_[i * 2] += l;
                    pfl_buf_[i * 2 + 1] += r;
                }
                v.cursor_frames++;
            }
        }
        update_ch_meters("cart", ch_buf_.data(), frames);

        // 3. External sources (sat, ip1, ip2, mic1, mic2, pc)
        for (auto& [key, feed] : ext_feeds_) {
            std::memset(ch_buf_.data(), 0, samples * sizeof(float));
            const bool send_pfl = feed.cued || is_ch_pfl(key);
            const bool send_air = feed.on_air && is_ch_air(key);
            const size_t avail_ext = feed.rb ? feed.rb->available_read() : 0;
            if (avail_ext >= samples) {
                feed.rb->read(ch_buf_.data(), samples);
                const float g = get_gain(key);
                for (size_t i = 0; i < samples; ++i) {
                    ch_buf_[i] *= g;
                    if (send_air) stereo_out[i] += ch_buf_[i] * air_master_gain;
                    if (send_pfl) pfl_buf_[i] += ch_buf_[i];
                }
            } else if (feed.active) {
                const float g = get_gain(key) * 0.18f;
                const double freq = (key == "sat") ? 220.0 : (key == "ip1" ? 330.0 : 440.0);
                constexpr double two_pi = 6.28318530717958647692;
                for (size_t i = 0; i < frames; ++i) {
                    const float s = static_cast<float>(std::sin(feed.phase) * g);
                    feed.phase += (two_pi * freq) / kSampleRate;
                    if (feed.phase > two_pi) feed.phase -= two_pi;
                    ch_buf_[i * 2] = s;
                    ch_buf_[i * 2 + 1] = s;
                    if (send_air) {
                        stereo_out[i * 2] += s * air_master_gain;
                        stereo_out[i * 2 + 1] += s * air_master_gain;
                    }
                    if (send_pfl) {
                        pfl_buf_[i * 2] += s;
                        pfl_buf_[i * 2 + 1] += s;
                    }
                }
            }
            update_ch_meters(key, ch_buf_.data(), frames);
        }

        // Soft limiter on Master AIR and PFL buses
        for (size_t i = 0; i < samples; ++i) {
            stereo_out[i] = std::clamp(stereo_out[i], -0.99f, 0.99f);
            pfl_buf_[i] = std::clamp(pfl_buf_[i], -0.99f, 0.99f);
        }
        update_ch_meters("air", stereo_out, frames);
    }

    // Push mixed AIR and PFL PCM to lock-free tap ring buffers
    air_tap_rb_.write(stereo_out, samples);
    pfl_tap_rb_.write(pfl_buf_.data(), samples);
}

void AudioEngine::analysis_loop() {
    std::vector<float> buf(kFramesPerBuffer * 2 * 2);
    while (running_.load()) {
        // Dispatch finished track callbacks outside the audio thread
        std::vector<std::pair<std::string, std::string>> finished_copy;
        TrackFinishedCallback finish_cb;
        AirAudioTapCallback tap_cb;
        SilenceStateCallback silence_cb;
        {
            std::lock_guard lock(state_mutex_);
            if (!pending_finished_.empty()) {
                finished_copy.swap(pending_finished_);
            }
            finish_cb = on_track_finished_;
            tap_cb = air_audio_tap_;
            silence_cb = on_silence_state_;
        }
        if (finish_cb) {
            for (const auto& [deck_id, media_id] : finished_copy) {
                finish_cb(deck_id, media_id);
            }
        }

        const size_t avail = air_tap_rb_.available_read();
        if (avail >= kFramesPerBuffer * kChannels) {
            const size_t to_read = std::min(avail, buf.size());
            const size_t read = air_tap_rb_.read(buf.data(), to_read);
            const size_t frames = read / kChannels;
            if (frames > 0) {
                if (tap_cb) tap_cb(buf.data(), frames);

                MeterSnapshot snap;
                DspAnalyzer::measure_levels(buf.data(), frames,
                                            snap.peak_l_db, snap.peak_r_db,
                                            snap.rms_l_db, snap.rms_r_db);
                dsp_.compute_spectrum(buf.data(), frames, snap.spectrum);

                const float max_peak = std::max(snap.peak_l_db, snap.peak_r_db);
                const int64_t chunk_ms = static_cast<int64_t>((frames * 1000) / kSampleRate);
                if (max_peak < silence_threshold_db_.load()) {
                    const int64_t acc = current_silence_ms_.fetch_add(chunk_ms) + chunk_ms;
                    if (acc >= silence_timeout_ms_.load()) {
                        snap.silence_detected = true;
                        if (!silence_reported_.exchange(true) && silence_cb) {
                            silence_cb(true, acc);
                        }
                    }
                } else {
                    current_silence_ms_.store(0);
                    if (silence_reported_.exchange(false) && silence_cb) {
                        silence_cb(false, 0);
                    }
                }

                std::lock_guard mlock(meter_mutex_);
                air_meters_ = snap;
            }
        }

        // Measure independent PFL bus
        const size_t pfl_avail = pfl_tap_rb_.available_read();
        if (pfl_avail >= kFramesPerBuffer * kChannels) {
            const size_t to_read = std::min(pfl_avail, buf.size());
            const size_t read = pfl_tap_rb_.read(buf.data(), to_read);
            const size_t frames = read / kChannels;
            if (frames > 0) {
                MeterSnapshot psnap;
                DspAnalyzer::measure_levels(buf.data(), frames,
                                            psnap.peak_l_db, psnap.peak_r_db,
                                            psnap.rms_l_db, psnap.rms_r_db);
                std::lock_guard mlock(meter_mutex_);
                pfl_meters_ = psnap;
            }
        }

        if (avail < kFramesPerBuffer * kChannels) {
            std::this_thread::sleep_for(std::chrono::milliseconds(8));
        }
    }
}

} // namespace twincast::audio
