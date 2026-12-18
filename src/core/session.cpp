#include "core/session.h"
#include <algorithm>
#include <utility>

namespace {
std::string trim(std::string text) {
    const auto first = text.find_first_not_of(" \r\n\t");
    if (first == std::string::npos) return {};
    return text.substr(first, text.find_last_not_of(" \r\n\t") - first + 1);
}

void strip(std::string& text, const std::string& open, const std::string& close) {
    size_t pos = 0;
    while ((pos = text.find(open, pos)) != std::string::npos) {
        auto end = text.find(close, pos + open.size());
        text.erase(pos, end == std::string::npos ? end : end + close.size() - pos);
    }
}
} // namespace

bool Session::submit(std::string text) {
    text = trim(std::move(text));
    if (!data.ready() || text.empty()) return false;
    data.error.clear();
    if (text == "/clear") {
        data.history.clear();
        stopSpeech();
        services.changed();
    } else if (text == "/say" || text.rfind("/say ", 0) == 0) {
        startSpeech(trim(text.substr(4)));
    } else {
        turnStart = data.history.size();
        data.history.push_back({"user", std::move(text), {}, {}});
        ask();
    }
    return true;
}

void Session::ask() {
    data.generation = Generation::Awaiting;
    generation = ++next;
    services.changed();
    services.request(generation, data.history);
}

bool Session::accepts(Operation id) const {
    return generation == id &&
           (data.generation == Generation::Awaiting || data.generation == Generation::Streaming);
}

void Session::chunk(Operation id, std::string delta) {
    if (!accepts(id)) return;
    data.generation = Generation::Streaming;
    data.partial += delta;
    services.changed();
}

void Session::reply(Operation id, std::string text, std::vector<ToolCall> calls) {
    if (!accepts(id)) return;
    text = std::exchange(data.partial, {}) + text;
    strip(text, "<think>", "</think>");
    text = trim(std::move(text));
    if (calls.empty() && text.empty()) {
        fail(id, "Empty response");
        return;
    }
    data.history.push_back({"assistant", text, calls, {}});
    if (!calls.empty()) {
        data.generation = Generation::Tools;
        generation = ++next;
        services.changed();
        services.runTools(generation, std::move(calls));
        return;
    }
    data.generation = Generation::Idle;
    strip(text, "```", "```");
    text.erase(std::remove(text.begin(), text.end(), '#'), text.end());
    for (auto pos = text.find("**"); pos != std::string::npos; pos = text.find("**", pos))
        text.erase(pos, 2);
    startSpeech(trim(std::move(text)));
}

void Session::toolResults(Operation id, std::vector<std::string> results) {
    if (generation != id || data.generation != Generation::Tools) return;
    const auto calls = data.history.back().calls;
    if (results.size() != calls.size()) {
        fail(id, "Missing tool result");
        return;
    }
    for (size_t i = 0; i < calls.size(); ++i)
        data.history.push_back({"tool", std::move(results[i]), {}, calls[i].id});
    ask();
}

void Session::cancel() {
    if (data.generation == Generation::Idle) return;
    data.generation = Generation::Idle;
    data.history.resize(turnStart);
    data.partial.clear();
    services.cancelRequest();
    services.changed();
}

void Session::fail(Operation id, std::string error) {
    if (id == generation && data.generation != Generation::Idle) {
        data.error = std::move(error);
        cancel();
        return;
    }
    if (id == recording && data.capture != Capture::Idle)
        data.capture = Capture::Idle;
    else if (id == speech && data.playback != Playback::Idle)
        stopSpeech();
    else
        return;
    data.error = std::move(error);
    services.changed();
}

void Session::toggleRecording(Input source) {
    if (data.ready()) {
        stopSpeech();
        data.error.clear();
        data.microphone = source;
        data.capture = Capture::Recording;
        recording = ++next;
        services.changed();
        services.record(recording);
    } else if (data.capture == Capture::Recording && source == data.microphone) {
        data.capture = Capture::Transcribing;
        services.changed();
        services.transcribe(recording);
    }
}

void Session::transcript(Operation id, std::string text) {
    if (id != recording || data.capture != Capture::Transcribing) return;
    data.capture = Capture::Idle;
    if (!submit(std::move(text))) services.changed();
}

void Session::startSpeech(std::string text) {
    stopSpeech();
    if (!text.empty()) {
        speech = ++next;
        data.playback = Playback::Synthesizing;
        services.speak(speech, text);
    }
    services.changed();
}

void Session::stopSpeech() {
    if (data.playback == Playback::Idle) return;
    data.playback = Playback::Idle;
    services.stopSpeech();
}

bool Session::playing(Operation id) {
    if (id != speech || data.playback != Playback::Synthesizing) return false;
    data.playback = Playback::Playing;
    services.changed();
    return true;
}

bool Session::stopped(Operation id) {
    if (id != speech || data.playback == Playback::Idle) return false;
    data.playback = Playback::Idle;
    services.changed();
    return true;
}
