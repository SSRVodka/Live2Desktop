#include "agent/config.h"
#include "agent/openai.h"
#include "tools/platform.h"
#include <nlohmann/json.hpp>
#include <fstream>
#include <cstdlib>
#include <regex>
#include <stdexcept>
using Json = nlohmann::json;
namespace {
void check(bool condition, const std::string& field) {
    if (!condition)
        throw std::invalid_argument("Invalid or missing " + field);
}
std::string required(const Json& j, const char* field) {
    check(j.contains(field) && j[field].is_string() && !j[field].get_ref<const std::string&>().empty(),
          field);
    return j.at(field);
}
bool validKey(std::string_view value) {
    return value.find_first_of("\r\n\0", 0, 3) == value.npos;
}
void parseEndpoint(const Json& j, Endpoint& service, bool live = false) {
    service.endpoint = required(j, "endpoint");
    service.model = required(j, "model");
    service.api_key = j.value("api_key", "");
    service.api_key_env = j.value("api_key_env", "");
    check(service.api_key.empty() || service.api_key_env.empty(), "credentials (choose api_key or api_key_env)");
    check(validKey(service.api_key) && validKey(service.api_key_env), "credential characters");
    service.timeoutMs = j.value("timeout_ms", service.timeoutMs);
    check(service.timeoutMs > 0, "timeout_ms");
    static const std::regex url(
        R"(^(http|https|ws|wss)://([a-zA-Z0-9._-]+|\[::1\])(:([0-9]{1,5}))?(/[^\s#]*)?$)");
    std::smatch match;
    check(std::regex_match(service.endpoint, match, url), "endpoint");
    const auto scheme = match[1].str(), host = match[2].str();
    check(live == (scheme == "ws" || scheme == "wss"), "endpoint protocol");
    check(scheme == "https" || scheme == "wss" || host == "localhost" || host == "127.0.0.1" ||
              host == "[::1]",
          "endpoint security");
    if (match[4].matched) {
        int port = std::stoi(match[4]);
        check(port > 0 && port <= 65535, "endpoint port");
    }
}
std::string readFile(const std::filesystem::path& path) {
    std::ifstream f(path, std::ios::binary);
    check(f.good(), "file " + path.u8string());
    return {std::istreambuf_iterator<char>(f), {}};
}
} // namespace
ModuleConfig ModuleConfig::load(const std::filesystem::path& file) {
    return parse(readFile(file), file.parent_path());
}
ModuleConfig ModuleConfig::parse(const std::string& text, std::filesystem::path base) {
    ModuleConfig out;
    std::string path = "settings";
    try {
        auto root = Json::parse(text);
        check(root.is_object(), "agent document");
        if (root.contains("schema_version")) {
            check(root.at("schema_version").is_number_integer() && root.at("schema_version") == 1,
                  "schema_version");
            check(root.contains("agent"), "agent");
        }
        if (root.contains("agent")) {
            auto document = root.at("agent");
            if (document.is_string()) {
                auto file = base / std::filesystem::u8path(document.get<std::string>());
                base = file.parent_path();
                document = Json::parse(readFile(file));
            }
            check(document.is_object() && !document.contains("agent"), "agent");
            root = std::move(document);
        }
        for (auto& [key, value] : root.items()) {
            static const std::set<std::string> fields{"model", "logging", "prompt", "context",
                                                      "skills", "tools", "mcp", "physical"};
            check(fields.count(key) && value.is_object(), "agent section " + key);
        }
        path = "prompt";
        auto prompt = root.value("prompt", Json::object());
        for (auto& file : prompt.value("files", std::vector<std::string>{}))
            out.llm.system_prompt += readFile(base / std::filesystem::u8path(file)) + "\n";
        out.llm.system_prompt += prompt.value("text", "");
        path = "skills.directories";
        for (auto& directory :
             root.value("skills", Json::object()).value("directories", std::vector<std::string>{}))
            out.skillRoots.push_back(base / std::filesystem::u8path(directory));
        path = "context";
        auto ctx = root.value("context", Json::object());
        auto compact = ctx.value("compact", Json::object());
        out.maxTokens = ctx.value("max_tokens", out.maxTokens);
        out.reserve = ctx.value("reserved_output_tokens", out.reserve);
        out.threshold = compact.value("threshold", out.threshold);
        out.target = compact.value("target", out.target);
        out.keepTurns = compact.value("preserve_recent_turns", out.keepTurns);
        check(out.maxTokens > out.reserve && out.reserve > 0 && out.keepTurns >= 0 && out.target > 0 &&
                  out.target < out.threshold && out.threshold <= 1,
              "token budget");
        path = "tools";
        auto tools = root.value("tools", Json::object());
        out.search = tools.value("history_search", Json::object()).value("enabled", true);
        out.shell = tools.value("shell", Json::object()).value("enabled", false) && agent::shellAvailable();
        out.screenshot = tools.value("screenshot", Json::object()).value("enabled", false);
#ifndef AGENT_SCREENSHOT
        out.screenshot = false;
#endif
        const auto deepseekSearch = tools.value("deepseek_search", Json::object());
        const auto deepseekFetch = tools.value("deepseek_fetch", Json::object());
        out.deepseek.search = deepseekSearch.value("enabled", false);
        out.deepseek.fetch = deepseekFetch.value("enabled", false);
        out.deepseek.endpoint = deepseekSearch.value(
            "endpoint", deepseekFetch.value("endpoint", out.deepseek.endpoint));
        out.deepseek.api_key_env = deepseekSearch.value(
            "api_key_env", deepseekFetch.value("api_key_env", ""));
        out.deepseek.api_key = deepseekSearch.value(
            "api_key", deepseekFetch.value("api_key", ""));
        check(out.deepseek.api_key.empty() || out.deepseek.api_key_env.empty(),
              "DeepSeek credentials (choose api_key or api_key_env)");
        check(validKey(out.deepseek.api_key) && validKey(out.deepseek.api_key_env),
              "DeepSeek credential characters");
        check(out.deepseek.endpoint.rfind("https://", 0) == 0 ||
                  out.deepseek.endpoint.rfind("http://127.0.0.1", 0) == 0 ||
                  out.deepseek.endpoint.rfind("http://localhost", 0) == 0,
              "DeepSeek endpoint");
        out.deepseek.timeoutMs = deepseekSearch.value(
            "timeout_ms", deepseekFetch.value("timeout_ms", out.deepseek.timeoutMs));
        out.deepseek.count = deepseekSearch.value("count", out.deepseek.count);
        out.deepseek.maxContentChars = deepseekFetch.value(
            "max_content_chars", deepseekSearch.value("max_content_chars", out.deepseek.maxContentChars));
        check(out.deepseek.timeoutMs > 0 && out.deepseek.count >= 1 && out.deepseek.count <= 50 &&
                  out.deepseek.maxContentChars > 0, "DeepSeek limits");
        if (root.contains("logging")) {
            using agent::EventLevel;
            path = "logging.event_level";
            static const std::map<std::string, EventLevel> levels = {{"off", EventLevel::Off},
                                                                     {"error", EventLevel::Error},
                                                                     {"warn", EventLevel::Warn},
                                                                     {"info", EventLevel::Info},
                                                                     {"debug", EventLevel::Debug}};
            const auto level = levels.find(root.at("logging").value("event_level", "info"));
            check(level != levels.end(), "level (use off, error, warn, info or debug)");
            out.eventLevel = level->second;
        }
        path = "model";
        if (root.contains("model") && root.at("model").value("enabled", true)) {
            const auto& j = root.at("model");
            parseEndpoint(j, out.llm);
            out.llm.stream = j.value("stream", true);
            out.llm.images = j.value("images", false);
            if (j.contains("extra_body")) {
                path += ".extra_body";
                const auto& extra = j.at("extra_body");
                check(extra.is_object(), "JSON object");
                for (auto key : agent::openai::reservedChatFields)
                    check(!extra.contains(key), std::string("reserved field ") + key);
                out.llm.extraBody = extra.dump();
            }
        }
        path = "mcp";
        if (out.llm && root.contains("mcp")) {
            const auto& m = root.at("mcp");
            out.enableMcp = m.value("enabled", false);
            const auto pinned = m.value("pinned_tools", Json::array());
            check(pinned.is_array(), "mcp.pinned_tools");
            for (const auto& name : pinned) {
                check(name.is_string() && !name.get<std::string>().empty(), "mcp.pinned_tools name");
                check(std::find(out.pinnedTools.begin(), out.pinnedTools.end(), name.get<std::string>()) ==
                          out.pinnedTools.end(),
                      "mcp.pinned_tools duplicate");
                out.pinnedTools.push_back(name.get<std::string>());
            }
            if (out.enableMcp) {
                const auto servers = m.value("servers", Json::object());
                check(servers.is_object(), "servers");
                for (const auto& [name, server] : servers.items()) {
                    if (!server.value("enabled", true))
                        continue;
                    auto& s = out.servers[name];
                    s.command = server.value("command", "");
                    s.url = server.value("url", "");
                    s.transport = server.value("transport", s.url.empty() ? "stdio" : "streamable_http");
                    s.auth_token_env = server.value("auth_token_env", "");
                    check((s.command.empty()) != (s.url.empty()), "command or url");
                    check((s.transport == "stdio" && !s.command.empty()) ||
                              ((s.transport == "streamable_http" || s.transport == "sse") && !s.url.empty()),
                          "transport");
                    if (!s.url.empty()) {
                        const bool https = s.url.rfind("https://", 0) == 0;
                        const bool loopback = s.url.rfind("http://localhost", 0) == 0 ||
                                              s.url.rfind("http://127.0.0.1", 0) == 0 ||
                                              s.url.rfind("http://[::1]", 0) == 0;
                        check((https || loopback) && s.url.find("://") != std::string::npos, "mcp url");
                    }
                    s.args = server.value("args", s.args);
                    s.env = server.value("env", s.env);
                    s.exclude_tools = server.value("exclude_tools", s.exclude_tools);
                }
            }
        }
        path = "physical";
        const auto physical = root.value("physical", Json::object());
        auto hearing = physical.value("hearing", Json::object());
        auto speech = physical.value("speech", Json::object());
        path = "physical.hearing.stt";
        if (hearing.value("enabled", false)) {
            auto& stt = out.stt;
            auto& j = hearing.at("stt");
            stt.mode = j.value("mode", "recording");
            stt.language = j.value("language", "");
            stt.automatic = j.value("server_vad", false);
            bool live = stt.mode == "realtime";
            check(live || stt.mode == "recording" || stt.mode == "sse", "mode");
            check(live || !stt.automatic, "server_vad");
            parseEndpoint(j, stt, live);
        }
        path = "physical.speech.tts";
        out.autoSpeak = speech.value("auto_speak", true);
        if (speech.value("enabled", false)) {
            auto& j = speech.at("tts");
            auto& tts = out.tts;
            tts.mode = j.value("mode", "wav");
            check(tts.mode == "wav" || tts.mode == "pcm" || tts.mode == "stream_wav", "mode");
            tts.voice = required(j, "voice");
            parseEndpoint(j, tts);
        }
    } catch (const Json::exception&) {
        throw std::invalid_argument("Malformed " + path);
    } catch (const std::invalid_argument& e) {
        throw std::invalid_argument(path + " - " + e.what());
    }
    return out;
}
std::vector<std::string> ModuleConfig::resolveCredentials() {
    std::vector<std::string> errors;
    auto resolve = [&](Endpoint& endpoint, const char* name) {
        if (endpoint.api_key_env.empty())
            return;
        const char* value = std::getenv(endpoint.api_key_env.c_str());
        if (value && *value && validKey(value))
            endpoint.api_key = value;
        else {
            errors.push_back(std::string(name) + " credential unavailable");
            endpoint.endpoint.clear();
        }
    };
    resolve(llm, "Chat");
    resolve(stt, "STT");
    resolve(tts, "TTS");
    if (deepseek.search || deepseek.fetch) {
        if (!deepseek.api_key_env.empty()) {
            const char* value = std::getenv(deepseek.api_key_env.c_str());
            if (value && *value && validKey(value))
                deepseek.api_key = value;
            else {
                errors.push_back("DeepSeek credential unavailable");
                deepseek.search = deepseek.fetch = false;
            }
        }
        if (deepseek.api_key.empty()) {
            errors.push_back("DeepSeek credential unavailable");
            deepseek.search = deepseek.fetch = false;
        }
    }
    if (!llm)
        enableMcp = false;
    return errors;
}
