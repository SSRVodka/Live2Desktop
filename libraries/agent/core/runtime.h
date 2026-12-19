#pragma once
#include "agent/runtime.h"
#include "tools/mcp.h"
#include <future>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <unordered_map>
#include <limits>
struct sqlite3;
namespace agent {
class History {
    sqlite3* db = nullptr;
    std::filesystem::path assets;
    std::string conversation;

  public:
    uint64_t covered = 0;
    std::string checkpoint;
    std::map<uint64_t, std::string> continuation;
    History(const ModuleConfig&, const std::string&, std::vector<Message>&);
    ~History();
    void save(const std::vector<Message>&, size_t);
    void compact(uint64_t, std::string);
    void clear();
};
struct Skill {
    std::filesystem::path path;
    std::string description;
};
struct Http {
    virtual ~Http() = default;
    virtual void poll() = 0;
    static std::unique_ptr<Http> start(Session&, Operation, const LLMConfig&, std::string, bool);
};
using Clock = std::chrono::steady_clock;
class ScreenCapture;
inline void validateConversationId(const std::string& id) {
    if (id.empty() || id.size() > 128 ||
        id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_") != id.npos)
        throw std::invalid_argument("Invalid conversation ID");
}
struct AgentResources {
    std::shared_ptr<ScreenCapture> capture;
    std::set<std::string> open;
};
class Runtime {
    Session& session;
    ModuleConfig config;
    History repository;
    McpRuntime mcp;
    std::map<std::string, Skill> skills;
    std::map<std::string, std::string> activeSkills;
    std::shared_ptr<ScreenCapture> capture;
    bool available(const std::string&) const;
    std::map<std::string, Tool> registry;
    std::set<std::string> builtIn;
    std::deque<std::string> retained;
    struct SearchPage {
        std::string cursor, query;
        std::vector<std::string> catalog;
        size_t offset;
    };
    std::deque<SearchPage> pages;
    std::vector<std::string> catalog() const;
    ToolResult discover(std::string query, const std::string& cursor);
    std::unique_ptr<Http> http;
    std::mutex postMutex;
    std::deque<std::function<void(Session&)>> posted;
    struct Job {
        Request request;
        Tool tool;
        std::atomic<bool> cancel{false};
        Operation batch = 0;
        size_t index = 0;
        uint64_t revision = 0;
        Clock::time_point deadline;
        std::future<std::pair<Decision, std::string>> checks;
        std::future<ToolResult> task;
        bool waiting = false, terminal = false, user = false;
        size_t historyStart = std::numeric_limits<size_t>::max();
        size_t historyIndex = std::numeric_limits<size_t>::max();
    };
    std::map<Operation, std::unique_ptr<Job>> jobs;
    size_t resultStart = 0;
    size_t remaining = 0;
    unsigned rounds = 0;
    void discoverSkills();
    void builtins();
    bool pinned(const std::string&) const;
    void retainPinned();
    std::string activate(const std::string&);
    std::vector<std::string> commandSuggestions(const std::string&) const;
    bool validateTool(const std::string&, const std::string&, std::string&) const;
    bool callUserTool(const std::string&, const std::string&, const std::string&, std::string&);
    std::string definitions() const;
    std::string prompt() const;
    std::vector<Message> context(bool force, const std::string& tools);
    Operation schedule(std::string, std::string, Operation, size_t, const Request* parent = nullptr,
                       Operation forced = 0, bool user = false,
                       size_t historyStart = std::numeric_limits<size_t>::max(),
                       size_t historyIndex = std::numeric_limits<size_t>::max());
    void execute(Job&);
    void complete(Job&, Status, ToolResult);
    void step(Job&);
    ToolResult local(const Request&);

  public:
    bool ready = true;
    std::string reasoning;
    Runtime(Session&, const ModuleConfig&);
    ~Runtime();
    friend class Session;
    void request();
    void run(std::vector<ToolCall>);
    void endTurn();
    void cancel();
    void poll();
};
} // namespace agent
