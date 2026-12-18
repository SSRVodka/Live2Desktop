#include "interaction/logging.h"
#include "interaction/session.h"

namespace interaction {
void EventLog::operator()(const Event& event) const noexcept {
    if (!sink || threshold == EventLevel::Off)
        return;
    // Payloads can contain user content, service errors or binary data.
    const auto write = [&](EventLevel level, const char* name) {
        if (level > threshold)
            return;
        try {
            sink(level, std::string("event=") + name + " sequence=" + std::to_string(event.sequence) +
                            " run=" + std::to_string(event.run) +
                            " operation=" + std::to_string(event.operation));
        } catch (...) {
            // A failing diagnostic sink must not interrupt delivery to other listeners.
        }
    };
    switch (event.kind) {
    case Kind::RunFailed: return write(EventLevel::Error, "RunFailed");
    case Kind::Failure: return write(EventLevel::Warn, "Failure");
    case Kind::RunStarted: return write(EventLevel::Info, "RunStarted");
    case Kind::RunCompleted: return write(EventLevel::Info, "RunCompleted");
    case Kind::RunCancelled: return write(EventLevel::Info, "RunCancelled");
    case Kind::ToolStarted: return write(EventLevel::Info, "ToolStarted");
    case Kind::ToolCompleted: return write(EventLevel::Info, "ToolCompleted");
    case Kind::CaptureStarted: return write(EventLevel::Info, "CaptureStarted");
    case Kind::CaptureStopped: return write(EventLevel::Info, "CaptureStopped");
    case Kind::SpeechStarted: return write(EventLevel::Info, "SpeechStarted");
    case Kind::SpeechStopped: return write(EventLevel::Info, "SpeechStopped");
    case Kind::TranscriptFinal: return write(EventLevel::Info, "TranscriptFinal");
    case Kind::SynthesisStarted: return write(EventLevel::Info, "SynthesisStarted");
    case Kind::PlaybackStarted: return write(EventLevel::Info, "PlaybackStarted");
    case Kind::PlaybackStopped: return write(EventLevel::Info, "PlaybackStopped");
    case Kind::PlaybackDrained: return write(EventLevel::Info, "PlaybackDrained");
    case Kind::TextDelta: return write(EventLevel::Debug, "TextDelta");
    case Kind::TextCommitted: return write(EventLevel::Debug, "TextCommitted");
    case Kind::TranscriptPartial: return write(EventLevel::Debug, "TranscriptPartial");
    case Kind::Audio: return write(EventLevel::Debug, "Audio");
    case Kind::Image: return write(EventLevel::Debug, "Image");
    }
}
} // namespace interaction
