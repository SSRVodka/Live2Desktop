#pragma once
#include <string>
#include <vector>
#include "utils/consts.h"

struct ModelCatalog {
    std::vector<std::string> models;
    std::string current;
    std::string trayIcon;

    bool load(const std::string& path = CONFIG_FILE_PATH);
    bool select(const std::string& name);

  private:
    std::string configPath;
};
