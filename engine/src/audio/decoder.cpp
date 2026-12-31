#include "twincast/audio/decoder.hpp"
#include "twincast/core/types.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <mpg123.h>
#include <sndfile.h>

namespace twincast::audio {

namespace {

bool has_mp3_extension(const std::string& path) {
    auto ext = std::filesystem::path(path).extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
    return ext == ".mp3";
}

std::vector<float> resample_linear_stereo(const std::vector<float>& src,
                                          uint32_t src_rate,
                                          uint32_t src_channels,
                                          uint32_t dst_rate) {
    if (src.empty() || src_channels == 0 || src_rate == 0) return {};
    const size_t src_frames = src.size() / src_channels;
    if (src_frames == 0) return {};

    if (src_rate == dst_rate && src_channels == 2) {
        return src;
    }

    const double ratio = static_cast<double>(dst_rate) / static_cast<double>(src_rate);
    const size_t dst_frames = static_cast<size_t>(std::llround(src_frames * ratio));
    std::vector<float> out(dst_frames * 2, 0.0f);

    for (size_t i = 0; i < dst_frames; ++i) {
        const double src_pos = static_cast<double>(i) / ratio;
        const size_t idx0 = std::min(static_cast<size_t>(src_pos), src_frames - 1);
        const size_t idx1 = std::min(idx0 + 1, src_frames - 1);
        const float frac = static_cast<float>(src_pos - static_cast<double>(idx0));

        float l0 = src[idx0 * src_channels];
        float r0 = (src_channels > 1) ? src[idx0 * src_channels + 1] : l0;
        float l1 = src[idx1 * src_channels];
        float r1 = (src_channels > 1) ? src[idx1 * src_channels + 1] : l1;

        out[i * 2] = l0 + (l1 - l0) * frac;
        out[i * 2 + 1] = r0 + (r1 - r0) * frac;
    }
    return out;
}

std::vector<float> compute_waveform_peaks(const std::vector<float>& stereo_pcm, size_t bins) {
    std::vector<float> peaks(bins, 0.0f);
    if (stereo_pcm.empty() || bins == 0) return peaks;

    const size_t total_frames = stereo_pcm.size() / 2;
    if (total_frames == 0) return peaks;

    const double frames_per_bin = static_cast<double>(total_frames) / static_cast<double>(bins);
    float global_max = 0.0001f;

    for (size_t b = 0; b < bins; ++b) {
        const size_t start = static_cast<size_t>(b * frames_per_bin);
        const size_t end = std::min(total_frames, static_cast<size_t>((b + 1) * frames_per_bin));
        float max_val = 0.0f;
        for (size_t f = start; f < end; ++f) {
            float l = std::fabs(stereo_pcm[f * 2]);
            float r = std::fabs(stereo_pcm[f * 2 + 1]);
            max_val = std::max(max_val, std::max(l, r));
        }
        peaks[b] = max_val;
        global_max = std::max(global_max, max_val);
    }

    for (float& p : peaks) {
        p = std::clamp(p / global_max, 0.0f, 1.0f);
    }
    return peaks;
}

DecodedAudioInfo decode_mp3(const std::string& path, size_t waveform_bins, bool probe_only) {
    DecodedAudioInfo info;
    int err = MPG123_OK;
    mpg123_handle* mh = mpg123_new(nullptr, &err);
    if (!mh) {
        info.error = "Failed to allocate mpg123 handle";
        return info;
    }

    mpg123_param(mh, MPG123_ADD_FLAGS, MPG123_FORCE_FLOAT, 0.0);
    if (mpg123_open(mh, path.c_str()) != MPG123_OK) {
        info.error = mpg123_strerror(mh);
        mpg123_delete(mh);
        return info;
    }

    long rate = 0;
    int channels = 0;
    int encoding = 0;
    if (mpg123_getformat(mh, &rate, &channels, &encoding) != MPG123_OK) {
        info.error = mpg123_strerror(mh);
        mpg123_close(mh);
        mpg123_delete(mh);
        return info;
    }

    mpg123_format_none(mh);
    mpg123_format(mh, rate, channels, MPG123_ENC_FLOAT_32);

    info.sample_rate = static_cast<uint32_t>(rate);
    info.channels = static_cast<uint32_t>(channels);

    if (probe_only) {
        mpg123_scan(mh);
        off_t length = mpg123_length(mh);
        if (length > 0 && rate > 0) {
            info.duration_ms = (static_cast<int64_t>(length) * 1000) / rate;
        }
        info.ok = true;
        mpg123_close(mh);
        mpg123_delete(mh);
        return info;
    }

    std::vector<float> raw_pcm;
    const size_t chunk_floats = 8192;
    std::vector<float> buf(chunk_floats);
    size_t done_bytes = 0;

    while (true) {
        int r = mpg123_read(mh, reinterpret_cast<unsigned char*>(buf.data()),
                            chunk_floats * sizeof(float), &done_bytes);
        if (done_bytes > 0) {
            size_t count = done_bytes / sizeof(float);
            raw_pcm.insert(raw_pcm.end(), buf.begin(), buf.begin() + count);
        }
        if (r == MPG123_DONE) break;
        if (r != MPG123_OK && r != MPG123_NEW_FORMAT) {
            info.error = mpg123_strerror(mh);
            mpg123_close(mh);
            mpg123_delete(mh);
            return info;
        }
    }

    mpg123_close(mh);
    mpg123_delete(mh);

    info.pcm_interleaved = resample_linear_stereo(raw_pcm, info.sample_rate, info.channels, kSampleRate);
    info.sample_rate = kSampleRate;
    info.channels = kChannels;
    const size_t frames = info.pcm_interleaved.size() / 2;
    info.duration_ms = static_cast<int64_t>((frames * 1000) / kSampleRate);
    info.waveform_peaks = compute_waveform_peaks(info.pcm_interleaved, waveform_bins);
    info.ok = true;
    return info;
}

DecodedAudioInfo decode_sndfile(const std::string& path, size_t waveform_bins, bool probe_only) {
    DecodedAudioInfo info;
    SF_INFO sfinfo{};
    SNDFILE* sf = sf_open(path.c_str(), SFM_READ, &sfinfo);
    if (!sf) {
        info.error = sf_strerror(nullptr);
        return info;
    }

    if (sfinfo.samplerate <= 0 || sfinfo.channels <= 0) {
        info.error = "Invalid audio file metadata";
        sf_close(sf);
        return info;
    }

    info.sample_rate = static_cast<uint32_t>(sfinfo.samplerate);
    info.channels = static_cast<uint32_t>(sfinfo.channels);
    info.duration_ms = (static_cast<int64_t>(sfinfo.frames) * 1000) / sfinfo.samplerate;

    if (probe_only) {
        info.ok = true;
        sf_close(sf);
        return info;
    }

    std::vector<float> raw_pcm(static_cast<size_t>(sfinfo.frames) * sfinfo.channels);
    sf_count_t read_frames = sf_readf_float(sf, raw_pcm.data(), sfinfo.frames);
    sf_close(sf);

    if (read_frames <= 0) {
        info.error = "Failed to read PCM frames";
        return info;
    }
    raw_pcm.resize(static_cast<size_t>(read_frames) * sfinfo.channels);

    info.pcm_interleaved = resample_linear_stereo(raw_pcm, info.sample_rate, info.channels, kSampleRate);
    info.sample_rate = kSampleRate;
    info.channels = kChannels;
    const size_t frames = info.pcm_interleaved.size() / 2;
    info.duration_ms = static_cast<int64_t>((frames * 1000) / kSampleRate);
    info.waveform_peaks = compute_waveform_peaks(info.pcm_interleaved, waveform_bins);
    info.ok = true;
    return info;
}

} // namespace

bool AudioDecoder::init_global() {
    return mpg123_init() == MPG123_OK;
}

void AudioDecoder::shutdown_global() {
    mpg123_exit();
}

DecodedAudioInfo AudioDecoder::decode_file(const std::string& path, size_t waveform_bins) {
    if (!std::filesystem::exists(path)) {
        DecodedAudioInfo info;
        info.error = "File does not exist: " + path;
        return info;
    }
    if (has_mp3_extension(path)) {
        return decode_mp3(path, waveform_bins, false);
    }
    return decode_sndfile(path, waveform_bins, false);
}

DecodedAudioInfo AudioDecoder::probe_file(const std::string& path) {
    if (!std::filesystem::exists(path)) {
        DecodedAudioInfo info;
        info.error = "File does not exist: " + path;
        return info;
    }
    if (has_mp3_extension(path)) {
        return decode_mp3(path, 0, true);
    }
    return decode_sndfile(path, 0, true);
}

bool AudioDecoder::generate_musical_wav(const std::string& path,
                                        double duration_sec,
                                        double base_freq_hz,
                                        double chord_ratio1,
                                        double chord_ratio2,
                                        float amplitude) {
    const size_t total_frames = static_cast<size_t>(duration_sec * kSampleRate);
    std::vector<float> pcm(total_frames * 2, 0.0f);

    constexpr double two_pi = 6.28318530717958647692;
    for (size_t i = 0; i < total_frames; ++i) {
        const double t = static_cast<double>(i) / static_cast<double>(kSampleRate);
        // Subtle rhythmic pulse + fade-in/fade-out envelope
        double env = 1.0;
        if (t < 0.05) env = t / 0.05;
        if (t > duration_sec - 0.1) env = std::max(0.0, (duration_sec - t) / 0.1);
        const double beat = 0.75 + 0.25 * std::sin(two_pi * 2.0 * t);

        const double s1 = std::sin(two_pi * base_freq_hz * t);
        const double s2 = 0.6 * std::sin(two_pi * (base_freq_hz * chord_ratio1) * t);
        const double s3 = 0.4 * std::sin(two_pi * (base_freq_hz * chord_ratio2) * t);

        const float sample_l = static_cast<float>((s1 + s2 * 0.9 + s3) * 0.5 * amplitude * env * beat);
        const float sample_r = static_cast<float>((s1 + s2 + s3 * 0.9) * 0.5 * amplitude * env * beat);
        pcm[i * 2] = sample_l;
        pcm[i * 2 + 1] = sample_r;
    }

    SF_INFO sfinfo{};
    sfinfo.samplerate = kSampleRate;
    sfinfo.channels = 2;
    sfinfo.format = SF_FORMAT_WAV | SF_FORMAT_PCM_16;

    SNDFILE* sf = sf_open(path.c_str(), SFM_WRITE, &sfinfo);
    if (!sf) return false;
    sf_count_t written = sf_writef_float(sf, pcm.data(), static_cast<sf_count_t>(total_frames));
    sf_close(sf);
    return written == static_cast<sf_count_t>(total_frames);
}

} // namespace twincast::audio
