#pragma once
#include "agent/runtime.h"

// Live2Desktop owns the title policy. Each request is a separate, transient text session.
class ConversationTitles {
  public:
    explicit ConversationTitles(const LLMConfig&);
    void expect(const agent::Conversation&);
    void watch(agent::Session&, const std::string& title);
    void cancel(const std::string& id);
    void discardReply(const std::string& id) { requests.erase(id); }
    std::vector<agent::Conversation> poll();

  private:
    ModuleConfig options;
    std::map<std::string, std::unique_ptr<agent::Session>> requests;
};
