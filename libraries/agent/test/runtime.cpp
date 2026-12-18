#include "agent/session.h"
#include "agent/logging.h"
#include "agent/provider.h"
#include <iostream>
#include <stdexcept>
using namespace agent;
#define CHECK(x)                                                                                             \
    do {                                                                                                     \
        if (!(x)) {                                                                                          \
            std::cerr << __LINE__ << " " << #x << "\n";                                                      \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (0)
struct Host : ModelProvider, SessionServices {
    Capabilities caps;
    bool automatic = false;
    bool captureEnabled() const override { return true; }
    bool speechEnabled() const override { return true; }
    bool automaticCapture() const override { return automatic; }
    Operation run = 0, playing = 0, recording = 0;
    void record(Operation id) override { recording = id; }
    std::vector<std::string> segments;
    Capabilities capabilities() const override { return caps; }
    void request(Operation op, const ModelRequest&) override { run = op; }
    void cancelRequest() override {}
    void speak(Operation op, const std::string& text) override {
        playing = op;
        segments.push_back(text);
    }
};
int main() {
    const Frame audio{Modality::Audio, "private audio"};
    for (auto threshold :
         {EventLevel::Off, EventLevel::Error, EventLevel::Warn, EventLevel::Info, EventLevel::Debug}) {
        std::vector<EventLevel> levels;
        std::string lines;
        EventLog log{threshold, [&](EventLevel level, const std::string& line) {
                         levels.push_back(level);
                         lines += line;
                     }};
        for (auto kind : {Kind::RunFailed, Kind::Failure, Kind::RunStarted, Kind::Audio})
            log({kind, 42, 17, "private payload", 9, &audio});
        CHECK(levels.size() == static_cast<size_t>(threshold) && lines.find("private") == std::string::npos);
        for (size_t i = 0; i < levels.size(); ++i)
            CHECK(levels[i] == static_cast<EventLevel>(i + 1));
        if (threshold == EventLevel::Debug)
            CHECK(lines.find("event=Audio sequence=17 run=9 operation=42") != std::string::npos);
    }
    Stream queue(5);
    Frame frame{Modality::Audio, "1234"};
    CHECK(queue.push(frame) == Flow::Accepted && queue.push(frame) == Flow::Duplicate);
    frame.sequence++;
    CHECK(queue.push(frame) == Flow::Full && queue.pop()->bytes == "1234");
    CHECK(queue.push(frame) == Flow::Accepted);
    frame.sequence = 3;
    CHECK(queue.push(frame) == Flow::Gap && queue.drained());
    Host host;
    Session session(host, host);
    session.subscribe(EventLog{EventLevel::Debug, [](EventLevel, const std::string&) {
                                   throw std::runtime_error("unavailable log destination");
                               }});
    auto pic = Frame{Modality::Image, "picture"};
    CHECK(!session.submit("describe", {pic}) && !host.run);
    host.caps.image = true;
    unsigned images = 0, terminal = 0;
    std::string deltas;
    session.subscribe([&](const Event& e) {
        if (e.kind == Kind::TextDelta)
            deltas += e.payload;
        if (e.kind == Kind::Image)
            ++images;
        if (e.kind == Kind::RunCompleted || e.kind == Kind::RunFailed || e.kind == Kind::RunCancelled)
            ++terminal;
    });
    CHECK(session.submit("describe", {pic}));
    auto id = host.run;
    session.receive(id, {Modality::Text, "<thi"}, true);
    session.receive(id, {Modality::Text, "nk>private.</think>Hello. Next ", 1}, true);
    CHECK(session.state().partial == "Hello. Next " && deltas == session.state().partial);
    CHECK(host.segments.size() == 1 && host.segments[0] == "Hello." && session.playing(host.playing));
    CHECK(session.receive(id, pic) == Flow::Accepted && images == 1);
    CHECK(session.receive(id, pic) == Flow::Duplicate);
    session.reply(id, "sentence.");
    CHECK(terminal == 1 && host.segments.back() == "Next sentence." &&
          session.state().activity() == Activity::Speaking);
    CHECK(session.submit("again"));
    session.cancel();
    CHECK(session.receive(host.run, pic) == Flow::Closed && images == 1 && terminal == 2);
    host.caps.audioInput = host.caps.audioOutput = true;
    CHECK(session.submit("", {{Modality::Audio, "pcm"}}));
    session.receive(host.run, {Modality::Audio, "data"});
    session.reply(host.run, "caption");
    CHECK(host.segments.size() == 2 && terminal == 3);
    CHECK(session.submit("gap"));
    CHECK(session.receive(host.run, {Modality::Text, "late", 2}) == Flow::Gap && terminal == 4);
    session.subscribe([&](const Event& e) {
        if (e.kind == Kind::TextDelta)
            session.cancel();
    });
    CHECK(session.submit("interrupt"));
    session.chunk(host.run, "progress");
    CHECK(terminal == 5 && session.state().ready());
    Operation request = 0;
    int cancelled = 0;
    CallbackProvider agent(
        "conversation", Capabilities{true, true},
        [&](const auto& conversation, Operation id, const Message& input) {
            if (conversation == "conversation" && input.role == "user")
                request = id;
        },
        [&](const auto&, Operation) { ++cancelled; });
    Session remote(agent, host);
    int started = 0, done = 0;
    remote.subscribe([&](const Event& e) {
        if (e.kind == Kind::ToolStarted)
            ++started;
        if (e.kind == Kind::ToolCompleted)
            ++done;
    });
    CHECK(remote.submit("explain and draw"));
    remote.toolActivity(request, "draw", true);
    remote.toolActivity(request, "draw", true);
    CHECK(remote.usingTools());
    remote.chunk(request, "<think>private.</think>First sentence.", true);
    CHECK(remote.state().visibleReply() == "First sentence." && host.segments.back() == "First sentence.");
    CHECK(remote.playing(host.playing));
    remote.chunk(request, " More while drawing.", true);
    CHECK(started == 1 && done == 0 && remote.state().activity() == Activity::Speaking);
    remote.toolActivity(request, "draw", false);
    CHECK(!remote.usingTools());
    remote.receive(request, pic);
    CHECK(remote.state().images.size() == 1 && remote.state().activity() == Activity::Speaking);
    remote.reply(request, "");
    CHECK(done == 1 && remote.state().history.back().attachments.size() == 1 &&
          remote.state().activity() == Activity::Speaking);
    CHECK(remote.submit("again"));
    remote.toolActivity(request, "draw", true);
    remote.cancel();
    CHECK(cancelled == 1 && remote.receive(request, pic) == Flow::Closed);
    CHECK(remote.submit("continue"));
    remote.chunk(request, "Read this.", true);
    auto count = host.segments.size();
    remote.fail(host.playing, "device error");
    remote.chunk(request, " Still visible.", true);
    remote.reply(request, "");
    CHECK(host.segments.size() == count && remote.state().history.back().text == "Read this. Still visible.");
    Host input;
    input.caps.text = false;
    input.automatic = true;
    Session capture(input, input);
    capture.toggleRecording(Input::Dialog);
    CHECK(capture.state().activity() == Activity::Idle);
    capture.boundary(input.recording, true);
    CHECK(capture.state().activity() == Activity::Listening);
    capture.boundary(input.recording, false);
    CHECK(capture.state().activity() == Activity::Thinking);
    capture.transcript(input.recording, "only transcribe");
    CHECK(capture.state().transcript == "only transcribe" && input.run == 0);
    input.caps.text = true;
    capture.toggleRecording(Input::Dialog);
    capture.transcript(input.recording, "/clear");
    CHECK(input.run && capture.state().history.back().text == "/clear");
}
