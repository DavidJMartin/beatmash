#include "beat_rearranger/Metric.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace beat_rearranger {

namespace {
constexpr double kEps = 1e-9;

bool near(double a, double b) { return std::abs(a - b) < 1e-6; }
} // namespace

int guessBars(double seconds, double bpm, int beatsPerBar)
{
    if (seconds <= 0 || bpm <= 0)
        return 4;
    const double bars = seconds * bpm / 60.0 / beatsPerBar;
    int best = 1;
    double bestErr = 1e9;
    for (int b : { 1, 2, 4, 8, 16, 32 })
    {
        const double err = std::abs(std::log(bars / b));
        if (err < bestErr)
        {
            bestErr = err;
            best = b;
        }
    }
    return best;
}

int guessBarsNoTempo(double seconds, int beatsPerBar, double* bpmOut)
{
    int best = 4;
    double bestErr = 1e9;
    for (int b : { 1, 2, 4, 8, 16, 32 })
    {
        const double bpm = b * beatsPerBar * 60.0 / std::max(seconds, kEps);
        if (bpm < 70 || bpm > 180)
            continue;
        const double err = std::abs(std::log(bpm / 120.0));
        if (err < bestErr)
        {
            bestErr = err;
            best = b;
        }
    }
    if (bpmOut)
        *bpmOut = best * beatsPerBar * 60.0 / std::max(seconds, kEps);
    return best;
}

Position positionOf(double beat, const LoopShape& shape)
{
    const double total = shape.totalBeats();
    double b = std::fmod(beat, total);
    if (b < 0)
        b += total;
    Position p;
    p.bar = int(std::floor((b + kEps) / shape.beatsPerBar));
    p.bar = std::clamp(p.bar, 0, shape.bars - 1);
    p.inBar = b - p.bar * shape.beatsPerBar;
    if (p.inBar < 0)
        p.inBar = 0;
    return p;
}

Family familyOf(double inBar, int beatsPerBar)
{
    const double whole = std::round(inBar);
    if (near(inBar, whole))
    {
        const int beat = int(whole) % beatsPerBar;
        if (beat == 0)
            return Family::Strong;
        // In even meters the middle beat is strong (beat 3 of 4); otherwise backbeats.
        if (beatsPerBar % 2 == 0 && beat == beatsPerBar / 2)
            return Family::Strong;
        return Family::Backbeat;
    }
    const double frac = inBar - std::floor(inBar);
    if (near(frac, 0.5))
        return Family::Eighth;
    if (near(frac, 0.25) || near(frac, 0.75))
        return Family::Sixteenth;
    return Family::Fine;
}

double metricWeight(double beat, const LoopShape& shape, const Tuning& t)
{
    const Position p = positionOf(beat, shape);
    switch (familyOf(p.inBar, shape.beatsPerBar))
    {
    case Family::Strong:
        if (near(p.inBar, 0.0))
            return p.bar == 0 ? t.weightLoopStart : t.weightBarStart;
        return t.weightBeat3;
    case Family::Backbeat: return t.weightBackbeat;
    case Family::Eighth: return t.weightEighth;
    case Family::Sixteenth: return t.weightSixteenth;
    case Family::Fine: return t.weightFine;
    }
    return t.weightFine;
}

double gridDistance(double dest, double src, const LoopShape& shape, const Tuning& t)
{
    const Position pd = positionOf(dest, shape);
    const Position ps = positionOf(src, shape);
    const bool samePos = near(pd.inBar, ps.inBar);
    if (samePos && pd.bar == ps.bar)
        return 0.0;

    const bool sameBar = pd.bar == ps.bar;
    const bool paired = (pd.bar % 2) == (ps.bar % 2); // bars 1&3, 2&4 (1-based)
    const Family fd = familyOf(pd.inBar, shape.beatsPerBar);
    const Family fs = familyOf(ps.inBar, shape.beatsPerBar);

    double d;
    if (samePos)
        d = paired ? t.samePosPaired : t.samePosUnpaired;
    else if (fd == fs)
        d = t.sameFamily + ((sameBar || paired) ? 0.0 : t.unpairedExtra);
    else
    {
        const int steps = std::abs(int(fd) - int(fs));
        d = t.crossFamily + t.crossFamilyStep * (steps - 1) + ((sameBar || paired) ? 0.0 : t.unpairedExtra);
    }
    d += t.weightDiffScale * std::abs(metricWeight(dest, shape, t) - metricWeight(src, shape, t));
    return d;
}

const char* positionLabel(double beat, const LoopShape& shape, char* buf, int bufSize)
{
    const Position p = positionOf(beat, shape);
    const int beatInBar = int(std::floor(p.inBar + kEps));
    const double frac = p.inBar - beatInBar;
    const double sixteenths = frac * 4.0;
    if (near(sixteenths, std::round(sixteenths)))
        std::snprintf(buf, size_t(bufSize), "%d.%d.%d", p.bar + 1, beatInBar + 1, int(std::round(sixteenths)) + 1);
    else
        std::snprintf(buf, size_t(bufSize), "%d.%d.%.2f", p.bar + 1, beatInBar + 1, sixteenths + 1);
    return buf;
}

} // namespace beat_rearranger
