#include "twincast/gateway/http_ws_server.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <sstream>
#ifdef _WIN32
#include <windows.h>
#include <ws2tcpip.h>
#elif defined(__APPLE__)
#include <arpa/inet.h>
#include <mach/mach.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/statvfs.h>
#include <sys/sysctl.h>
#include <unistd.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/statvfs.h>
#include <unistd.h>
#endif

namespace twincast::gateway {

namespace {

std::string json_str_field(const std::string& body, const std::string& key) {
    std::string pat = "\"" + key + "\"";
    size_t pos = 0;
    while ((pos = body.find(pat, pos)) != std::string::npos) {
        size_t p = pos + pat.size();
        while (p < body.size() && std::isspace(static_cast<unsigned char>(body[p]))) ++p;
        if (p >= body.size() || body[p] != ':') {
            pos += pat.size();
            continue;
        }
        ++p;
        while (p < body.size() && std::isspace(static_cast<unsigned char>(body[p]))) ++p;
        if (p >= body.size() || body[p] != '"') return "";
        ++p;
        std::string out;
        while (p < body.size()) {
            char c = body[p++];
            if (c == '"') return out;
            if (c == '\\' && p < body.size()) {
                char esc = body[p++];
                switch (esc) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    default: out.push_back(esc); break;
                }
            } else {
                out.push_back(c);
            }
        }
        return "";
    }
    return "";
}

double json_num_field(const std::string& body, const std::string& key, double def = 0.0) {
    std::string pat = "\"" + key + "\"";
    auto p = body.find(pat);
    if (p == std::string::npos) return def;
    p = body.find(':', p + pat.size());
    if (p == std::string::npos) return def;
    try {
        return std::stod(body.substr(p + 1));
    } catch (...) {
        return def;
    }
}

bool json_bool_field(const std::string& body, const std::string& key, bool def = false) {
    std::string pat = "\"" + key + "\"";
    auto p = body.find(pat);
    if (p == std::string::npos) return def;
    p = body.find(':', p + pat.size());
    if (p == std::string::npos) return def;
    auto sub = body.substr(p + 1, 16);
    if (sub.find("true") != std::string::npos) return true;
    if (sub.find("false") != std::string::npos) return false;
    return def;
}

std::string mime_type(const std::string& path) {
    auto ext = std::filesystem::path(path).extension().string();
    if (ext == ".html") return "text/html; charset=utf-8";
    if (ext == ".css") return "text/css; charset=utf-8";
    if (ext == ".js") return "application/javascript; charset=utf-8";
    if (ext == ".json") return "application/json; charset=utf-8";
    if (ext == ".svg") return "image/svg+xml";
    if (ext == ".png") return "image/png";
    return "application/octet-stream";
}

std::string compute_ws_accept(const std::string& client_key) {
    const std::string magic = client_key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
    unsigned char hash[EVP_MAX_MD_SIZE];
    unsigned int hash_len = 0;
    EVP_Digest(magic.data(), magic.size(), hash, &hash_len, EVP_sha1(), nullptr);
    unsigned char b64[64];
    int b64_len = EVP_EncodeBlock(b64, hash, static_cast<int>(hash_len));
    return std::string(reinterpret_cast<char*>(b64), static_cast<size_t>(b64_len));
}

std::string sha256_hex(const std::string& input) {
    unsigned char hash[EVP_MAX_MD_SIZE];
    unsigned int len = 0;
    EVP_Digest(input.data(), input.size(), hash, &len, EVP_sha256(), nullptr);
    static const char* hex = "0123456789abcdef";
    std::string out;
    out.reserve(len * 2);
    for (unsigned int i = 0; i < len; ++i) {
        out.push_back(hex[(hash[i] >> 4) & 0xF]);
        out.push_back(hex[hash[i] & 0xF]);
    }
    return out;
}

std::string random_token_hex(size_t bytes = 24) {
    std::vector<unsigned char> buf(bytes);
    RAND_bytes(buf.data(), static_cast<int>(bytes));
    static const char* hex = "0123456789abcdef";
    std::string out = "tc_";
    for (unsigned char b : buf) {
        out.push_back(hex[(b >> 4) & 0xF]);
        out.push_back(hex[b & 0xF]);
    }
    return out;
}

#ifdef _WIN32
constexpr int kSendFlags = 0;
constexpr int kShutRdWr = SD_BOTH;
inline void close_socket(twincast::gateway::SocketHandle s) { ::closesocket(s); }
#else
constexpr int kSendFlags = MSG_NOSIGNAL;
constexpr int kShutRdWr = SHUT_RDWR;
inline void close_socket(twincast::gateway::SocketHandle s) { ::close(s); }
#endif

bool send_all(twincast::gateway::SocketHandle fd, const char* data, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        auto n = ::send(fd, data + sent, static_cast<int>(len - sent), kSendFlags);
        if (n <= 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

bool send_ws_frame(twincast::gateway::SocketHandle fd, const std::string& payload) {
    std::vector<unsigned char> frame;
    frame.push_back(0x81); // FIN + Text
    const size_t len = payload.size();
    if (len < 126) {
        frame.push_back(static_cast<unsigned char>(len));
    } else if (len <= 65535) {
        frame.push_back(126);
        frame.push_back(static_cast<unsigned char>((len >> 8) & 0xFF));
        frame.push_back(static_cast<unsigned char>(len & 0xFF));
    } else {
        frame.push_back(127);
        for (int shift = 56; shift >= 0; shift -= 8) {
            frame.push_back(static_cast<unsigned char>((len >> shift) & 0xFF));
        }
    }
    frame.insert(frame.end(), payload.begin(), payload.end());
    return send_all(fd, reinterpret_cast<const char*>(frame.data()), frame.size());
}

} // namespace

HttpWsServer::HttpWsServer(db::DatabaseService& db,
                           audio::AudioEngine& audio,
                           recording::RecorderService& recorder,
                           automation::BroadcastController& controller,
                           std::string ui_root)
    : db_(db), audio_(audio), recorder_(recorder), controller_(controller), ui_root_(std::move(ui_root)) {}

HttpWsServer::~HttpWsServer() {
    stop();
}

bool HttpWsServer::start(uint16_t port) {
    port_ = port;
    plugins_.scan_plugins();
    listen_fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
    if (listen_fd_ == kInvalidSocket) return false;

    int opt = 1;
    setsockopt(listen_fd_, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&opt), sizeof(opt));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = htons(port_);

    if (::bind(listen_fd_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
        close_socket(listen_fd_);
        listen_fd_ = kInvalidSocket;
        return false;
    }

    if (::listen(listen_fd_, 64) < 0) {
        close_socket(listen_fd_);
        listen_fd_ = kInvalidSocket;
        return false;
    }

    running_.store(true);
    controller_.set_event_callback([this](const std::string& name, const std::string& payload) {
        broadcast_ws_event(name, payload);
    });

    accept_thread_ = std::thread([this]() { accept_loop(); });
    telemetry_thread_ = std::thread([this]() { telemetry_loop(); });
    return true;
}

void HttpWsServer::stop() {
    if (!running_.exchange(false)) return;
    if (listen_fd_ != kInvalidSocket) {
        ::shutdown(listen_fd_, kShutRdWr);
        close_socket(listen_fd_);
        listen_fd_ = kInvalidSocket;
    }
    {
        std::lock_guard lock(ws_mutex_);
        for (SocketHandle fd : ws_clients_) {
            ::shutdown(fd, kShutRdWr);
            close_socket(fd);
        }
        ws_clients_.clear();
    }
    if (accept_thread_.joinable()) accept_thread_.join();
    if (telemetry_thread_.joinable()) telemetry_thread_.join();
}

void HttpWsServer::accept_loop() {
    while (running_.load()) {
        sockaddr_in cli{};
        socklen_t clen = sizeof(cli);
        SocketHandle fd = ::accept(listen_fd_, reinterpret_cast<sockaddr*>(&cli), &clen);
        if (fd == kInvalidSocket) {
            if (!running_.load()) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            continue;
        }
        std::thread([this, fd]() { handle_client(fd); }).detach();
    }
}

void HttpWsServer::handle_client(SocketHandle client_fd) {
    char buf[16384];
    auto n = ::recv(client_fd, buf, static_cast<int>(sizeof(buf) - 1), 0);
    if (n <= 0) {
        close_socket(client_fd);
        return;
    }
    buf[n] = '\0';
    std::string req(buf, static_cast<size_t>(n));

    auto hdr_end = req.find("\r\n\r\n");
    if (hdr_end == std::string::npos) {
        close_socket(client_fd);
        return;
    }
    std::string headers = req.substr(0, hdr_end);
    std::string body = req.substr(hdr_end + 4);

    // Check Content-Length for POST/PUT bodies (with 32 MB cap and exception guard)
    size_t content_len = 0;
    auto cl_pos = headers.find("Content-Length:");
    if (cl_pos == std::string::npos) cl_pos = headers.find("content-length:");
    if (cl_pos != std::string::npos) {
        try {
            content_len = static_cast<size_t>(std::stoul(headers.substr(cl_pos + 15)));
        } catch (...) {
            std::string r400 = "HTTP/1.1 400 Bad Request\r\nContent-Length: 11\r\n\r\nBad Request";
            send_all(client_fd, r400.data(), r400.size());
            close_socket(client_fd);
            return;
        }
        constexpr size_t kMaxBodyBytes = 32ULL * 1024ULL * 1024ULL;
        if (content_len > kMaxBodyBytes) {
            std::string r413 = "HTTP/1.1 413 Payload Too Large\r\nContent-Length: 17\r\n\r\nPayload Too Large";
            send_all(client_fd, r413.data(), r413.size());
            close_socket(client_fd);
            return;
        }
    }
    while (body.size() < content_len) {
        auto r = ::recv(client_fd, buf, static_cast<int>(sizeof(buf)), 0);
        if (r <= 0) break;
        body.append(buf, static_cast<size_t>(r));
    }

    std::istringstream iss(headers);
    std::string method, full_path;
    iss >> method >> full_path;
    std::string path = full_path;
    auto qpos = path.find('?');
    if (qpos != std::string::npos) path = path.substr(0, qpos);

    // WebSocket Upgrade
    if (path == "/ws") {
        auto kpos = headers.find("Sec-WebSocket-Key:");
        if (kpos == std::string::npos) kpos = headers.find("sec-websocket-key:");
        if (kpos != std::string::npos) {
            auto line_end = headers.find("\r\n", kpos);
            std::string key = headers.substr(kpos + 18, line_end - (kpos + 18));
            key.erase(0, key.find_first_not_of(" \t"));
            key.erase(key.find_last_not_of(" \t\r\n") + 1);
            std::string accept = compute_ws_accept(key);
            std::string resp =
                "HTTP/1.1 101 Switching Protocols\r\n"
                "Upgrade: websocket\r\n"
                "Connection: Upgrade\r\n"
                "Sec-WebSocket-Accept: " + accept + "\r\n\r\n";
            if (send_all(client_fd, resp.data(), resp.size())) {
                {
                    std::lock_guard lock(ws_mutex_);
                    ws_clients_.push_back(client_fd);
                }
                // Keep socket open until client disconnects
                char tmp[256];
                while (running_.load() && ::recv(client_fd, tmp, static_cast<int>(sizeof(tmp)), 0) > 0) {}
                {
                    std::lock_guard lock(ws_mutex_);
                    ws_clients_.erase(std::remove(ws_clients_.begin(), ws_clients_.end(), client_fd), ws_clients_.end());
                }
            }
        }
        close_socket(client_fd);
        return;
    }

    if (method == "OPTIONS") {
        std::string resp = "HTTP/1.1 204 No Content\r\nAccess-Control-Allow-Origin: *\r\nAccess-Control-Allow-Methods: GET,POST,DELETE,OPTIONS\r\nAccess-Control-Allow-Headers: Content-Type,Authorization\r\n\r\n";
        send_all(client_fd, resp.data(), resp.size());
        close_socket(client_fd);
        return;
    }

    if (path.rfind("/api/", 0) == 0) {
        std::string actor_role = "admin"; // Local console default when require_auth_ is false
        auto auth_pos = headers.find("Authorization: Bearer ");
        if (auth_pos == std::string::npos) auth_pos = headers.find("authorization: Bearer ");
        if (auth_pos != std::string::npos) {
            auto le = headers.find("\r\n", auth_pos);
            std::string tok = headers.substr(auth_pos + 22, le - (auth_pos + 22));
            tok.erase(tok.find_last_not_of(" \t\r\n") + 1);
            std::string tok_name;
            if (!db_.validate_api_token(sha256_hex(tok), actor_role, tok_name)) {
                std::string err401 = "{\"ok\":false,\"error\":\"Invalid\"}";
                std::string r401 = "HTTP/1.1 401 Unauthorized\r\nContent-Type: application/json\r\nContent-Length: " +
                                   std::to_string(err401.size()) + "\r\n\r\n" + err401;
                send_all(client_fd, r401.data(), r401.size());
                close_socket(client_fd);
                return;
            }
        } else if (require_auth_.load() && path != "/api/v1/health") {
            std::string err401 = "{\"ok\":false,\"error\":\"Auth required\"}";
            std::string r401 = "HTTP/1.1 401 Unauthorized\r\nContent-Type: application/json\r\nContent-Length: " +
                               std::to_string(err401.size()) + "\r\n\r\n" + err401;
            send_all(client_fd, r401.data(), r401.size());
            close_socket(client_fd);
            return;
        }
        int code = 200;
        std::string json = route_api(method, full_path, body, actor_role, code);
        std::string status_text = (code == 200) ? "OK" : (code == 400 ? "Bad Request" : (code == 403 ? "Forbidden" : "Not Found"));
        std::string resp = "HTTP/1.1 " + std::to_string(code) + " " + status_text +
                           "\r\nContent-Type: application/json; charset=utf-8\r\n"
                           "Access-Control-Allow-Origin: *\r\n"
                           "Cache-Control: no-store\r\n"
                           "Content-Length: " + std::to_string(json.size()) + "\r\n\r\n" + json;
        send_all(client_fd, resp.data(), resp.size());
        close_socket(client_fd);
        return;
    }

    // Static UI serving
    if (path == "/") path = "/index.html";
    if (path.find("..") != std::string::npos) {
        std::string r403 = "HTTP/1.1 403 Forbidden\r\nContent-Length: 9\r\n\r\nForbidden";
        send_all(client_fd, r403.data(), r403.size());
        close_socket(client_fd);
        return;
    }

    std::filesystem::path file_path = std::filesystem::path(ui_root_) / path.substr(1);
    if (!std::filesystem::exists(file_path) || !std::filesystem::is_regular_file(file_path)) {
        std::string r404 = "HTTP/1.1 404 Not Found\r\nContent-Length: 9\r\n\r\nNot Found";
        send_all(client_fd, r404.data(), r404.size());
        close_socket(client_fd);
        return;
    }

    std::ifstream ifs(file_path, std::ios::binary);
    std::string content((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    std::string hdr = "HTTP/1.1 200 OK\r\nContent-Type: " + mime_type(file_path.string()) +
                      "\r\nContent-Length: " + std::to_string(content.size()) + "\r\n\r\n";
    send_all(client_fd, hdr.data(), hdr.size());
    send_all(client_fd, content.data(), content.size());
    close_socket(client_fd);
}

void HttpWsServer::broadcast_ws_event(const std::string& event_name, const std::string& payload_json) {
    std::string msg = "{\"event\":\"" + json_escape(event_name) + "\",\"data\":" + payload_json + "}";
    std::lock_guard lock(ws_mutex_);
    for (auto it = ws_clients_.begin(); it != ws_clients_.end();) {
        if (!send_ws_frame(*it, msg)) {
            close_socket(*it);
            it = ws_clients_.erase(it);
        } else {
            ++it;
        }
    }
}

SystemMetrics HttpWsServer::read_system_metrics() {
    SystemMetrics m;
#ifdef _WIN32
    auto ft_to_u64 = [](const FILETIME& ft) -> uint64_t {
        return (static_cast<uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
    };
    FILETIME idle_ft{}, kernel_ft{}, user_ft{};
    if (GetSystemTimes(&idle_ft, &kernel_ft, &user_ft)) {
        uint64_t idle_all = ft_to_u64(idle_ft);
        uint64_t total = ft_to_u64(kernel_ft) + ft_to_u64(user_ft);
        if (prev_cpu_total_ > 0 && total > prev_cpu_total_) {
            uint64_t dt = total - prev_cpu_total_;
            uint64_t di = idle_all - prev_cpu_idle_;
            m.cpu_percent = 100.0 * static_cast<double>(dt - di) / static_cast<double>(dt);
        }
        prev_cpu_total_ = total;
        prev_cpu_idle_ = idle_all;
    }

    MEMORYSTATUSEX mem_st{};
    mem_st.dwLength = sizeof(mem_st);
    if (GlobalMemoryStatusEx(&mem_st)) {
        m.ram_percent = static_cast<double>(mem_st.dwMemoryLoad);
    }

    std::error_code ec;
    auto si = std::filesystem::space(".", ec);
    if (!ec && si.capacity > 0) {
        m.disk_percent = 100.0 * static_cast<double>(si.capacity - si.available) / static_cast<double>(si.capacity);
    }
#elif defined(__APPLE__)
    host_cpu_load_info_data_t cpuinfo{};
    mach_msg_type_number_t count = HOST_CPU_LOAD_INFO_COUNT;
    if (host_statistics(mach_host_self(), HOST_CPU_LOAD_INFO, reinterpret_cast<host_info_t>(&cpuinfo), &count) == KERN_SUCCESS) {
        uint64_t total = static_cast<uint64_t>(cpuinfo.cpu_ticks[CPU_STATE_USER]) +
                         cpuinfo.cpu_ticks[CPU_STATE_SYSTEM] +
                         cpuinfo.cpu_ticks[CPU_STATE_IDLE] +
                         cpuinfo.cpu_ticks[CPU_STATE_NICE];
        uint64_t idle_all = static_cast<uint64_t>(cpuinfo.cpu_ticks[CPU_STATE_IDLE]);
        if (prev_cpu_total_ > 0 && total > prev_cpu_total_) {
            uint64_t dt = total - prev_cpu_total_;
            uint64_t di = idle_all - prev_cpu_idle_;
            m.cpu_percent = 100.0 * static_cast<double>(dt - di) / static_cast<double>(dt);
        }
        prev_cpu_total_ = total;
        prev_cpu_idle_ = idle_all;
    }
    int64_t mem_total = 0;
    size_t len = sizeof(mem_total);
    sysctlbyname("hw.memsize", &mem_total, &len, nullptr, 0);
    vm_statistics64_data_t vmstat{};
    mach_msg_type_number_t vcount = HOST_VM_INFO64_COUNT;
    if (mem_total > 0 && host_statistics64(mach_host_self(), HOST_VM_INFO64, reinterpret_cast<host_info64_t>(&vmstat), &vcount) == KERN_SUCCESS) {
        uint64_t page_size = 4096;
        uint64_t used = (static_cast<uint64_t>(vmstat.active_count) + vmstat.wire_count) * page_size;
        m.ram_percent = std::min(100.0, 100.0 * static_cast<double>(used) / static_cast<double>(mem_total));
    }
    struct statvfs vfs{};
    if (statvfs(".", &vfs) == 0 && vfs.f_blocks > 0) {
        uint64_t used = vfs.f_blocks - vfs.f_bfree;
        m.disk_percent = 100.0 * static_cast<double>(used) / static_cast<double>(vfs.f_blocks);
    }
#else
    // CPU from /proc/stat
    std::ifstream proc_stat("/proc/stat");
    std::string cpu_lbl;
    uint64_t user = 0, nice = 0, sys = 0, idle = 0, iowait = 0, irq = 0, softirq = 0;
    if (proc_stat >> cpu_lbl >> user >> nice >> sys >> idle >> iowait >> irq >> softirq) {
        uint64_t total = user + nice + sys + idle + iowait + irq + softirq;
        uint64_t idle_all = idle + iowait;
        if (prev_cpu_total_ > 0 && total > prev_cpu_total_) {
            uint64_t dt = total - prev_cpu_total_;
            uint64_t di = idle_all - prev_cpu_idle_;
            m.cpu_percent = 100.0 * static_cast<double>(dt - di) / static_cast<double>(dt);
        }
        prev_cpu_total_ = total;
        prev_cpu_idle_ = idle_all;
    }

    // RAM from /proc/meminfo
    std::ifstream meminfo("/proc/meminfo");
    std::string key;
    uint64_t val = 0;
    std::string unit;
    uint64_t mem_total = 0, mem_avail = 0;
    while (meminfo >> key >> val >> unit) {
        if (key == "MemTotal:") mem_total = val;
        else if (key == "MemAvailable:") mem_avail = val;
    }
    if (mem_total > 0) {
        m.ram_percent = 100.0 * static_cast<double>(mem_total - mem_avail) / static_cast<double>(mem_total);
    }

    // Disk from statvfs
    struct statvfs vfs{};
    if (statvfs(".", &vfs) == 0 && vfs.f_blocks > 0) {
        uint64_t used = vfs.f_blocks - vfs.f_bfree;
        m.disk_percent = 100.0 * static_cast<double>(used) / static_cast<double>(vfs.f_blocks);
    }
#endif
    return m;
}

std::string HttpWsServer::build_telemetry_json() {
    auto meters = audio_.get_air_meters();
    auto main_deck = audio_.get_deck_status("main");
    auto deck_a = audio_.get_deck_status("deck_a");
    auto deck_b = audio_.get_deck_status("deck_b");
    auto dev = audio_.get_device_info();
    auto channels = audio_.get_mixer_channels();
    auto active_pads = audio_.active_cart_pads();
    auto rec = recorder_.status();
    auto sys = read_system_metrics();
    auto st = controller_.get_active_station();

    std::ostringstream os;
    os << "{";
    os << "\"station_id\":\"" << json_escape(st.id) << "\",";
    os << "\"station_name\":\"" << json_escape(st.name) << "\",";
    os << "\"automation_mode\":\"" << json_escape(st.automation_mode) << "\",";
    os << "\"on_air\":" << (audio_.is_air_emitting() ? "true" : "false") << ",";
    os << "\"audio_backend\":\"" << json_escape(dev.backend_name) << "\",";
    os << "\"sample_rate\":" << dev.sample_rate << ",";
    os << "\"latency_ms\":" << dev.latency_ms << ",";
    os << "\"underruns\":" << audio_.get_underruns() << ",";
    os << "\"cpu\":" << static_cast<int>(sys.cpu_percent) << ",";
    os << "\"ram\":" << static_cast<int>(sys.ram_percent) << ",";
    os << "\"disk\":" << static_cast<int>(sys.disk_percent) << ",";

    os << "\"meters\":{";
    os << "\"peak_l_db\":" << meters.peak_l_db << ",\"peak_r_db\":" << meters.peak_r_db << ",";
    os << "\"rms_l_db\":" << meters.rms_l_db << ",\"rms_r_db\":" << meters.rms_r_db << ",";
    os << "\"silence\":" << (meters.silence_detected ? "true" : "false") << ",\"spectrum\":[";
    for (size_t i = 0; i < meters.spectrum.size(); ++i) {
        if (i > 0) os << ",";
        os << meters.spectrum[i];
    }
    os << "]},";

    auto write_deck = [&](const char* name, const audio::DeckStatus& d) {
        os << "\"" << name << "\":{";
        os << "\"media_id\":\"" << json_escape(d.media_id) << "\",";
        os << "\"title\":\"" << json_escape(d.title) << "\",";
        os << "\"artist\":\"" << json_escape(d.artist) << "\",";
        os << "\"state\":\"" << to_string(d.state) << "\",";
        os << "\"position_ms\":" << d.position_ms << ",\"duration_ms\":" << d.duration_ms << ",";
        os << "\"stop_after_current\":" << (d.stop_after_current ? "true" : "false") << ",";
        os << "\"cued_pfl\":" << (d.cued_pfl ? "true" : "false");
        if (std::string(name) == "main") {
            os << ",\"waveform\":[";
            for (size_t i = 0; i < d.waveform.size(); ++i) {
                if (i > 0) os << ",";
                os << d.waveform[i];
            }
            os << "]";
        }
        os << "}";
    };
    write_deck("main", main_deck); os << ",";
    write_deck("deck_a", deck_a); os << ",";
    write_deck("deck_b", deck_b); os << ",";

    os << "\"active_pads\":[";
    for (size_t i = 0; i < active_pads.size(); ++i) {
        if (i > 0) os << ",";
        os << "\"" << json_escape(active_pads[i]) << "\"";
    }
    os << "],";

    os << "\"mixer\":[";
    for (size_t i = 0; i < channels.size(); ++i) {
        if (i > 0) os << ",";
        const auto& c = channels[i];
        os << "{\"key\":\"" << c.key << "\",\"label\":\"" << json_escape(c.label)
           << "\",\"fader_db\":" << c.fader_db << ",\"muted\":" << (c.muted ? "true" : "false")
           << ",\"pfl\":" << (c.pfl ? "true" : "false") << ",\"peak_l_db\":" << c.peak_l_db << "}";
    }
    os << "],";

    os << "\"recording\":{\"active\":" << (rec.active ? "true" : "false")
       << ",\"paused\":" << (rec.paused ? "true" : "false")
       << ",\"duration_ms\":" << rec.duration_ms
       << ",\"bytes\":" << rec.bytes_written << "}";

    os << "}";
    return os.str();
}

void HttpWsServer::telemetry_loop() {
    while (running_.load()) {
        std::string payload = build_telemetry_json();
        broadcast_ws_event("engine.telemetry", payload);
        std::this_thread::sleep_for(std::chrono::milliseconds(66)); // ~15 Hz real-time telemetry
    }
}

std::string HttpWsServer::route_api(const std::string& method, const std::string& full_path, const std::string& body,
                                    const std::string& actor_role, int& status_code) {
    status_code = 200;
    std::string path = full_path;
    auto qpos = path.find('?');
    if (qpos != std::string::npos) path = path.substr(0, qpos);

    if (method == "POST" && actor_role == "auditor") {
        status_code = 403;
        return "{\"ok\":false,\"error\":\"RBAC: auditor role is read-only\"}";
    }

    const std::string st_id = controller_.active_station_id();

    if (method == "GET" && path == "/api/v1/health") {
        auto dev = audio_.get_device_info();
        return "{\"ok\":true,\"version\":\"4.2.0 Pro\",\"audio_backend\":\"" + json_escape(dev.backend_name) + "\",\"sample_rate\":" + std::to_string(dev.sample_rate) + "}";
    }
    if (method == "GET" && path == "/api/v1/stations") {
        auto list = db_.get_stations();
        std::ostringstream os;
        os << "[";
        for (size_t i = 0; i < list.size(); ++i) {
            if (i > 0) os << ",";
            os << "{\"id\":\"" << json_escape(list[i].id) << "\",\"name\":\"" << json_escape(list[i].name)
               << "\",\"network_name\":\"" << json_escape(list[i].network_name)
               << "\",\"studio_name\":\"" << json_escape(list[i].studio_name)
               << "\",\"timezone\":\"" << json_escape(list[i].timezone)
               << "\",\"automation_mode\":\"" << json_escape(list[i].automation_mode)
               << "\",\"active\":" << (list[i].id == st_id ? "true" : "false") << "}";
        }
        os << "]";
        return os.str();
    }
    if (method == "POST" && path == "/api/v1/stations/switch") {
        std::string target = json_str_field(body, "station_id");
        std::string err;
        if (controller_.switch_station(target, err)) return "{\"ok\":true}";
        status_code = 400;
        return "{\"ok\":false,\"error\":\"" + json_escape(err) + "\"}";
    }
    if (method == "POST" && path == "/api/v1/stations") {
        db::StationRecord st;
        st.id = json_str_field(body, "id");
        st.name = json_str_field(body, "name");
        if (st.id.empty() || st.name.empty()) { status_code = 400; return "{\"ok\":false,\"error\":\"id and name required\"}"; }
        st.frequency = json_str_field(body, "frequency");
        st.network_name = "Cadena Twin Radio Network";
        st.studio_name = json_str_field(body, "studio_name");
        if (st.studio_name.empty()) st.studio_name = "Studio Remoto";
        st.timezone = "GMT -03:00";
        st.automation_mode = "AUTO";
        return db_.create_station(st) ? "{\"ok\":true}" : "{\"ok\":false}";
    }
    if (method == "GET" && path == "/api/v1/status") {
        return build_telemetry_json();
    }

    // Playback
    if (method == "POST" && path == "/api/v1/playback/play") return controller_.play() ? "{\"ok\":true}" : "{\"ok\":false}";
    if (method == "POST" && path == "/api/v1/playback/pause") return controller_.pause() ? "{\"ok\":true}" : "{\"ok\":false}";
    if (method == "POST" && path == "/api/v1/playback/stop") return controller_.stop_playback() ? "{\"ok\":true}" : "{\"ok\":false}";
    if (method == "POST" && path == "/api/v1/playback/next") return controller_.next_track() ? "{\"ok\":true}" : "{\"ok\":false}";
    if (method == "POST" && path == "/api/v1/playback/fade") return controller_.fade_out() ? "{\"ok\":true}" : "{\"ok\":false}";
    if (method == "POST" && path == "/api/v1/playback/segue") return controller_.segue() ? "{\"ok\":true}" : "{\"ok\":false}";
    if (method == "POST" && path == "/api/v1/playback/stop-after-current") {
        controller_.set_stop_after_current(json_bool_field(body, "enabled", true));
        return "{\"ok\":true}";
    }
    if (method == "POST" && path == "/api/v1/playback/seek") {
        int64_t pos = static_cast<int64_t>(json_num_field(body, "position_ms", 0));
        audio_.seek_deck("main", pos);
        return "{\"ok\":true}";
    }
    if (method == "POST" && path == "/api/v1/automation/mode") {
        std::string mode = json_str_field(body, "mode");
        return controller_.set_automation_mode(mode) ? "{\"ok\":true}" : "{\"ok\":false}";
    }

    // Playlist
    if (method == "GET" && path == "/api/v1/playlist") {
        auto pl = db_.get_playlist(st_id);
        std::ostringstream os;
        os << "[";
        for (size_t i = 0; i < pl.size(); ++i) {
            if (i > 0) os << ",";
            const auto& p = pl[i];
            os << "{\"id\":\"" << json_escape(p.id) << "\",\"position\":" << p.position
               << ",\"scheduled_time\":\"" << json_escape(p.scheduled_time)
               << "\",\"media_id\":\"" << json_escape(p.media_id)
               << "\",\"content_type\":\"" << json_escape(p.content_type)
               << "\",\"title\":\"" << json_escape(p.title)
               << "\",\"artist\":\"" << json_escape(p.artist)
               << "\",\"category\":\"" << json_escape(p.category)
               << "\",\"duration_ms\":" << p.duration_ms
               << ",\"status\":\"" << json_escape(p.status)
               << "\",\"source_origin\":\"" << json_escape(p.source_origin)
               << "\",\"is_locked\":" << (p.is_locked ? "true" : "false") << "}";
        }
        os << "]";
        return os.str();
    }
    if (method == "POST" && path == "/api/v1/playlist/generate") {
        std::string mode = json_str_field(body, "mode");
        if (mode.empty()) mode = "by_genre";
        std::string genre = json_str_field(body, "genre");
        std::string clock_id = json_str_field(body, "clock_id");
        int mins = static_cast<int>(json_num_field(body, "duration_min", 60));
        bool apply = json_bool_field(body, "apply", true);
        auto res = controller_.generate_playlist(mode, genre, clock_id, mins, apply);
        std::ostringstream os;
        os << "{\"ok\":" << (res.ok ? "true" : "false") << ",\"count\":" << res.items.size()
           << ",\"total_duration_ms\":" << res.total_duration_ms << ",\"diagnostics\":[";
        for (size_t i = 0; i < res.diagnostics.size(); ++i) {
            if (i > 0) os << ",";
            const auto& d = res.diagnostics[i];
            os << "{\"title\":\"" << json_escape(d.title) << "\",\"selected\":" << (d.selected ? "true" : "false")
               << ",\"reason\":\"" << json_escape(d.reason) << "\"}";
        }
        os << "]}";
        return os.str();
    }
    if (method == "POST" && path == "/api/v1/playlist/lock") {
        std::string id = json_str_field(body, "item_id");
        bool locked = json_bool_field(body, "locked", true);
        return db_.toggle_playlist_item_lock(id, locked) ? "{\"ok\":true}" : "{\"ok\":false}";
    }
    if (method == "POST" && path == "/api/v1/playlist/insert") {
        std::string media_id = json_str_field(body, "media_id");
        auto m = db_.get_media_item(media_id);
        if (m.id.empty()) { status_code = 404; return "{\"ok\":false}"; }
        auto pl = db_.get_playlist(st_id);
        db::PlaylistItemRecord item;
        item.id = "pl_" + std::to_string(now_epoch_ms());
        item.station_id = st_id;
        item.position = static_cast<int>(pl.size() + 1);
        item.scheduled_time = "17:00:00";
        item.media_id = m.id;
        item.content_type = m.content_type;
        item.title = m.title + (m.content_type == "music" ? " — " + m.artist : "");
        item.artist = m.artist;
        item.category = m.category;
        item.duration_ms = m.duration_ms;
        item.status = "queued";
        item.source_origin = "manual";
        item.file_path = m.file_path;
        db_.insert_playlist_item(item);
        broadcast_ws_event("playlist.updated", "{}");
        return "{\"ok\":true}";
    }
    if (method == "POST" && path == "/api/v1/playlist/move") {
        std::string id = json_str_field(body, "item_id");
        int pos = static_cast<int>(json_num_field(body, "position", 1));
        bool ok = db_.move_playlist_item(st_id, id, pos);
        if (ok) broadcast_ws_event("playlist.updated", "{}");
        return ok ? "{\"ok\":true}" : "{\"ok\":false,\"error\":\"Locked or invalid item\"}";
    }
    if (method == "POST" && path == "/api/v1/playlist/delete") {
        std::string id = json_str_field(body, "item_id");
        bool ok = db_.delete_playlist_item(id);
        if (ok) broadcast_ws_event("playlist.updated", "{}");
        return ok ? "{\"ok\":true}" : "{\"ok\":false,\"error\":\"Cannot delete locked item\"}";
    }
    if (method == "POST" && path == "/api/v1/playlist/play-item") {
        std::string id = json_str_field(body, "item_id");
        return controller_.play_playlist_item_now(id) ? "{\"ok\":true}" : "{\"ok\":false}";
    }

    // Aux Decks
    if (method == "POST" && path.rfind("/api/v1/decks/", 0) == 0) {
        auto rest = path.substr(14); // after /api/v1/decks/
        auto slash = rest.find('/');
        if (slash != std::string::npos) {
            std::string deck_id = rest.substr(0, slash);
            std::string action = rest.substr(slash + 1);
            if (action == "play") return controller_.deck_play(deck_id) ? "{\"ok\":true}" : "{\"ok\":false}";
            if (action == "pause") return controller_.deck_pause(deck_id) ? "{\"ok\":true}" : "{\"ok\":false}";
            if (action == "stop") return controller_.deck_stop(deck_id) ? "{\"ok\":true}" : "{\"ok\":false}";
            if (action == "cue") { controller_.deck_cue(deck_id, json_bool_field(body, "pfl", true)); return "{\"ok\":true}"; }
            if (action == "load") {
                std::string err;
                return controller_.deck_load(deck_id, json_str_field(body, "media_id"), err) ? "{\"ok\":true}" : "{\"ok\":false}";
            }
        }
    }

    // Cartuchera
    if (method == "GET" && path == "/api/v1/cart") {
        auto pads = db_.get_cart_pads(st_id);
        std::ostringstream os;
        os << "[";
        for (size_t i = 0; i < pads.size(); ++i) {
            if (i > 0) os << ",";
            const auto& p = pads[i];
            os << "{\"id\":\"" << json_escape(p.id) << "\",\"bank\":" << p.bank_index << ",\"slot\":" << p.slot_index
               << ",\"label\":\"" << json_escape(p.label) << "\",\"category\":\"" << json_escape(p.category)
               << "\",\"color\":\"" << json_escape(p.color_hex) << "\",\"shortcut\":\"" << json_escape(p.shortcut_key) << "\"}";
        }
        os << "]";
        return os.str();
    }
    if (method == "POST" && path == "/api/v1/cart/trigger") {
        std::string err;
        if (controller_.trigger_cart(json_str_field(body, "pad_id"), err)) return "{\"ok\":true}";
        status_code = 400;
        return "{\"ok\":false,\"error\":\"" + json_escape(err) + "\"}";
    }
    if (method == "POST" && path == "/api/v1/cart/stop") {
        std::string pid = json_str_field(body, "pad_id");
        if (pid.empty()) controller_.stop_all_cart();
        else controller_.stop_cart(pid);
        return "{\"ok\":true}";
    }
    if (method == "POST" && path == "/api/v1/cart/assign") {
        std::string media_id = json_str_field(body, "media_id");
        std::string file_path = json_str_field(body, "file_path");
        std::string label = json_str_field(body, "label");
        if (!media_id.empty() && file_path.empty()) {
            auto mi = db_.get_media_item(media_id);
            if (mi.id.empty()) { status_code = 404; return "{\"ok\":false,\"error\":\"Media not found\"}"; }
            file_path = mi.file_path;
            if (label.empty()) label = mi.title;
        }
        if (file_path.empty()) { status_code = 400; return "{\"ok\":false,\"error\":\"media_id or file_path required\"}"; }
        db::CartPadRecord pad;
        pad.id = json_str_field(body, "id");
        if (pad.id.empty()) pad.id = "pad_" + std::to_string(now_epoch_ms());
        pad.station_id = st_id;
        pad.bank_index = static_cast<int>(json_num_field(body, "bank", 0));
        pad.slot_index = static_cast<int>(json_num_field(body, "slot", 0));
        pad.label = label.empty() ? std::filesystem::path(file_path).stem().string() : label;
        pad.category = json_str_field(body, "category");
        if (pad.category.empty()) pad.category = "SFX";
        pad.media_id = media_id;
        pad.file_path = file_path;
        pad.color_hex = json_str_field(body, "color");
        if (pad.color_hex.empty()) pad.color_hex = "#8B5CF6";
        pad.shortcut_key = json_str_field(body, "shortcut");
        pad.gain_db = static_cast<float>(json_num_field(body, "gain_db", 0.0));
        if (db_.upsert_cart_pad(pad)) {
            broadcast_ws_event("cart.updated", "{\"pad_id\":\"" + json_escape(pad.id) + "\"}");
            return "{\"ok\":true,\"id\":\"" + json_escape(pad.id) + "\"}";
        }
        status_code = 500;
        return "{\"ok\":false}";
    }
    if (method == "POST" && path == "/api/v1/cart/delete") {
        std::string pid = json_str_field(body, "pad_id");
        if (db_.delete_cart_pad(pid)) {
            broadcast_ws_event("cart.updated", "{\"deleted\":\"" + json_escape(pid) + "\"}");
            return "{\"ok\":true}";
        }
        status_code = 404;
        return "{\"ok\":false}";
    }

    // Mixer
    if (method == "POST" && path == "/api/v1/mixer/channel") {
        std::string key = json_str_field(body, "key");
        if (body.find("fader_db") != std::string::npos) {
            audio_.set_channel_fader(key, static_cast<float>(json_num_field(body, "fader_db", 0.0)));
        }
        if (body.find("muted") != std::string::npos) {
            audio_.set_channel_mute(key, json_bool_field(body, "muted", false));
        }
        if (body.find("pfl") != std::string::npos) {
            audio_.set_channel_pfl(key, json_bool_field(body, "pfl", false));
        }
        for (const auto& ch : audio_.get_mixer_channels()) {
            if (ch.key == key) {
                db_.save_mixer_channel(st_id, key, ch.fader_db, ch.muted, ch.pfl);
                break;
            }
        }
        return "{\"ok\":true}";
    }

    // Sources
    if (method == "GET" && path == "/api/v1/sources") {
        auto srcs = db_.get_sources(st_id);
        std::ostringstream os;
        os << "[";
        for (size_t i = 0; i < srcs.size(); ++i) {
            if (i > 0) os << ",";
            const auto& s = srcs[i];
            os << "{\"id\":\"" << json_escape(s.id) << "\",\"name\":\"" << json_escape(s.name)
               << "\",\"type\":\"" << json_escape(s.type) << "\",\"endpoint\":\"" << json_escape(s.endpoint)
               << "\",\"status\":\"" << json_escape(s.status) << "\",\"latency_ms\":" << s.latency_ms
               << ",\"auto_failover\":" << (s.auto_failover ? "true" : "false") << "}";
        }
        os << "]";
        return os.str();
    }
    if (method == "POST" && path == "/api/v1/sources/create") {
        db::AudioSourceRecord s;
        s.id = json_str_field(body, "id");
        if (s.id.empty()) s.id = "src_" + std::to_string(now_epoch_ms());
        s.station_id = st_id;
        s.name = json_str_field(body, "name");
        if (s.name.empty()) { status_code = 400; return "{\"ok\":false,\"error\":\"name required\"}"; }
        s.type = json_str_field(body, "type");
        if (s.type.empty()) s.type = "ip";
        s.channel_key = json_str_field(body, "channel_key");
        if (s.channel_key.empty()) s.channel_key = "ip1";
        s.endpoint = json_str_field(body, "endpoint");
        s.status = "standby";
        s.latency_ms = static_cast<int>(json_num_field(body, "latency_ms", 120));
        s.bitrate_kbps = static_cast<int>(json_num_field(body, "bitrate_kbps", 128));
        s.auto_failover = json_bool_field(body, "auto_failover", false);
        return db_.upsert_source(s) ? "{\"ok\":true,\"id\":\"" + json_escape(s.id) + "\"}" : "{\"ok\":false}";
    }
    if (method == "POST" && path == "/api/v1/sources/cue") {
        std::string err;
        return controller_.cue_source(json_str_field(body, "source_id"), "Operador", err) ? "{\"ok\":true}" : "{\"ok\":false}";
    }
    if (method == "POST" && path == "/api/v1/sources/swap-to-air") {
        std::string err;
        if (controller_.swap_to_air(json_str_field(body, "source_id"), "Operador", err)) return "{\"ok\":true}";
        status_code = 400;
        return "{\"ok\":false,\"error\":\"" + json_escape(err) + "\"}";
    }
    if (method == "POST" && path == "/api/v1/sources/to-air") {
        std::string err;
        if (controller_.to_air(json_str_field(body, "source_id"), "Operador", err)) return "{\"ok\":true}";
        status_code = 400;
        return "{\"ok\":false,\"error\":\"" + json_escape(err) + "\"}";
    }
    if (method == "POST" && path == "/api/v1/sources/standby") {
        return controller_.standby_source(json_str_field(body, "source_id"), "Operador") ? "{\"ok\":true}" : "{\"ok\":false}";
    }
    if (method == "POST" && path == "/api/v1/sources/failover") {
        return controller_.set_source_failover(json_str_field(body, "source_id"), json_bool_field(body, "enabled", true)) ? "{\"ok\":true}" : "{\"ok\":false}";
    }
    if (method == "POST" && path == "/api/v1/sources/connect") {
        std::string src_id = json_str_field(body, "source_id");
        std::string proto = json_str_field(body, "protocol");
        std::string endpoint = json_str_field(body, "endpoint");
        int port_num = static_cast<int>(json_num_field(body, "port", 5004));
        if (port_num < 1 || port_num > 65535) port_num = 5004;
        auto src = db_.get_source(src_id);
        if (src.id.empty()) { status_code = 404; return "{\"ok\":false,\"error\":\"Source not found\"}"; }
        if (endpoint.empty()) endpoint = src.endpoint;
        std::lock_guard rlock(recv_mutex_);
        auto& r = receivers_[src_id];
        if (!r) r = std::make_unique<links::StreamReceiver>();
        auto cb = [this](const std::string& ch_key, const float* pcm, size_t frames) {
            audio_.push_external_pcm(ch_key, pcm, frames);
        };
        bool started = false;
        if (proto == "rtp_opus") started = r->start_rtp_listener(src.channel_key, static_cast<uint16_t>(port_num), true, cb);
        else if (proto == "rtp_pcm") started = r->start_rtp_listener(src.channel_key, static_cast<uint16_t>(port_num), false, cb);
        else if (proto == "tcp_pcm") started = r->start_tcp_pcm_listener(src.channel_key, static_cast<uint16_t>(port_num), cb);
        else if (proto == "pulse" || proto == "audio_input") started = r->start_pulse_capture(src.channel_key, cb);
        else if (proto == "srt") started = r->start_srt_listener(src.channel_key, endpoint, cb);
        else if (proto == "rtmp" || proto == "shoutcast" || proto == "icecast" || proto == "http") started = r->start_ffmpeg_stream(src.channel_key, endpoint, cb);
        else if (proto == "qpsk") started = r->start_qpsk_receiver(src.channel_key, static_cast<uint16_t>(port_num), 12500.0, 27500, cb);
        if (started) {
            audio_.set_source_feed(src.channel_key, true, src.status == "on_air", src.status == "cued");
            return "{\"ok\":true}";
        }
        status_code = 400;
        return "{\"ok\":false,\"error\":\"" + json_escape(r->telemetry().last_error) + "\"}";
    }
    if (method == "POST" && path == "/api/v1/sources/disconnect") {
        std::string src_id = json_str_field(body, "source_id");
        std::lock_guard rlock(recv_mutex_);
        auto it = receivers_.find(src_id);
        if (it != receivers_.end() && it->second) it->second->stop();
        return "{\"ok\":true}";
    }

    // Clocks, Schedule, Rotation, Media, Commercials, Recording, Logs
    if (method == "GET" && path == "/api/v1/clocks") {
        auto clks = db_.get_clocks(st_id);
        std::ostringstream os;
        os << "[";
        for (size_t i = 0; i < clks.size(); ++i) {
            if (i > 0) os << ",";
            const auto& c = clks[i];
            os << "{\"id\":\"" << json_escape(c.id) << "\",\"name\":\"" << json_escape(c.name)
               << "\",\"time_range\":\"" << json_escape(c.time_range) << "\",\"genre_desc\":\"" << json_escape(c.genre_desc)
               << "\",\"slots\":[";
            for (size_t j = 0; j < c.slots.size(); ++j) {
                if (j > 0) os << ",";
                const auto& sl = c.slots[j];
                os << "{\"id\":\"" << json_escape(sl.id) << "\",\"content_type\":\"" << json_escape(sl.content_type)
                   << "\",\"category\":\"" << json_escape(sl.category) << "\",\"label\":\"" << json_escape(sl.label)
                   << "\",\"duration_ms\":" << sl.estimated_duration_ms << "}";
            }
            os << "]}";
        }
        os << "]";
        return os.str();
    }
    if (method == "POST" && path == "/api/v1/clocks") {
        db::ClockRecord c;
        c.id = json_str_field(body, "id");
        if (c.id.empty()) c.id = "clk_" + std::to_string(now_epoch_ms());
        c.station_id = st_id;
        c.name = json_str_field(body, "name");
        c.time_range = json_str_field(body, "time_range");
        c.genre_desc = json_str_field(body, "genre_desc");
        c.target_duration_ms = static_cast<int64_t>(json_num_field(body, "target_duration_ms", 3600000));
        return db_.upsert_clock(c) ? "{\"ok\":true,\"id\":\"" + json_escape(c.id) + "\"}" : "{\"ok\":false}";
    }
    if (method == "POST" && path == "/api/v1/clocks/slots") {
        db::ClockSlotRecord sl;
        sl.id = "cs_" + std::to_string(now_epoch_ms());
        sl.clock_id = json_str_field(body, "clock_id");
        sl.position = static_cast<int>(json_num_field(body, "position", 1));
        sl.content_type = json_str_field(body, "content_type");
        sl.category = json_str_field(body, "category");
        sl.label = json_str_field(body, "label");
        sl.estimated_duration_ms = static_cast<int64_t>(json_num_field(body, "duration_ms", 180000));
        return db_.add_clock_slot(sl) ? "{\"ok\":true}" : "{\"ok\":false}";
    }
    if (method == "POST" && path == "/api/v1/clocks/slots/delete") {
        return db_.delete_clock_slot(json_str_field(body, "slot_id")) ? "{\"ok\":true}" : "{\"ok\":false}";
    }
    if (method == "GET" && path == "/api/v1/schedule") {
        auto blks = db_.get_schedule(st_id);
        std::ostringstream os;
        os << "[";
        for (size_t i = 0; i < blks.size(); ++i) {
            if (i > 0) os << ",";
            const auto& b = blks[i];
            os << "{\"id\":\"" << json_escape(b.id) << "\",\"clock_id\":\"" << json_escape(b.clock_id)
               << "\",\"start_time\":\"" << json_escape(b.start_time)
               << "\",\"end_time\":\"" << json_escape(b.end_time) << "\",\"name\":\"" << json_escape(b.name)
               << "\",\"mode\":\"" << json_escape(b.mode) << "\",\"host_name\":\"" << json_escape(b.host_name) << "\"}";
        }
        os << "]";
        return os.str();
    }
    if (method == "POST" && path == "/api/v1/schedule") {
        db::ScheduleBlockRecord blk;
        blk.id = json_str_field(body, "id");
        if (blk.id.empty()) blk.id = "sch_" + std::to_string(now_epoch_ms());
        blk.station_id = st_id;
        blk.clock_id = json_str_field(body, "clock_id");
        blk.start_time = json_str_field(body, "start_time");
        blk.end_time = json_str_field(body, "end_time");
        blk.name = json_str_field(body, "name");
        blk.mode = json_str_field(body, "mode");
        blk.host_name = json_str_field(body, "host_name");
        if (blk.start_time >= blk.end_time) {
            status_code = 400;
            return "{\"ok\":false,\"error\":\"Hora de inicio debe ser menor que fin\"}";
        }
        if (db_.has_schedule_overlap(st_id, blk.id, blk.start_time, blk.end_time)) {
            status_code = 400;
            return "{\"ok\":false,\"error\":\"Solapamiento de horario detectado con otro bloque\"}";
        }
        return db_.upsert_schedule_block(blk) ? "{\"ok\":true}" : "{\"ok\":false}";
    }
    if (method == "POST" && path == "/api/v1/schedule/delete") {
        return db_.delete_schedule_block(json_str_field(body, "id")) ? "{\"ok\":true}" : "{\"ok\":false}";
    }
    if (method == "GET" && path == "/api/v1/rotation") {
        auto r = db_.get_rotation_settings(st_id);
        std::ostringstream os;
        os << "{\"rotate_by_category\":" << (r.rotate_by_category ? "true" : "false")
           << ",\"repeat_avoid_hours\":" << r.repeat_avoid_hours
           << ",\"artist_separation_tracks\":" << r.artist_separation_tracks
           << ",\"normalize_loudness\":" << (r.normalize_loudness ? "true" : "false")
           << ",\"auto_insert_id\":" << (r.auto_insert_id ? "true" : "false")
           << ",\"include_new_releases\":" << (r.include_new_releases ? "true" : "false") << "}";
        return os.str();
    }
    if (method == "POST" && path == "/api/v1/rotation") {
        db::RotationSettingsRecord r = db_.get_rotation_settings(st_id);
        if (body.find("rotate_by_category") != std::string::npos) r.rotate_by_category = json_bool_field(body, "rotate_by_category", r.rotate_by_category);
        if (body.find("repeat_avoid_hours") != std::string::npos) r.repeat_avoid_hours = static_cast<int>(json_num_field(body, "repeat_avoid_hours", r.repeat_avoid_hours));
        if (body.find("artist_separation_tracks") != std::string::npos) r.artist_separation_tracks = static_cast<int>(json_num_field(body, "artist_separation_tracks", r.artist_separation_tracks));
        if (body.find("normalize_loudness") != std::string::npos) r.normalize_loudness = json_bool_field(body, "normalize_loudness", r.normalize_loudness);
        if (body.find("auto_insert_id") != std::string::npos) r.auto_insert_id = json_bool_field(body, "auto_insert_id", r.auto_insert_id);
        if (body.find("include_new_releases") != std::string::npos) r.include_new_releases = json_bool_field(body, "include_new_releases", r.include_new_releases);
        db_.save_rotation_settings(r);
        audio_.set_normalize_loudness(r.normalize_loudness);
        return "{\"ok\":true}";
    }
    if (method == "GET" && path == "/api/v1/media") {
        auto items = db_.get_media_items(st_id);
        std::ostringstream os;
        os << "[";
        for (size_t i = 0; i < items.size(); ++i) {
            if (i > 0) os << ",";
            const auto& m = items[i];
            os << "{\"id\":\"" << json_escape(m.id) << "\",\"title\":\"" << json_escape(m.title)
               << "\",\"artist\":\"" << json_escape(m.artist) << "\",\"genre\":\"" << json_escape(m.genre)
               << "\",\"category\":\"" << json_escape(m.category) << "\",\"content_type\":\"" << json_escape(m.content_type)
               << "\",\"duration_ms\":" << m.duration_ms << ",\"file_status\":\"" << json_escape(m.file_status) << "\"}";
        }
        os << "]";
        return os.str();
    }
    if (method == "POST" && path == "/api/v1/media/scan") {
        std::string dir = json_str_field(body, "dir");
        if (dir.empty()) dir = (std::filesystem::path(db_.get_config("data_dir", "data")) / "media").string();
        int count = db_.scan_media_directory(st_id, dir);
        return "{\"ok\":true,\"imported\":" + std::to_string(count) + "}";
    }
    if (method == "POST" && path == "/api/v1/media/upload") {
        std::string fname = json_str_field(body, "filename");
        std::string b64 = json_str_field(body, "data_base64");
        if (fname.empty() || b64.empty()) {
            status_code = 400;
            return "{\"ok\":false,\"error\":\"filename and data_base64 required\"}";
        }
        std::string safe_name = std::filesystem::path(fname).filename().string();
        if (safe_name.empty() || safe_name == "." || safe_name == ".." ||
            safe_name.find('/') != std::string::npos || safe_name.find('\\') != std::string::npos) {
            status_code = 400;
            return "{\"ok\":false,\"error\":\"Invalid filename\"}";
        }
        std::filesystem::path media_dir = std::filesystem::path(db_.get_config("data_dir", "data")) / "media";
        std::error_code ec;
        std::filesystem::create_directories(media_dir, ec);
        std::filesystem::path dest = media_dir / safe_name;
        if (std::filesystem::exists(dest, ec)) {
            dest = media_dir /
                   (dest.stem().string() + "_" + std::to_string(now_epoch_ms()) + dest.extension().string());
        }

        std::string clean_b64;
        clean_b64.reserve(b64.size());
        for (char c : b64) {
            if (!std::isspace(static_cast<unsigned char>(c))) clean_b64.push_back(c);
        }
        if (clean_b64.empty() || (clean_b64.size() % 4) != 0) {
            status_code = 400;
            return "{\"ok\":false,\"error\":\"Invalid base64 payload length\"}";
        }
        std::vector<unsigned char> raw((clean_b64.size() * 3) / 4 + 4);
        int decoded_len = EVP_DecodeBlock(raw.data(), reinterpret_cast<const unsigned char*>(clean_b64.data()),
                                          static_cast<int>(clean_b64.size()));
        if (decoded_len < 0) {
            status_code = 400;
            return "{\"ok\":false,\"error\":\"Invalid base64 payload\"}";
        }
        size_t pad = 0;
        if (!clean_b64.empty() && clean_b64.back() == '=') ++pad;
        if (clean_b64.size() >= 2 && clean_b64[clean_b64.size() - 2] == '=') ++pad;
        size_t actual_len = static_cast<size_t>(decoded_len) > pad ? static_cast<size_t>(decoded_len) - pad : 0;

        {
            std::ofstream ofs(dest, std::ios::binary);
            ofs.write(reinterpret_cast<const char*>(raw.data()), static_cast<std::streamsize>(actual_len));
        }

        auto probe = audio::AudioDecoder::probe_file(dest.string());
        if (!probe.ok) {
            std::filesystem::remove(dest, ec);
            status_code = 400;
            return "{\"ok\":false,\"error\":\"Unsupported or invalid audio file\"}";
        }
        db::MediaItemRecord m;
        m.id = "m_" + std::to_string(now_epoch_ms());
        m.station_id = st_id;
        m.title = json_str_field(body, "title");
        if (m.title.empty()) m.title = dest.stem().string();
        m.artist = json_str_field(body, "artist");
        if (m.artist.empty()) m.artist = "Importado";
        m.album = "Subido";
        m.genre = json_str_field(body, "genre");
        if (m.genre.empty()) m.genre = "General";
        m.category = json_str_field(body, "category");
        if (m.category.empty()) m.category = "Música A";
        m.content_type = json_str_field(body, "content_type");
        if (m.content_type.empty()) m.content_type = "music";
        m.file_path = dest.string();
        m.duration_ms = probe.duration_ms;
        m.sample_rate = static_cast<int>(probe.sample_rate);
        m.channels = static_cast<int>(probe.channels);
        m.file_status = "ok";
        if (!db_.upsert_media_item(m)) {
            status_code = 500;
            return "{\"ok\":false,\"error\":\"DB insert failed\"}";
        }
        return "{\"ok\":true,\"id\":\"" + json_escape(m.id) + "\",\"title\":\"" + json_escape(m.title) +
               "\",\"duration_ms\":" + std::to_string(m.duration_ms) + "}";
    }
    if (method == "POST" && path == "/api/v1/media/verify") {
        int missing = db_.verify_media_files(st_id);
        return "{\"ok\":true,\"missing\":" + std::to_string(missing) + "}";
    }
    if (method == "POST" && path == "/api/v1/media/update") {
        auto item = db_.get_media_item(json_str_field(body, "id"));
        if (item.id.empty()) { status_code = 404; return "{\"ok\":false}"; }
        auto t = json_str_field(body, "title"); if (!t.empty()) item.title = t;
        auto a = json_str_field(body, "artist"); if (!a.empty()) item.artist = a;
        auto g = json_str_field(body, "genre"); if (!g.empty()) item.genre = g;
        auto c = json_str_field(body, "category"); if (!c.empty()) item.category = c;
        return db_.upsert_media_item(item) ? "{\"ok\":true}" : "{\"ok\":false}";
    }
    if (method == "POST" && path == "/api/v1/media/delete") {
        return db_.delete_media_item(json_str_field(body, "id")) ? "{\"ok\":true}" : "{\"ok\":false}";
    }
    if (method == "GET" && path == "/api/v1/commercials") {
        auto list = db_.get_commercials(st_id);
        std::ostringstream os;
        os << "[";
        for (size_t i = 0; i < list.size(); ++i) {
            if (i > 0) os << ",";
            const auto& c = list[i];
            os << "{\"id\":\"" << json_escape(c.id) << "\",\"client\":\"" << json_escape(c.client_name)
               << "\",\"campaign\":\"" << json_escape(c.campaign_name) << "\",\"title\":\"" << json_escape(c.title)
               << "\",\"scheduled\":" << c.plays_scheduled << ",\"confirmed\":" << c.plays_confirmed << "}";
        }
        os << "]";
        return os.str();
    }
    if (method == "GET" && path == "/api/v1/station/setup") {
        auto st = controller_.get_active_station();
        std::string done = db_.get_config("setup_completed", st.id.empty() ? "0" : "1");
        return "{\"setup_completed\":" + std::string(done == "1" ? "true" : "false") +
               ",\"station_name\":\"" + json_escape(db_.get_config("station_name", st.name)) +
               "\",\"frequency\":\"" + json_escape(db_.get_config("frequency", st.frequency)) +
               "\",\"music_base_dir\":\"" + json_escape(db_.get_config("music_base_dir", "")) +
               "\",\"hth_folder\":\"" + json_escape(db_.get_config("hth_folder", "")) +
               "\",\"hth_enabled\":" + std::string(db_.get_config("hth_enabled", "0") == "1" ? "true" : "false") +
               ",\"nowplaying_path\":\"" + json_escape(db_.get_config("nowplaying_path", "data/nowplaying.txt")) + "\"}";
    }
    if (method == "POST" && path == "/api/v1/station/setup") {
        std::string name = json_str_field(body, "station_name");
        if (name.empty()) name = "Mi Emisora FM";
        std::string freq = json_str_field(body, "frequency");
        if (freq.empty()) freq = "96.9 FM";
        std::string music_dir = json_str_field(body, "music_base_dir");
        std::string hth_dir = json_str_field(body, "hth_folder");
        bool hth_en = json_bool_field(body, "hth_enabled", !hth_dir.empty());
        std::string np_path = json_str_field(body, "nowplaying_path");
        if (np_path.empty()) np_path = "data/nowplaying.txt";

        db::StationRecord sr;
        sr.id = st_id;
        sr.name = name;
        sr.frequency = freq;
        sr.network_name = json_str_field(body, "network_name");
        if (sr.network_name.empty()) sr.network_name = name;
        sr.studio_name = json_str_field(body, "studio_name");
        if (sr.studio_name.empty()) sr.studio_name = "Estudio Central";
        sr.timezone = json_str_field(body, "timezone");
        if (sr.timezone.empty()) sr.timezone = "Local";
        sr.automation_mode = "AUTO";
        db_.create_station(sr);

        db_.set_config("setup_completed", "1");
        db_.set_config("station_name", name);
        db_.set_config("frequency", freq);
        db_.set_config("music_base_dir", music_dir);
        db_.set_config("hth_folder", hth_dir);
        db_.set_config("hth_enabled", hth_en ? "1" : "0");
        db_.set_config("nowplaying_path", np_path);

        int imported = 0;
        if (!music_dir.empty()) {
            imported = db_.scan_media_directory(st_id, music_dir);
        }
        std::string sw_err;
        controller_.switch_station(st_id, sw_err);
        return "{\"ok\":true,\"imported\":" + std::to_string(imported) + "}";
    }
    if (method == "POST" && path == "/api/v1/hth/announce") {
        std::string err;
        if (controller_.announce_hth_hour(err)) return "{\"ok\":true}";
        status_code = 400;
        return "{\"ok\":false,\"error\":\"" + json_escape(err) + "\"}";
    }
    if (method == "POST" && path == "/api/v1/commercials") {
        db::CommercialSpotRecord s;
        s.id = "com_" + std::to_string(now_epoch_ms());
        s.station_id = st_id;
        s.client_name = json_str_field(body, "client");
        s.campaign_name = json_str_field(body, "campaign");
        s.title = json_str_field(body, "title");
        s.media_id = json_str_field(body, "media_id");
        if (s.media_id.empty()) { status_code = 400; return "{\"ok\":false,\"error\":\"media_id required\"}"; }
        s.plays_scheduled = static_cast<int>(json_num_field(body, "scheduled", 10));
        return db_.upsert_commercial(s) ? "{\"ok\":true,\"id\":\"" + json_escape(s.id) + "\"}" : "{\"ok\":false}";
    }
    if (method == "POST" && path == "/api/v1/commercials/insert-block") {
        std::string err;
        int n = controller_.insert_commercial_block(err);
        if (n > 0) return "{\"ok\":true,\"inserted\":" + std::to_string(n) + "}";
        status_code = 400;
        return "{\"ok\":false,\"error\":\"" + json_escape(err) + "\"}";
    }
    if (method == "POST" && path == "/api/v1/commercials/delete") {
        return db_.delete_commercial(json_str_field(body, "id")) ? "{\"ok\":true}" : "{\"ok\":false}";
    }
    if (method == "GET" && path == "/api/v1/recordings") {
        auto recs = db_.get_recordings(st_id);
        std::ostringstream os;
        os << "[";
        for (size_t i = 0; i < recs.size(); ++i) {
            if (i > 0) os << ",";
            const auto& r = recs[i];
            os << "{\"id\":\"" << json_escape(r.id) << "\",\"file_path\":\"" << json_escape(r.file_path)
               << "\",\"format\":\"" << json_escape(r.format) << "\",\"duration_ms\":" << r.duration_ms
               << ",\"size_bytes\":" << r.size_bytes << ",\"status\":\"" << json_escape(r.status) << "\"}";
        }
        os << "]";
        return os.str();
    }
    if (method == "GET" && path == "/api/v1/auth/tokens") {
        if (actor_role != "admin") { status_code = 403; return "{\"ok\":false,\"error\":\"Admin required\"}"; }
        auto toks = db_.list_api_tokens();
        std::ostringstream os;
        os << "[";
        for (size_t i = 0; i < toks.size(); ++i) {
            if (i > 0) os << ",";
            os << "{\"id\":\"" << json_escape(toks[i].id) << "\",\"name\":\"" << json_escape(toks[i].name)
               << "\",\"role\":\"" << json_escape(toks[i].role) << "\",\"revoked\":" << (toks[i].revoked ? "true" : "false") << "}";
        }
        os << "]";
        return os.str();
    }
    if (method == "POST" && path == "/api/v1/auth/tokens") {
        if (actor_role != "admin") { status_code = 403; return "{\"ok\":false,\"error\":\"Admin required\"}"; }
        std::string raw = random_token_hex();
        db::ApiTokenRecord tok;
        tok.id = "tok_" + std::to_string(now_epoch_ms());
        tok.name = json_str_field(body, "name");
        if (tok.name.empty()) tok.name = "Remote Client";
        tok.role = json_str_field(body, "role");
        if (tok.role.empty()) tok.role = "operator";
        tok.token_hash = sha256_hex(raw);
        tok.created_ms = now_epoch_ms();
        if (db_.create_api_token(tok)) {
            return "{\"ok\":true,\"id\":\"" + tok.id + "\",\"token\":\"" + raw + "\",\"role\":\"" + json_escape(tok.role) + "\"}";
        }
        return "{\"ok\":false}";
    }
    if (method == "POST" && path == "/api/v1/auth/tokens/revoke") {
        if (actor_role != "admin") { status_code = 403; return "{\"ok\":false,\"error\":\"Admin required\"}"; }
        return db_.revoke_api_token(json_str_field(body, "id")) ? "{\"ok\":true}" : "{\"ok\":false,\"error\":\"Token not found\"}";
    }
    if (method == "GET" && path == "/api/v1/plugins") {
        auto list = plugins_.list_plugins();
        std::ostringstream os;
        os << "[";
        for (size_t i = 0; i < list.size(); ++i) {
            if (i > 0) os << ",";
            const auto& p = list[i];
            os << "{\"id\":\"" << json_escape(p.id) << "\",\"name\":\"" << json_escape(p.name)
               << "\",\"version\":\"" << json_escape(p.version) << "\",\"author\":\"" << json_escape(p.author)
               << "\",\"enabled\":" << (p.enabled ? "true" : "false") << ",\"valid\":" << (p.valid ? "true" : "false") << "}";
        }
        os << "]";
        return os.str();
    }
    if (method == "POST" && path == "/api/v1/plugins/toggle") {
        std::string err;
        if (plugins_.set_plugin_enabled(json_str_field(body, "id"), json_bool_field(body, "enabled", true), err)) {
            return "{\"ok\":true}";
        }
        status_code = 400;
        return "{\"ok\":false,\"error\":\"" + json_escape(err) + "\"}";
    }
    if (method == "POST" && path == "/api/v1/recording/start") {
        std::string err;
        std::string fmt = json_str_field(body, "format");
        if (fmt.empty()) fmt = "wav";
        if (controller_.start_recording(fmt, "Operador", err)) return "{\"ok\":true}";
        status_code = 400;
        return "{\"ok\":false,\"error\":\"" + json_escape(err) + "\"}";
    }
    if (method == "POST" && path == "/api/v1/recording/pause") {
        controller_.pause_recording(json_bool_field(body, "paused", true));
        return "{\"ok\":true}";
    }
    if (method == "POST" && path == "/api/v1/recording/stop") {
        auto st = controller_.stop_recording("Operador");
        return "{\"ok\":true,\"file_path\":\"" + json_escape(st.file_path) + "\",\"bytes\":" + std::to_string(st.bytes_written) + "}";
    }
    if (method == "GET" && path == "/api/v1/logs") {
        auto logs = db_.get_audit_logs(st_id, 60);
        std::ostringstream os;
        os << "[";
        for (size_t i = 0; i < logs.size(); ++i) {
            if (i > 0) os << ",";
            os << "{\"id\":" << logs[i].id << ",\"actor\":\"" << json_escape(logs[i].actor)
               << "\",\"action\":\"" << json_escape(logs[i].action) << "\",\"detail\":\"" << json_escape(logs[i].detail)
               << "\",\"created_ms\":" << logs[i].created_ms << "}";
        }
        os << "]";
        return os.str();
    }

    status_code = 404;
    return "{\"ok\":false,\"error\":\"Endpoint not found\"}";
}

} // namespace twincast::gateway
