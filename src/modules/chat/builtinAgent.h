#pragma once
#include "interaction/session.h"
#include "config/module_config.h"
#include <QObject>
#include <QThreadPool>
#include <memory>
#include <atomic>

namespace Chat {
class Client;
}
class McpRuntime;

class BuiltinAgent final : public QObject, public interaction::IAgentBackend {
  public:
    BuiltinAgent();
    ~BuiltinAgent() override;
    void start(interaction::Session&, const ModuleConfig&);
    bool toolsReady() const { return mcpReady; }
    interaction::Capabilities capabilities() const override { return caps; }
    void request(interaction::Operation, const std::vector<interaction::Message>&) override;
    void cancelRequest() override;
    void runTools(interaction::Operation, std::vector<interaction::ToolCall>) override;

  private:
    interaction::Session* target = nullptr;
    interaction::Capabilities caps;
    std::unique_ptr<McpRuntime> mcp;
    std::unique_ptr<Chat::Client> chat;
    std::atomic<interaction::Operation> activeBatch{0};
    QThreadPool workers;
    bool mcpReady = false;
};
