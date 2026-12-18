#pragma once
#include "session.h"
#include <utility>
namespace interaction {
// A remote agent receives only new inputs and executes its own tools. The local snapshot
// is a view for the host. A transport posts received frames back to the session executor.
class RemoteAgent final : public IAgentBackend {
  public:
    using Send = std::function<void(const std::string&, Operation, const Message&)>;
    using Cancel = std::function<void(const std::string&, Operation)>;
    RemoteAgent(std::string conversation, Capabilities capabilities, Send send, Cancel cancel = {},
                std::vector<Message> view = {})
        : conversation(std::move(conversation)), caps(capabilities), send(std::move(send)),
          stop(std::move(cancel)) {
        history = std::move(view);
    }
    Capabilities capabilities() const override { return caps; }
    void request(Operation id, const std::vector<Message>& messages) override {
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
} // namespace interaction
