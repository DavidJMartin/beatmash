#pragma once
// Sections mode: decide, for every destination slot on the grid, which part of the
// loop plays there. The result is a flat list of segments covering the loop.

#include "beat_rearranger/Loop.h"
#include "beat_rearranger/Tuning.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace beat_rearranger {

enum class SliceMode : int
{
    Sections, // equal grid slices
    Hits,     // slices between detected onsets
};

struct Params
{
    uint64_t seed = 1;
    double mash = 0.0;     // 0..1: how many slots change and how far they move
    int stepsPerBeat = 2;  // grid: 1 = 1/4, 2 = 1/8, 4 = 1/16 (sections mode)
    SliceMode mode = SliceMode::Sections;

    // Hits mode only.
    double phase = 0.0;    // where in each hit-to-hit gap the slice starts: 0 onset, 0.5 decay, 1 quietest stretch
    double length = 1.0;   // slice length: 0 = 15 ms grain, 1 = the rest of the gap (log scale)
    double smooth = 0.0;   // both modes: let slices ring on under the ones after them (0 = one slice at a time)
    double repeat = 0.0;   // both modes: how much of each bar plays the pattern bar's moves (1 = the same bar throughout)
    double room = 0.0;     // both modes: short shared reverb (see addRoom)
    double spread = 0.0;   // seeded jitter around the phase position
    double autoGain = 0.4; // lift quiet slices toward their hit's level (0 = off)
    double snap = 0.5;     // hits mode: give phase-moved slices a fast attack and a decay (0 = as they are)
    double seek = 0.0;     // hits mode: move phase-moved slices onto nearby micro-transients (reach; 0 = off)
    double density = 0.5;  // 0.5 = the loop's own hits; above adds hits at empty positions, below thins them out
};

enum class MoveKind : int
{
    None,        // plays what was there (possibly shifted by a chunk move)
    SamePos,     // same beat, other bar
    SameFamily,  // same strength class, other beat
    CrossFamily, // other strength class
    Offset8,
    Offset16,
    Triplet,
    Fine,
    Arbitrary,
    Added,       // hits mode: a new hit at a position the loop had none
};

const char* moveKindName(MoveKind k);

// What one destination slot ended up with (for debugging and the CLI map).
struct SlotDecision
{
    double destStart = 0;  // beats
    double srcStart = 0;   // beats (wrapped into the loop)
    double length = 0;     // beats actually played (may differ from the slot length)
    double distance = 0;
    double chunkShift = 0; // beats, from the chunk layer
    MoveKind kind = MoveKind::None;
    int srcHit = -1;       // hits mode: which hit the slice came from (-1: not a hit)
    float gain = 1.0f;     // hits mode: auto-gain applied to the slice
};

// A stretch of the output timeline. While t is in [start, end), the source position is
// t + srcOffset (wrapped into the loop), or nothing if silent.
struct Segment
{
    double start = 0;
    double end = 0;
    double srcOffset = 0;
    bool silent = false;
    float gain = 1.0f;   // linear gain on this segment
    float fadeMs = 0.0f; // minimum crossfade at this segment's edges (0: the global setting)
    float decayMs = 0.0f; // > 0: exponential decay (time constant) from envStart, so a tail plays like a small hit
    double envStart = 0;  // loop time (beats) where the decay starts
    double relBeats = 0;  // > 0: fade to silence over this long (beats)...
    double relEnd = 0;    // ... reaching zero at this loop time (after `end` if the slice rings on)
    int tail = -1;        // >= 0: past this hit's splice, read its continued tail instead of the loop
    bool rings = false;   // keeps sounding from `end` to `relEnd`, on top of what follows
};

struct TailBank;

struct Arrangement
{
    LoopShape shape;
    Params params;
    double maxDistance = 0;
    double changeFraction = 0;
    std::vector<SlotDecision> slots;
    std::vector<Segment> segments; // sorted, contiguous, covering [0, totalBeats)

    // Smooth: continued tails for ringing slices (null when nothing rings), the longest ring in
    // beats, and the level the sum is kept under (the loop's own peak).
    std::shared_ptr<const TailBank> tails;
    double maxRing = 0;
    float ceiling = 1.0f;

    std::shared_ptr<const std::vector<std::vector<float>>> room; // Room: one pass of the reverb, stereo; null when off

    bool isIdentity() const;
};

struct Analysis;

// Hits mode needs the loop's analysis; without one (or with no hits) it falls back to sections.
Arrangement buildArrangement(const Params& params, const LoopShape& shape, const Tuning& tuning = {},
                             const Analysis* analysis = nullptr);

// Human-readable map of the decisions, one line per changed slot.
std::string describe(const Arrangement& arr);

} // namespace beat_rearranger
