#include "drivers/resourceLoader.h"
#include "config/jsonFile.h"
#include "config/paths.h"
#include <algorithm>

std::string modelMetadata(const std::string& name) {
    const auto file = paths::modelOverride(QString::fromStdString(name));
    if (QFile::exists(file))
        return file.toStdString();
    return RESOURCE_ROOT_DIR + name + "/" + name + ".model3.json";
}

bool ModelCatalog::load(const std::string& path) {
    try {
        const auto root = readJson(path);
        ModelCatalog next;
        next.trayIcon = RESOURCE_ROOT_DIR + root.at("systemtray").get<std::string>();
        next.models = root.at("model").get<std::vector<std::string>>();
        if (next.models.empty() || std::any_of(next.models.begin(), next.models.end(), [](const auto& name) {
                return name.empty() || name == "." || name == ".." || name.find_first_of("/\\:") != name.npos;
            }))
            return false;
        next.current = paths::state().value("avatar/character").toString().toStdString();
        if (std::find(next.models.begin(), next.models.end(), next.current) == next.models.end())
            next.current = next.models.front();
        *this = std::move(next);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

bool ModelCatalog::select(const std::string& name) {
    if (std::find(models.begin(), models.end(), name) == models.end())
        return false;
    auto settings = paths::state();
    settings.setValue("avatar/character", QString::fromStdString(name));
    settings.sync();
    if (settings.status() != QSettings::NoError)
        return false;
    current = name;
    return true;
}
