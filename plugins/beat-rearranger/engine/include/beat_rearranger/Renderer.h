#pragma once
// Transport-locked, stateless rendering: output sample i is a pure function of the
// arrangement, the loop and the host beat position of that sample. Rendering a block
// from bar 5, or a bounce from bar 1, gives the same samples at the same beats.

#include "beat_rearranger/Arrangement.h"
#include "beat_rearranger/Loop.h"

namespace beat_rearranger {

struct RenderSettings
{
    double fadeMs = 3.0; // crossfade length on every slice edge (1–5 ms)
};

// Renders numFrames frames. Frame i plays host beat startBeat + i * beatsPerFrame
// (beatsPerFrame = bpm / 60 / sampleRate). The loop is varispeeded to fit: its whole
// length always spans shape.totalBeats() beats. `bpm` sets the fade length in beats.
// Output channels beyond the loop's are filled from its last channel (mono -> stereo).
void render(const Loop& loop, const Arrangement& arr, double startBeat, double beatsPerFrame, double bpm,
            float* const* out, int numOutChannels, int numFrames, const RenderSettings& settings = {});

} // namespace beat_rearranger
