#pragma once
#include "config/module_config.h"
#include <mcp.cpp/include/mcp_server.h>
#include <mcp.cpp/include/mcp_stdio_client.h>
#include <memory>
#include <future>

class McpRuntime {
  public:
    ~McpRuntime();
    bool start(const ModuleConfig& settings);
    std::vector<mcp::tool> tools() const;
    std::string call(const std::string& name, const std::string& arguments);

  private:
    std::map<std::string, std::shared_ptr<mcp::stdio_client>> clients;
    std::unique_ptr<mcp::server> server;
    std::future<bool> listener;
};
