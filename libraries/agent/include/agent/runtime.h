#pragma once
#include "config.h"
#include "session.h"
namespace agent {
class Agent {
    ModuleConfig settings;
    Hooks registrations;

  public:
    explicit Agent(ModuleConfig options = {}) : settings(std::move(options)) {}
    static Agent open(const std::filesystem::path& file, std::filesystem::path data = {});
    Hooks& hooks() { return registrations; }
    std::unique_ptr<Session> openSession(std::string conversation, SessionServices* devices = nullptr,
                                         ModelProvider* provider = nullptr);
};
} // namespace agent
