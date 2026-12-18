#include "interaction/session.h"
#include <algorithm>
#include <cctype>
#include <set>
namespace interaction {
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
void IAgentBackend::begin(Message m) {
    turnStart = history.size();
    history.push_back(std::move(m));
}
void IAgentBackend::complete(Message m) { history.push_back(std::move(m)); }
bool IAgentBackend::resolve(const std::vector<std::string>& results) {
    const auto calls = history.back().calls;
    if (calls.size() != results.size())
        return false;
    for (size_t i = 0; i < calls.size(); ++i)
        history.push_back({"tool", results[i], {}, calls[i].id});
    return true;
}
void IAgentBackend::abandon() { history.resize(turnStart); }
void IAgentBackend::clear() {
    history.clear();
    turnStart = 0;
}

Activity SessionState::activity() const {
    if (capture == Capture::Recording || voiceActive)
        return Activity::Listening;
    if (playback == Playback::Playing)
        return Activity::Speaking;
    if (!ready() || playback == Playback::Synthesizing)
        return Activity::Thinking;
    return Activity::Idle;
}
Session::Session(IAgentBackend& b, SessionServices& io) : backend(b), services(io), data{b.snapshot()} {}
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
void Session::notify(Kind kind, Operation id, std::string payload) {
    Event event{kind, id, ++serial, std::move(payload)};
    for (const auto& listener : listeners)
        listener(event);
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
bool Session::submitNow(std::string text, std::vector<Frame> parts) {
    text = trim(text);
    if (!data.ready() || (text.empty() && parts.empty()))
        return false;
    data.error.clear();
    if (parts.empty() && text == "/clear") {
        stopSpeech();
        backend.clear();
        services.changed();
        return true;
    }
    if (parts.empty() && (text == "/say" || text.rfind("/say ", 0) == 0)) {
        stopSpeech();
        startSpeech(trim(text.substr(4)));
        finishSpeech();
        return true;
    }
    auto caps = backend.capabilities();
    bool valid = text.empty() || caps.text;
    for (const auto& p : parts)
        valid &= !p.bytes.empty() && ((p.kind == Modality::Image && caps.image) ||
                                      (p.kind == Modality::Audio && caps.audioInput));
    if (!valid) {
        data.error = "Unsupported agent input";
        notify(Kind::Failure, 0, data.error);
        return false;
    }
    stopSpeech();
    backend.begin({"user", std::move(text), {}, {}, std::move(parts)});
    ask();
    return true;
}
void Session::ask() {
    data.generation = Generation::Awaiting;
    generation = ++next;
    spoken = 0;
    allowed = false;
    images.clear();
    std::fill_n(expected, 3, 0);
    if (data.history.back().role == "user") {
        run = generation;
        notify(Kind::RunStarted, run);
    }
    backend.request(generation, backend.snapshot());
}
bool Session::accepts(Operation id) const {
    return id == generation &&
           (data.generation == Generation::Awaiting || data.generation == Generation::Streaming);
}
void Session::chunk(Operation id, std::string delta, bool committed) {
    dispatch([this, id, delta = std::move(delta), committed] {
        if (!accepts(id))
            return;
        data.generation = Generation::Streaming;
        data.partial += delta;
        notify(Kind::TextDelta, id, delta);
        allowed = committed;
        if (allowed)
            commit(false);
    });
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
    if (frame.bytes.empty() || frame.bytes.size() > 16 * 1024 * 1024 ||
        (frame.kind == Modality::Audio && !backend.capabilities().audioOutput)) {
        fail(id, "Invalid frame");
        return Flow::Invalid;
    }
    ++expected[i];
    if (frame.kind == Modality::Text)
        chunk(id, frame.bytes, committed);
    else
        dispatch([this, id, frame] {
            if (!accepts(id))
                return;
            if (frame.kind == Modality::Image) {
                images.push_back(frame);
                notify(Kind::Image, id, frame.bytes);
            } else {
                nativeAudio = true;
                notify(Kind::Audio, id, frame.bytes);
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
        if (!backend.capabilities().audioOutput)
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
        data.partial += text;
        auto answer = trim(visible(data.partial, false));
        if (calls.empty()) {
            if (answer.empty() && images.empty() && !nativeAudio) {
                fail(id, "Empty response");
                return;
            }
            commit(true);
        } else {
            std::set<std::string> ids;
            for (auto& c : calls)
                if (c.id.empty() || !ids.insert(c.id).second) {
                    fail(id, "Invalid tool call ID");
                    return;
                }
        }
        backend.complete({"assistant", std::move(answer), calls, {}, std::move(images)});
        data.partial.clear();
        nativeAudio = false;
        if (!calls.empty()) {
            data.generation = Generation::Tools;
            generation = ++next;
            for (auto& c : calls)
                notify(Kind::ToolStarted, generation, c.id);
            backend.runTools(generation, std::move(calls));
        } else {
            data.generation = Generation::Idle;
            notify(Kind::RunCompleted, run);
            finishSpeech();
        }
    });
}
void Session::toolResults(Operation id, std::vector<std::string> results) {
    dispatch([this, id, results = std::move(results)] {
        if (generation != id || data.generation != Generation::Tools)
            return;
        const auto calls = data.history.back().calls;
        if (!backend.resolve(results)) {
            fail(id, "Missing tool result");
            return;
        }
        for (auto& c : calls)
            notify(Kind::ToolCompleted, id, c.id);
        ask();
    });
}
void Session::interrupt() {
    if (data.generation != Generation::Idle) {
        data.generation = Generation::Idle;
        data.partial.clear();
        nativeAudio = false;
        images.clear();
        backend.abandon();
        backend.cancelRequest();
        notify(Kind::RunCancelled, run);
    }
    if (data.capture != Capture::Idle) {
        data.capture = Capture::Idle;
        data.voiceActive = false;
        data.transcript.clear();
        services.stopCapture();
        notify(Kind::CaptureStopped, recording);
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
            images.clear();
            backend.abandon();
            backend.cancelRequest();
            stopSpeech();
            kind = Kind::RunFailed;
        } else if (id == recording && data.capture != Capture::Idle) {
            data.capture = Capture::Idle;
            data.voiceActive = false;
            data.transcript.clear();
            services.stopCapture();
        } else if (id == speech)
            stopSpeech();
        else
            return;
        data.error = error;
        notify(kind, kind == Kind::RunFailed ? run : id, error);
    });
}
void Session::toggleRecording(Input source) {
    dispatch([this, source] {
        if (data.capture == Capture::Idle) {
            interrupt();
            data.error.clear();
            data.capture = Capture::Recording;
            data.microphone = source;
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
        }
    });
}
void Session::transcript(Operation id, std::string text) {
    dispatch([this, id, text = std::move(text)] {
        if (id != recording || data.capture == Capture::Idle)
            return;
        data.capture = Capture::Idle;
        data.voiceActive = false;
        data.transcript.clear();
        notify(Kind::TranscriptFinal, id, text);
        if (!trim(text).empty())
            submit(text);
    });
}
void Session::startSpeech(std::string text) {
    if (text.empty() || !backend.capabilities().speech)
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
} // namespace interaction
