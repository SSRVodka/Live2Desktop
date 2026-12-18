#include "drivers/wavFileHandler.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>

namespace {
uint32_t little(const unsigned char* p, unsigned bytes) {
    uint32_t v = 0;
    while (bytes)
        v = (v << 8) | p[--bytes];
    return v;
}
} // namespace

bool WavFileHandler::Start(const std::string& path) {
    *this = {};
    std::ifstream in(std::filesystem::u8path(path), std::ios::binary);
    std::vector<unsigned char> data(std::istreambuf_iterator<char>(in), {});
    if (data.size() < 12 || memcmp(data.data(), "RIFF", 4) || memcmp(data.data() + 8, "WAVE", 4))
        return false;

    unsigned channels = 0, bytes = 0;
    for (size_t i = 12; i + 8 <= data.size();) {
        const auto* chunk = data.data() + i;
        const size_t size = little(chunk + 4, 4);
        if (size > data.size() - i - 8) return false;
        const auto* p = chunk + 8;
        if (!memcmp(chunk, "fmt ", 4)) {
            if (size < 16 || little(p, 2) != 1) return false;
            channels = little(p + 2, 2);
            rate = little(p + 4, 4);
            const unsigned bits = little(p + 14, 2);
            if (!channels || !rate || (bits != 8 && bits != 16 && bits != 24)) return false;
            bytes = bits / 8;
        } else if (!memcmp(chunk, "data", 4)) {
            if (!bytes || !size || size % (bytes * channels)) return false;
            const int scale = 1 << (8 * bytes - 1);
            for (size_t frame = 0; frame < size; frame += bytes * channels) {
                float power = 0;
                for (unsigned c = 0; c < channels; ++c) {
                    int v = little(p + frame + c * bytes, bytes);
                    if (bytes == 1)
                        v -= scale;
                    else if (v >= scale)
                        v -= 2 * scale;
                    const float x = float(v) / scale;
                    power += x * x;
                }
                samples.push_back(power / channels);
            }
            return true;
        }
        i += 8 + size + (size & 1);
    }
    return false;
}

bool WavFileHandler::Update(float seconds) {
    if (offset == samples.size()) {
        rms = 0;
        return false;
    }
    position += std::max(seconds, 0.f) * rate;
    const size_t end = std::min(samples.size(), size_t(position));
    if (end == offset) return true;
    double power = 0;
    for (auto i = offset; i < end; ++i)
        power += samples[i];
    rms = std::sqrt(power / (end - offset));
    offset = end;
    return true;
}
