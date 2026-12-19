#include "agent/runtime.h"
#include "../tools/platform.h"
#include "agent/openai.h"
#include <nlohmann/json.hpp>
#include <fstream>
#include <future>
#include <iostream>
#include <thread>
#include <stdexcept>
using namespace agent;
using Json = nlohmann::json;
using namespace std::chrono_literals;
namespace fs = std::filesystem;
#define CHECK(x)                                                                                             \
    do {                                                                                                     \
        if (!(x))                                                                                            \
            throw std::runtime_error(std::to_string(__LINE__) + " " #x);                                     \
    } while (false)
struct Host : ModelProvider, SessionServices {
    Operation current = 0;
    int spoken = 0;
    std::vector<Message> input;
    std::string prompt, tools;
    Capabilities capabilities() const override { return {true, true}; }
    void request(Operation id, const ModelRequest& data) override {
        current = id;
        input = data.messages;
        prompt = data.prompt;
        tools = data.tools;
    }
    void cancelRequest() override {}
    bool speechEnabled() const override { return true; }
    void speak(Operation, const std::string&) override { ++spoken; }
};
template <class F> void until(Session& s, F done) {
    auto end = std::chrono::steady_clock::now() + 4s;
    do {
        s.poll();
        s.hooks().drain();
        if (done())
            return;
        std::this_thread::sleep_for(1ms);
    } while (std::chrono::steady_clock::now() < end);
    throw std::runtime_error("timeout");
}
Outcome invoke(Session& s, std::string name, std::string args = "{}") {
    std::vector<Outcome> results;
    auto sub = s.hooks().after(name, [&](auto& o) { results.push_back(o); });
    auto id = s.invoke(name, args);
    until(s, [&] { return !results.empty(); });
    CHECK(results.size() == 1 && results.front().id == id);
    return results.front();
}
void policies() {
    Host host;
    Agent owner;
    auto s = owner.openSession("one", &host, &host);
    auto other = owner.openSession("two", &host, &host);
    int all = 0, local = 0, started = 0;
    Operation pending = 0;
    auto global = owner.hooks().on(Kind::TextDelta, [&](auto&) { ++all; });
    Subscription once;
    once = s->hooks().on(Kind::TextDelta, [&](auto&) {
        ++local;
        once.reset();
    });
    auto progress = s->hooks().on([&](auto& e) {
        if (e.kind == Kind::ApprovalRequested)
            pending = e.operation;
        if (e.kind == Kind::ToolStarted)
            ++started;
    });
    for (auto p : {s.get(), other.get()}) {
        CHECK(p->submit("test"));
        p->chunk(host.current, "a");
        p->chunk(host.current, "b");
        p->reply(host.current, "");
        p->hooks().drain();
    }
    CHECK(all == 4 && local == 1);
    std::atomic<int> executed{0};
    CHECK(s->addTool({"test", "", R"({"required":["value"],"properties":{"value":{"type":"integer"}}})",
                      [&](auto& args, auto&) {
                          ++executed;
                          return ToolResult{args};
                      }}));
    CHECK(s->addTool({"extra", "Extra tool", "{}", [](auto&, auto&) { return ToolResult{}; }}));
    CHECK(s->submit("discover"));
    CHECK(host.tools.find("discover_tools") != std::string::npos &&
          host.tools.find("Extra tool") == std::string::npos);
    s->reply(host.current, "", {{"discover", "discover_tools", R"({"query":"extra"})"}});
    until(*s, [&] { return !s->usingTools(); });
    auto matches = Json::parse(host.input.back().text).at("matches");
    CHECK(matches.size() == 1 && matches[0]["name"] == "extra" && matches[0]["parameters"].is_object());
    CHECK(host.tools.find("Extra tool") == std::string::npos);
    s->reply(host.current, "", {{"use", "extra", "{}"}});
    until(*s, [&] { return !s->usingTools(); });
    CHECK(host.tools.find("Extra tool") != std::string::npos);
    s->reply(host.current, "done");
    CHECK(s->submit("next turn") && host.tools.find("Extra tool") != std::string::npos);
    s->reply(host.current, "done");
    s->hooks().drain();
    started = 0;
    auto policy = owner.hooks().before(
        "test",
        [](auto& r) { return r.arguments == R"({"value":2})" ? Decision::RequireApproval : Decision::Deny; },
        Phase::Policy);
    auto first = owner.hooks().before("test", [](auto& r) {
        r.arguments = "first";
        return Decision::Allow;
    });
    auto second = s->hooks().before("test", [](auto& r) {
        if (r.arguments != "first")
            return Decision::Deny;
        r.arguments = R"({"value":2})";
        return Decision::Allow;
    });
    std::vector<Outcome> outcomes;
    auto audit = s->hooks().after("test", [&](auto& r) { outcomes.push_back(r); });
    auto request = [&] {
        auto id = s->invoke("test");
        until(*s, [&] { return pending == id; });
        return id;
    };
    auto id = request();
    CHECK(s->approve(id, true) && !s->approve(id, true));
    until(*s, [&] { return outcomes.size() == 1; });
    CHECK(executed == 1 && outcomes.back().status == Status::Completed);
    id = request();
    s->cancelOperation(id);
    CHECK(!s->approve(id, true));
    id = request();
    policy.reset();
    CHECK(s->approve(id, true));
    s->hooks().drain();
    CHECK(outcomes.size() == 3 && outcomes[1].status == Status::Cancelled &&
          outcomes[2].status == Status::Denied);
    auto approve = s->hooks().before("test", [](auto&) { return Decision::RequireApproval; });
    auto deny = owner.hooks().before("test", [](auto&) { return Decision::Deny; }, Phase::Policy);
    CHECK(invoke(*s, "test").status == Status::Denied && pending == id);
    approve.reset();
    deny.reset();
    auto invalid = s->hooks().before("test", [](auto& r) {
        r.arguments = "{}";
        return Decision::Allow;
    });
    CHECK(invoke(*s, "test").status == Status::Denied);
    invalid.reset();
    auto fail = s->hooks().before("test", [](auto&) -> Decision { throw 1; });
    CHECK(invoke(*s, "test").status == Status::Denied && executed == 1 && started == 1);
}
void disclosure() {
    Agent owner;
    Host host;
    auto one = owner.openSession("one", &host, &host);
    auto two = owner.openSession("two", &host, &host);
    auto add = [](Session& s, int i) {
        CHECK(s.addTool({"item" + std::to_string(i), "Catalog entry " + std::to_string(i), "{}",
                         [](auto&, auto&) { return ToolResult{"ok"}; }}));
    };
    auto schemas = [&](Session& s) {
        CHECK(s.submit("list"));
        auto result = Json::parse(host.tools);
        s.reply(host.current, "ok");
        return result;
    };
    add(*one, 0);
    auto initial = schemas(*one);
    CHECK(initial.size() == 2 && initial.dump().find("item0") != std::string::npos);
    for (int i = 1; i < 17; ++i)
        add(*one, i);
    for (int i = 0; i < 17; ++i)
        add(*two, i);
    auto page = Json::parse(invoke(*one, "discover_tools", R"({"query":"CATALOG entry"})").result);
    CHECK(page["matches"].size() == 4);
    auto cursor = Json{{"cursor", page.at("next_cursor")}}.dump();
    CHECK(invoke(*two, "discover_tools", cursor).status == Status::Failed);
    auto next = Json::parse(invoke(*one, "discover_tools", cursor).result);
    CHECK(next["matches"].size() == 4 && page["matches"][3]["name"] < next["matches"][0]["name"]);
    auto exact = Json::parse(invoke(*one, "discover_tools", R"({"query":"ITEM1"})").result);
    CHECK(exact["matches"][0]["name"] == "item1");
    add(*one, 17);
    CHECK(invoke(*one, "discover_tools", cursor).status == Status::Failed);
    auto deny = one->hooks().before("item0", [](auto&) { return Decision::Deny; });
    CHECK(invoke(*one, "item0").status == Status::Denied && schemas(*one).size() == 2);
    deny.reset();
    for (int i = 0; i < 16; ++i)
        CHECK(invoke(*one, "item" + std::to_string(i)).status == Status::Completed);
    CHECK(invoke(*one, "item0").status == Status::Completed);
    CHECK(invoke(*one, "item16").status == Status::Completed);
    auto retained = schemas(*one);
    CHECK(retained.size() == 18 && retained == schemas(*one) && schemas(*two).size() == 2);
    for (auto& item : retained)
        CHECK(item["function"]["name"] != "item1");
    CHECK(one->submit("/clear") && schemas(*one).size() == 2);
}
void approvalScope() {
    Agent owner;
    auto policy = owner.hooks().before("history_search", [](auto&) { return Decision::RequireApproval; });
    auto one = owner.openSession("one");
    auto two = owner.openSession("two");
    Operation first = 0, second = 0;
    auto observe = owner.hooks().on(Kind::ApprovalRequested,
                                    [&](auto& e) { (e.session == "one" ? first : second) = e.operation; });
    one->invoke("history_search");
    two->invoke("history_search");
    until(*one, [&] { return first; });
    until(*two, [&] { return second; });
    CHECK(first != second && !two->approve(first, true) && !one->approve(second, true));
    one.reset();
    auto stale = first;
    first = 0;
    one = owner.openSession("one");
    one->invoke("history_search");
    until(*one, [&] { return first; });
    CHECK(!one->approve(stale, true) && one->approve(first, false));
}
void delivery() {
    Host host;
    Agent owner;
    auto s = owner.openSession("live", &host, &host);
    std::promise<void> resume;
    auto wait = resume.get_future();
    std::atomic<int> gaps = 0, posted = 0;
    auto slow = s->hooks().on(Kind::RunStarted, [&](auto& e) {
        if (e.kind == Kind::RunStarted)
            wait.wait();
    });
    auto throwing = s->hooks().on(Kind::TextDelta, [](auto&) { throw 1; });
    auto reader = s->hooks().on([&](auto& e) {
        if (e.kind == Kind::Overflow) {
            ++gaps;
            s->post([&](Session&) { ++posted; });
        }
    });
    s->submit("test");
    for (int i = 0; i < 400; ++i)
        s->chunk(host.current, "x");
    s->reply(host.current, "");
    resume.set_value();
    s->hooks().drain();
    s->poll();
    CHECK(gaps == 1 && posted == 1 && s->state().history.back().text.size() == 400);
    auto timeout = s->hooks().before("late", [](auto&) { return Decision::RequireApproval; });
    std::atomic<int> called = 0;
    CHECK(s->addTool({"late", "", "{}",
                      [&](auto&, auto&) {
                          ++called;
                          return ToolResult{};
                      },
                      "", 15ms}));
    CHECK(invoke(*s, "late").status == Status::Denied && !called);
    std::atomic<int> cancelled = 0;
    auto audit = owner.hooks().after("late", [&](auto& o) {
        if (o.status == Status::Cancelled)
            ++cancelled;
    });
    s->invoke("late");
    s.reset();
    CHECK(cancelled == 1 && !called);
}
void closeDuringCallback() {
    Agent owner;
    std::promise<void> entered, resume;
    auto wait = resume.get_future();
    std::atomic<int> completed = 0;
    auto sub = owner.hooks().on(Kind::RunStarted, [&](auto&) {
        entered.set_value();
        wait.wait();
        ++completed;
    });
    auto closing = std::async(std::launch::async, [&] {
        Host host;
        auto session = owner.openSession("close", &host, &host);
        session->submit("hello");
        session.reset();
        return completed.load();
    });
    entered.get_future().wait();
    bool blocked = closing.wait_for(10ms) == std::future_status::timeout;
    resume.set_value();
    CHECK(blocked && closing.get() == 1);
}
void actions() {
    Host host;
    Session s(host, host);
    std::atomic<bool> finish = false;
    std::vector<Outcome> outcomes;
    Operation action = 0, completedRun = 0, parent = 0;
    auto completed = s.hooks().on(Kind::ActionCompleted, [&](const Event& e) {
        completedRun = e.run;
        parent = e.parent;
    });
    auto sub = s.hooks().on(Kind::ActionStarted, [&](auto& e) { action = e.operation; });
    auto audit = s.hooks().after("", [&](auto& o) { outcomes.push_back(o); });
    CHECK(s.addTool({"wave", "", "{}",
                     [&](auto&, auto& stop) {
                         while (!finish && !stop)
                             std::this_thread::sleep_for(1ms);
                         return ToolResult{"waved"};
                     },
                     "arm"}));
    CHECK(s.submit("wave"));
    s.chunk(host.current, "Hello.", true);
    const auto originalRun = host.current;
    auto tool = s.invoke("wave");
    until(s, [&] { return action && !outcomes.empty(); });
    CHECK(action != tool && outcomes.front().id == tool && host.spoken == 1);
    s.reply(host.current, "");
    s.invoke("wave");
    until(s, [&] { return outcomes.size() == 3; });
    CHECK(outcomes.back().status == Status::Failed && s.state().ready());
    CHECK(s.submit("new run") && host.current != originalRun);
    finish = true;
    until(s, [&] { return outcomes.size() == 4; });
    CHECK(outcomes.back().id == action && outcomes.back().status == Status::Completed);
    CHECK(outcomes.back().run == originalRun && outcomes.back().parent == tool &&
          completedRun == originalRun && parent == tool);
    s.reply(host.current, "done");
    finish = false;
    action = 0;
    s.invoke("wave");
    until(s, [&] { return action; });
    s.cancelOperation(action);
    s.hooks().drain();
    CHECK(outcomes.size() == 6 && outcomes.back().status == Status::Cancelled);
    auto redirect = s.hooks().before("action:wave", [](Request& r) {
        r.arguments = R"({"target":"other"})";
        return Decision::Allow;
    });
    s.invoke("wave");
    until(s, [&] { return outcomes.size() == 8; });
    CHECK(outcomes.back().name == "action:wave" && outcomes.back().status == Status::Denied);
    CHECK(s.addTool(
        {"fall", "", "{}", [](auto&, auto&) -> ToolResult { throw std::runtime_error("failed"); }, "other"}));
    s.invoke("fall");
    until(s, [&] { return outcomes.size() == 10; });
    CHECK(outcomes.back().name == "action:fall" && outcomes.back().status == Status::Failed);
}
void foreground() {
    struct Devices : Host {
        int stopped = 0, released = 0;
        bool captureEnabled() const override { return true; }
        void stopCapture() override { ++released; }
        void stopSpeech() override { ++stopped; }
    } devices;
    Agent owner;
    auto s = owner.openSession("first", &devices, &devices);
    s->toggleRecording(Input::Dialog);
    s->setServices(nullptr);
    CHECK(devices.released == 1 && s->state().ready());
    s->setServices(&devices);
    CHECK(s->submit("speak"));
    s->chunk(devices.current, "One! ", true);
    CHECK(devices.spoken == 1);
    s->setServices(nullptr);
    CHECK(devices.stopped == 1 && !s->state().ready());
    s->reply(devices.current, "Two!");
    CHECK(devices.spoken == 1 && s->state().history.back().text == "One! Two!");
}
void conversations(const fs::path& root) {
    ModuleConfig config;
    config.dataDirectory = root;
    Host host;
    Agent owner(config);
    auto first = owner.openSession("default", &host, &host);
    CHECK(first->submit("keep"));
    first->reply(host.current, "kept");
    auto item = owner.createConversation("New chat");
    auto second = owner.openSession(item.id, &host, &host);
    CHECK(second->submit("hello", {{Modality::Image, "png", 0, 0, "image/png"}}));
    try {
        owner.deleteConversation(item.id);
        CHECK(false);
    } catch (const std::logic_error&) {}
    second->reply(host.current, "ok");
    owner.renameConversation(item.id, "  Notes  ");
    second.reset();
    auto list = Agent(config).conversations();
    CHECK(list.size() == 2 && list[0].id == item.id && list[0].title == "Notes");
    second = owner.openSession(item.id, &host, &host);
    CHECK(second->state().history.front().attachments.front().bytes == "png");
    CHECK(second->submit("/clear") && owner.conversations().front().title == "Notes");
    CHECK(second->submit("again", {{Modality::Image, "png", 0, 0, "image/png"}}));
    second->reply(host.current, "ok");
    second.reset();
    owner.deleteConversation(item.id);
    CHECK(!exists(root / "attachments" / item.id));
    list = owner.conversations();
    CHECK(list.size() == 1 && list.front().id == "default");
    first.reset();
    CHECK(owner.openSession("default")->state().history.back().text == "kept");
}
void images(const fs::path& root) {
    ModuleConfig opts;
    opts.search = false;
    opts.dataDirectory = root;
    Host host;
    Agent owner(opts);
    auto s = owner.openSession("media", &host, &host);
    std::atomic<bool> release = false;
    CHECK(s->addTool({"draw", "", "{}", [&](auto& args, auto& stop) {
                          while (args == "{}" && !release && !stop)
                              std::this_thread::sleep_for(1ms);
                          return ToolResult{"image", {{Modality::Image, args, 7, 5100, "image/png"}}};
                      }}));
    s->setAttachmentPolicy([](auto& m, auto&) { return m.toolId != "second"; });
    CHECK(s->submit("draw"));
    CHECK(host.tools.find("discover_tools") != std::string::npos);
    s->reply(host.current, "", {{"first", "draw", "{}"}, {"second", "draw", R"({"x":2})"}});
    until(*s, [&] { return s->state().history.back().toolStatus == "completed"; });
    auto page = s->page(0, 2);
    CHECK(page.front().toolId == "first" && page.front().attachments.empty());
    release = true;
    until(*s, [&] { return !s->usingTools(); });
    CHECK(host.input.back().attachments.empty() && host.input[2].attachments.front().bytes == "{}");
    s->reply(host.current, "done");
    s.reset();
    s = owner.openSession("media", &host, &host);
    CHECK(invoke(*s, "history_search").status == Status::Denied);
    CHECK(s->state().history[3].attachments.front().bytes == R"({"x":2})");
    const auto& frame = s->state().history[3].attachments.front();
    CHECK(frame.sequence == 7 && frame.timestampUs == 5100);
    Agent temporary;
    auto memory = temporary.openSession("media", &host, &host);
    CHECK(memory->state().history.empty() && memory->submit("temporary"));
    memory->reply(host.current, "ok");
    CHECK(invoke(*memory, "history_search").result.find("temporary") != std::string::npos);
    memory.reset();
    CHECK(temporary.openSession("media")->state().history.empty());
    const auto encoded = openai::chatRequest(s->page(0, 5), "model", "", true, "");
    CHECK(encoded.find("Images from tool call first") < encoded.find("Images from tool call second"));
    CHECK(encoded.find("Images from tool call second") < encoded.find("done"));
    CHECK(s->submit("follow-up") && host.input.size() == 3);
    s->cancel();
}
void unavailable() {
    auto cfg = ModuleConfig::parse(R"({"tools":{"screenshot":{"enabled":true},"shell":{"enabled":true}}})");
    CHECK(cfg.shell == shellAvailable());
#ifdef AGENT_HEADLESS
    CHECK(!cfg.screenshot);
    cfg.screenshot = true;
#elif defined(__linux__)
    setenv("WAYLAND_DISPLAY", "/nonexistent/agent-test-socket", 1);
#else
    // Never request a real desktop in an unattended test.
    cfg.screenshot = false;
#endif
    Host host;
    auto s = Agent(cfg).openSession("missing", &host, &host);
    CHECK(!s->addTool({"screenshot", "", "{}", [](auto&, auto&) { return ToolResult{}; }}));
    CHECK(invoke(*s, "screenshot").status == Status::Denied);
    CHECK(invoke(*s, "discover_tools").result.find("screenshot") == std::string::npos);
    CHECK(invoke(*s, "history_search").status == Status::Completed);
    CHECK(s->submit("list") && host.tools.find("screenshot") == std::string::npos);
    s->reply(host.current, "ok");
}
void history(const fs::path& root) {
    auto dir = root / "skills" / "explain";
    fs::create_directories(dir);
    std::ofstream(root / "a") << "A";
    std::ofstream(root / "b") << "B";
    std::ofstream(dir / "SKILL.md")
        << "---\nname: explain\ndescription: Explain objects\n---\nSecret instructions";
    std::ofstream(dir / "ref") << "resource";
    std::string json = R"({"skills":{"directories":["skills"]},"prompt":{"files":["a","b"],"text":"C"}})";
    std::ofstream(root / "agent.json") << json;
    auto opts = ModuleConfig::parse(R"({"agent":"agent.json"})", root);
    CHECK(opts.llm.system_prompt == "A\nB\nC" &&
          opts.skillRoots == ModuleConfig::parse(json, root).skillRoots);
    opts.dataDirectory = root;
    opts.autoSpeak = false;
    opts.maxTokens = 2300;
    opts.reserve = 400;
    opts.keepTurns = 1;
    Host host;
    Agent owner(opts);
    auto s = owner.openSession("notes", &host, &host);
    int activated = 0, released = 0, compacted = 0;
    s->subscribe([&](auto& e) {
        if (e.kind == Kind::SkillActivated)
            ++activated;
        if (e.kind == Kind::SkillDeactivated)
            ++released;
        if (e.kind == Kind::Compacted)
            ++compacted;
    });
    CHECK(s->submit("/skill explain"));
    CHECK(s->submit("original", {{Modality::Image, "image", 0, 0, "image/png"}}));
    CHECK(invoke(*s, "skill_resource", R"({"name":"explain","path":"ref"})").result == "resource");
    CHECK(invoke(*s, "skill_resource", R"({"name":"explain","path":"../../a"})").status == Status::Failed);
    CHECK(host.prompt.find("Secret instructions") != std::string::npos);
    CHECK(host.tools.find("shell") == std::string::npos);
    s->setReasoning(host.current, "private");
    s->reply(host.current, "Answer");
    CHECK(host.spoken == 0 && activated == 1 && released == 1);
    const auto beforeInvalidCommand = s->state().history.size();
    CHECK(!s->submit("/say manual") && s->state().history.size() == beforeInvalidCommand);
    CHECK(s->submit("again"));
    CHECK(host.prompt.find("Explain objects") != std::string::npos);
    CHECK(host.prompt.find("Secret instructions") == std::string::npos);
    s->reply(host.current, "", {{"A", "activate_skill", R"({"name":"explain"})"}, {"B", "shell", "{}"}});
    until(*s, [&] { return !s->usingTools(); });
    CHECK(activated == 2 && s->state().history.back().toolStatus == "failed");
    s->reply(host.current, "ok");
    CHECK(s->addTool({"echo", "Echo a value",
                      R"({"type":"object","required":["value"],"properties":{"value":{"type":"string"}},"additionalProperties":false})",
                      [](const std::string& raw, const std::atomic<bool>&) {
                          auto value = Json::parse(raw).at("value").get<std::string>();
                          return ToolResult{"echo:" + value, {}, false};
                      }}));
    const auto beforeCall = s->state().history.size();
    CHECK(s->submit(R"(/call echo {"value":"ok"})"));
    until(*s, [&] { return s->state().ready() && s->state().history.size() == beforeCall + 2; });
    CHECK(s->state().history.back().role == "tool" &&
          s->state().history.back().toolStatus == "completed" &&
          s->state().history.back().text == "echo:ok");
    const auto beforeUnknown = s->state().history.size();
    CHECK(!s->submit("/unknown") && s->state().history.size() == beforeUnknown);
    for (int i = 0; i < 12; ++i) {
        CHECK(s->submit(std::string(300, 'a')));
        s->reply(host.current, "ok");
    }
    CHECK(compacted > 0 && s->submit("/compact"));
    auto count = s->state().history.size();
    s.reset();
    s = owner.openSession("notes", &host, &host);
    CHECK(s->state().history.size() == count && s->page(2, 1).front().attachments.front().bytes == "image");
    CHECK(s->submit("continued") && host.input.front().role == "system" && host.input.size() < count);
    s->cancel();
    CHECK(invoke(*s, "history_search", R"({"query":"original"})").result.find("original") !=
          std::string::npos);
    CHECK(invoke(*s, "history_search", R"({"query":"private"})").result == "[]");
    auto other = owner.openSession("other");
    CHECK(other->page(0, 10).empty() && invoke(*other, "history_search", R"({"id":1})").result == "[]");
    auto previous = host.input.front().text;
    CHECK(s->submit(std::string(10000, 'a')) && s->state().ready() && !s->state().error.empty());
    CHECK(s->submit("next") && host.input.front().text == previous);
    s->cancel();
    auto duplicate = opts;
    duplicate.skillRoots.push_back(opts.skillRoots.front());
    bool rejected = false;
    try {
        Agent(duplicate).openSession("duplicate");
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    CHECK(rejected);
    CHECK(invoke(*s, "screenshot").status == Status::Denied);
    CHECK(invoke(*s, "shell").status == Status::Denied);
#if defined(__linux__) || defined(_WIN32)
    opts.shell = true;
#ifdef __linux__
    unsetenv("WAYLAND_DISPLAY");
    unsetenv("DISPLAY");
    opts.screenshot = true;
    const char* command = u8"values=(one '你好'); printf %s \"${values[1]}\"";
    const char* sleep = "sleep 10";
    const char* large = "head -c 70000 /dev/zero";
#else
    const char* command = u8"Write-Output (@('one','你好')[1])";
    const char* sleep = "Start-Sleep -Seconds 10";
    const char* large = "Write-Output ('a' * 70000)";
#endif
    auto enabled = Agent(opts).openSession("enabled", &host, &host);
    CHECK(invoke(*enabled, "screenshot").status == Status::Denied);
    CHECK(invoke(*enabled, "discover_tools").result.find("screenshot") == std::string::npos);
    CHECK(!enabled->addTool({"shell", "", "{}", [](auto&, auto&) { return ToolResult{}; }}));
    if (!shellAvailable()) {
        CHECK(invoke(*enabled, "shell", Json{{"command", command}}.dump()).status == Status::Denied);
        CHECK(invoke(*enabled, "discover_tools").result.find("shell") == std::string::npos);
        CHECK(enabled->submit("list") && host.tools.find("shell") == std::string::npos);
        enabled->reply(host.current, "ok");
        return;
    }
    CHECK(enabled->submit("list"));
    CHECK(host.tools.find("timeout_ms") != std::string::npos &&
          host.tools.find("discover_tools") == std::string::npos);
    enabled->reply(host.current, "ok");
    CHECK(invoke(*enabled, "discover_tools").result.find("shell") == std::string::npos);
    auto deny = enabled->hooks().before("shell", [](auto&) { return Decision::Deny; });
    CHECK(invoke(*enabled, "shell", Json{{"command", command}}.dump()).status == Status::Denied);
    deny.reset();
    auto output = invoke(*enabled, "shell", Json{{"command", command}}.dump());
    CHECK(output.status == Status::Completed && output.result.find(u8"你好") != std::string::npos);
    CHECK(enabled->submit("/clear") && enabled->submit("tools"));
    CHECK(host.tools.find("timeout_ms") != std::string::npos);
    enabled->reply(host.current, "ok");
    auto error = invoke(*enabled, "shell", R"({"command":"exit 7"})");
    CHECK(error.status == Status::Failed && Json::parse(error.result)["exit_code"] == 7);
    auto timed = invoke(*enabled, "shell", Json{{"command", sleep}, {"timeout_ms", 30}}.dump());
    CHECK(timed.status == Status::Failed && timed.result.find("timed out") != std::string::npos);
    Operation running = 0;
    auto began = enabled->hooks().on(Kind::ToolStarted, [&](auto& e) { running = e.operation; });
    int cancelled = 0;
    auto audit = enabled->hooks().after("shell", [&](auto& r) {
        if (r.status == Status::Cancelled)
            ++cancelled;
    });
    auto id = enabled->invoke("shell", Json{{"command", sleep}}.dump());
    until(*enabled, [&] { return running == id; });
    std::this_thread::sleep_for(50ms);
    CHECK(enabled->cancelOperation(id) && !enabled->cancelOperation(id));
    enabled->hooks().drain();
    CHECK(cancelled == 1);
    auto oversized = invoke(*enabled, "shell", Json{{"command", large}}.dump());
    CHECK(oversized.status == Status::Failed && oversized.result.find("output limit") != std::string::npos);
#endif
}
#if defined(__linux__) && !defined(AGENT_HEADLESS)
void portal(const fs::path& work) {
    CHECK(std::getenv("WAYLAND_DISPLAY") && std::string(std::getenv("WAYLAND_DISPLAY")) == "agent-test");
    CHECK(std::getenv("XDG_RUNTIME_DIR") && work == std::getenv("XDG_RUNTIME_DIR"));
    ModuleConfig settings;
    settings.screenshot = true;
    Host host;
    auto listed = [&](Session& s) {
        CHECK(s.submit("list"));
        s.cancel();
        CHECK(host.tools.find("discover_tools") == std::string::npos);
        return host.tools.find("screenshot") != std::string::npos;
    };
    for (int i : {1, 2}) {
        auto s = Agent(settings).openSession("pending", &host, &host);
        until(*s, [&] { return exists(work / std::to_string(i)); });
        CHECK(!listed(*s) && invoke(*s, "screenshot").status == Status::Denied);
    }
    Agent owner(settings);
    auto s = owner.openSession("granted", &host, &host);
    until(*s, [&] { return listed(*s); });
    for (int i = 0; i < 2; ++i) {
        CHECK(s->submit("show"));
        s->reply(host.current, "", {{"screen", "screenshot", "{}"}});
        until(*s, [&] { return !s->usingTools(); });
        const auto& images = host.input.back().attachments;
        CHECK(images.size() == 1 && images.front().format == "image/png");
        CHECK(images.front().bytes.substr(16, 8) == std::string("\0\0\0\x60\0\0\0\x40", 8));
        s->reply(host.current, "done");
    }
    auto another = owner.openSession("another", &host, &host);
    CHECK(listed(*another));
    std::ofstream(work / "revoke").close();
    until(*s, [&] { return !listed(*s); });
    CHECK(invoke(*s, "screenshot").status == Status::Denied);
    CHECK(s->submit("after revocation") && host.tools.find("screenshot") == std::string::npos);
}
void screenshot() {
    // Only called by CTest inside a separate, authenticated Xvfb display.
    CHECK(std::getenv("DISPLAY") && std::getenv("XAUTHORITY") && !std::getenv("WAYLAND_DISPLAY"));
    ModuleConfig settings;
    settings.screenshot = true;
    Host host;
    auto session = Agent(settings).openSession("capture", &host, &host);
    CHECK(session->submit("show") && host.tools.find("screenshot") != std::string::npos);
    session->reply(host.current, "", {{"screen", "screenshot", "{}"}});
    until(*session, [&] { return !session->usingTools(); });
    const auto& result = host.input.back();
    CHECK(result.toolId == "screen" && result.attachments.size() == 1);
    const auto& image = result.attachments.front();
    CHECK(image.format == "image/png" && image.bytes.size() >= 24);
    CHECK(image.bytes.substr(0, 8) == std::string("\x89PNG\r\n\x1a\n", 8));
    CHECK(image.bytes.substr(16, 8) == std::string("\0\0\0\x60\0\0\0\x40", 8));
    session->reply(host.current, "ok");
    auto policy = session->hooks().before("screenshot", [](auto&) { return Decision::RequireApproval; });
    Operation pending = 0;
    auto observe = session->hooks().on(Kind::ApprovalRequested, [&](auto& e) { pending = e.operation; });
    Status outcome = Status::Completed;
    auto audit = session->hooks().after("screenshot", [&](auto& r) { outcome = r.status; });
    session->invoke("screenshot");
    until(*session, [&] { return pending; });
    setenv("DISPLAY", ":65534", 1);
    CHECK(session->approve(pending, true));
    session->hooks().drain();
    CHECK(outcome == Status::Denied);
}
#endif
int main(int argc, char** argv) {
    auto root = fs::temp_directory_path() /
                ("agent-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    try {
#if defined(__linux__) && !defined(AGENT_HEADLESS)
        if (argc == 3 && std::string(argv[1]) == "--portal") {
            portal(argv[2]);
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--xvfb") {
            screenshot();
            return 0;
        }
#endif
        policies();
        disclosure();
        approvalScope();
        delivery();
        closeDuringCallback();
        actions();
        foreground();
        conversations(root / "conversations");
        images(root);
        unavailable();
        history(root);
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        fs::remove_all(root);
        return 1;
    }
    fs::remove_all(root);
}
