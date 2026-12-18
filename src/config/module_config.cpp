#include "config/module_config.h"
#include "config/jsonFile.h"
#include <cstdlib>

bool ModuleConfig::load(const std::string& file) {
    try {
        const auto root = readJson(file);
        ModuleConfig next;
        const auto& stt = root.at("stt");
        const auto& tts = root.at("tts");
        const auto& llm = root.at("llm");
        const std::string prefix = MODULE_STT_MODEL_LOCAL_PROTOCOL;
        const auto path = stt.value("model", "");
        if (!path.empty() && path.compare(0, prefix.size(), prefix) != 0) return false;
        next.model = path.substr(std::min(prefix.size(), path.size()));
        next.language = stt.value("language", next.language);
        next.tts.server_url = tts.value("server_url", "");
        next.tts.api_key = tts.value("api_key", "");
        next.tts.model = tts.value("model", "");
        next.tts.voice = tts.value("voice", "");
        next.llm.model = llm.value("model", next.llm.model);
        next.llm.system_prompt = llm.value("system_prompt", next.llm.system_prompt);
        next.llm.base_url = llm.value("base_url", next.llm.base_url);
        next.llm.stream = llm.value("stream", false);
        next.llm.enable_thinking = llm.value("enable_thinking", false);
        const char* key = std::getenv("LLM_API_KEY");
        if (!key) key = std::getenv("OPENAI_API_KEY");
        next.llm.api_key = llm.value("api_key", key ? key : "");

        if (root.contains("mcp")) {
            const auto& mcp = root.at("mcp");
            next.enableMcp = mcp.value("enable", true);
            next.host = mcp.value("listen_addr", next.host);
            next.port = mcp.value("server_port", next.port);
        }
        if (next.enableMcp && (next.host.empty() || next.port < 1 || next.port > 65535)) return false;
        if (next.enableMcp && root.contains("mcpServers")) {
            if (!root.at("mcpServers").is_object()) return false;
            for (const auto& [name, item] : root.at("mcpServers").items()) {
                if (!item.value("enabled", true)) continue;
                auto& server = next.servers[name];
                server.command = item.at("command").get<std::string>();
                server.args = item.value("args", server.args);
                server.env = item.value("env", server.env);
                server.exclude_tools = item.value("exclude_tools", server.exclude_tools);
            }
        }
        *this = std::move(next);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}
