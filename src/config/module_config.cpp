#include "config/module_config.h"
#include "interaction/openai.h"
#include <nlohmann/json.hpp>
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
bool enabled(const Json& j) {
    check(!j.contains("api_key"), "credential_env (use an environment variable)");
    return j.value("enabled", true);
}
void parseEndpoint(const Json& j, Endpoint& service, bool live = false) {
    service.endpoint = required(j, "endpoint");
    service.model = required(j, "model");
    service.credentialEnv = j.value("credential_env", "");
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
} // namespace
ModuleConfig ModuleConfig::parse(const std::string& text) {
    ModuleConfig out;
    std::string path = "settings";
    try {
        auto root = Json::parse(text);
        check(root.at("schema_version").is_number_integer() && root.at("schema_version") == 1,
              "schema_version");
        if (root.contains("logging")) {
            using interaction::EventLevel;
            path = "logging.event_level";
            static const std::map<std::string, EventLevel> levels = {
                {"off", EventLevel::Off}, {"error", EventLevel::Error}, {"warn", EventLevel::Warn},
                {"info", EventLevel::Info}, {"debug", EventLevel::Debug}};
            const auto level = levels.find(root.at("logging").value("event_level", "info"));
            check(level != levels.end(), "level (use off, error, warn, info or debug)");
            out.eventLevel = level->second;
        }
        if (root.contains("active_agent")) {
            path = "active_agent";
            const auto& profile = root.at("agents").at(required(root, "active_agent"));
            check(required(profile, "backend") == "builtin", "backend");
            path += ".chat";
            auto& j = profile.at("chat");
            if (enabled(j)) {
                parseEndpoint(j, out.llm);
                out.llm.system_prompt = j.value("system_prompt", "");
                out.llm.stream = j.value("stream", true);
                out.llm.images = j.value("images", false);
                if (j.contains("extra_body")) {
                    path += ".extra_body";
                    const auto& extra = j.at("extra_body");
                    check(extra.is_object(), "JSON object");
                    for (auto key : interaction::openai::reservedChatFields)
                        check(!extra.contains(key), std::string("reserved field ") + key);
                    out.llm.extraBody = extra.dump();
                }
            }
            path = "active_agent.mcp";
            if (out.llm && profile.contains("mcp")) {
                const auto& m = profile.at("mcp");
                out.enableMcp = m.value("enabled", false);
                if (out.enableMcp) {
                    out.host = m.value("listen_addr", out.host);
                    out.port = m.value("port", out.port);
                    check(!out.host.empty() && out.port > 0 && out.port <= 65535, "listener");
                    const auto servers = m.value("servers", Json::object());
                    check(servers.is_object(), "servers");
                    for (const auto& [name, server] : servers.items()) {
                        if (!server.value("enabled", true))
                            continue;
                        auto& s = out.servers[name];
                        s.command = required(server, "command");
                        s.args = server.value("args", s.args);
                        s.env = server.value("env", s.env);
                        s.exclude_tools = server.value("exclude_tools", s.exclude_tools);
                    }
                }
            }
        }
        path = "speech";
        if (root.contains("speech")) {
            const auto& speech = root.at("speech");
            check(speech.is_object(), "speech");
            path = "speech.stt";
            if (speech.contains("stt") && enabled(speech.at("stt"))) {
                auto& stt = out.stt;
                auto& j = speech.at("stt");
                stt.mode = j.value("mode", "recording");
                stt.language = j.value("language", "");
                stt.automatic = j.value("server_vad", false);
                bool live = stt.mode == "realtime";
                check(live || stt.mode == "recording" || stt.mode == "sse", "mode");
                check(live || !stt.automatic, "server_vad");
                parseEndpoint(j, stt, live);
            }
            path = "speech.tts";
            if (speech.contains("tts") && enabled(speech.at("tts"))) {
                auto& j = speech.at("tts");
                auto& tts = out.tts;
                tts.mode = j.value("mode", "wav");
                check(tts.mode == "wav" || tts.mode == "pcm" || tts.mode == "stream_wav", "mode");
                tts.voice = required(j, "voice");
                parseEndpoint(j, tts);
            }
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
        if (endpoint.credentialEnv.empty())
            return;
        const char* value = std::getenv(endpoint.credentialEnv.c_str());
        if (value && *value)
            endpoint.api_key = value;
        else {
            errors.push_back(std::string(name) + " credential unavailable");
            endpoint.endpoint.clear();
        }
    };
    resolve(llm, "Chat");
    resolve(stt, "STT");
    resolve(tts, "TTS");
    if (!llm)
        enableMcp = false;
    return errors;
}
