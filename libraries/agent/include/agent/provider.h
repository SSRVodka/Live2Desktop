#pragma once
#include "session.h"
#include <utility>
namespace agent {
// A remote agent receives only new inputs and executes its own tools. The local snapshot
// is a view for the host. A transport posts received frames back to the session executor.
class CallbackProvider final : public ModelProvider {
  public:
    using Send = std::function<void(const std::string&, Operation, const Message&)>;
    using Cancel = std::function<void(const std::string&, Operation)>;
    CallbackProvider(std::string conversation, Capabilities capabilities, Send send, Cancel cancel = {})
        : conversation(std::move(conversation)), caps(capabilities), send(std::move(send)),
          stop(std::move(cancel)) {}
    Capabilities capabilities() const override { return caps; }
    void request(Operation id, const ModelRequest& input) override {
        const auto& messages = input.messages;
        active = id;
        send(conversation, id, messages.back());
    }
    void cancelRequest() override {
        if (stop)
            stop(conversation, active);
    }
    bool ownsTools() const override { return true; }

  private:
    std::string conversation;
    Capabilities caps;
    Send send;
    Cancel stop;
    Operation active = 0;
};
} // namespace agent
