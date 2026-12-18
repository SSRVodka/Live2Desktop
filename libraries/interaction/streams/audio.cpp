#include "interaction/audio.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>
namespace interaction::audio {
namespace {
uint32_t read(const char* p, unsigned n = 4) {
    uint32_t v = 0;
    for (unsigned i = 0; i < n; ++i)
        v |= uint32_t(static_cast<unsigned char>(p[i])) << (8 * i);
    return v;
}
void write(std::string& out, uint32_t n, unsigned count = 4) {
    for (unsigned i = 0; i < count; ++i)
        out.push_back(char(n >> (8 * i)));
}
float sample(const char* p, Sample type) {
    if (type == Sample::S16)
        return static_cast<int16_t>(read(p, 2)) / 32768.f;
    auto v = read(p);
    float result;
    std::memcpy(&result, &v, 4);
    return std::isfinite(result) ? std::clamp(result, -1.f, 1.f) : 0;
}
void encode(std::string& out, Sample type, float x) {
    if (type == Sample::S16)
        write(out, uint32_t(std::clamp(std::lround(x * 32768), -32768L, 32767L)), 2);
    else {
        uint32_t v;
        std::memcpy(&v, &x, 4);
        write(out, v);
    }
}
void require(bool value) {
    if (!value)
        throw std::invalid_argument("Invalid or unsupported audio format");
}
} // namespace
std::string wav(Format f, std::string_view pcm) {
    require(f.valid() && pcm.size() % f.stride() == 0 && pcm.size() <= UINT32_MAX - 36);
    std::string s = "RIFF";
    write(s, pcm.size() + 36);
    s += "WAVEfmt ";
    write(s, 16);
    write(s, f.sample == Sample::S16 ? 1 : 3, 2);
    write(s, f.channels, 2);
    write(s, f.rate);
    write(s, f.stride() * f.rate);
    write(s, f.stride(), 2);
    write(s, 8 * f.stride() / f.channels, 2);
    s += "data";
    write(s, pcm.size());
    s += pcm;
    return s;
}
Converter::Converter(Format target, std::optional<Format> source) : out(target) {
    require(target.valid());
    if (source) {
        in = *source;
        require(in.valid());
        ready = true;
    }
}
bool Converter::parseHeader() {
    if (!header) {
        if (carry.size() < 12)
            return false;
        require(carry.compare(0, 4, "RIFF") == 0 && carry.compare(8, 4, "WAVE") == 0);
        carry.erase(0, 12);
        header = true;
    }
    while (carry.size() >= 8) {
        auto n = read(carry.data() + 4);
        if (carry.compare(0, 4, "data") == 0) {
            require(in.valid());
            carry.erase(0, 8);
            if (n != UINT32_MAX && n != 0)
                remaining = n;
            return ready = true;
        }
        require(n <= 65536);
        size_t skip = 8 + n + (n & 1);
        if (carry.size() < skip)
            return false;
        if (carry.compare(0, 4, "fmt ") == 0) {
            require(n >= 16);
            auto p = carry.data() + 8;
            auto encoding = read(p, 2), bits = read(p + 14, 2);
            require((encoding == 1 && bits == 16) || (encoding == 3 && bits == 32));
            in = {read(p + 4), read(p + 2, 2), encoding == 1 ? Sample::S16 : Sample::F32};
            require(in.valid() && read(p + 12, 2) == in.stride());
        }
        carry.erase(0, skip);
    }
    return false;
}
std::string Converter::feed(std::string_view bytes, bool final) {
    require(!done);
    done = final;
    carry += bytes;
    if (!ready && !parseHeader()) {
        require(!final);
        return {};
    }
    size_t n = std::min<uint64_t>(carry.size(), remaining);
    n -= n % in.stride();
    std::string result;
    if (in.rate == out.rate && in.channels == out.channels && in.sample == out.sample)
        result = carry.substr(0, n);
    else {
        // Integrate each input frame over its overlap with output frames.
        // Integer ticks preserve phase across packet boundaries and avoid drift.
        auto emitFrame = [&] {
            for (unsigned c = 0; c < out.channels; ++c) {
                encode(result, out.sample, sums[c] / phase);
                sums[c] = 0;
            }
            phase = 0;
        };
        for (size_t i = 0; i < n; i += in.stride()) {
            auto p = carry.data() + i;
            double values[] = {sample(p, in.sample),
                               sample(p + (in.channels - 1) * in.stride() / in.channels, in.sample)};
            if (out.channels == 1)
                values[0] = (values[0] + values[1]) * 0.5;
            for (unsigned left = out.rate; left;) {
                unsigned take = std::min<uint64_t>(left, in.rate - phase);
                for (unsigned c = 0; c < out.channels; ++c)
                    sums[c] += take * values[c];
                phase += take;
                left -= take;
                if (phase == in.rate)
                    emitFrame();
            }
        }
        if (final && phase)
            emitFrame();
    }
    carry.erase(0, n);
    if (remaining != UINT64_MAX)
        remaining -= n;
    if (!remaining)
        carry.clear();
    if (final)
        require(carry.empty() && (remaining == UINT64_MAX || !remaining));
    return result;
}
PlaybackBuffer::PlaybackBuffer(Format f, unsigned ms)
    : format(f), limit(uint64_t(ms) * f.rate / 1000 * f.stride()) {
    require(f.valid() && limit);
}
bool PlaybackBuffer::append(std::string_view pcm) {
    if (pcm.size() > available())
        return false;
    require(pcm.size() % format.stride() == 0);
    queued += pcm;
    const size_t step = format.stride() / format.channels;
    for (size_t i = 0; i < pcm.size();) {
        const size_t n = std::min<size_t>(format.rate / 100 * format.stride(), pcm.size() - i);
        double sum = 0;
        for (size_t j = 0; j < n; j += step) {
            double x = sample(pcm.data() + i + j, format.sample);
            sum += x * x;
        }
        frames += n / format.stride();
        levels.push_back({frames, float(std::sqrt(sum * step / n))});
        i += n;
    }
    return true;
}
void PlaybackBuffer::sent(size_t bytes) {
    require(bytes <= queued.size());
    queued.erase(0, bytes);
}
std::optional<float> PlaybackBuffer::played(uint64_t frame) {
    while (!levels.empty() && levels.front().end <= frame)
        levels.pop_front();
    if (levels.empty())
        return {};
    return levels.front().rms;
}
void PlaybackBuffer::reset() {
    queued.clear();
    levels.clear();
    frames = 0;
}
} // namespace interaction::audio
