#pragma once
#include <string>
#include <vector>
#include "utils/consts.h"

std::string modelMetadata(const std::string& name);

struct ModelCatalog {
    std::vector<std::string> models;
    std::string current;
    std::string trayIcon;

    bool load(const std::string& path = CONFIG_FILE_PATH);
    bool select(const std::string& name);
};
