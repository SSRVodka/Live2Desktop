#include "mcp.h"
#include <mcp_stdio_client.h>
#include <algorithm>

namespace agent {
bool McpRuntime::start(const ModuleConfig& settings) {
    if (!settings.enableMcp)
        return true;
    try {
        for (const auto& [id, config] : settings.servers) {
            std::string command = config.command;
            for (auto& arg : config.args)
                command += " " + arg;
            auto client = std::make_shared<mcp::stdio_client>(command, config.env);
            if (!client->initialize(id, mcp::MCP_VERSION))
                throw std::runtime_error("MCP initialization failed");
            for (auto& tool : client->get_tools()) {
                const auto& exclude = config.exclude_tools;
                if (std::find(exclude.begin(), exclude.end(), tool.name) != exclude.end())
                    continue;
                if (!clients.emplace(tool.name, client).second)
                    throw std::runtime_error("Duplicate tool");
                auto spec = tool.to_json();
                definitions[tool.name] = {spec.value("description", ""), spec.at("inputSchema").dump()};
            }
        }
        return true;
    } catch (...) {
        definitions.clear();
        clients.clear();
        return false;
    }
}
std::string McpRuntime::call(const std::string& name, const std::string& arguments) {
    return clients.at(name)
        ->call_tool(name, mcp::json::parse(arguments))
        .value("content", mcp::json::array())
        .dump();
}
} // namespace agent
