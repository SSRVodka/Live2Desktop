#include "drivers/wavFileHandler.h"
#include <cmath>

int main(int argc, char** argv) {
    WavFileHandler wav;
    if (argc != 2 || !wav.Start(argv[1])) return 1;
    if (!wav.Update(0) || wav.GetRms() != 0) return 2;
    if (!wav.Update(0.08f) || std::abs(wav.GetRms()-0.006926f) > 0.00001f) return 3;
    if (!wav.Update(0.08f) || std::abs(wav.GetRms()-0.134510f) > 0.00001f) return 4;
    wav.Update(100);
    if (wav.Update(0.01f) || wav.GetRms() != 0) return 5;
    return wav.Start("missing.wav") ? 6 : 0;
}
