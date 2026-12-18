#pragma once
#include "config.h"
#include "session.h"
namespace agent {
struct Conversation {
    std::string id, title;
};

class Agent {
    ModuleConfig settings;
    Hooks registrations;
    std::shared_ptr<AgentResources> resources;

  public:
    explicit Agent(ModuleConfig options = {});
    static Agent open(const std::filesystem::path& file, std::filesystem::path data = {});
    // Saved conversations require a data directory. Close a session before deleting it.
    std::vector<Conversation> conversations() const;
    Conversation createConversation(std::string title);
    void renameConversation(const std::string& id, std::string title);
    void deleteConversation(const std::string& id);
    Hooks& hooks() { return registrations; }
    std::unique_ptr<Session> openSession(std::string conversation, SessionServices* devices = nullptr,
                                         ModelProvider* provider = nullptr);
};
} // namespace agent
