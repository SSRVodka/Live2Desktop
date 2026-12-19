#pragma once
#include "agent/config.h"
#include <memory>
namespace mcp {
class client;
}
namespace agent {
class McpRuntime {
    std::map<std::string, std::shared_ptr<mcp::client>> clients;

  public:
    std::map<std::string, std::pair<std::string, std::string>> definitions;
    bool start(const ModuleConfig&);
    std::string call(const std::string&, const std::string&);
};
} // namespace agent
