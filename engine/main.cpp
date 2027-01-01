#include "twincast/audio/mixer.hpp"
#include "twincast/automation/automation.hpp"
#include "twincast/db/database.hpp"
#include "twincast/gateway/http_ws_server.hpp"
#include "twincast/recording/recorder.hpp"

#include <atomic>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <thread>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#endif

namespace {
#ifdef _WIN32
struct WinsockGuard {
    WinsockGuard() { WSADATA wsa{}; WSAStartup(MAKEWORD(2, 2), &wsa); }
    ~WinsockGuard() { WSACleanup(); }
};
#endif
std::string resolve_default_data_dir() {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (fs::exists("data", ec) || fs::exists("CMakeLists.txt", ec)) {
        fs::create_directories("data", ec);
        std::ofstream probe("data/.write_probe");
        if (probe.is_open()) {
            probe.close();
            fs::remove("data/.write_probe", ec);
            return "data";
        }
    }
#ifdef _WIN32
    if (const char* appdata = std::getenv("APPDATA"); appdata && *appdata) {
        return (fs::path(appdata) / "TwinCast").string();
    }
#elif defined(__APPLE__)
    if (const char* home = std::getenv("HOME"); home && *home) {
        return (fs::path(home) / "Library" / "Application Support" / "TwinCast").string();
    }
#else
    if (const char* xdg = std::getenv("XDG_DATA_HOME"); xdg && *xdg) {
        return (fs::path(xdg) / "TwinCast").string();
    }
    if (const char* home = std::getenv("HOME"); home && *home) {
        return (fs::path(home) / ".local" / "share" / "TwinCast").string();
    }
#endif
    return "data";
}

std::string resolve_default_ui_dir() {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (fs::exists("ui", ec)) return "ui";
    if (fs::exists("../Resources/ui", ec)) return "../Resources/ui";
    if (fs::exists("/usr/share/twincast/ui", ec)) return "/usr/share/twincast/ui";
    return "ui";
}

std::atomic<bool> g_running{true};
void handle_sig(int) {
    g_running.store(false);
}
} // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
    WinsockGuard wsa_guard;
#endif
    uint16_t port = 8080;
    bool prefer_pulse = true;
    bool demo_seed = false;
    std::string data_dir;
    std::string ui_dir;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--port" && i + 1 < argc) {
            port = static_cast<uint16_t>(std::atoi(argv[++i]));
        } else if (arg == "--data-dir" && i + 1 < argc) {
            data_dir = argv[++i];
        } else if (arg == "--ui-dir" && i + 1 < argc) {
            ui_dir = argv[++i];
        } else if (arg == "--headless") {
            prefer_pulse = false;
        } else if (arg == "--demo-seed") {
            demo_seed = true;
        }
    }
    if (data_dir.empty()) data_dir = resolve_default_data_dir();
    if (ui_dir.empty()) ui_dir = resolve_default_ui_dir();

    std::signal(SIGINT, handle_sig);
    std::signal(SIGTERM, handle_sig);

    twincast::db::DatabaseService db;
    std::string err;
    const std::string db_path = (std::filesystem::path(data_dir) / "twincast.db").string();
    if (!db.open(db_path, err)) {
        std::cerr << "[FATAL] Database error (" << db_path << "): " << err << "\n";
        return 1;
    }
    db.set_config("data_dir", data_dir);
    if (db.get_config("nowplaying_path").empty()) {
        db.set_config("nowplaying_path", (std::filesystem::path(data_dir) / "nowplaying.txt").string());
    }
    if (demo_seed) {
        db.seed_initial_data_if_empty((std::filesystem::path(data_dir) / "media").string());
    }

    twincast::audio::AudioEngine audio;
    if (!audio.start(prefer_pulse)) {
        std::cerr << "[FATAL] AudioEngine failed to start\n";
        return 1;
    }

    twincast::recording::RecorderService recorder;
    twincast::automation::BroadcastController controller(db, audio, recorder);
    controller.start("twin_fm_969");

    twincast::gateway::HttpWsServer server(db, audio, recorder, controller, ui_dir);
    if (!server.start(port)) {
        std::cerr << "[FATAL] Failed to bind HTTP/WS server on port " << port << "\n";
        return 1;
    }

    auto dev = audio.get_device_info();
    std::cout << "==============================================\n";
    std::cout << "  TwinCast Radio Suite Pro v4.3.2 Engine\n";
    std::cout << "  Audio Backend : " << dev.backend_name << " (" << dev.sample_rate << " Hz)\n";
    std::cout << "  Data Dir      : " << data_dir << "\n";
    std::cout << "  Console & API : http://127.0.0.1:" << port << "\n";
    std::cout << "  WebSocket     : ws://127.0.0.1:" << port << "/ws\n";
    std::cout << "==============================================\n";

    while (g_running.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }

    std::cout << "\nShutting down TwinCast Engine gracefully...\n";
    server.stop();
    controller.stop();
    audio.stop();
    db.close();
    return 0;
}
