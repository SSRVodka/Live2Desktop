#include "interaction/session.h"
#include <iostream>
using namespace interaction;
#define CHECK(x)                                                                                             \
    do {                                                                                                     \
        if (!(x)) {                                                                                          \
            std::cerr << __LINE__ << " " << #x << "\n";                                                      \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (0)
struct Host : IAgentBackend, SessionServices {
    Capabilities caps;
    Operation run = 0, playing = 0;
    std::vector<std::string> segments;
    Capabilities capabilities() const override { return caps; }
    void request(Operation op, const std::vector<Message>&) override { run = op; }
    void runTools(Operation, std::vector<ToolCall>) override {}
    void cancelRequest() override {}
    void speak(Operation op, const std::string& text) override {
        playing = op;
        segments.push_back(text);
    }
};
int main() {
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
    auto pic = Frame{Modality::Image, "picture"};
    CHECK(!session.submit("describe", {pic}) && !host.run);
    host.caps.image = true;
    unsigned images = 0, terminal = 0;
    session.subscribe([&](const Event& e) {
        if (e.kind == Kind::Image)
            ++images;
        if (e.kind == Kind::RunCompleted || e.kind == Kind::RunFailed || e.kind == Kind::RunCancelled)
            ++terminal;
    });
    CHECK(session.submit("describe", {pic}));
    auto id = host.run;
    session.receive(id, {Modality::Text, "<thi"}, true);
    session.receive(id, {Modality::Text, "nk>private.</think>Hello. Next ", 1}, true);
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
}
