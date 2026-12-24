#pragma once
// Every number that shapes the result lives here, so tuning by ear means editing
// this struct (or overriding fields from the CLI), never hunting through the code.

namespace beat_rearranger {

struct Tuning
{
    // --- Knob mapping -------------------------------------------------------
    // Max allowed move distance: 0 at mash = 0, else
    // minDistance + (maxDistance - minDistance) * mash^distanceCurve.
    double minDistance = 1.0;
    double maxDistance = 6.5;
    double distanceCurve = 1.4; // > 1 keeps the low end of the knob gentle
    // Fraction of slots that change: maxChangeFraction * mash^changeCurve.
    double maxChangeFraction = 0.85;
    double changeCurve = 0.9;

    // --- Metric weights (bar start > beat 1 > beat 3 > beats 2/4 > 8ths > 16ths > off-grid)
    double weightLoopStart = 1.0;
    double weightBarStart = 0.9;
    double weightBeat3 = 0.75;
    double weightBackbeat = 0.6;
    double weightEighth = 0.4;
    double weightSixteenth = 0.25;
    double weightFine = 0.1;

    // --- Grid move distances (the ladder) ----------------------------------
    double samePosPaired = 1.0;   // same beat, paired bar (1<->3, 2<->4)
    double samePosUnpaired = 1.5; // same beat, unpaired bar
    double sameFamily = 2.0;      // same strength class, different beat (1<->3, 2<->4)
    double unpairedExtra = 0.5;   // added when bars are neither the same nor paired
    double crossFamily = 3.0;     // neighbouring classes (beat 1 <-> beat 2)
    double crossFamilyStep = 0.8; // each further class apart (beat -> 8th -> 16th)
    double weightDiffScale = 0.5; // times |weight(dest) - weight(src)|

    // --- Chunk shifts (multi-beat chunks moved by whole beats) --------------
    double chunkBeats = 2.0;
    double chunkShift2 = 3.25; // shift by 2 beats (beat 1 <-> beat 3 alignment)
    double chunkShift1 = 3.5;  // shift by 1 or 3 beats (pulls the groove around)
    double chunkFractionScale = 0.5; // fraction of chunks shifted at full mash (ramps in from the gate)

    // --- Off-grid offsets from an anchor slot -------------------------------
    double offset8 = 4.0;     // +-1/8 note (only when the grid is coarser)
    double offset16 = 4.5;    // +-1/16 note
    double offsetTriplet = 5.5;
    double offsetFine = 5.75; // 32nds and dotted 16ths
    double arbitrary = 6.0;   // anywhere in the loop
    double anchorFactor = 0.3;      // times the anchor's own grid distance
    double anchorMaxDistance = 2.5; // only anchors this close to the destination
    int arbitraryCandidates = 8;

    // --- Lengths that don't fit the grid ------------------------------------
    double oddLengthMinDistance = 6.25; // gate opens when the max distance reaches this
    double oddLengthProbability = 0.35;

    // --- Category shares: how likely each kind of move is when allowed ------
    double shareSamePos = 1.0;
    double shareSameFamily = 1.0;
    double shareCrossFamily = 1.0;
    double shareOffset8 = 1.0;
    double shareOffset16 = 0.8;
    double shareTriplet = 0.7;
    double shareFine = 0.5;
    double shareArbitrary = 0.5;

    // --- Hits mode ----------------------------------------------------------
    double hitGridTolerance = 0.06;  // beats: an onset this close to a 16th counts as on the grid
    double hitLoudnessScale = 1.5;   // distance per unit of loudness-rank difference
    double hitCentroidScale = 2.0;   // distance per unit of brightness difference (0..1 of Nyquist)
    double sliceMinMs = 5.0;         // shortest slice (length knob at 0)
    double spreadFraction = 0.25;    // spread at 1 jitters the start by up to this fraction of the gap
    double autoGainMaxDb = 24.0;     // auto-gain ceiling
    double tailFadeMs = 12.0;        // edge fade at phase 1 (scales with phase; never below the fade knob)
    double phaseRamp = 0.25;         // share of the Phase knob over which one slice slides onset → tail (1 = all together)
    double snapFullPhase = 0.25;     // a slice's phase at which Snap applies fully (it fades in from phase 0)
    double snapDecayMaxMs = 250.0;   // decay time constant at snap just above 0
    double snapDecayMinMs = 6.0;     //   ... and at snap 1 (tiny ticks)
    // Release: a slice that stops while its sound is still going (its hit was cut off by the next
    // one in the source, Length shortened it, or a quieter slice follows) fades to silence instead
    // of being chopped. The louder it still is at the end, and the more exposed the end, the longer.
    double releaseShare = 0.6;       // at most this share of the slice (0 = off)...
    double releaseShareShort = 0.9;  // ... rising to this for very short slices, so a grain is a little decay
    double releaseShortMs = 60.0;    // slices shorter than this count as short
    double releaseMaxMs = 120.0;     // ... and at most this long
    double releaseFloorDb = -50.0;   // no release when the end is this far below the loop's loudest hit
    double releaseFullDb = -30.0;    // full release from here up
    double releaseMaskDb = 6.0;      // a next hit this much louder than the tail hides the end: only...
    double releaseMinMs = 10.0;      // ... this much release, so there's still no hard edge

