#pragma once
#include <string>
#include <vector>

// Linear PCM amplitude analysis, shared by playback and motion audio.
class WavFileHandler {
  public:
    bool Start(const std::string& path);
    bool Update(float seconds);
    float GetRms() const { return rms; }

  private:
    std::vector<float> samples;
    size_t offset = 0;
    double position = 0;
    unsigned rate = 0;
    float rms = 0;
};
