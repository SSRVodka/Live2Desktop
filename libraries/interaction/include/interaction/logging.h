#pragma once
#include <functional>
#include <string>

namespace interaction {
struct Event;
enum class EventLevel { Off, Error, Warn, Info, Debug };

// A Session listener. The host owns the destination and copies any line it keeps.
struct EventLog {
    EventLevel threshold = EventLevel::Off;
    std::function<void(EventLevel, const std::string&)> sink;
    void operator()(const Event&) const noexcept;
};
} // namespace interaction
