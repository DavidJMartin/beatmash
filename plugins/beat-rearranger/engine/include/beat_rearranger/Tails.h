#pragma once
// Continued tails: what each hit would have gone on sounding like if the next hit hadn't
// been recorded over it. Used by Smooth to let slices ring under the ones that follow.
// Deterministic; computed once per loop.

#include "beat_rearranger/Loop.h"

#include <cstdint>
#include <vector>

namespace beat_rearranger {

struct Hit;

struct HitTail
{
    double splice = 0;                        // source frame (whole) where the continuation takes over, just before the next onset
    std::vector<std::vector<float>> channels; // [0, kTailContext) repeats the real samples before the splice
};

constexpr int kTailContext = 2;

struct TailBank
{
    size_t length = 0; // frames after the splice
    std::vector<HitTail> tails; // one per hit
};

// Continue `x` (the last stretch of a decaying sound, one vector per channel, same length) by
// `length` frames: a linear-prediction model of its resonances, carried on from the last real
// samples, driven by noise like its own, dying away at its own rate.
std::vector<std::vector<float>> continueSound(const std::vector<std::vector<double>>& x, size_t length, double sampleRate,
                                              uint64_t key);

TailBank buildTails(const Loop& loop, const std::vector<Hit>& hits, double lengthMs = 500.0);

} // namespace beat_rearranger
