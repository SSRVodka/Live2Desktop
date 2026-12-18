#include "config/module_config.h"
#include "config/jsonFile.h"
#include "drivers/resourceLoader.h"
#include <QTemporaryDir>
#include <iostream>

int main() {
    QTemporaryDir dir;
    const auto file = dir.filePath("test.json").toStdString();
    auto data = nlohmann::json::parse(R"({
        "stt":{}, "tts":{}, "llm":{}, "mcp":{"enable":false},
        "mcpServers":{"example":{"enabled":false}}, "unknown":17,
        "model":["a","猫"], "systemtray":"tray.png"
    })");
    qputenv("LLM_API_KEY", "test-only");
    ModuleConfig settings;
    ModelCatalog catalog;
    if (!writeJson(file, data) || !settings.load(file) || settings.llm.api_key != "test-only" ||
        !catalog.load(file) || catalog.select("absent") || !catalog.select("猫"))
        return 1;
    data["userdata"]["current"] = "猫";
    if (readJson(file) != data) return 2;
    data["llm"]["api_key"] = "explicit";
    if (!writeJson(file, data) || !settings.load(file) || settings.llm.api_key != "explicit") return 3;
    if (!writeJson(file, nullptr) || settings.load(file) || settings.llm.api_key != "explicit" ||
        catalog.select("a") || catalog.current != "猫" || !readJson(file).is_null())
        return 4;
    return 0;
}
