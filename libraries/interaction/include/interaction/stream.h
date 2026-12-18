#pragma once
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <utility>

namespace interaction {
using Operation = std::uint64_t;
enum class Modality { Text, Image, Audio };
struct Frame {
    Modality kind;
    std::string bytes; // Binary payloads may include NULs.
    std::uint64_t sequence = 0, timestampUs = 0;
    std::string format;
};
enum class Flow { Accepted, Duplicate, Full, Closed, Gap, Invalid };

// One writer and reader on the session executor. Full does not consume a sequence number.
class Stream {
  public:
    explicit Stream(size_t limit) : limit(limit) {}
    Flow push(const Frame& frame) {
        if (closed)
            return Flow::Closed;
        if (frame.sequence < next)
            return Flow::Duplicate;
        if (frame.sequence > next) {
            cancel();
            return Flow::Gap;
        }
        if (frame.bytes.empty() || frame.bytes.size() > limit || frame.timestampUs < time) {
            cancel();
            return Flow::Invalid;
        }
        if (frame.bytes.size() > limit - used)
            return Flow::Full;
        queue.push_back(frame);
        used += frame.bytes.size();
        ++next;
        time = frame.timestampUs;
        return Flow::Accepted;
    }
    std::optional<Frame> pop() {
        if (queue.empty())
            return {};
        auto result = std::move(queue.front());
        queue.pop_front();
        used -= result.bytes.size();
        return result;
    }
    void finish() { closed = true; }
    void cancel() {
        finish();
        queue.clear();
        used = 0;
    }
    bool drained() const { return closed && queue.empty(); }
    size_t size() const { return used; }

  private:
    size_t limit, used = 0;
    uint64_t next = 0, time = 0;
    bool closed = false;
    std::deque<Frame> queue;
};
} // namespace interaction
