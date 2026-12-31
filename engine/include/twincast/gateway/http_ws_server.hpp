#pragma once

#include "twincast/automation/automation.hpp"
#include "twincast/links/stream_receiver.hpp"
#include "twincast/plugins/plugin_manager.hpp"
#include <atomic>
#include <map>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#endif

namespace twincast::gateway {

#ifdef _WIN32
using SocketHandle = SOCKET;
constexpr SocketHandle kInvalidSocket = INVALID_SOCKET;
#else
using SocketHandle = int;
constexpr SocketHandle kInvalidSocket = -1;
#endif

struct SystemMetrics {
    double cpu_percent = 0.0;
    double ram_percent = 0.0;
    double disk_percent = 0.0;
};

class HttpWsServer {
public:
    HttpWsServer(db::DatabaseService& db,
                 audio::AudioEngine& audio,
                 recording::RecorderService& recorder,
                 automation::BroadcastController& controller,
                 std::string ui_root = "ui");
    ~HttpWsServer();

    bool start(uint16_t port = 8080);
    void stop();
    uint16_t port() const { return port_; }
    void set_require_auth(bool req) { require_auth_.store(req); }

    void broadcast_ws_event(const std::string& event_name, const std::string& payload_json);

private:
    void accept_loop();
    void telemetry_loop();
    void handle_client(SocketHandle client_fd);
    std::string route_api(const std::string& method, const std::string& path, const std::string& body,
                          const std::string& actor_role, int& status_code);
    std::string build_telemetry_json();
    SystemMetrics read_system_metrics();

    db::DatabaseService& db_;
    audio::AudioEngine& audio_;
    recording::RecorderService& recorder_;
    automation::BroadcastController& controller_;
    plugins::PluginManager plugins_;
    std::string ui_root_;

    uint16_t port_ = 8080;
    SocketHandle listen_fd_ = kInvalidSocket;
    std::atomic<bool> running_{false};
    std::thread accept_thread_;
    std::thread telemetry_thread_;

    std::mutex ws_mutex_;
    std::vector<SocketHandle> ws_clients_;
    std::atomic<bool> require_auth_{false};
    std::map<std::string, std::unique_ptr<links::StreamReceiver>> receivers_;
    std::mutex recv_mutex_;

    // For real CPU delta calculation from /proc/stat
    uint64_t prev_cpu_total_ = 0;
    uint64_t prev_cpu_idle_ = 0;
};

} // namespace twincast::gateway