    // Smooth: a slice that would stop rings on under the next ones, as one-shots from a sampler do.
    double ringMaxMs = 450.0;        // longest ring at Smooth 1
    double ringShare = 3.0;          // ... and at most this many times the slice's own length, so rolls stay clear
    double ringFlamMs = 15.0;        // a hit starting this close to a slice's end is left out of its ring

    // Repeat: beats switch to the pattern bar's version one by one, the ends of phrases last.
    double repeatTwoBar = 0.6;       // loops over 2 bars repeat every 2 bars by here on the knob, every bar at 1
    double repeatFill = 0.5;         // how strongly the switching order favours the start of the phrase (0 = random)
    double repeatMinGapMs = 20.0;    // where two versions meet, drop a hit this close before the next

    // Phase always leaves at least this much of the hit to play (or half its gap, if that's less):
    // the quietest point is often right before the next hit, which left 20 ms blips.
    double tailMinMs = 80.0;
    double lengthMinMs = 15.0;       // slice length at Length 0

    // Seek moves a tail slice onto the nearest micro-transient (sudden rise in high-frequency
    // energy) within transientSearchMs * seek, so it opens with an attack of its own.
    double transientSearchMs = 15.0;
    double transientGuardMs = 3.0;   // never closer than this after the hit's own peak
    double transientWindowMs = 2.0;  // a burst: high-frequency energy over this window...
    double transientBackMs = 10.0;   // ... against this much before it
    double transientMinRise = 1.6;   // ... at least this much more (~ +2 dB)
    double transientMinLevel = 1e-3; // ... and at least this much of the hit's attack energy (-30 dB)
    double transientPrerollMs = 0.25;

    // --- Hits mode: Density -----------------------------------------------------
    // Above 0.5, Density adds hits at empty positions: up to addFraction of the eligible ones
    // at density 1. Empty 8ths and 16ths are always eligible; triplet and late positions open
    // as Mash's max distance passes theirs, ramping in over addRampDistance.
    double addEighth = 3.0;          // empty 8ths (and beats)
    double addSixteenth = 3.75;      // empty 16ths
    double addThirtySecond = 3.75;   // 32nds between 16ths (ghost rolls); always eligible like 8ths/16ths
    double addScale16 = 0.8;         // finer tiers fill more sparingly: share of addFraction for 16ths
    double addScale32 = 0.35;        //   ... for 32nds
    double addScaleOff = 0.7;        //   ... for triplet and late positions
    double addOffCap = 0.08;         // off-grid (triplet, late) positions never pass this share, so the
                                     // top of Density adds on-grid hits only
    double addTriplet = 5.25;        // 8th- and 16th-note triplet positions
    double addLate = 5.75;           // 16ths played late by lateBeats ("just off the grid")
    double lateBeats = 1.0 / 24.0;   // a 32nd-note triplet: ~21 ms at 120 BPM
    double addFraction = 0.6;
    double addRampDistance = 1.5;
    double addMinGapBeats = 0.06;    // keep this far from existing hits (and half of it from other added ones)
    double addRankFocus = 4.0;       // how strongly a position's metric weight picks the hit's loudness
    double addFocusLoosen = 0.75;    // at mash 1 that focus drops by this fraction (loud hits on weak positions)
    // Below 0.5, Density removes hits: up to removeFractionMax of them at density 0. What
    // stays longest: off-beat, quiet, bright hits (the keep* weights, summing to 1); kicks and
    // snares on strong beats go first. Mash blends randomness into that order.
    double keepOffbeat = 0.4;
    double keepQuiet = 0.3;
    double keepBright = 0.3;
    double removeFractionMax = 0.85;
    double removeRandomMin = 0.25;   // share of randomness in the removal order at mash 0
    double removeRandomMax = 0.8;    //   ... and at mash 1
    double swingMaxBeats = 0.08;     // follow the loop's measured swing up to this much
};

} // namespace beat_rearranger
