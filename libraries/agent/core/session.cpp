#include "runtime.h"
#include <algorithm>
#include <cctype>
#include <set>
namespace agent {
namespace {
std::string trim(std::string s) {
    const auto first = s.find_first_not_of(" \r\n\t");
    return first == s.npos ? "" : s.substr(first, s.find_last_not_of(" \r\n\t") - first + 1);
}
std::string speakable(std::string s) {
    size_t pos = 0;
    constexpr const char* fence = "\x60\x60\x60";
    while ((pos = s.find(fence, pos)) != s.npos) {
        auto end = s.find(fence, pos + 3);
        s.erase(pos, end == s.npos ? s.npos : end + 3 - pos);
    }
    s.erase(std::remove_if(s.begin(), s.end(), [](char c) { return c == '#' || c == '*' || c == '\x60'; }),
            s.end());
    return s;
}
// Re-evaluate the unclosed sentence when a chunk ends inside markup or a URL.
struct SlashCommand {
    std::string name, arguments;
};
bool parseSlashCommand(const std::string& text, SlashCommand& command) {
    if (text.size() < 2 || text.front() != '/' || std::isspace(static_cast<unsigned char>(text[1])))
        return false;
    const auto end = text.find_first_of(" \r\n\t", 1);
    command.name = text.substr(1, end == text.npos ? text.size() - 1 : end - 1);
    command.arguments = end == text.npos ? "" : trim(text.substr(end + 1));
    return true;
}
size_t sentenceEnd(const std::string& s, bool phrase) {
    for (size_t i = 0; i < s.size(); ++i) {
        if (s.compare(i, 3, "。") == 0 || s.compare(i, 3, "！") == 0 || s.compare(i, 3, "？") == 0)
            return i + 3;
        if (s[i] == '\n')
            return i + 1;
        if (i + 1 < s.size() && !std::isspace((unsigned char)s[i + 1]))
            continue;
        if (s[i] == '!' || s[i] == '?')
            return i + 1;
        if (s[i] == '.') {
            const auto word = s.substr(s.find_last_of(" \t\n", i) + 1, i - s.find_last_of(" \t\n", i));
            if (word == "Dr." || word == "Mr." || word == "Mrs." || word == "Ms." || word == "e.g." ||
                word == "i.e." || word.size() == 2)
                continue;
            if (i + 1 == s.size() && i && std::isdigit((unsigned char)s[i - 1]))
                continue;
            return i + 1;
        }
    }
    auto space = s.find_last_of(" \t");
    return phrase && space != s.npos ? space + 1 : 0;
}
} // namespace
std::string SessionState::visibleReply() const {
    return partial;
}
Activity SessionState::activity() const {
    if (capture == Capture::Recording && (!automaticCapture || voiceActive))
        return Activity::Listening;
    if (playback == Playback::Playing)
        return Activity::Speaking;
    if (capture == Capture::Transcribing || generation != Generation::Idle ||
        playback == Playback::Synthesizing)
        return Activity::Thinking;
    return Activity::Idle;
}
void Session::dispatch(std::function<void()> f) {
    pending.push_back(std::move(f));
    if (busy)
        return;
    busy = true;
    try {
        while (!pending.empty()) {
            auto task = std::move(pending.front());
            pending.pop_front();
            task();
        }
    } catch (...) {
        busy = false;
        pending.clear();
        throw;
    }
    busy = false;
}
Operation Session::allocate() {
    // A delayed approval or provider completion must never match a different session.
    static std::atomic<Operation> serial{0};
    return serial.fetch_add(1, std::memory_order_relaxed) + 1;
}
void Session::notify(Kind kind, Operation id, std::string payload, const Frame* frame, std::string name) {
    Event event{kind, id, ++serial, std::move(payload), run, frame, conversation, std::move(name)};
    if (auto it = runtime->jobs.find(id); it != runtime->jobs.end()) {
        event.run = it->second->request.run;
        event.parent = it->second->request.parent;
    }
    observers.publish(event);
    if (closing)
        return;
    const size_t count = listeners.size();
    for (size_t i = 0; i < count; ++i) {
        try {
            listeners[i](event);
        } catch (...) {
        } // An observer cannot interrupt a state transition.
    }
    services->changed();
}
bool Session::submit(std::string text, std::vector<Frame> parts) {
    if (busy) {
        dispatch([this, text = std::move(text), parts = std::move(parts)]() mutable {
            submitNow(std::move(text), std::move(parts));
        });
        return true;
    }
    bool result = false;
    dispatch([&] { result = submitNow(std::move(text), std::move(parts)); });
    return result;
}
bool Session::submitNow(std::string text, std::vector<Frame> parts, bool commands) {
    text = trim(text);
    data.error.clear();
    data.transcript.clear();
    speechFailed = false;
    SlashCommand command;
    if (commands && parseSlashCommand(text, command)) {
        auto reject = [&](const std::string& message) {
            data.error = message;
            notify(Kind::Failure, 0, data.error);
            return false;
        };
        if (!data.ready())
            return reject("Commands require an idle session");
        if (!parts.empty())
            return reject("Slash commands do not accept attachments");
        if (command.name == "compact") {
            if (!command.arguments.empty())
                return reject("/compact does not accept arguments");
            try {
                runtime->context(true, runtime->definitions());
                return true;
            } catch (...) {
                return reject("Unable to compact context");
            }
        }
        if (command.name == "clear") {
            if (!command.arguments.empty())
                return reject("/clear does not accept arguments");
            stopSpeech();
            try {
                runtime->repository.clear();
            } catch (...) {
                return reject("Unable to clear conversation");
            }
            history.clear();
            runtime->retainPinned();
            runtime->pages.clear();
            services->changed();
            return true;
        }
        if (command.name == "skill") {
            const auto end = command.arguments.find_first_of(" \r\n\t");
            if (command.arguments.empty() || end != command.arguments.npos)
                return reject("Usage: /skill <skill-name>");
            if (!runtime->skills.count(command.arguments))
                return reject("Unknown skill: " + command.arguments);
            try {
                runtime->activate(command.arguments);
                services->changed();
                return true;
            } catch (...) {
                return reject("Unable to activate skill: " + command.arguments);
            }
        }
        if (command.name == "call") {
            const auto end = command.arguments.find_first_of(" \r\n\t");
            if (command.arguments.empty() || end == command.arguments.npos)
                return reject("Usage: /call <tool-name> <json-object>");
            const auto name = command.arguments.substr(0, end);
            const auto arguments = trim(command.arguments.substr(end + 1));
            if (arguments.empty())
                return reject("Usage: /call <tool-name> <json-object>");
            std::string error;
            if (!runtime->callUserTool(text, name, arguments, error))
                return reject(error);
            return true;
        }
        return reject("Unknown command: /" + command.name);
    }
    if (!data.ready() || (text.empty() && parts.empty()))
        return false;
    auto caps = capabilities();
    bool valid = text.empty() || caps.text;
    for (const auto& p : parts)
        valid &=
            !p.bytes.empty() && p.bytes.size() <= 16 * 1024 * 1024 &&
            ((p.kind == Modality::Image && caps.image) || (p.kind == Modality::Audio && caps.audioInput));
    if (!valid) {
        data.error = "Unsupported agent input";
        notify(Kind::Failure, 0, data.error);
        return false;
    }
    stopSpeech();
    run = allocate();
    turnStart = history.size();
    store({"user", std::move(text), {}, {}, std::move(parts)});
    ask();
    return true;
}
std::vector<std::string> Session::commandSuggestions(const std::string& text) const {
    return runtime->commandSuggestions(text);
}

void Session::ask() {
    data.generation = Generation::Awaiting;
    const bool firstRequest = data.history.back().role == "user";
    generation = firstRequest ? run : allocate();
    spoken = 0;
    allowed = provisional = false;
    data.images.clear();
    imageBytes = 0;
    tagPrefix.clear();
    privateEnd.clear();
    std::fill_n(expected, 3, 0);
    std::fill_n(lastTime, 3, 0);
    activeTools.clear();
    finishedTools.clear();
    if (firstRequest)
        notify(Kind::RunStarted, run);
    else
        services->changed();
    runtime->request();
}
bool Session::accepts(Operation id) const {
    return id == generation &&
           (data.generation == Generation::Awaiting || data.generation == Generation::Streaming);
}
void Session::chunk(Operation id, std::string delta, bool committed) {
    dispatch([this, id, delta = std::move(delta), committed] { append(id, delta, committed); });
}
// Consume reasoning tags before exposing a delta or a snapshot. Keep only an
// incomplete delimiter between chunks, never the private body.
std::string Session::displayText(std::string_view bytes, bool final) {
    std::string output;
    for (char c : bytes) {
        if (c == '<') {
            if (privateEnd.empty())
                output += tagPrefix;
            tagPrefix = "<";
        } else if (!tagPrefix.empty()) {
            tagPrefix += c;
            if (!privateEnd.empty()) {
                if (privateEnd == tagPrefix)
                    privateEnd.clear();
                else if (privateEnd.find(tagPrefix) == 0)
                    continue;
            } else if (tagPrefix == "<think>" || tagPrefix == "<reasoning>") {
                privateEnd = "</" + tagPrefix.substr(1);
            } else if (std::string_view("<think>").find(tagPrefix) == 0 ||
                       std::string_view("<reasoning>").find(tagPrefix) == 0) {
                continue;
            } else
                output += tagPrefix;
            tagPrefix.clear();
        } else if (privateEnd.empty())
            output += c;
    }
    if (final && privateEnd.empty())
        output += tagPrefix;
    return output;
}
void Session::append(Operation id, const std::string& delta, bool committed) {
    if (!accepts(id) || delta.empty())
        return;
    if (data.partial.size() + delta.size() > 8 * 1024 * 1024) {
        fail(id, "Response too long");
        return;
    }
    data.generation = Generation::Streaming;
    auto clean = displayText(delta, false);
    if (clean.empty())
        return;
    data.partial += clean;
    notify(Kind::TextDelta, id, clean);
    provisional |= !committed;
    allowed = committed && !provisional;
    if (allowed && clean.find_first_of(".?!\n。？！") != std::string::npos)
        commit(false);
}
Flow Session::receive(Operation id, const Frame& frame, bool committed) {
    if (!accepts(id))
        return Flow::Closed;
    const auto i = static_cast<unsigned>(frame.kind);
    if (i >= 3)
        return Flow::Invalid;
    if (frame.sequence < expected[i])
        return Flow::Duplicate;
    if (frame.sequence > expected[i]) {
        fail(id, "Stream sequence gap");
        return Flow::Gap;
    }
    if (frame.timestampUs < lastTime[i] || frame.bytes.empty() || frame.bytes.size() > 16 * 1024 * 1024 ||
        (frame.kind == Modality::Audio && !capabilities().audioOutput)) {
        fail(id, "Invalid frame");
        return Flow::Invalid;
    }
    if (frame.kind == Modality::Image && imageBytes + frame.bytes.size() > 16 * 1024 * 1024) {
        fail(id, "Image response too large");
        return Flow::Invalid;
    }
    if (queuedBytes[i] + frame.bytes.size() > 16 * 1024 * 1024)
        return Flow::Full;
    if (frame.kind == Modality::Image)
        imageBytes += frame.bytes.size();
    lastTime[i] = frame.timestampUs;
    ++expected[i];
    queuedBytes[i] += frame.bytes.size();
    dispatch([this, id, frame, i, committed] {
        queuedBytes[i] -= frame.bytes.size();
        if (!accepts(id))
            return;
        if (frame.kind == Modality::Text) {
            append(id, frame.bytes, committed);
        } else if (frame.kind == Modality::Image) {
            data.images.push_back(frame);
            notify(Kind::Image, id, {}, &frame);
        } else {
            nativeAudio = true;
            notify(Kind::Audio, id, {}, &frame);
        }
    });
    return Flow::Accepted;
}
void Session::commit(bool final, bool phrase) {
    auto s = speakable(data.partial);
    while (spoken < s.size()) {
        auto rest = s.substr(spoken);
        auto length = final ? rest.size() : sentenceEnd(rest, phrase);
        if (!length)
            break;
        auto text = trim(rest.substr(0, length));
        spoken += length;
        if (text.empty())
            continue;
        notify(Kind::TextCommitted, generation, text);
        if (runtime->config.autoSpeak && !capabilities().audioOutput)
            startSpeech(text);
    }
}
void Session::flushPhrase(Operation id) {
    dispatch([this, id] {
        if (allowed && accepts(id))
            commit(false, true);
    });
}
void Session::reply(Operation id, std::string text, std::vector<ToolCall> calls) {
    dispatch([this, id, text = std::move(text), calls = std::move(calls)]() mutable {
        if (!accepts(id))
            return;
        if (!activeTools.empty() || (!calls.empty() && provider && provider->ownsTools())) {
            fail(id, "Unresolved tool activity");
            return;
        }
        if (text.size() > 8 * 1024 * 1024 - data.partial.size()) {
            fail(id, "Response too long");
            return;
        }
        data.partial += displayText(text, true);
        auto answer = trim(data.visibleReply());
        if (calls.empty()) {
            if (answer.empty() && data.images.empty() && !nativeAudio) {
                fail(id, "Empty response");
                return;
            }
            commit(true);
        } else {
            if (calls.size() > 64) {
                fail(id, "Too many tool calls");
                return;
            }
            std::set<std::string> ids;
            for (auto& c : calls)
                if (c.id.empty() || !ids.insert(c.id).second) {
                    fail(id, "Invalid tool call ID");
                    return;
                }
        }
        store({"assistant", std::move(answer), calls, {}, std::move(data.images)});
        data.images.clear();
        data.partial.clear();
        nativeAudio = false;
        if (!calls.empty()) {
            data.generation = Generation::Tools;
            generation = allocate();
            runtime->run(std::move(calls));
        } else {
            try {
                runtime->repository.save(history, turnStart);
            } catch (...) {
                fail(id, "Unable to persist conversation");
                return;
            }
            runtime->endTurn();
            data.generation = Generation::Idle;
            notify(Kind::RunCompleted, run);
            finishSpeech();
        }
    });
}
void Session::toolActivity(Operation id, std::string callId, bool started) {
    dispatch([this, id, callId = std::move(callId), started] {
        if (!accepts(id) || callId.empty() || finishedTools.count(callId))
            return;
        if (started) {
            if (activeTools.insert(callId).second)
                notify(Kind::ToolStarted, id, callId);
        } else if (activeTools.erase(callId)) {
            finishedTools.insert(callId);
            notify(Kind::ToolCompleted, id, callId);
        }
    });
}
void Session::interrupt() {
    if (data.generation == Generation::Idle && userToolPending)
        runtime->cancel();
    if (data.generation != Generation::Idle) {
        data.generation = Generation::Idle;
        data.partial.clear();
        nativeAudio = false;
        data.images.clear();
        abandon();
        notify(Kind::RunCancelled, run);
    }
    if (data.capture != Capture::Idle) {
        bool capturing = data.capture == Capture::Recording;
        data.capture = Capture::Idle;
        data.voiceActive = false;
        data.transcript.clear();
        services->stopCapture();
        if (capturing)
            notify(Kind::CaptureStopped, recording);
        else
            services->changed();
    }
    stopSpeech();
}
void Session::cancel() {
    dispatch([this] { interrupt(); });
}
void Session::fail(Operation id, std::string error) {
    dispatch([this, id, error = std::move(error)] {
        if (!id)
            return;
        Kind kind = Kind::Failure;
        if (id == generation && data.generation != Generation::Idle) {
            data.generation = Generation::Idle;
            data.partial.clear();
            nativeAudio = false;
            data.images.clear();
            abandon();
            stopSpeech();
            kind = Kind::RunFailed;
        } else if (id == recording && data.capture != Capture::Idle) {
            data.capture = Capture::Idle;
            data.voiceActive = false;
            data.transcript.clear();
            services->stopCapture();
        } else if (id == speech) {
            speechFailed = true;
            stopSpeech();
        } else
            return;
        data.error = error;
        notify(kind, kind == Kind::RunFailed ? run : id, error);
    });
}
void Session::toggleRecording(Input source) {
    dispatch([this, source] {
        if (data.capture == Capture::Idle) {
            if (!services->captureEnabled())
                return;
            interrupt();
            data.error.clear();
            data.capture = Capture::Recording;
            data.transcript.clear();
            data.automaticCapture = services->automaticCapture();
            data.microphone = source;
            run = 0;
            recording = allocate();
            notify(Kind::CaptureStarted, recording);
            services->record(recording);
        } else if (data.capture == Capture::Recording && source == data.microphone) {
            data.capture = Capture::Transcribing;
            data.voiceActive = false;
            notify(Kind::CaptureStopped, recording);
            services->transcribe(recording);
        }
    });
}
void Session::preview(Operation id, std::string text) {
    dispatch([this, id, text = std::move(text)] {
        if (id == recording && data.capture != Capture::Idle) {
            data.transcript = text;
            notify(Kind::TranscriptPartial, id, text);
        }
    });
}
void Session::boundary(Operation id, bool active) {
    dispatch([this, id, active] {
        if (id == recording && data.capture == Capture::Recording && data.voiceActive != active) {
            data.voiceActive = active;
            notify(active ? Kind::SpeechStarted : Kind::SpeechStopped, id);
            if (!active && data.automaticCapture) {
                data.capture = Capture::Transcribing;
                notify(Kind::CaptureStopped, id);
            }
        }
    });
}
void Session::transcript(Operation id, std::string text) {
    dispatch([this, id, text = std::move(text)] {
        if (id != recording || data.capture == Capture::Idle)
            return;
        data.capture = Capture::Idle;
        data.voiceActive = false;
        const auto final = trim(text);
        const bool send = capabilities().text && !final.empty();
        data.transcript = send ? "" : final;
        notify(Kind::TranscriptFinal, id, final);
        if (send)
            submitNow(final, {}, false);
    });
}
void Session::startSpeech(std::string text) {
    if (speechFailed || text.empty() || !services->speechEnabled())
        return;
    if (!speech) {
        speech = allocate();
        data.playback = Playback::Synthesizing;
        notify(Kind::SynthesisStarted, speech);
    }
    services->speak(speech, text);
}
void Session::finishSpeech() {
    if (speech)
        services->finishSpeech(speech);
}
void Session::stopSpeech() {
    if (!speech)
        return;
    auto old = std::exchange(speech, 0);
    data.playback = Playback::Idle;
    services->stopSpeech();
    notify(Kind::PlaybackStopped, old);
}
bool Session::playing(Operation id) {
    if (!id || id != speech)
        return false;
    dispatch([this, id] {
        if (id == speech && data.playback != Playback::Playing) {
            data.playback = Playback::Playing;
            notify(Kind::PlaybackStarted, id);
        }
    });
    return true;
}
bool Session::stopped(Operation id) {
    if (!id || id != speech)
        return false;
    dispatch([this, id] {
        if (id == speech) {
            speech = 0;
            data.playback = Playback::Idle;
            notify(Kind::PlaybackDrained, id);
        }
    });
    return true;
}
} // namespace agent
