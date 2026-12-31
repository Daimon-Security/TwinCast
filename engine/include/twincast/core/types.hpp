#pragma once

#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

namespace twincast {

constexpr uint32_t kSampleRate = 44100;
constexpr uint32_t kChannels = 2;
constexpr uint32_t kFramesPerBuffer = 512;
constexpr uint32_t kSpectrumBands = 24;

enum class PlaybackState {
    Stopped,
    Playing,
    Paused,
    FadingOut,
    Error
};

enum class AutomationMode {
    Auto,
    Manual
};

enum class BroadcastState {
    OnAir,
    Auto,
    Manual,
    Standby,
    ExternalSource,
    Emergency,
    NoSignal
};

enum class SourceStatus {
    OnAir,
    Cued,
    Standby,
    Available,
    NoSignal,
    Disconnected
};

inline std::string to_string(PlaybackState s) {
    switch (s) {
        case PlaybackState::Stopped: return "stopped";
        case PlaybackState::Playing: return "playing";
        case PlaybackState::Paused: return "paused";
        case PlaybackState::FadingOut: return "fading_out";
        case PlaybackState::Error: return "error";
    }
    return "stopped";
}

inline std::string to_string(AutomationMode m) {
    return m == AutomationMode::Auto ? "AUTO" : "MANUAL";
}

inline std::string to_string(SourceStatus s) {
    switch (s) {
        case SourceStatus::OnAir: return "on_air";
        case SourceStatus::Cued: return "cued";
        case SourceStatus::Standby: return "standby";
        case SourceStatus::Available: return "available";
        case SourceStatus::NoSignal: return "no_signal";
        case SourceStatus::Disconnected: return "disconnected";
    }
    return "disconnected";
}

inline int64_t now_epoch_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

inline std::string json_escape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out += static_cast<char>(c);
                }
        }
    }
    return out;
}

} // namespace twincast
