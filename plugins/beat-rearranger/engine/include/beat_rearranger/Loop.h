#pragma once

#include <cstddef>
#include <vector>

namespace beat_rearranger {

// A loaded loop: deinterleaved float audio. The whole file is assumed to be exactly
// `bars` bars long (see LoopShape), so beats map linearly onto frames.
struct Loop
{
    double sampleRate = 44100.0;
    std::vector<std::vector<float>> channels;

    int numChannels() const { return int(channels.size()); }
    size_t numFrames() const { return channels.empty() ? 0 : channels[0].size(); }
    double seconds() const { return sampleRate > 0 ? double(numFrames()) / sampleRate : 0.0; }
};

struct LoopShape
{
    int bars = 4;
    int beatsPerBar = 4;
    double totalBeats() const { return double(bars * beatsPerBar); }
};

// Pick a bar count for a loop of `seconds` at `bpm`: the nearest of 1, 2, 4, 8, 16, 32
// (comparing ratios, not differences).
int guessBars(double seconds, double bpm, int beatsPerBar = 4);

// With no tempo known, pick bars so the implied tempo is nearest 120 within 70–180 BPM.
// Returns bars; writes the implied tempo to *bpmOut if given.
int guessBarsNoTempo(double seconds, int beatsPerBar = 4, double* bpmOut = nullptr);

} // namespace beat_rearranger
