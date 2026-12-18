#pragma once

#include <cstdint>
#include <string>
#include <vector>

using Operation = std::uint64_t;

struct ToolCall {
    std::string id, name, arguments;
};

struct Message {
    std::string role, text;
    std::vector<ToolCall> calls;
    std::string toolId;
};

enum class Generation { Idle, Awaiting, Streaming, Tools };
enum class Capture { Idle, Recording, Transcribing };
enum class Playback { Idle, Synthesizing, Playing };
enum class Input { Dialog, Hotkey };

struct SessionState {
    Generation generation = Generation::Idle;
    Capture capture = Capture::Idle;
    Playback playback = Playback::Idle;
    Input microphone = Input::Dialog;
    std::vector<Message> history;
    std::string partial;
    std::string error;
    bool ready() const { return capture == Capture::Idle && generation == Generation::Idle; }
};

// The adapter delivers all completions on the same thread as commands.
class SessionServices {
  public:
    virtual ~SessionServices() = default;
    virtual void changed() = 0;
    virtual void request(Operation, const std::vector<Message>&) = 0;
    virtual void cancelRequest() = 0;
    virtual void runTools(Operation, std::vector<ToolCall>) = 0;
    virtual void record(Operation) = 0;
    virtual void transcribe(Operation) = 0;
    virtual void speak(Operation, const std::string&) = 0;
    virtual void stopSpeech() = 0;
};

class Session {
  public:
    explicit Session(SessionServices& services) : services(services) {}
    const SessionState& state() const { return data; }
    bool submit(std::string text);
    void cancel();
    void toggleRecording(Input source);
    void transcript(Operation id, std::string text);
    void chunk(Operation id, std::string delta);
    void reply(Operation id, std::string text, std::vector<ToolCall> calls = {});
    void toolResults(Operation id, std::vector<std::string> results);
    void fail(Operation id, std::string error);
    bool playing(Operation id);
    bool stopped(Operation id);

  private:
    SessionServices& services;
    SessionState data;
    Operation next = 0, generation = 0, recording = 0, speech = 0;
    size_t turnStart = 0;
    bool accepts(Operation id) const;
    void ask();
    void startSpeech(std::string text);
    void stopSpeech();
};
