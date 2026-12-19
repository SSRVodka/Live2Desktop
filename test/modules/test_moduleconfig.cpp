#include "../profile.h"
#include "agent/config.h"
#include "config/jsonFile.h"
#include "drivers/resourceLoader.h"
#include <fstream>
#include <iostream>
#define CHECK(x)                                                                                             \
    do {                                                                                                     \
        if (!(x)) {                                                                                          \
            std::cerr << __LINE__ << " " << #x << "\n";                                                      \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (0)
int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    TestProfile dir;
    CHECK(dir.isValid());
    const auto file = dir.filePath("test.json").toStdString();
    using Json = nlohmann::json;
    auto catalogData = Json::parse(R"({"model":["a","猫"],"systemtray":"tray.png","unknown":17})");
    ModelCatalog catalog;
    CHECK(writeJson(file, catalogData) && catalog.load(file) && !catalog.select("absent") &&
          catalog.select("猫"));
    CHECK(readJson(file) == catalogData);
    ModelCatalog restored;
    CHECK(restored.load(file) && restored.current == "猫");
    catalogData["model"] = {"a"};
    CHECK(writeJson(file, catalogData) && restored.load(file) && restored.current == "a");
    CHECK(writeJson(file, nullptr) && !restored.load(file) && restored.current == "a");
    const auto base = std::filesystem::u8path(dir.path().toStdString());
    const auto folder = base / std::filesystem::u8path("配置");
    std::filesystem::create_directory(folder);
    std::ofstream(folder / "agent.json") << R"({"prompt":{"files":["提示.md"]},"skills":{"directories":["skills"]}})";
    std::ofstream(folder / std::filesystem::u8path("提示.md")) << "Hello";
    auto external = ModuleConfig::parse(R"({"agent":"配置/agent.json"})", base);
    CHECK(external.llm.system_prompt == "Hello\n" && external.skillRoots.at(0) == folder / "skills");
    Json j = {{"schema_version", 1}, {"agent", Json::object()}};
    CHECK(!ModuleConfig::parse(j.dump()).llm);
    auto rejected = [&] {
        try {
            ModuleConfig::parse(j.dump());
            return false;
        } catch (const std::invalid_argument&) {
            return true;
        }
    };
    j["schema_version"] = 2;
    CHECK(rejected());
    j["schema_version"] = 1;
    j["agent"]["logging"]["event_level"] = "everything";
    CHECK(rejected());
    j["agent"]["logging"]["event_level"] = "debug";
    CHECK(ModuleConfig::parse(j.dump()).eventLevel == agent::EventLevel::Debug);
    j["agent"]["model"] = Json::object();
    CHECK(rejected());
    auto& a = j["agent"];
    a["model"] = {
        {"model", "chat"}, {"endpoint", "https://example.org/chat"}, {"api_key_env", "L2D_TEST_TOKEN"}};
    a["mcp"] = {{"enabled", true}, {"servers", {{"disabled", {{"enabled", false}}}}}};
    CHECK(ModuleConfig::parse(j.dump()).llm.extraBody == "{}");
    auto& extra = a["model"]["extra_body"];
    extra = Json::array();
    CHECK(rejected());
    for (auto field : {"model", "messages", "stream", "tools", "api_key", "api_key_env"}) {
        extra = {{field, "override"}};
        CHECK(rejected());
    }
    extra = Json::parse(R"({"reasoning_effort":"low","options":{"flags":[true,false]}})");
    auto config = ModuleConfig::parse(j.dump());
    CHECK(Json::parse(config.llm.extraBody) == extra);
    CHECK(config.enableMcp && config.servers.empty() && config.llm.api_key.empty());
    a["tools"]["deepseek_search"] = {{"enabled", true}, {"api_key", "deepseek-test"}};
    a["tools"]["deepseek_fetch"] = {{"enabled", true}};
    a["mcp"]["pinned_tools"] = {"calendar_list"};
    auto deepseek = ModuleConfig::parse(j.dump());
    CHECK(deepseek.deepseek.search && deepseek.deepseek.fetch &&
          deepseek.deepseek.api_key == "deepseek-test" &&
          deepseek.pinnedTools == std::vector<std::string>{"calendar_list"});
    a["tools"]["deepseek_search"]["api_key_env"] = "L2D_TEST_TOKEN";
    CHECK(rejected());
    a["tools"]["deepseek_search"].erase("api_key_env");
    qunsetenv("L2D_TEST_TOKEN");
    CHECK(!config.resolveCredentials().empty() && !config.llm && !config.enableMcp);
    qputenv("L2D_TEST_TOKEN", "private-test-key");
    auto active = ModuleConfig::parse(j.dump());
    CHECK(active.resolveCredentials().empty() && active.llm.api_key == "private-test-key" && !active.tts);
    CHECK(active.llm.model == "chat");
    a["model"]["api_key"] = "direct-chat";
    CHECK(rejected());
    a["model"]["api_key_env"] = "";
    auto direct = ModuleConfig::parse(j.dump());
    CHECK(direct.resolveCredentials().empty() && direct.llm.api_key == "direct-chat");
    a["model"]["api_key"] = "bad\r\nheader";
    CHECK(rejected());
    a.erase("model");
    auto& physical = a["physical"];
    auto& stt = physical["hearing"]["stt"];
    stt = {{"model", "test"}, {"endpoint", "http://example.org/input"}};
    CHECK(!ModuleConfig::parse(j.dump()).stt);
    physical["hearing"]["enabled"] = true;
    CHECK(rejected());
    stt["endpoint"] = "http://127.0.0.1:8081/input";
    CHECK(ModuleConfig::parse(j.dump()).stt && active.llm && !active.stt);
    physical["speech"] = {
        {"enabled", true},
        {"auto_speak", false},
        {"tts", {{"model", "test"}, {"endpoint", "https://example.org/speech"}, {"voice", "sample"}}}};
    CHECK(ModuleConfig::parse(j.dump()).tts && !ModuleConfig::parse(j.dump()).autoSpeak);
    auto& tts = physical["speech"]["tts"];
    tts["api_key"] = "direct-tts";
    stt["api_key_env"] = "L2D_TEST_TOKEN";
    auto speech = ModuleConfig::parse(j.dump());
    CHECK(speech.resolveCredentials().empty() && speech.tts.api_key == "direct-tts" &&
          speech.stt.api_key == "private-test-key");
    tts["api_key_env"] = "L2D_TEST_TOKEN";
    CHECK(rejected());
    tts.erase("api_key");
    stt["api_key"] = "direct-stt";
    CHECK(rejected());
    stt.erase("api_key_env");
    speech = ModuleConfig::parse(j.dump());
    CHECK(speech.resolveCredentials().empty() && speech.stt.api_key == "direct-stt" &&
          speech.tts.api_key == "private-test-key");
    CHECK(writeJson(file, j) && readJson(file).dump().find("private-test-key") == std::string::npos);
}
