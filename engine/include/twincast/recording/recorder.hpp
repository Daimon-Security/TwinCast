#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <sndfile.h>
#include <lame/lame.h>
#include <string>

namespace twincast::recording {

struct RecordingStatus {
    bool active = false;
    bool paused = false;
    std::string id;
    std::string file_path;
    std::string format = "wav"; // "wav" | "mp3"
    int64_t duration_ms = 0;
    int64_t bytes_written = 0;
    std::string started_at;
    std::string error;
};

class RecorderService {
public:
    RecorderService() = default;
    ~RecorderService();

    bool start(const std::string& id, const std::string& file_path, const std::string& format, std::string& out_error);
    void pause(bool paused);
    RecordingStatus stop();

    // Called from AudioEngine analysis thread (non-RT) with mixed AIR stereo float32 frames
    void write_frames(const float* stereo_pcm, size_t frames);

    RecordingStatus status() const;

private:
    mutable std::mutex mutex_;
    RecordingStatus status_;
    SNDFILE* sf_ = nullptr;
    lame_t lame_ = nullptr;
    FILE* mp3_file_ = nullptr;
    uint64_t total_frames_ = 0;
};

} // namespace twincast::recording
