#include "twincast/audio/mixer.hpp"
#include "twincast/automation/automation.hpp"
#include "twincast/db/database.hpp"
#include "twincast/gateway/http_ws_server.hpp"
#include "twincast/recording/recorder.hpp"

#include <atomic>
#include <csignal>
#include <cstdlib>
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
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--port" && i + 1 < argc) {
            port = static_cast<uint16_t>(std::atoi(argv[++i]));
        } else if (arg == "--headless") {
            prefer_pulse = false;
        } else if (arg == "--demo-seed") {
            demo_seed = true;
        }
    }

    std::signal(SIGINT, handle_sig);
    std::signal(SIGTERM, handle_sig);

    twincast::db::DatabaseService db;
    std::string err;
    if (!db.open("data/twincast.db", err)) {
        std::cerr << "[FATAL] Database error: " << err << "\n";
        return 1;
    }
    if (demo_seed) {
        db.seed_initial_data_if_empty("data/media");
    }

    twincast::audio::AudioEngine audio;
    if (!audio.start(prefer_pulse)) {
        std::cerr << "[FATAL] AudioEngine failed to start\n";
        return 1;
    }

    twincast::recording::RecorderService recorder;
    twincast::automation::BroadcastController controller(db, audio, recorder);
    controller.start("twin_fm_969");

    twincast::gateway::HttpWsServer server(db, audio, recorder, controller, "ui");
    if (!server.start(port)) {
        std::cerr << "[FATAL] Failed to bind HTTP/WS server on port " << port << "\n";
        return 1;
    }

    auto dev = audio.get_device_info();
    std::cout << "==============================================\n";
    std::cout << "  TwinCast Radio Suite Pro v4.2.0 Engine\n";
    std::cout << "  Audio Backend : " << dev.backend_name << " (" << dev.sample_rate << " Hz)\n";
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
