#pragma once
#include <cstdint>
#include <deque>
#include <string>
#include <string_view>
#include <optional>
#include <vector>

namespace interaction::audio {
enum class Sample { S16, F32 };
struct Format {
    unsigned rate = 0, channels = 1;
    Sample sample = Sample::S16;
    unsigned stride() const { return channels * (sample == Sample::S16 ? 2 : 4); }
    bool valid() const { return rate >= 8000 && rate <= 192000 && (channels == 1 || channels == 2); }
};
std::string wav(Format format, std::string_view pcm);

// Feed arbitrary byte boundaries. A missing source format selects incremental WAV input.
class Converter {
  public:
    Converter(Format target, std::optional<Format> source = {});
    std::string feed(std::string_view bytes, bool final = false);

  private:
    Format out, in;
    std::string carry;
    uint64_t remaining = UINT64_MAX, phase = 0;
    double sums[2]{};
    bool header = false, ready = false, done = false;
    bool parseHeader();
};

// Single executor. Keep amplitude until the output clock reaches the corresponding frame.
class PlaybackBuffer {
  public:
    explicit PlaybackBuffer(Format format, unsigned maxMs = 2000);
    size_t available() const { return limit - queued.size(); }
    std::string_view pending() const { return queued; }
    bool append(std::string_view);
    void sent(size_t bytes);
    std::optional<float> played(uint64_t frame);
    void reset();

  private:
    Format format;
    size_t limit;
    std::string queued;
    uint64_t frames = 0;
    struct Level {
        uint64_t end;
        float rms;
    };
    std::deque<Level> levels;
};
} // namespace interaction::audio
