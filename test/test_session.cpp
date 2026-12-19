#include "agent/session.h"
#include "core/avatar.h"
#include <iostream>
#include <thread>
using namespace agent;

#define CHECK(expr)                                                                                          \
    do {                                                                                                     \
        if (!(expr)) {                                                                                       \
            std::cerr << #expr << " failed at " << __LINE__ << '\n';                                         \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (false)

struct FakeAvatar final : AvatarEngine {
    std::string name;
    std::optional<float> rms;
    bool load(const std::string& next, const Commit& commit) override {
        if (commit && !commit())
            return false;
        name = next;
        return true;
    }
    AvatarCapabilities capabilities() const override { return {}; }
    void resize(int, int) override {}
    void draw(float, std::optional<float> amplitude) override { rms = amplitude; }
    void look(float, float) override {}
    void tap() override {}
};

struct Fake : SessionServices, ModelProvider {
    Operation requestId = 0, captureId = 0, speechId = 0;
    int requests = 0, stops = 0, inputs = 0;
    std::string spoken;
    bool captureEnabled() const override { return true; }
    bool speechEnabled() const override { return true; }
    void changed() override {}
    void request(Operation id, const ModelRequest&) override {
        requestId = id;
        ++requests;
    }
    void cancelRequest() override {}
    void record(Operation id) override {
        captureId = id;
        ++inputs;
    }
    void transcribe(Operation) override {}
    void speak(Operation id, const std::string& text) override {
        speechId = id;
        spoken = text;
    }
    void stopSpeech() override { ++stops; }
};

int main() {
    Fake io;
    Session session(io, io);
    for (auto name : {"foo", "bar"})
        CHECK(session.addTool({name, "", "{}", [](auto&, auto&) { return ToolResult{"ok"}; }}));
    CHECK(session.commandSuggestions("/call fo").size() == 1);
    CHECK(session.commandSuggestions("/call foo").empty());
    const auto& state = session.state();
    session.toggleRecording(Input::Hotkey);
    session.toggleRecording(Input::Dialog);
    CHECK(state.activity() == Activity::Listening);
    CHECK(io.inputs == 1 && state.capture == Capture::Recording);
    session.toggleRecording(Input::Hotkey);
    session.transcript(io.captureId, "hello");
    session.transcript(io.captureId, "hello");
    CHECK(!session.submit("duplicate") && state.history.size() == 1 && io.requests == 1);

    auto first = io.requestId;
    session.reply(first, "", {{"A", "foo", "{}"}, {"B", "bar", "{}"}});
    CHECK(state.generation == Generation::Tools && state.playback == Playback::Idle);
    FakeAvatar fake;
    AvatarEngine& avatar = fake;
    CHECK(state.activity() == Activity::Thinking && !avatar.expression("thinking"));
    CHECK(avatar.load("first"));
    avatar.resize(128, 128);
    avatar.look(0, 1);
    avatar.tap();
    CHECK(avatar.load("second") && fake.name == "second" && state.generation == Generation::Tools);
    for (int i = 0; i < 500 && session.usingTools(); ++i) {
        session.poll();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(io.requests == 2 && state.history.size() == 4);
    CHECK(state.history[2].toolId == "A" && state.history[3].toolId == "B");
    session.chunk(first, "stale");
    session.chunk(io.requestId, "<think>hidden</think>Hello");
    session.chunk(io.requestId, " **world** ```code```");
    session.reply(io.requestId, "");
    CHECK(io.spoken == "Hello world" && state.ready() && state.history.size() == 5);
    auto speaking = io.speechId;
    CHECK(session.playing(speaking));
    avatar.draw(0.02f, 0.5f);
    CHECK(fake.rms == 0.5f && state.playback == Playback::Playing);
    session.toggleRecording(Input::Dialog);
    CHECK(!session.playing(speaking));
    CHECK(io.stops == 1 && state.playback == Playback::Idle);
    session.toggleRecording(Input::Dialog);
    session.transcript(io.captureId, "   ");
    CHECK(state.activity() == Activity::Idle && state.ready() && io.requests == 2);
    const auto beforeInvalid = state.history.size();
    CHECK(!session.submit("/say local") && !state.error.empty() && state.history.size() == beforeInvalid);
    CHECK(!session.stopped(speaking));
    CHECK(session.submit("/clear") && state.history.empty() && io.requests == 2);
    CHECK(session.submit("test"));
    session.chunk(io.requestId, "partial");
    session.fail(io.requestId, "timeout");
    CHECK(state.ready() && state.partial.empty() && state.history.empty());
    CHECK(session.submit("cancel"));
    session.reply(io.requestId, "", {{"C", "foo", "{}"}});
    session.cancel();
    session.poll();
    CHECK(state.ready() && state.history.empty() && io.requests == 4);
}
