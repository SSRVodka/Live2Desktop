#include <interaction/audio.h>
#include <cmath>
#include <iostream>
using namespace interaction::audio;
#define CHECK(x)                                                                                             \
    do {                                                                                                     \
        if (!(x)) {                                                                                          \
            std::cerr << __LINE__ << " " << #x << "\n";                                                      \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (0)
int main() {
    Format stereo{48000, 2, Sample::F32}, mono{16000}, speaker{48000, 2};
    std::string samples;
    for (unsigned i = 0; i < 48000; ++i) {
        float v = 0.7 * std::sin(i * 0.0576);
        samples.append(reinterpret_cast<const char*>(&v), 4);
        samples.append(reinterpret_cast<const char*>(&v), 4);
    }
    auto wave = wav(stereo, samples);
    CHECK(Converter(stereo).feed(wave, true) == samples);
    auto raw = Converter(mono, stereo).feed(samples, true);
    CHECK(raw.size() == 32000);
    Converter c(mono);
    std::string split;
    for (char b : wave)
        split += c.feed({&b, 1});
    split += c.feed({}, true);
    CHECK(split == raw);
    auto up = Converter(speaker, Format{24000}).feed(raw, true);
    CHECK(up.size() == 128000 && up.substr(0, 2) == up.substr(2, 2));
    PlaybackBuffer q(mono, 20);
    CHECK(q.append(raw.substr(0, 320)) && q.append(std::string(320, 0)) && !q.append("xx"));
    q.sent(640);
    CHECK(q.played(0).value() > 0.4 && q.played(160) == 0 && !q.played(320));
    q.reset();
    CHECK(!q.played(0) && q.available() == 640);
    // Simulate a speaker clock 30 ms behind the producer, advancing 1 ms per tick.
    PlaybackBuffer delayed(mono);
    int underruns = 0, errors = 0;
    for (int tick = 0; tick < 130; ++tick) {
        if (tick < 100 && tick % 10 == 0) {
            CHECK(delayed.append(tick % 20 ? std::string(320, 0) : raw.substr(0, 320)));
            delayed.sent(320);
        }
        if (tick < 30)
            continue;
        auto amplitude = delayed.played((tick - 30) * 16);
        if (!amplitude)
            ++underruns;
        else if ((*amplitude > 0.4f) != ((tick - 30) % 20 < 10))
            ++errors;
    }
    CHECK(!underruns && !errors && !delayed.played(1600));
    auto bad = wave;
    bad[20] = 7;
    for (auto& data : {bad, wave.substr(0, wave.size() - 1), std::string("bad")}) {
        try {
            Converter(mono).feed(data, true);
            return 1;
        } catch (const std::invalid_argument&) {
        }
    }
}
