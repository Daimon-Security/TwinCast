#include "twincast/plugins/plugin_manager.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace twincast::plugins {

namespace {

std::string extract_str(const std::string& json, const std::string& key) {
    std::string pat = "\"" + key + "\"";
    auto p = json.find(pat);
    if (p == std::string::npos) return "";
    p = json.find(':', p + pat.size());
    if (p == std::string::npos) return "";
    auto q1 = json.find('"', p + 1);
    if (q1 == std::string::npos) return "";
    auto q2 = json.find('"', q1 + 1);
    if (q2 == std::string::npos) return "";
    return json.substr(q1 + 1, q2 - q1 - 1);
}

std::vector<std::string> extract_str_array(const std::string& json, const std::string& key) {
    std::vector<std::string> out;
    std::string pat = "\"" + key + "\"";
    auto p = json.find(pat);
    if (p == std::string::npos) return out;
    auto b1 = json.find('[', p + pat.size());
    auto b2 = json.find(']', b1);
    if (b1 == std::string::npos || b2 == std::string::npos) return out;
    std::string arr = json.substr(b1 + 1, b2 - b1 - 1);
    size_t pos = 0;
    while ((pos = arr.find('"', pos)) != std::string::npos) {
        auto end = arr.find('"', pos + 1);
        if (end == std::string::npos) break;
        out.push_back(arr.substr(pos + 1, end - pos - 1));
        pos = end + 1;
    }
    return out;
}

} // namespace

PluginManager::PluginManager(std::string plugins_root)
    : plugins_root_(std::move(plugins_root)) {}

bool PluginManager::is_permission_allowed(const std::string& perm) {
    static const std::vector<std::string> kAllowlist = {
        "read:status",
        "read:playlist",
        "write:playlist",
        "trigger:cart",
        "control:playback",
        "subscribe:events"
    };
    return std::find(kAllowlist.begin(), kAllowlist.end(), perm) != kAllowlist.end();
}

PluginManifest PluginManager::parse_manifest(const std::string& path) {
    PluginManifest m;
    m.manifest_path = path;
    std::ifstream ifs(path);
    if (!ifs.is_open()) {
        m.validation_error = "Cannot open manifest";
        return m;
    }
    std::string content((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());

    m.id = extract_str(content, "id");
    m.name = extract_str(content, "name");
    m.version = extract_str(content, "version");
    m.author = extract_str(content, "author");
    m.description = extract_str(content, "description");
    m.permissions = extract_str_array(content, "permissions");

    if (m.id.empty() || m.name.empty() || m.version.empty()) {
        m.validation_error = "Missing required fields (id, name, version)";
        return m;
    }
    for (const auto& perm : m.permissions) {
        if (!is_permission_allowed(perm)) {
            m.validation_error = "Disallowed permission requested: " + perm;
            return m;
        }
    }

    m.valid = true;
    m.enabled = true;
    return m;
}

int PluginManager::scan_plugins() {
    namespace fs = std::filesystem;
    std::lock_guard lock(mutex_);
    plugins_.clear();
    if (!fs::exists(plugins_root_)) return 0;

    for (const auto& entry : fs::directory_iterator(plugins_root_)) {
        if (!entry.is_directory()) continue;
        fs::path manifest = entry.path() / "plugin.json";
        if (!fs::exists(manifest)) continue;
        plugins_.push_back(parse_manifest(manifest.string()));
    }
    return static_cast<int>(plugins_.size());
}

std::vector<PluginManifest> PluginManager::list_plugins() const {
    std::lock_guard lock(mutex_);
    return plugins_;
}

bool PluginManager::set_plugin_enabled(const std::string& id, bool enabled, std::string& out_error) {
    std::lock_guard lock(mutex_);
    for (auto& p : plugins_) {
        if (p.id == id) {
            if (enabled && !p.valid) {
                out_error = "Cannot enable invalid plugin: " + p.validation_error;
                return false;
            }
            p.enabled = enabled;
            return true;
        }
    }
    out_error = "Plugin not found";
    return false;
}

} // namespace twincast::plugins
