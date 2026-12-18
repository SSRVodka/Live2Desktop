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
std::string visible(std::string s, bool speech) {
    for (auto open : {std::string("<think>"), std::string("<reasoning>"), std::string("\x60\x60\x60")}) {
        if (!speech && open.front() == '\x60')
            continue;
        auto close = open.front() == '<' ? "</" + open.substr(1) : open;
        size_t p = 0;
        while ((p = s.find(open, p)) != s.npos) {
            auto end = s.find(close, p + open.size());
            s.erase(p, end == s.npos ? s.npos : end + close.size() - p);
        }
    }
    if (speech)
        s.erase(
            std::remove_if(s.begin(), s.end(), [](char c) { return c == '#' || c == '*' || c == '\x60'; }),
            s.end());
    return s;
}
// Re-evaluate the unclosed sentence when a chunk ends inside markup or a URL.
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
    return visible(partial, false);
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
void Session::notify(Kind kind, Operation id, std::string payload, const Frame* frame, std::string name) {
    Event event{kind, id, ++serial, std::move(payload), run, frame, conversation, std::move(name)};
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
    services.changed();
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
    if (!data.ready() || (text.empty() && parts.empty()))
        return false;
    data.error.clear();
    data.transcript.clear();
    speechFailed = false;
    if (commands && parts.empty() && text == "/compact") {
        try {
            runtime->context(true);
            return true;
        } catch (...) {
            data.error = "Unable to compact context";
            notify(Kind::Failure, 0, data.error);
            return false;
        }
    }
    if (commands && parts.empty() && text == "/clear") {
        stopSpeech();
        try {
            runtime->repository.clear();
        } catch (...) {
            data.error = "Unable to clear conversation";
            notify(Kind::Failure, 0, data.error);
            return false;
        }
        history.clear();
        services.changed();
        return true;
    }
    if (commands && parts.empty() && (text == "/say" || text.rfind("/say ", 0) == 0)) {
        if (!services.speechEnabled() || trim(text.substr(4)).empty()) {
            data.error = "Speech synthesis and text are required";
            notify(Kind::Failure, 0, data.error);
            return false;
        }
        stopSpeech();
        run = 0;
        startSpeech(trim(text.substr(4)));
        finishSpeech();
        return true;
    }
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
    if (commands && !text.empty() && text.front() == '/') {
        auto name = text.substr(1, text.find_first_of(" \n") - 1);
        if (runtime->skills.count(name)) {
            try {
                runtime->activate(name);
            } catch (...) {
                data.error = "Unable to load skill";
                notify(Kind::Failure, 0, data.error);
                return false;
            }
        }
    }
    turnStart = history.size();
    store({"user", std::move(text), {}, {}, std::move(parts)});
    ask();
    return true;
}
void Session::ask() {
    data.generation = Generation::Awaiting;
    generation = ++next;
    spoken = 0;
    allowed = provisional = false;
    data.images.clear();
    std::fill_n(expected, 3, 0);
    std::fill_n(lastTime, 3, 0);
    activeTools.clear();
    finishedTools.clear();
    if (data.history.back().role == "user") {
        run = generation;
        notify(Kind::RunStarted, run);
    } else
        services.changed();
    runtime->request();
}
bool Session::accepts(Operation id) const {
    return id == generation &&
           (data.generation == Generation::Awaiting || data.generation == Generation::Streaming);
}
void Session::chunk(Operation id, std::string delta, bool committed) {
    dispatch([this, id, delta = std::move(delta), committed] { append(id, delta, committed); });
}
void Session::append(Operation id, const std::string& delta, bool committed) {
    if (!accepts(id) || delta.empty())
        return;
    if (data.partial.size() + delta.size() > 8 * 1024 * 1024) {
        fail(id, "Response too long");
        return;
    }
    data.generation = Generation::Streaming;
    data.partial += delta;
    notify(Kind::TextDelta, id, delta);
    provisional |= !committed;
    allowed = committed && !provisional;
    if (allowed && delta.find_first_of(".?!\n。？！") != std::string::npos)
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
    if (queuedBytes[i] + frame.bytes.size() > 16 * 1024 * 1024)
        return Flow::Full;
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
    auto s = visible(data.partial, true);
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
        data.partial += text;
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
            generation = ++next;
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
        services.stopCapture();
        if (capturing)
            notify(Kind::CaptureStopped, recording);
        else
            services.changed();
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
            services.stopCapture();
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
            if (!services.captureEnabled())
                return;
            interrupt();
            data.error.clear();
            data.capture = Capture::Recording;
            data.transcript.clear();
            data.automaticCapture = services.automaticCapture();
            data.microphone = source;
            run = 0;
            recording = ++next;
            notify(Kind::CaptureStarted, recording);
            services.record(recording);
        } else if (data.capture == Capture::Recording && source == data.microphone) {
            data.capture = Capture::Transcribing;
            data.voiceActive = false;
            notify(Kind::CaptureStopped, recording);
            services.transcribe(recording);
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
    if (speechFailed || text.empty() || !services.speechEnabled())
        return;
    if (!speech) {
        speech = ++next;
        data.playback = Playback::Synthesizing;
        notify(Kind::SynthesisStarted, speech);
    }
    services.speak(speech, text);
}
void Session::finishSpeech() {
    if (speech)
        services.finishSpeech(speech);
}
void Session::stopSpeech() {
    if (!speech)
        return;
    auto old = std::exchange(speech, 0);
    data.playback = Playback::Idle;
    services.stopSpeech();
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
