#pragma once

#include <string>
#include <vector>

struct WavData {
    int sampleRate = 48000;
    int channels = 2;
    std::vector<float> samples;  // interleaved, -1..1
};

// Reads PCM 16/24/32-bit and IEEE float 32-bit (incl. WAVE_FORMAT_EXTENSIBLE).
bool readWav(const std::string& path, WavData& out, std::string& error);
// Writes 32-bit float WAV.
bool writeWav(const std::string& path, const WavData& in, std::string& error);
