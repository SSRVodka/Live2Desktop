#pragma once
#include "stream.h"
#include <functional>
#include <chrono>
#include <vector>
#include <set>

namespace interaction {
struct ToolCall {
    std::string id, name, arguments;
};
struct Message {
    std::string role, text;
    std::vector<ToolCall> calls;
    std::string toolId;
    std::vector<Frame> attachments;
    std::chrono::system_clock::time_point timestamp = std::chrono::system_clock::now();
};
struct Capabilities {
    bool text = true, image = false, audioInput = false, audioOutput = false;
};
enum class Generation { Idle, Awaiting, Streaming, Tools };
enum class Capture { Idle, Recording, Transcribing };
enum class Playback { Idle, Synthesizing, Playing };
enum class Input { Dialog, Hotkey };
enum class Activity { Idle, Listening, Thinking, Speaking };
enum class Kind {
    RunStarted,
    TextDelta,
    TextCommitted,
    Image,
    Audio,
    ToolStarted,
    ToolCompleted,
    RunCompleted,
    RunFailed,
    RunCancelled,
    CaptureStarted,
    CaptureStopped,
    SpeechStarted,
    SpeechStopped,
    TranscriptPartial,
    TranscriptFinal,
    SynthesisStarted,
    PlaybackStarted,
    PlaybackStopped,
    PlaybackDrained,
    Failure
};
struct Event {
    Kind kind;
    Operation operation;
    uint64_t sequence;
    std::string payload;
    Operation run;
    const Frame* frame; // Borrowed for this callback only.
};

// Backends own the conversation. A hosted service can use just the latest turn.
class IAgentBackend {
  public:
    virtual ~IAgentBackend() = default;
    virtual Capabilities capabilities() const { return {}; }
    virtual void request(Operation, const std::vector<Message>&) = 0;
    virtual void cancelRequest() = 0;
    virtual bool ownsTools() const { return false; }
    virtual void runTools(Operation, std::vector<ToolCall>) {}
    const std::vector<Message>& snapshot() const { return history; }
    void begin(Message);
    void complete(Message);
    bool resolve(const std::vector<std::string>&, std::vector<Frame>);
    void abandon();
    void clear();

  protected:
    std::vector<Message> history;

  private:
    size_t turnStart = 0;
};
class SessionServices {
  public:
    virtual ~SessionServices() = default;
    virtual bool speechEnabled() const { return false; }
    virtual bool captureEnabled() const { return false; }
    virtual bool automaticCapture() const { return false; }
    virtual void changed() {}
    virtual void record(Operation) {}
    virtual void transcribe(Operation) {}
    virtual void speak(Operation, const std::string&) {}
    virtual void finishSpeech(Operation) {}
    virtual void stopSpeech() {}
    virtual void stopCapture() {}
};
struct SessionState {
    const std::vector<Message>& history;
    Generation generation = Generation::Idle;
    Capture capture = Capture::Idle;
    Playback playback = Playback::Idle;
    Input microphone = Input::Dialog;
    std::string partial, error, transcript;
    std::vector<Frame> images;
    bool voiceActive = false, automaticCapture = false;
    bool ready() const { return capture == Capture::Idle && generation == Generation::Idle; }
    Activity activity() const;
    std::string visibleReply() const;
};

// All entry points belong to a single executor. Post worker completions to it.
class Session {
  public:
    Session(IAgentBackend& backend, SessionServices& services);
    Session(const Session&) = delete;
    const SessionState& state() const { return data; }
    bool usingTools() const {
        return data.generation == Generation::Tools ||
               (data.generation != Generation::Idle && !activeTools.empty());
    }
    using Listener = std::function<void(const Event&)>;
    void subscribe(Listener listener) { listeners.push_back(std::move(listener)); }
    bool submit(std::string text, std::vector<Frame> parts = {});
    void cancel();
    void toggleRecording(Input source);
    void transcript(Operation id, std::string text);
    void preview(Operation id, std::string text);
    void boundary(Operation id, bool started);
    void chunk(Operation id, std::string delta, bool committed = false);
    Flow receive(Operation id, const Frame& frame, bool committed = false);
    void reply(Operation id, std::string text, std::vector<ToolCall> calls = {});
    void toolResults(Operation id, std::vector<std::string> results, std::vector<Frame> pictures = {});
    void toolActivity(Operation id, std::string callId, bool started);
    void fail(Operation id, std::string error);
    bool playing(Operation id);
    bool stopped(Operation id);
    void flushPhrase(Operation id);

  private:
    IAgentBackend& backend;
    SessionServices& services;
    SessionState data;
    Operation next = 0, run = 0, generation = 0, recording = 0, speech = 0;
    uint64_t serial = 0, expected[3]{};
    std::deque<Listener> listeners;
    std::deque<std::function<void()>> pending;
    bool busy = false;
    size_t spoken = 0;
    bool nativeAudio = false, allowed = false, provisional = false, speechFailed = false;
    std::set<std::string> activeTools, finishedTools;
    uint64_t lastTime[3]{};
    size_t queuedBytes[3]{};
    bool submitNow(std::string, std::vector<Frame>, bool commands = true);
    void dispatch(std::function<void()>);
    void notify(Kind, Operation, std::string payload = {}, const Frame* frame = nullptr);
    bool accepts(Operation id) const;
    void ask();
    void append(Operation id, const std::string& delta, bool committed);
    void commit(bool final, bool phrase = false);
    void startSpeech(std::string);
    void finishSpeech();
    void stopSpeech();
    void interrupt();
};
} // namespace interaction
