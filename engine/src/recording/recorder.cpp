#include "twincast/recording/recorder.hpp"
#include "twincast/core/types.hpp"

#include <chrono>
#include <ctime>
#include <filesystem>
#include <vector>

namespace twincast::recording {

namespace {
std::string iso_now() {
    auto now = std::chrono::system_clock::now();
    std::time_t t = std::chrono::system_clock::to_time_t(now);
    std::tm tm_buf{};
#ifdef _WIN32
    localtime_s(&tm_buf, &t);
#else
    localtime_r(&t, &tm_buf);
#endif
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &tm_buf);
    return std::string(buf);
}
} // namespace

RecorderService::~RecorderService() {
    stop();
}

bool RecorderService::start(const std::string& id, const std::string& file_path,
                            const std::string& format, std::string& out_error) {
    std::lock_guard lock(mutex_);
    if (status_.active) {
        out_error = "Recording already in progress";
        return false;
    }

    std::error_code ec;
    auto parent = std::filesystem::path(file_path).parent_path();
    if (!parent.empty()) std::filesystem::create_directories(parent, ec);

    if (format == "mp3") {
        lame_ = lame_init();
        if (!lame_) {
            out_error = "Failed to initialize LAME MP3 encoder";
            return false;
        }
        lame_set_in_samplerate(lame_, kSampleRate);
        lame_set_num_channels(lame_, kChannels);
        lame_set_brate(lame_, 192);
        lame_set_quality(lame_, 2);
        if (lame_init_params(lame_) < 0) {
            lame_close(lame_);
            lame_ = nullptr;
            out_error = "Invalid LAME parameters";
            return false;
        }
        mp3_file_ = std::fopen(file_path.c_str(), "wb");
        if (!mp3_file_) {
            lame_close(lame_);
            lame_ = nullptr;
            out_error = "Cannot open output MP3 file";
            return false;
        }
    } else {
        SF_INFO sfinfo{};
        sfinfo.samplerate = kSampleRate;
        sfinfo.channels = kChannels;
        sfinfo.format = SF_FORMAT_WAV | SF_FORMAT_PCM_16;
        sf_ = sf_open(file_path.c_str(), SFM_WRITE, &sfinfo);
        if (!sf_) {
            out_error = sf_strerror(nullptr);
            return false;
        }
    }

    total_frames_ = 0;
    status_ = RecordingStatus{};
    status_.active = true;
    status_.paused = false;
    status_.id = id;
    status_.file_path = file_path;
    status_.format = (format == "mp3") ? "mp3" : "wav";
    status_.started_at = iso_now();
    return true;
}

void RecorderService::pause(bool paused) {
    std::lock_guard lock(mutex_);
    if (status_.active) {
        status_.paused = paused;
    }
}

RecordingStatus RecorderService::stop() {
    std::lock_guard lock(mutex_);
    if (!status_.active) return status_;

    if (sf_) {
        sf_close(sf_);
        sf_ = nullptr;
    }
    if (lame_ && mp3_file_) {
        unsigned char mp3_buf[8192];
        int flush_bytes = lame_encode_flush(lame_, mp3_buf, sizeof(mp3_buf));
        if (flush_bytes > 0) {
            std::fwrite(mp3_buf, 1, static_cast<size_t>(flush_bytes), mp3_file_);
            status_.bytes_written += flush_bytes;
        }
        std::fclose(mp3_file_);
        mp3_file_ = nullptr;
        lame_close(lame_);
        lame_ = nullptr;
    }

    if (std::filesystem::exists(status_.file_path)) {
        std::error_code ec;
        auto sz = std::filesystem::file_size(status_.file_path, ec);
        if (!ec) status_.bytes_written = static_cast<int64_t>(sz);
    }

    status_.active = false;
    status_.paused = false;
    return status_;
}

void RecorderService::write_frames(const float* stereo_pcm, size_t frames) {
    std::lock_guard lock(mutex_);
    if (!status_.active || status_.paused || !stereo_pcm || frames == 0) return;

    if (sf_) {
        sf_count_t written = sf_writef_float(sf_, stereo_pcm, static_cast<sf_count_t>(frames));
        if (written > 0) {
            total_frames_ += static_cast<uint64_t>(written);
            status_.duration_ms = static_cast<int64_t>((total_frames_ * 1000) / kSampleRate);
            status_.bytes_written += written * kChannels * 2;
        }
    } else if (lame_ && mp3_file_) {
        std::vector<float> left(frames);
        std::vector<float> right(frames);
        for (size_t i = 0; i < frames; ++i) {
            left[i] = stereo_pcm[i * 2];
            right[i] = stereo_pcm[i * 2 + 1];
        }
        std::vector<unsigned char> mp3_buf(frames * 2 + 7200);
        int encoded = lame_encode_buffer_ieee_float(
            lame_, left.data(), right.data(), static_cast<int>(frames),
            mp3_buf.data(), static_cast<int>(mp3_buf.size()));
        if (encoded > 0) {
            std::fwrite(mp3_buf.data(), 1, static_cast<size_t>(encoded), mp3_file_);
            status_.bytes_written += encoded;
        }
        total_frames_ += frames;
        status_.duration_ms = static_cast<int64_t>((total_frames_ * 1000) / kSampleRate);
    }
}

RecordingStatus RecorderService::status() const {
    std::lock_guard lock(mutex_);
    return status_;
}

} // namespace twincast::recording
