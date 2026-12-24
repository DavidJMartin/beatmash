#pragma once
// Metric weights and musical move distances between positions in the loop.
// Positions are in beats from the loop start.

#include "beat_rearranger/Loop.h"
#include "beat_rearranger/Tuning.h"

namespace beat_rearranger {

// Strength classes, strongest first. The order matters: cross-class distance grows
// with the number of classes apart.
enum class Family : int
{
    Strong = 0,    // beats 1 and 3
    Backbeat = 1,  // beats 2 and 4
    Eighth = 2,    // 8th-note offbeats
    Sixteenth = 3, // 16th-note offbeats
    Fine = 4,      // anything finer / off-grid
};

struct Position
{
    int bar = 0;          // 0-based
    double inBar = 0.0;   // beats from the bar start
};

Position positionOf(double beat, const LoopShape& shape);
Family familyOf(double inBar, int beatsPerBar);
double metricWeight(double beat, const LoopShape& shape, const Tuning& t);

// Distance for moving the slice that starts at `src` to the slot that starts at `dest`.
// 0 for identity. Both positions are expected on the slot grid.
double gridDistance(double dest, double src, const LoopShape& shape, const Tuning& t);

// "Bar 2 beat 3.2" style label (1-based bar.beat.sixteenth) for debug output.
const char* positionLabel(double beat, const LoopShape& shape, char* buf, int bufSize);

} // namespace beat_rearranger
