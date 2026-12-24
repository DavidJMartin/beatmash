#pragma once
// Minimal WAV reading/writing for the CLI and tests (the plugin uses JUCE's readers).
// Reads PCM 8/16/24/32-bit and float 32/64-bit, including WAVE_FORMAT_EXTENSIBLE.

#include "beat_rearranger/Loop.h"

#include <string>
#include <vector>

namespace beat_rearranger {

bool readWav(const std::string& path, Loop& out, std::string& error);

// Writes 24-bit PCM (bitsPerSample = 24) or 32-bit float (bitsPerSample = 32).
bool writeWav(const std::string& path, const std::vector<std::vector<float>>& channels, double sampleRate,
              int bitsPerSample, std::string& error);

} // namespace beat_rearranger
