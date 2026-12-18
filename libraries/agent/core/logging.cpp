#include "agent/logging.h"
#include "agent/session.h"

namespace agent {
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
    case Kind::Overflow: return write(EventLevel::Warn, "Overflow");
    case Kind::ApprovalRequested: return write(EventLevel::Info, "ApprovalRequested");
    case Kind::ActionStarted: return write(EventLevel::Info, "ActionStarted");
    case Kind::ActionCompleted: return write(EventLevel::Info, "ActionCompleted");
    case Kind::ActionCancelled: return write(EventLevel::Info, "ActionCancelled");
    case Kind::ActionFailed: return write(EventLevel::Warn, "ActionFailed");
    case Kind::ToolFailed: return write(EventLevel::Warn, "ToolFailed");
    case Kind::Compacting: return write(EventLevel::Info, "Compacting");
    case Kind::Compacted: return write(EventLevel::Info, "Compacted");
    case Kind::SkillActivated: return write(EventLevel::Info, "SkillActivated");
    case Kind::SkillDeactivated: return write(EventLevel::Info, "SkillDeactivated");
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
} // namespace agent
