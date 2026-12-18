#include "drivers/resourceLoader.h"
#include "config/jsonFile.h"
#include <algorithm>

bool ModelCatalog::load(const std::string& path) {
    try {
        const auto root = readJson(path);
        ModelCatalog next;
        next.configPath = path;
        next.trayIcon = RESOURCE_ROOT_DIR + root.at("systemtray").get<std::string>();
        next.models = root.at("model").get<std::vector<std::string>>();
        if (next.models.empty()) return false;
        next.current = root.value("userdata", nlohmann::json::object()).value("current", next.models.front());
        if (std::find(next.models.begin(), next.models.end(), next.current) == next.models.end())
            next.current = next.models.front();
        *this = std::move(next);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

bool ModelCatalog::select(const std::string& name) {
    if (std::find(models.begin(), models.end(), name) == models.end()) return false;
    try {
        auto root = readJson(configPath);
        if (!root.is_object() || !root.contains("model") || !root.at("model").is_array()) return false;
        root["userdata"]["current"] = name;
        if (!writeJson(configPath, root)) return false;
        current = name;
        return true;
    } catch (const std::exception&) {
        return false;
    }
}
