#pragma once

#include <mutex>
#include <string>
#include <vector>

namespace twincast::plugins {

struct PluginManifest {
    std::string id;
    std::string name;
    std::string version;
    std::string author;
    std::string description;
    std::vector<std::string> permissions;
    bool enabled = false;
    bool valid = false;
    std::string validation_error;
    std::string manifest_path;
};

class PluginManager {
public:
    explicit PluginManager(std::string plugins_root = "plugins");

    int scan_plugins();
    std::vector<PluginManifest> list_plugins() const;
    bool set_plugin_enabled(const std::string& id, bool enabled, std::string& out_error);
    static bool is_permission_allowed(const std::string& perm);

private:
    PluginManifest parse_manifest(const std::string& path);

    std::string plugins_root_;
    mutable std::mutex mutex_;
    std::vector<PluginManifest> plugins_;
};

} // namespace twincast::plugins
