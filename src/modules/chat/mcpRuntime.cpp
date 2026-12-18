#include "modules/chat/mcpRuntime.h"
#include <algorithm>
#include "utils/consts.h"
#include <QTcpSocket>

McpRuntime::~McpRuntime() {
    if (server) server->stop();
    if (listener.valid()) listener.wait();
}

bool McpRuntime::start(const ModuleConfig& settings) {
    if (!settings.enableMcp) return true;
    try {
        decltype(clients) backends;
        auto frontend = std::make_unique<mcp::server>(settings.host, settings.port,
                                                      appName " Frontend MCP Server", mcp::MCP_VERSION);
        frontend->set_capabilities({{"tools", mcp::json::object()}});
        for (const auto& [id, config] : settings.servers) {
            std::string command = config.command;
            for (const auto& arg : config.args)
                command += " " + arg;
            auto client = std::make_shared<mcp::stdio_client>(command, config.env);
            if (!client->initialize(id, mcp::MCP_VERSION)) return false;
            for (const auto& tool : client->get_tools()) {
                const auto& exclude = config.exclude_tools;
                if (std::find(exclude.begin(), exclude.end(), tool.name) != exclude.end()) continue;
                if (!backends.emplace(tool.name, client).second) return false;
                frontend->register_tool(
                    tool, [client, name = tool.name](const mcp::json& params, const std::string&) {
                        return client->call_tool(name, params);
                    });
            }
        }
        // Own the listener so shutdown does not wait for the SDK's periodic maintenance sleep.
        auto task = std::async(std::launch::async, [ptr = frontend.get()] { return ptr->start(true); });
        QTcpSocket probe;
        for (int attempt = 0; attempt < 10; ++attempt) {
            if (task.wait_for(std::chrono::milliseconds(10)) == std::future_status::ready) return false;
            probe.connectToHost(QString::fromStdString(settings.host), settings.port);
            if (probe.waitForConnected(100)) break;
            probe.abort();
            if (attempt == 9) {
                frontend->stop();
                return false;
            }
        }
        if (task.wait_for(std::chrono::milliseconds(0)) == std::future_status::ready) return false;
        listener = std::move(task);
        clients = std::move(backends);
        server = std::move(frontend);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

std::vector<mcp::tool> McpRuntime::tools() const {
    return server ? server->get_tools() : std::vector<mcp::tool>{};
}

std::string McpRuntime::call(const std::string& name, const std::string& arguments) {
    const auto found = clients.find(name);
    if (found == clients.end()) return "Tool failed: unknown tool " + name;
    const auto& client = found->second;
    const auto result = client->call_tool(name, mcp::json::parse(arguments));
    return result.value("content", mcp::json::array()).dump();
}
