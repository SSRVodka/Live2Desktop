#pragma once
#include "hooks.h"
#include "config.h"
#include <functional>
#include <chrono>
#include <vector>
#include <set>
#include <string_view>

namespace agent {
struct ToolCall {
    std::string id, name, arguments;
};
struct Message {
    std::string role, text;
    std::vector<ToolCall> calls;
    std::string toolId;
    std::vector<Frame> attachments;
    std::chrono::system_clock::time_point timestamp = std::chrono::system_clock::now();
    uint64_t id = 0;
    std::string toolName, toolStatus;
    bool interrupted = false;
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
    Failure,
    Overflow,
    ApprovalRequested,
    ActionStarted,
    ActionCompleted,
    ActionCancelled,
    ActionFailed,
    Compacting,
    Compacted,
    SkillActivated,
    SkillDeactivated,
    ToolFailed
};
struct Event {
    Kind kind;
    Operation operation;
    uint64_t sequence;
    std::string payload;
    Operation run;
    const Frame* frame; // Borrowed for inline listeners only.
    std::string session, name;
    std::chrono::system_clock::time_point timestamp = std::chrono::system_clock::now();
    Operation parent = 0;
};

// Model transports receive the current context and return output on the session executor.
struct ModelRequest {
    std::vector<Message> messages;
    std::string prompt, tools;
};
class ModelProvider {
  public:
    virtual ~ModelProvider() = default;
    virtual Capabilities capabilities() const { return {}; }
    virtual void request(Operation, const ModelRequest&) = 0;
    virtual void cancelRequest() = 0;
    virtual bool ownsTools() const { return false; }
};
class Runtime;
struct AgentResources;
struct ToolResult {
    std::string text;
    std::vector<Frame> images;
    bool failed = false;
};
using Handler = std::function<ToolResult(const std::string&, const std::atomic<bool>&)>;
struct Tool {
    std::string name, description, schema;
    Handler execute;
    std::string resource; // An action occupies this resource until it finishes.
    std::chrono::milliseconds decisionTimeout{30000};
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
    bool voiceActive = false, automaticCapture = false, userToolPending = false;
    bool ready() const {
        return capture == Capture::Idle && generation == Generation::Idle && !userToolPending;
    }
    Activity activity() const;
    std::string visibleReply() const;
};

// All entry points belong to a single executor. Post worker completions to it.
class Session {
  public:
    Session(ModelProvider& provider, SessionServices& services);
    Session(std::string id, const ModuleConfig&, const Hooks* parent, SessionServices* devices,
            ModelProvider* provider, std::shared_ptr<AgentResources> resources = {});
    ~Session();
    Hooks& hooks() { return observers; }
    Capabilities capabilities() const;
    bool toolsReady() const;
    void poll();
    bool addTool(Tool);
    using AttachmentPolicy = std::function<bool(const Message&, const std::string& endpoint)>;
    void setAttachmentPolicy(AttachmentPolicy fn) { allowAttachments = std::move(fn); }
    Operation invoke(std::string name, std::string arguments = "{}");
    bool approve(Operation id, bool allow);
    bool cancelOperation(Operation id);
    std::vector<Message> page(uint64_t before, size_t limit) const;
    uint64_t sequence() const { return serial; }
    const std::string& id() const { return conversation; }
    void post(std::function<void(Session&)>);
    void setReasoning(Operation, std::string);
    void stopPlayback();
    void setServices(SessionServices* devices);
    Session(const Session&) = delete;
    const SessionState& state() const { return data; }
    bool usingTools() const {
        return data.userToolPending || data.generation == Generation::Tools ||
               (data.generation != Generation::Idle && !activeTools.empty());
    }
    using Listener = std::function<void(const Event&)>;
    void subscribe(Listener listener) { listeners.push_back(std::move(listener)); }
    bool submit(std::string text, std::vector<Frame> parts = {});
    std::vector<std::string> commandSuggestions(const std::string& text) const;
    void cancel();
    void toggleRecording(Input source);
    void transcript(Operation id, std::string text);
    void preview(Operation id, std::string text);
    void boundary(Operation id, bool started);
    void chunk(Operation id, std::string delta, bool committed = false);
    Flow receive(Operation id, const Frame& frame, bool committed = false);
    void reply(Operation id, std::string text, std::vector<ToolCall> calls = {});
    void toolActivity(Operation id, std::string callId, bool started);
    void fail(Operation id, std::string error);
    bool playing(Operation id);
    bool stopped(Operation id);
    void flushPhrase(Operation id);

  private:
    friend class Runtime;
    std::string conversation;
    Hooks observers;
    AttachmentPolicy allowAttachments;
    std::vector<Message> history;
    size_t turnStart = 0;
    uint64_t messageId = 0;
    std::unique_ptr<Runtime> runtime;
    ModelProvider* provider;
    SessionServices* services;
    std::shared_ptr<AgentResources> resources;
    SessionState data;
    static Operation allocate();
    Operation run = 0, generation = 0, recording = 0, speech = 0;
    uint64_t serial = 0, expected[3]{};
    std::deque<Listener> listeners;
    std::deque<std::function<void()>> pending;
    bool busy = false;
    bool closing = false;
    size_t spoken = 0;
    bool nativeAudio = false, allowed = false, provisional = false, speechFailed = false;
    bool userToolPending = false;
    std::set<std::string> activeTools, finishedTools;
    uint64_t lastTime[3]{};
    size_t queuedBytes[3]{}, imageBytes = 0;
    bool submitNow(std::string, std::vector<Frame>, bool commands = true);
    void dispatch(std::function<void()>);
    void notify(Kind, Operation, std::string payload = {}, const Frame* frame = nullptr,
                std::string name = {});
    void store(Message message);
    void abandon();
    bool accepts(Operation id) const;
    void ask();
    std::string tagPrefix, privateEnd;
    std::string displayText(std::string_view, bool final);
    void append(Operation id, const std::string& delta, bool committed);
    void commit(bool final, bool phrase = false);
    void startSpeech(std::string);
    void finishSpeech();
    void stopSpeech();
    void interrupt();
};
} // namespace agent
