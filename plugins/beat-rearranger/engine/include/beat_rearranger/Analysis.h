#pragma once
// One-off analysis of a loaded loop: onset detection (spectral flux + adaptive threshold)
// and per-hit features used by hits mode. Deterministic; computed once per loop.

#include "beat_rearranger/Loop.h"
#include "beat_rearranger/Tails.h"

#include <cstddef>
#include <memory>
#include <vector>

namespace beat_rearranger {

struct AnalysisSettings
{
    int fftSize = 1024;
    int hop = 128;
    double thresholdWindowMs = 60;  // +- window for the adaptive threshold's local mean
    double thresholdScale = 1.4;    // local mean multiplier
    double thresholdFloor = 0.06;   // fraction of the loop's max flux, always added
    double minGapMs = 30;           // onsets closer than this merge
    double preRollMs = 0.5;         // start a hit this long before the detected attack
    double decayDb = 9.0;           // "decay point" = envelope this far below the hit's peak
    double quietWindowMinMs = 5;    // window for the quietest-stretch search,
    double quietWindowMaxMs = 40;   //   20% of the gap, clamped to these
};

// One hit, from its onset to the next onset. Positions are in source frames and may run
// past the loop end for the last hit (the loop is cyclic).
struct Hit
{
    double onset = 0;
    double end = 0;      // next onset
    double peakPos = 0;  // loudest point of the attack
    double decay = 0;    // envelope has fallen decayDb below the peak (capped mid-gap)
    double quiet = 0;    // start of the quietest window before the next hit
    float peak = 0;      // linear peak amplitude of the attack
    float loudness = 0;  // RMS of the first 50 ms
    float centroid = 0;  // spectral centroid at the onset, 0..1 of Nyquist (brightness)
    float loudnessRank = 0; // 0 = quietest hit, 1 = loudest
    double gap() const { return end - onset; }
};

struct Analysis
{
    double sampleRate = 44100;
    size_t numFrames = 0;
    std::vector<Hit> hits;
    std::vector<float> flux;           // spectral flux per hop (for debugging/plots)
    int hop = 128;
    std::vector<double> energyPrefix;  // prefix sums of the mono signal squared, size numFrames + 1
    std::vector<float> absPeak;        // per frame, the largest |sample| across channels
    float loopPeak = 0;                // the loop's largest |sample|
    std::vector<double> hfPrefix;      // prefix sums of the squared first difference (attack energy), size numFrames + 1

    std::shared_ptr<const TailBank> tails; // how each hit would have rung on (Smooth)

    // Mean square of the mono signal over [start, start + length) frames, cyclic.
    double meanSquare(double start, double length) const;
    // Mean squared first difference over [start, start + length) frames, cyclic: high-frequency
    // energy, which jumps at attacks (micro-transients included) and ignores low-end ringing.
    double hfMean(double start, double length) const;
    // Largest |sample| over [start, start + length) frames, cyclic.
    float peakIn(double start, double length) const;
};

Analysis analyse(const Loop& loop, const AnalysisSettings& settings = {});

} // namespace beat_rearranger
