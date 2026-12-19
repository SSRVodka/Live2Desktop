#include "mcp.h"
#include <mcp_client.h>
#include <mcp_sse_client.h>
#include <mcp_stdio_client.h>
#include <mcp_streamable_http_client.h>
#include <algorithm>
#include <cstdlib>
#include <stdexcept>

namespace agent {
namespace {
void configure_auth(const ServerConfig& config, const std::shared_ptr<mcp::client>& client) {
    if (config.auth_token_env.empty())
        return;
    const char* token = std::getenv(config.auth_token_env.c_str());
    if (!token || !*token)
        throw std::runtime_error("MCP authentication credential unavailable");
    if (auto http = std::dynamic_pointer_cast<mcp::streamable_http_client>(client))
        http->set_auth_token(token);
    else if (auto sse = std::dynamic_pointer_cast<mcp::sse_client>(client))
        sse->set_auth_token(token);
}
}

bool McpRuntime::start(const ModuleConfig& settings) {
    if (!settings.enableMcp)
        return true;
    try {
        for (const auto& [id, config] : settings.servers) {
            std::shared_ptr<mcp::client> client;
            if (!config.url.empty()) {
                if (config.transport == "streamable_http") {
                    client = std::make_shared<mcp::streamable_http_client>(config.url);
                } else if (config.transport == "sse") {
                    client = std::make_shared<mcp::sse_client>(config.url);
                } else {
                    throw std::runtime_error("Unsupported MCP transport");
                }
            } else {
                if (config.transport != "stdio")
                    throw std::runtime_error("MCP stdio transport requires command");
                std::string command = config.command;
                for (const auto& arg : config.args)
                    command += " " + arg;
                client = std::make_shared<mcp::stdio_client>(command, config.env);
            }
            configure_auth(config, client);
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
