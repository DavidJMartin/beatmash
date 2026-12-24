#include "beat_rearranger/Arrangement.h"

#include "beat_rearranger/Analysis.h"
#include "beat_rearranger/Hash.h"
#include "beat_rearranger/Metric.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

namespace beat_rearranger {

namespace {

constexpr double kEps = 1e-9;
constexpr int kNumKinds = int(MoveKind::Arbitrary) + 1;

double wrap(double beat, double total)
{
    double b = std::fmod(beat, total);
    if (b < 0)
        b += total;
    if (b >= total - kEps)
        b = 0;
    return b;
}

bool onGrid(double offset, double slotLen)
{
    const double k = offset / slotLen;
    return std::abs(k - std::round(k)) < 1e-6;
}

struct Candidate
{
    MoveKind kind;
    double srcStart;
    double distance;
    uint64_t id; // stable identity for the ranking hash
};

double shareOf(MoveKind k, const Tuning& t)
{
    switch (k)
    {
    case MoveKind::SamePos: return t.shareSamePos;
    case MoveKind::SameFamily: return t.shareSameFamily;
    case MoveKind::CrossFamily: return t.shareCrossFamily;
    case MoveKind::Offset8: return t.shareOffset8;
    case MoveKind::Offset16: return t.shareOffset16;
    case MoveKind::Triplet: return t.shareTriplet;
    case MoveKind::Fine: return t.shareFine;
    case MoveKind::Arbitrary: return t.shareArbitrary;
    case MoveKind::None:
    case MoveKind::Added: return 0.0;
    }
    return 0.0;
}

MoveKind gridKind(double dest, double src, const LoopShape& shape)
{
    const Position pd = positionOf(dest, shape);
    const Position ps = positionOf(src, shape);
    if (std::abs(pd.inBar - ps.inBar) < 1e-6)
        return MoveKind::SamePos;
    if (familyOf(pd.inBar, shape.beatsPerBar) == familyOf(ps.inBar, shape.beatsPerBar))
        return MoveKind::SameFamily;
    return MoveKind::CrossFamily;
}

struct OffsetDef
{
    double beats;
    MoveKind kind;
};

// Offsets from an anchor slot, in beats. Ones that land back on the slot grid are skipped
// (they duplicate grid candidates).
const std::vector<OffsetDef>& offsetTable()
{
    static const std::vector<OffsetDef> table = [] {
        std::vector<OffsetDef> v;
        auto both = [&](double b, MoveKind k) {
            v.push_back({ b, k });
            v.push_back({ -b, k });
        };
        both(0.5, MoveKind::Offset8);
        both(0.25, MoveKind::Offset16);
        both(0.75, MoveKind::Offset16);
        both(1.0 / 3.0, MoveKind::Triplet);
        both(2.0 / 3.0, MoveKind::Triplet);
        both(1.0 / 6.0, MoveKind::Triplet);
        both(5.0 / 6.0, MoveKind::Triplet);
        both(0.125, MoveKind::Fine);
        both(0.375, MoveKind::Fine);
        both(0.625, MoveKind::Fine);
        both(0.875, MoveKind::Fine);
        return v;
    }();
    return table;
}

double offsetTier(MoveKind k, const Tuning& t)
{
    switch (k)
    {
    case MoveKind::Offset8: return t.offset8;
    case MoveKind::Offset16: return t.offset16;
    case MoveKind::Triplet: return t.offsetTriplet;
    case MoveKind::Fine: return t.offsetFine;
    default: return t.arbitrary;
    }
}

// All candidate sources for one destination slot, independent of the knob.
void enumerateCandidates(int slot, double slotLen, int numSlots, const Params& p, const LoopShape& shape,
                         const Tuning& t, std::vector<Candidate>& out)
{
    out.clear();
    const double total = shape.totalBeats();
    const double dest = slot * slotLen;

    // Grid sources.
    for (int c = 0; c < numSlots; ++c)
    {
        if (c == slot)
            continue;
        const double src = c * slotLen;
        out.push_back({ gridKind(dest, src, shape), src, gridDistance(dest, src, shape, t),
                        (uint64_t(1) << 40) | uint64_t(c) });
    }

    // Off-grid offsets from nearby anchors (the slot itself and musically close slots).
    const auto& offsets = offsetTable();
    for (int a = 0; a < numSlots; ++a)
    {
        const double anchor = a * slotLen;
        const double anchorDist = (a == slot) ? 0.0 : gridDistance(dest, anchor, shape, t);
        if (anchorDist > t.anchorMaxDistance)
            continue;
        for (size_t o = 0; o < offsets.size(); ++o)
        {
            const OffsetDef& od = offsets[o];
            if (onGrid(od.beats, slotLen))
                continue;
            out.push_back({ od.kind, wrap(anchor + od.beats, total), offsetTier(od.kind, t) + t.anchorFactor * anchorDist,
                            (uint64_t(2) << 40) | (uint64_t(a) << 8) | uint64_t(o) });
        }
    }

    // Arbitrary start points anywhere in the loop.
    for (int i = 0; i < t.arbitraryCandidates; ++i)
    {
        const double u = toUnit(hashKeys(p.seed, { kSaltArbitrary, uint64_t(slot), uint64_t(i) }));
        out.push_back({ MoveKind::Arbitrary, wrap(u * total, total), t.arbitrary, (uint64_t(3) << 40) | uint64_t(i) });
    }
}

struct ChunkMove
{
    double shift = 0;
    double distance = 0;
};

ChunkMove decideChunk(int chunk, const Params& p, double maxDist, const Tuning& t)
{
    // Chunks phase in one by one once their tier opens, rather than all at once.
    const double gate = std::min(t.chunkShift1, t.chunkShift2);
    const double ramp = std::clamp((maxDist - gate) / std::max(1e-9, t.maxDistance - gate), 0.0, 1.0);
    const double u = toUnit(hashKeys(p.seed, { kSaltChunkChange, uint64_t(chunk) }));
    if (u >= ramp * t.chunkFractionScale)
        return {};
    ChunkMove best;
    double bestKey = -1;
    for (int s : { -3, -2, -1, 1, 2, 3 })
    {
        const double d = (std::abs(s) == 2) ? t.chunkShift2 : t.chunkShift1;
        if (d > maxDist)
            continue;
        const double key = toUnit(hashKeys(p.seed, { kSaltChunkShift, uint64_t(chunk), uint64_t(int64_t(s)) }));
        if (key > bestKey)
        {
            bestKey = key;
            best = { double(s), d };
        }
    }
    return best;
}

double pickLengthFactor(int slot, const Params& p, double maxDist, const Tuning& t)
{
    if (maxDist < t.oddLengthMinDistance)
        return 1.0;
    if (toUnit(hashKeys(p.seed, { kSaltLengthGate, uint64_t(slot) })) >= t.oddLengthProbability)
        return 1.0;
    struct W
    {
        double factor, weight;
    };
    static const std::array<W, 5> table = { { { 0.5, 1.0 }, { 0.75, 1.0 }, { 1.5, 1.0 }, { 2.0 / 3.0, 0.7 }, { 4.0 / 3.0, 0.7 } } };
    double sum = 0;
    for (const W& w : table)
        sum += w.weight;
    double u = toUnit(hashKeys(p.seed, { kSaltLengthPick, uint64_t(slot) })) * sum;
    for (const W& w : table)
    {
        if (u < w.weight)
            return w.factor;
        u -= w.weight;
    }
    return 1.0;
}

void pushSegment(std::vector<Segment>& segs, Segment s)
{
    if (s.end - s.start < kEps)
        return;
    if (!segs.empty())
    {
        Segment& last = segs.back();
        const bool sameSound = (last.silent && s.silent)
                               || (!last.silent && !s.silent && std::abs(last.srcOffset - s.srcOffset) < 1e-9
                                   && last.gain == s.gain && last.fadeMs == s.fadeMs && last.decayMs == s.decayMs
                                   && (s.decayMs <= 0 || std::abs(last.envStart - s.envStart) < 1e-9)
                                   && last.relBeats == s.relBeats
                                   && (s.relBeats <= 0 || std::abs(last.relEnd - s.relEnd) < 1e-9));
        const bool merge = sameSound;
        if (merge && std::abs(last.end - s.start) < kEps)
        {
            last.end = s.end;
            return;
        }
    }
    segs.push_back(s);
}

// Wrap segments into [0, total), normalise offsets (offsets a whole loop apart are the
// same thing, so identity reads as 0), sort and merge.
void finalizeSegments(Arrangement& arr, double total)
{
    std::vector<Segment> wrapped;
    for (Segment s : arr.segments)
    {
        while (s.start >= total - kEps)
        {
            s.start -= total;
            s.end -= total;
            s.envStart -= total;
            s.relEnd -= total;
        }
        if (s.end > total + kEps)
        {
            Segment tail = s;
            tail.start = 0;
            tail.end = s.end - total;
            tail.envStart = s.envStart - total;
            tail.relEnd = s.relEnd - total;
            s.end = total;
            wrapped.push_back(tail);
        }
        wrapped.push_back(s);
    }
    for (Segment& s : wrapped)
    {
        s.srcOffset = std::fmod(s.srcOffset, total);
        if (s.srcOffset < 0)
            s.srcOffset += total;
        if (s.srcOffset > total - 1e-9)
            s.srcOffset = 0;
    }
    std::stable_sort(wrapped.begin(), wrapped.end(), [](const Segment& a, const Segment& b) { return a.start < b.start; });
    std::vector<Segment> merged;
    for (const Segment& s : wrapped)
        pushSegment(merged, s);
    if (merged.empty())
        merged.push_back({ 0, total, 0, false });
    merged.front().start = 0;
    merged.back().end = total;
    arr.segments.swap(merged);
}

// How long a slice should fade to silence before it stops, in frames. `endDb`: its level at the end;
// `nextDb`: the level of a slice following straight away (none: very low), which hides the cut when
// clearly louder. Levels are relative to the loop's loudest hit.
double releaseFrames(double endDb, double nextDb, double len, double msFrames, const Tuning& t)
{
    if (t.releaseShare <= 0)
        return 0.0;
    const double need = std::clamp((endDb - t.releaseFloorDb) / (t.releaseFullDb - t.releaseFloorDb), 0.0, 1.0);
    const double exposed = std::clamp((t.releaseMaskDb - (nextDb - endDb)) / (2.0 * t.releaseMaskDb), 0.0, 1.0);
    const double shortness = std::clamp(2.0 - len / (0.5 * t.releaseShortMs * msFrames), 0.0, 1.0);
    const double share = t.releaseShare + (std::max(t.releaseShare, t.releaseShareShort) - t.releaseShare) * shortness;
    const double longest = std::min(share * len, t.releaseMaxMs * msFrames);
    const double release = need * std::max(exposed * longest, std::min(t.releaseMinMs * msFrames, longest));
    return release < 3.0 * msFrames ? 0.0 : release; // shorter than the edge fade: leave it to that
}

double loudestHit(const Analysis& an)
{
    double loudest = 1e-9;
    for (const Hit& h : an.hits)
        loudest = std::max(loudest, double(h.loudness));
    return loudest;
}

// Sections mode: release slices that stop at a decent level with something quieter after them.
void releaseSections(Arrangement& arr, const Analysis& an, const Tuning& t)
{
    const double total = arr.shape.totalBeats();
    const double fpb = double(an.numFrames) / total;
    const double msFrames = an.sampleRate / 1000.0;
    const double loudest = loudestHit(an);
    auto& segs = arr.segments;
    auto db = [&](double from, double span) { return 20.0 * std::log10(std::sqrt(an.meanSquare(from, span)) / loudest + 1e-9); };
    for (size_t i = 0; segs.size() > 1 && i < segs.size(); ++i)
    {
        Segment& s = segs[i];
        const Segment& nx = segs[(i + 1) % segs.size()];
        const double jump = std::fmod(std::abs(s.srcOffset - nx.srcOffset), total);
        if (s.silent || (!nx.silent && (jump < 1e-9 || total - jump < 1e-9)))
            continue; // the source just carries on
        const double len = (s.end - s.start) * fpb;
        const double window = std::min(10.0 * msFrames, 0.5 * len);
        const double endDb = db((s.end + s.srcOffset) * fpb - window, window);
        const double nextDb = nx.silent ? -200.0 : db((nx.start + nx.srcOffset) * fpb, 20.0 * msFrames);
        s.relBeats = releaseFrames(endDb, nextDb, len, msFrames, t) / fpb;
        s.relEnd = s.end;
    }
}

// Smooth: let every slice that would stop ring on past its end, over whatever comes next. Past the
// point where the source has its next hit, the slice reads its own hit's continued tail.
void ringOut(Arrangement& arr, const Analysis& an, const Tuning& t)
{
    const Params& p = arr.params;
    auto& segs = arr.segments;
    if (p.smooth <= 0 || !an.tails || an.tails->tails.size() != an.hits.size() || segs.size() < 2)
        return;
    const double total = arr.shape.totalBeats();
    const double frames = double(an.numFrames);
    const double fpb = frames / total;
    const double ms = an.sampleRate / 1000.0;
    const auto& hits = an.hits;
    auto same = [total](double x, double y) {
        const double d = std::fmod(std::abs(x - y), total);
        return d < 1e-9 || total - d < 1e-9;
    };
    // The hit sounding at a source frame.
    auto hitAt = [&](double frame) {
        frame = wrap(frame, frames);
        auto it = std::upper_bound(hits.begin(), hits.end(), frame, [](double v, const Hit& h) { return v < h.onset; });
        return it == hits.begin() ? int(hits.size()) - 1 : int(it - hits.begin()) - 1;
    };
    const double longest = std::min(t.ringMaxMs * ms, double(an.tails->length) - (t.ringFlamMs + 5.0) * ms);
    const double lengthKnob = p.mode == SliceMode::Hits ? std::clamp(p.length, 0.0, 1.0) : 1.0;

    // A slice split at the loop end: its first part carries the same release.
    const bool split = !segs.back().silent && !segs.front().silent && same(segs.back().srcOffset, segs.front().srcOffset)
                       && same(segs.back().relEnd, segs.front().relEnd);
    const size_t n = segs.size();
    for (size_t i = 0; i < n; ++i)
    {
        Segment& s = segs[i];
        const Segment& nx = segs[(i + 1) % n];
        if (s.silent || (!nx.silent && same(s.srcOffset, nx.srcOffset)))
            continue; // the source just carries on
        const double len = (s.end - s.start) * fpb;
        const double srcStart = (s.start + s.srcOffset) * fpb;
        const double srcEnd = srcStart + len;
        if (len > 0.5 * frames)
            continue; // could meet its own tail
        const int hit = hitAt(std::max(srcEnd - t.ringFlamMs * ms, srcStart + std::min(ms, 0.5 * len)));

        double ring = p.smooth * lengthKnob * std::min(longest, t.ringShare * std::max(len, 40.0 * ms));
        // The same sound starting again cuts the old one off, as on a sampler (two copies would phase).
        for (size_t j = 1; j < n; ++j)
        {
            const Segment& later = segs[(i + j) % n];
            const double gap = (later.start + (i + j >= n ? total : 0.0) - s.end) * fpb;
            if (gap >= ring)
                break;
            if (!later.silent && hitAt((later.start + later.srcOffset) * fpb + ms) == hit)
            {
                ring = std::max(0.0, gap);
                break;
            }
        }
        if (ring < 3.0 * ms)
            continue;
        s.tail = hit;
        s.rings = true;
        s.relBeats += ring / fpb;
        s.relEnd = s.end + ring / fpb;
        arr.maxRing = std::max(arr.maxRing, ring / fpb);
    }
    if (split)
    {
        segs.back().relBeats = segs.front().relBeats;
        segs.back().relEnd = segs.front().relEnd + total;
        segs.back().tail = segs.front().tail;
    }
    if (arr.maxRing > 0)
    {
        arr.tails = an.tails;
        arr.ceiling = an.loopPeak;
    }
}

// Repeat: which beat of the loop each beat plays (itself, unless the knob has reached its seeded
// switching point). Loops over two bars settle into a two-bar pattern first, then one bar;
// two-bar loops go straight to one bar, one-bar loops to half a bar.
std::vector<int> repeatPlan(const Params& p, const LoopShape& shape, const Tuning& t)
{
    const int perBar = shape.beatsPerBar;
    const int total = shape.bars * perBar;
    std::vector<int> plan(static_cast<size_t>(total));
    for (int b = 0; b < total; ++b)
        plan[size_t(b)] = b;
    const double r = std::clamp(p.repeat, 0.0, 1.0);
    if (r <= 0)
        return plan;
    const int last = shape.bars > 1 ? perBar : (perBar % 2 == 0 ? perBar / 2 : perBar); // the shortest pattern, in beats
    const bool twoStage = shape.bars > 2;
    const double first = twoStage ? r / t.repeatTwoBar : r;
    const double second = twoStage ? (r - t.repeatTwoBar) / (1.0 - t.repeatTwoBar) : 0.0;
    auto pointOf = [&](int b, uint64_t stage) {
        // Late in the bar, and late in the loop, switches last: those are the fills.
        const double fill = 0.6 * double(b % perBar) / std::max(1, perBar - 1) + 0.4 * double(b) / std::max(1, total - 1);
        return (1.0 - t.repeatFill) * toUnit(hashKeys(p.seed, { kSaltRepeat, stage, uint64_t(b) })) + t.repeatFill * std::min(fill, 0.999);
    };
    for (int b = 0; b < total; ++b)
    {
        int& src = plan[size_t(b)];
        if (pointOf(b, 0) < first)
            src %= twoStage ? 2 * perBar : last;
        if (pointOf(b, 1) < second)
            src %= last;
    }
    return plan;
}

// Median offset of the loop's hits from a grid subdivision, in beats: how late (or early)
// the loop plays its offbeat 8ths or 16ths. 0 when there aren't enough such hits.
double measureSwing(const std::vector<double>& beats, double step, double phaseOfStep, double tolerance)
{
    std::vector<double> offs;
    for (double b : beats)
    {
        const double rel = b / step - phaseOfStep;
        const double off = (rel - std::round(rel)) * step;
        const double cell = std::round(rel) + phaseOfStep; // in steps
        // Only offbeats of this subdivision (not positions that are also coarser grid points).
        const double inBeat = std::fmod(cell * step, 1.0);
        const bool isOffbeat = std::abs(inBeat - phaseOfStep * step) < 1e-6 || std::abs(inBeat - (1.0 - phaseOfStep * step)) < 1e-6;
        if (std::abs(off) <= tolerance && isOffbeat)
            offs.push_back(off);
    }
    if (offs.size() < 2)
        return 0.0;
    std::nth_element(offs.begin(), offs.begin() + long(offs.size() / 2), offs.end());
    return offs[offs.size() / 2];
}

struct AddedPos
{
    double beat;
    MoveKind tierKind; // which rung of the ladder it belongs to (for describe/debug)
    double distance;
    float targetRank;  // loudness rank that suits its metric weight
    uint64_t id;       // stable identity for hashing
    double scale;      // share of the fill fraction this kind of position gets
};

// Empty rhythmic positions where a new hit could go. Depends only on the loop and its
// hits, never on the knobs, so turning Mash only switches positions on, one by one.
// Beat positions of the loop's hits (attack, not the pre-rolled onset).
std::vector<double> hitBeatsOf(const Analysis& an, const LoopShape& shape)
{
    const double total = shape.totalBeats();
    const double fpb = double(an.numFrames) / total;
    std::vector<double> beats;
    for (const Hit& h : an.hits)
        beats.push_back(wrap((h.onset + 0.0005 * an.sampleRate) / fpb, total)); // undo the pre-roll
    return beats;
}

// The loop's own swing on offbeat 8ths and 16ths, in beats.
std::pair<double, double> loopSwing(const Analysis& an, const LoopShape& shape, const Tuning& t)
{
    const std::vector<double> beats = hitBeatsOf(an, shape);
    return { std::clamp(measureSwing(beats, 0.5, 1.0, 0.12), -t.swingMaxBeats, t.swingMaxBeats),
             std::clamp(measureSwing(beats, 0.25, 1.0, 0.08), -t.swingMaxBeats, t.swingMaxBeats) };
}

// `occupied`: beats that already have a hit.
std::vector<AddedPos> addablePositions(const Analysis& an, const LoopShape& shape, const Tuning& t,
                                       const std::vector<double>& occupied)
{
    const double total = shape.totalBeats();
    const std::vector<double>& hitBeats = occupied;

    // The loop's own swing on offbeat 8ths and 16ths, so added offbeats sit in its groove.
    const auto [swing8, swing16] = loopSwing(an, shape, t);

    auto cyclicDist = [&](double a, double b) {
        const double d = std::fmod(std::abs(a - b), total);
        return std::min(d, total - d);
    };
    std::vector<AddedPos> out;
    auto consider = [&](double beat, MoveKind kind, double dist, uint64_t id, double scale) {
        beat = wrap(beat, total);
        for (double hb : hitBeats)
            if (cyclicDist(beat, hb) < t.addMinGapBeats)
                return;
        for (const AddedPos& a : out)
            if (cyclicDist(beat, a.beat) < 0.5 * t.addMinGapBeats)
                return;
        const double w = metricWeight(beat, shape, t);
        const float target = float(std::clamp((w - t.weightFine) / (t.weightLoopStart - t.weightFine), 0.0, 1.0));
        out.push_back({ beat, kind, dist, target, id, scale });
    };

    const int n8 = int(std::lround(total * 2)), n16 = int(std::lround(total * 4));
    for (int k = 0; k < n8; ++k)
        consider(k * 0.5 + (k % 2 ? swing8 : 0.0), MoveKind::SameFamily, t.addEighth, (uint64_t(1) << 32) | uint64_t(k), 1.0);
    for (int k = 1; k < n16; k += 2)
        consider(k * 0.25 + swing16, MoveKind::CrossFamily, t.addSixteenth, (uint64_t(2) << 32) | uint64_t(k), t.addScale16);
    // 32nds: halfway between this 16th and the next, wherever swing put them.
    for (int k = 0; k < n16; ++k)
    {
        const double a = k * 0.25 + (k % 2 ? swing16 : 0.0);
        const double b = (k + 1) * 0.25 + ((k + 1) % 2 ? swing16 : 0.0);
        consider(0.5 * (a + b), MoveKind::Fine, t.addThirtySecond, (uint64_t(5) << 32) | uint64_t(k), t.addScale32);
    }
    for (int k = 0; k < int(std::lround(total * 6)); ++k)
        if (k % 3 != 0) // 1/6-beat steps that aren't 8ths
            consider(k / 6.0, MoveKind::Triplet, t.addTriplet, (uint64_t(3) << 32) | uint64_t(k), t.addScaleOff);
    for (int k = 0; k < n16; ++k)
        consider(k * 0.25 + (k % 2 ? swing16 : 0.0) + t.lateBeats, MoveKind::Fine, t.addLate, (uint64_t(4) << 32) | uint64_t(k),
                 t.addScaleOff);
    return out;
}

// A tail slice starting at `start`: move it to the strongest micro-transient (a sudden rise in
// high-frequency energy: a rattle, a ring, a buzz) within reach, so it opens with an attack of its
// own. Reach grows with Seek; never back into the hit's own main attack. Returns `start` when
// nothing nearby rises enough.
double snapToTransient(const Analysis& an, const Hit& sh, double start, double amount, double minLen, const Tuning& t)
{
    const double sr = an.sampleRate;
    const double reach = amount * t.transientSearchMs / 1000.0 * sr;
    const double blk = 0.0005 * sr; // 0.5 ms; the search steps by half of it
    const double win = t.transientWindowMs / 1000.0 * sr;
    const double back = t.transientBackMs / 1000.0 * sr;
    const double lo = std::max(start - reach, sh.peakPos + t.transientGuardMs / 1000.0 * sr);
    const double hi = std::min(start + reach, sh.end - minLen - win);
    if (reach < blk || lo > hi)
        return start;
    const double floorLevel = t.transientMinLevel * an.hfMean(sh.peakPos - blk, 2.0 * blk);
    double best = -1, bestScore = 0;
    for (double b = std::floor(lo); b <= hi; b += 0.5 * blk)
    {
        const double now = an.hfMean(b, win);
        if (now < floorLevel)
            continue;
        const double rise = now / (an.hfMean(b - back, back) + 1e-15);
        if (rise < t.transientMinRise)
            continue;
        const double score = rise * (1.0 - 0.5 * std::abs(b - start) / reach); // nearer wins ties
        if (score > bestScore)
        {
            bestScore = score;
            best = b;
        }
    }
    return best < 0 ? start : best - t.transientPrerollMs / 1000.0 * sr;
}

// Hits mode: destinations are the loop's own onsets, so the groove stays the loop's, plus,
// as Mash rises, new hits at empty rhythmic positions. Each destination plays a slice of a
// hit (itself, unless Mash moves it), starting at the phase position within that hit's
// gap, for the length knob's duration.
void buildHits(Arrangement& arr, const Analysis& an, const Tuning& t)
{
    const Params& p = arr.params;
    const LoopShape& shape = arr.shape;
    const double total = shape.totalBeats();
    const double frames = double(an.numFrames);
    const double fpb = frames / total; // source frames per beat
    const auto& hits = an.hits;
    const int numHits = int(hits.size());
    const double minLen = t.sliceMinMs / 1000.0 * an.sampleRate;
    const double maxGain = std::pow(10.0, t.autoGainMaxDb / 20.0);

    // Metric position of each hit: snapped to the 16th grid when close, else its real position.
    std::vector<double> pos(static_cast<size_t>(numHits));
    for (int h = 0; h < numHits; ++h)
    {
        const double beat = hits[size_t(h)].onset / fpb;
        const double q = std::round(beat * 4.0) / 4.0;
        pos[size_t(h)] = wrap(std::abs(beat - q) <= t.hitGridTolerance ? q : beat, total);
    }

    // Brightness as a rank among the loop's hits (0 darkest .. 1 brightest).
    std::vector<double> brightRank(static_cast<size_t>(numHits), 0.5);
    {
        std::vector<int> byBright(static_cast<size_t>(numHits));
        for (int h = 0; h < numHits; ++h)
            byBright[size_t(h)] = h;
        std::stable_sort(byBright.begin(), byBright.end(),
                         [&](int x, int y) { return hits[size_t(x)].centroid < hits[size_t(y)].centroid; });
        for (int i = 0; i < numHits && numHits > 1; ++i)
            brightRank[size_t(byBright[size_t(i)])] = double(i) / double(numHits - 1);
    }

    // The base beat: the loop's own hits.
    struct Base
    {
        double frame;
        double beat;     // metric position
        int hit;         // the loop's hit at this position
        int src;         // the hit it plays (before any Mash move)
        uint64_t key;    // stable identity for hashing
    };
    std::vector<Base> bases;
    const double preroll = 0.0005 * an.sampleRate;
    for (int h = 0; h < numHits; ++h)
        bases.push_back({ hits[size_t(h)].onset, pos[size_t(h)], h, h, uint64_t(h) });
    const int numBases = int(bases.size());

    // Destinations: the base hits Density keeps, plus the added positions it switches on.
    struct Dest
    {
        double frame;
        int hit;              // the loop's hit at this position, or -1 for an added one
        const AddedPos* add;  // for added positions
        uint64_t key;
    };
    std::vector<Dest> dests;

    // Below 0.5: thin the beat out. What survives longest is what makes a sparse loop
    // interesting: off-beat, quiet, bright hits (ghosts, hats, percussion). Downbeats,
    // backbeats and the loudest hits go first, so it never collapses to kick and snare.
    // Mash blends in a seeded random share. The count only grows as Density falls, and the
    // order doesn't depend on Density, so turning it down only ever removes more.
    std::vector<bool> removed(static_cast<size_t>(numBases), false);
    const double thin = std::clamp((0.5 - p.density) * 2.0, 0.0, 1.0) * t.removeFractionMax;
    const int removeCount = std::min(numBases - 1, int(std::floor(thin * numBases + 1e-9)));
    if (removeCount > 0)
    {
        const double a = t.removeRandomMin + (t.removeRandomMax - t.removeRandomMin) * p.mash;
        std::vector<std::pair<double, int>> score;
        for (int b = 0; b < numBases; ++b)
        {
            const Base& base = bases[size_t(b)];
            const double w = std::clamp((metricWeight(base.beat, shape, t) - t.weightFine) / (t.weightLoopStart - t.weightFine), 0.0, 1.0);
            const double keep = t.keepOffbeat * (1.0 - w) + t.keepQuiet * (1.0 - hits[size_t(base.src)].loudnessRank)
                                + t.keepBright * brightRank[size_t(base.src)];
            const double u = toUnit(hashKeys(p.seed, { kSaltRemove, base.key }));
            score.push_back({ (1.0 - a) * keep + a * u, b }); // lowest score goes first
        }
        std::sort(score.begin(), score.end());
        for (int i = 0; i < removeCount; ++i)
            removed[size_t(score[size_t(i)].second)] = true;
    }
    std::vector<double> occupied;
    for (int b = 0; b < numBases; ++b)
    {
        const Base& base = bases[size_t(b)];
        occupied.push_back(wrap((base.frame + preroll) / fpb, total));
        if (!removed[size_t(b)])
            dests.push_back({ base.frame, base.hit, nullptr, base.key });
    }

    // Above 0.5: fill empty positions. Mash decides which kinds of position may be used.
    // Off-grid positions (triplets, late 16ths) stop at a low ceiling early on, so pushing
    // Density higher adds on-grid hits only: dense and off the grid gets messy fast.
    const double fill = std::clamp((p.density - 0.5) * 2.0, 0.0, 1.0) * t.addFraction;
    const std::vector<AddedPos> addable = fill > 0 ? addablePositions(an, shape, t, occupied) : std::vector<AddedPos> {};
    for (const AddedPos& a : addable)
    {
        const double eligible = a.distance <= std::max(t.addSixteenth, t.addThirtySecond)
                                    ? 1.0
                                    : std::clamp((arr.maxDistance - a.distance) / t.addRampDistance, 0.0, 1.0);
        const bool offGrid = a.distance > std::max(t.addSixteenth, t.addThirtySecond);
        const double gate = offGrid ? eligible * std::min(fill * a.scale, t.addOffCap) : fill * eligible * a.scale;
        if (toUnit(hashKeys(p.seed, { kSaltAddGate, a.id })) < gate)
            dests.push_back({ a.beat * fpb - preroll, -1, &a, (uint64_t(1) << 48) | a.id });
    }
    for (Dest& d : dests)
    {
        d.frame = std::fmod(d.frame, frames);
        if (d.frame < 0)
            d.frame += frames;
    }
    std::stable_sort(dests.begin(), dests.end(), [](const Dest& a, const Dest& b) { return a.frame < b.frame; });

    arr.slots.resize(dests.size());
    std::array<int, kNumKinds> counts {};
    struct HitCand
    {
        MoveKind kind;
        int hit;        // -1: arbitrary point
        double frame;   // arbitrary point's position
        double distance;
        uint64_t id;
    };
    std::vector<HitCand> cands;

    // What each destination plays, in source frames; turned into segments once all are known,
    // because how a slice should end depends on what follows it.
    struct Slice
    {
        double destFrame, destEndFrame;
        double start, len;
        float gain, fadeMs, decayMs;
        bool fromOnset; // the hit playing itself from its onset
        bool plain;     // ... right up to its own next onset
        double want;    // length before the next destination cut it short
        double avail;   // source left from `start` to its hit's end
        double srcGap;  // its hit's whole gap (0: no hit)
        double shift = 0; // Repeat: frames moved from the beat it was made for
    };
    std::vector<Slice> slices;

    for (size_t di = 0; di < dests.size(); ++di)
    {
        const Dest& dest = dests[di];
        const double destFrame = dest.frame;
        const double destEndFrame = di + 1 < dests.size() ? dests[di + 1].frame : dests[0].frame + frames;
        const double destGap = destEndFrame - destFrame;
        const uint64_t key = dest.key; // stable identity for hashing
        SlotDecision& sd = arr.slots[di];
        sd.destStart = destFrame / fpb;
        int src = dest.hit;
        double arbitraryFrame = -1;

        if (dest.add)
        {
            // An added hit: pick a source whose loudness suits the position (quiet hits on
            // weak positions, loud ones on strong), with a seeded draw among them. Mash
            // loosens the match, so loud hits start landing on weak positions.
            const double focus = t.addRankFocus * (1.0 - t.addFocusLoosen * p.mash);
            double bestKey = -1e300;
            for (int c = 0; c < numHits; ++c)
            {
                const double w = std::exp(-focus * std::abs(hits[size_t(c)].loudnessRank - dest.add->targetRank));
                const double k = std::log(toUnitOpen(hashKeys(p.seed, { kSaltAddSource, dest.add->id, uint64_t(c) }))) / w;
                if (k > bestKey)
                {
                    bestKey = k;
                    src = c;
                }
            }
            sd.kind = MoveKind::Added;
            sd.distance = dest.add->distance;
        }
        else if (toUnit(hashKeys(p.seed, { kSaltHitChange, uint64_t(dest.hit) })) < arr.changeFraction)
        {
            const int d = dest.hit;
            const Hit& dh = hits[size_t(d)];
            cands.clear();
            for (int c = 0; c < numHits; ++c)
            {
                if (c == d)
                    continue;
                const Hit& ch = hits[size_t(c)];
                double dist = gridDistance(pos[size_t(d)], pos[size_t(c)], shape, t);
                if (dist <= 0)
                    dist = t.samePosPaired; // two hits on the same 16th: treat as the gentlest move
                dist += t.hitLoudnessScale * std::abs(dh.loudnessRank - ch.loudnessRank)
                        + t.hitCentroidScale * std::abs(dh.centroid - ch.centroid);
                cands.push_back({ gridKind(pos[size_t(d)], pos[size_t(c)], shape), c, 0.0, dist, (uint64_t(1) << 40) | uint64_t(c) });
            }
            for (int i = 0; i < t.arbitraryCandidates; ++i)
            {
                const double f = toUnit(hashKeys(p.seed, { kSaltHitArbitrary, uint64_t(d), uint64_t(i) })) * frames;
                cands.push_back({ MoveKind::Arbitrary, -1, f, t.arbitrary, (uint64_t(3) << 40) | uint64_t(i) });
            }
            counts.fill(0);
            for (const auto& c : cands)
                ++counts[size_t(c.kind)];
            const HitCand* best = nullptr;
            double bestKey = -1e300;
            for (const auto& c : cands)
            {
                if (c.distance > arr.maxDistance)
                    continue;
                const double w = shareOf(c.kind, t) / std::max(1, counts[size_t(c.kind)]);
                if (w <= 0)
                    continue;
                const double k = std::log(toUnitOpen(hashKeys(p.seed, { kSaltHitCandidate, uint64_t(d), c.id }))) / w;
                if (k > bestKey)
                {
                    bestKey = k;
                    best = &c;
                }
            }
            if (best)
            {
                sd.kind = best->kind;
                sd.distance = best->distance;
                src = best->hit;
                arbitraryFrame = best->frame;
            }
        }

        // This slice's own phase. Each slice has a seeded point on the knob where it starts
        // sliding from its hit toward its tail, so turning Phase up moves a few slices first,
        // then most, then all: real hits and tails side by side. Each slice's phase only
        // rises with the knob, from 0 at knob 0 to 1 at knob 1.
        const double ramp = std::clamp(t.phaseRamp, 0.01, 1.0);
        const double phaseAt = toUnit(hashKeys(p.seed, { kSaltPhase, key })) * (1.0 - ramp);
        const double ph = std::clamp((std::clamp(p.phase, 0.0, 1.0) - phaseAt) / ramp, 0.0, 1.0);

        // Snap: slices off their attack get a fast attack and an exponential decay, so a tail
        // plays like a small hit rather than a swell of noise. Phase-0 slices (real hits)
        // are left alone; random points (src < 0) always count as off their attack.
        const double offAttack = src < 0 ? 1.0 : std::min(1.0, ph / t.snapFullPhase); // how far off its attack
        const double snapAmt = std::clamp(p.snap, 0.0, 1.0) * offAttack;
        const double seekAmt = std::clamp(p.seek, 0.0, 1.0) * offAttack;
        const float decayMs = snapAmt > 0 ? float(t.snapDecayMaxMs * std::pow(t.snapDecayMinMs / t.snapDecayMaxMs, snapAmt)) : 0.0f;

        // Where the slice starts and how long it is, in source frames.
        double sliceStart, sliceAvail, refStart;
        if (src >= 0)
        {
            const Hit& sh = hits[size_t(src)];
            sliceStart = ph <= 0.5 ? sh.onset + (sh.decay - sh.onset) * (ph * 2.0)
                                   : sh.decay + (sh.quiet - sh.decay) * ((ph - 0.5) * 2.0);
            if (p.spread > 0)
            {
                const double j = toUnit(hashKeys(p.seed, { kSaltSpread, key })) * 2.0 - 1.0;
                sliceStart += j * p.spread * t.spreadFraction * sh.gap();
            }
            const double latest = std::max(sh.onset, sh.end - std::max(minLen, std::min(t.tailMinMs / 1000.0 * an.sampleRate, 0.5 * sh.gap())));
            // A whole number of samples after the onset, so the slice reads the source on the
            // same sample grid as the hit itself (in between, the cubic interpolation
            // overshoots a little on sharp attacks).
            sliceStart = std::clamp(sliceStart, sh.onset, latest);
            if (seekAmt > 0)
                sliceStart = snapToTransient(an, sh, sliceStart, seekAmt, minLen, t);
            sliceStart = std::clamp(sliceStart, sh.onset, latest);
            sliceStart = sh.onset + std::round(sliceStart - sh.onset);
            sliceAvail = sh.end - sliceStart;
            refStart = sh.onset;
        }
        else
        {
            sliceStart = arbitraryFrame;
            sliceAvail = destGap;
            refStart = -1;
        }
        double len = sliceAvail;
        const double shortest = std::max(minLen, t.lengthMinMs / 1000.0 * an.sampleRate);
        if (p.length < 1.0 && sliceAvail > shortest)
            len = shortest * std::pow(sliceAvail / shortest, std::clamp(p.length, 0.0, 1.0));
        const double want = len;
        len = std::min(len, destGap); // never past the next destination

        // Edge fades read a little past each end of the slice. Unless this slice is the
        // hit playing itself, keep its fade-out inside its own gap, so it doesn't pick up
        // the next hit's attack (the transient we're trying to miss).
        // Tails fade in slowly (a swell) unless snapped, which wants a sharp attack.
        const float fadeMs = float(t.tailFadeMs * ph * (1.0 - snapAmt));
        // An edge fades over the longest of its two slices' fades (and the fade knob, up to
        // 5 ms), so allow for the longest any neighbour can bring.
        const double halfFade = 0.5 * std::max(t.tailFadeMs, 5.0) / 1000.0 * an.sampleRate;
        // (Only if its next hit still follows it: when Density removed that one, or an added
        // hit cut in, the slice ends somewhere else and must fade inside its own gap.)
        const bool fromOnset = dest.hit >= 0 && src == dest.hit && sliceStart == hits[size_t(src)].onset;
        const bool plainHit = fromOnset && std::abs(destGap - hits[size_t(src)].gap()) < 1.0;
        if (!plainHit)
            len = std::max(std::min(minLen, len), std::min(len, sliceAvail - halfFade));

        float gain = 1.0f;
        if (p.autoGain > 0 && refStart >= 0 && sliceStart > refStart)
        {
            const double cur = an.meanSquare(std::fmod(sliceStart, frames), len);
            const double ref = an.meanSquare(std::fmod(refStart, frames), len);
            const double g = cur > 1e-14 ? std::sqrt(ref / cur) : maxGain;
            gain = float(std::pow(std::clamp(g, 1.0, maxGain), p.autoGain));
            // Never lift a slice above the loop's own loudest sample.
            const float slicePeak = an.peakIn(sliceStart - halfFade, len + 2.0 * halfFade);
            if (slicePeak > 0)
                gain = std::max(1.0f, std::min(gain, an.loopPeak / slicePeak));
        }

        // Whole samples between destination and source, so at the loop's own tempo every slice
        // reads exact samples (the cubic interpolation overshoots between samples on sharp
        // attacks). Moves the start by under half a sample; a hit playing itself is unchanged.
        sliceStart = destFrame + std::round(sliceStart - destFrame);

        sd.srcHit = src;
        sd.srcStart = wrap(sliceStart / fpb, total);
        sd.length = len / fpb;
        sd.gain = gain;

        slices.push_back({ destFrame, destEndFrame, sliceStart, len, gain, fadeMs, decayMs, fromOnset,
                           plainHit && len >= destGap - 1.0, want, sliceAvail, src >= 0 ? hits[size_t(src)].gap() : 0.0 });
    }

    // Repeat: a beat that has switched plays the pattern beat's slices instead of its own. Where
    // neither was touched, the loop's own hits stay, so mash 0 is still the loop.
    if (p.repeat > 0)
    {
        const std::vector<int> plan = repeatPlan(p, shape, t);
        const int numBeats = int(plan.size());
        // Hits just ahead of a beat belong to it.
        auto beatOf = [&](double frame) { return int(std::floor(wrap(frame, frames) / fpb + 0.06)) % numBeats; };
        std::vector<bool> touched(plan.size(), false);
        for (int b = 0; b < numBases; ++b)
            if (removed[size_t(b)])
                touched[size_t(beatOf(bases[size_t(b)].frame))] = true;
        for (size_t i = 0; i < slices.size(); ++i)
            if (!slices[i].fromOnset)
                touched[size_t(beatOf(slices[i].destFrame))] = true;

        std::vector<std::pair<Slice, SlotDecision>> laid;
        for (int b = 0; b < numBeats; ++b)
        {
            int from = plan[size_t(b)];
            if (!touched[size_t(b)] && !touched[size_t(from)])
                from = b;
            const double shift = std::round((b - from) * fpb); // whole samples, to stay on the source's grid
            for (size_t i = 0; i < slices.size(); ++i)
            {
                if (beatOf(slices[i].destFrame) != from)
                    continue;
                Slice s = slices[i];
                SlotDecision d = arr.slots[i];
                if (from != b)
                {
                    s.destFrame = wrap(s.destFrame + shift, frames);
                    s.shift = shift;
                    d.destStart = s.destFrame / fpb;
                    if (d.kind == MoveKind::None)
                        d.kind = MoveKind::SamePos;
                }
                laid.push_back({ s, d });
            }
        }
        std::stable_sort(laid.begin(), laid.end(), [](const auto& a, const auto& b) { return a.first.destFrame < b.first.destFrame; });
        auto gapAfter = [&](size_t i) {
            return i + 1 < laid.size() ? laid[i + 1].first.destFrame - laid[i].first.destFrame
                                       : laid[0].first.destFrame + frames - laid[i].first.destFrame;
        };
        for (size_t i = 0; i < laid.size() && laid.size() > 1;)
        {
            const size_t next = (i + 1) % laid.size();
            if (laid[i].first.shift != laid[next].first.shift && gapAfter(i) < t.repeatMinGapMs / 1000.0 * an.sampleRate)
                laid.erase(laid.begin() + long(i));
            else
                ++i;
        }
        if (!laid.empty()) // a pattern with no hits at all would be silence: keep the original
        {
            slices.clear();
            arr.slots.clear();
            const double halfFade = 0.5 * std::max(t.tailFadeMs, 5.0) / 1000.0 * an.sampleRate;
            for (size_t i = 0; i < laid.size(); ++i)
            {
                Slice s = laid[i].first;
                const double gap = gapAfter(i);
                s.destEndFrame = s.destFrame + gap;
                const bool plainHit = s.fromOnset && std::abs(gap - s.srcGap) < 1.0;
                s.len = std::min(s.want, gap);
                if (!plainHit)
                    s.len = std::max(std::min(minLen, s.len), std::min(s.len, s.avail - halfFade));
                s.plain = plainHit && s.len >= gap - 1.0;
                laid[i].second.length = s.len / fpb;
                slices.push_back(s);
                arr.slots.push_back(laid[i].second);
            }
        }
    }

    // Levels for deciding releases, in dB relative to the loop's loudest hit.
    const double loudest = loudestHit(an);
    const double msFrames = an.sampleRate / 1000.0;
    auto levelDb = [&](const Slice& s, double from, double span) {
        span = std::min(span, s.len - from);
        double a = std::sqrt(an.meanSquare(s.start + from, span)) * s.gain;
        if (s.decayMs > 0)
            a *= std::exp(-(from + 0.5 * span) / (s.decayMs * msFrames));
        return 20.0 * std::log10(a / loudest + 1e-9);
    };

    for (size_t i = 0; i < slices.size(); ++i)
    {
        const Slice& s = slices[i];
        const Slice& nx = slices[(i + 1) % slices.size()];
        const double destStart = s.destFrame / fpb;
        const double destEnd = s.destEndFrame / fpb;
        const double playEnd = destStart + s.len / fpb;

        // Release. Two hits still in their original order need none: the sound just carries on.
        double release = 0;
        if (!(s.plain && nx.fromOnset && s.shift == nx.shift))
        {
            const double window = std::min(10.0 * msFrames, 0.5 * s.len);
            const bool follows = s.destEndFrame - (s.destFrame + s.len) < 10.0 * msFrames;
            release = releaseFrames(levelDb(s, s.len - window, window), follows ? levelDb(nx, 0.0, 20.0 * msFrames) : -200.0, s.len,
                                    msFrames, t);
        }
        arr.segments.push_back({ destStart, playEnd, s.start / fpb - destStart, false, s.gain, s.fadeMs, s.decayMs, destStart,
                                 release / fpb, playEnd });
        if (playEnd < destEnd - kEps)
            arr.segments.push_back({ playEnd, destEnd, 0.0, true, 1.0f, 0.0f });
    }
    finalizeSegments(arr, total);
}

} // namespace

const char* moveKindName(MoveKind k)
{
    switch (k)
    {
    case MoveKind::None: return "none";
    case MoveKind::SamePos: return "same-pos";
    case MoveKind::SameFamily: return "same-class";
    case MoveKind::CrossFamily: return "cross-class";
    case MoveKind::Offset8: return "offset-8th";
    case MoveKind::Offset16: return "offset-16th";
    case MoveKind::Triplet: return "triplet";
    case MoveKind::Fine: return "fine";
    case MoveKind::Arbitrary: return "arbitrary";
    case MoveKind::Added: return "added";
    }
    return "?";
}

bool Arrangement::isIdentity() const
{
    return segments.size() == 1 && !segments[0].silent && std::abs(segments[0].srcOffset) < kEps && segments[0].gain == 1.0f;
}

Arrangement buildArrangement(const Params& params, const LoopShape& shapeIn, const Tuning& t, const Analysis* analysis)
{
    Arrangement arr;
    arr.shape = shapeIn;
    arr.shape.bars = std::max(1, arr.shape.bars);
    arr.shape.beatsPerBar = std::max(1, arr.shape.beatsPerBar);
    arr.params = params;
    arr.params.mash = std::clamp(params.mash, 0.0, 1.0);
    arr.params.stepsPerBeat = std::clamp(params.stepsPerBeat, 1, 16);

    const LoopShape& shape = arr.shape;
    const Params& p = arr.params;
    const double total = shape.totalBeats();
    const double slotLen = 1.0 / p.stepsPerBeat;
    const int numSlots = int(std::lround(total / slotLen));

    const double k = p.mash;
    arr.maxDistance = (k <= 0) ? 0.0 : t.minDistance + (t.maxDistance - t.minDistance) * std::pow(k, t.distanceCurve);
    arr.changeFraction = (k <= 0) ? 0.0 : t.maxChangeFraction * std::pow(k, t.changeCurve);

    if (analysis && p.room > 0)
        arr.ceiling = analysis->loopPeak;

    if (p.mode == SliceMode::Hits && analysis && !analysis->hits.empty() && analysis->numFrames > 0)
    {
        buildHits(arr, *analysis, t);
        ringOut(arr, *analysis, t);
        return arr;
    }
    arr.params.mode = SliceMode::Sections; // no analysis: sections it is

    // Chunk layer: whole multi-beat chunks shifted by whole beats.
    const int numChunks = std::max(1, int(std::floor(total / t.chunkBeats + kEps)));
    std::vector<ChunkMove> chunks(static_cast<size_t>(numChunks));
    for (int c = 0; c < numChunks; ++c)
        chunks[size_t(c)] = decideChunk(c, p, arr.maxDistance, t);

    // Slot layer.
    std::vector<Candidate> cands;
    std::array<int, kNumKinds> counts {};
    arr.slots.resize(size_t(numSlots));
    for (int s = 0; s < numSlots; ++s)
    {
        SlotDecision& d = arr.slots[size_t(s)];
        d.destStart = s * slotLen;
        d.length = slotLen;
        const int chunk = std::min(numChunks - 1, int(std::floor(d.destStart / t.chunkBeats + kEps)));
        d.chunkShift = chunks[size_t(chunk)].shift;
        d.distance = chunks[size_t(chunk)].distance;
        d.srcStart = wrap(d.destStart - d.chunkShift, total);

        const double u = toUnit(hashKeys(p.seed, { kSaltSlotChange, uint64_t(s) }));
        if (u >= arr.changeFraction)
            continue;

        enumerateCandidates(s, slotLen, numSlots, p, shape, t, cands);
        counts.fill(0);
        for (const Candidate& c : cands)
            ++counts[size_t(c.kind)];

        // Weighted ranking (Efraimidis–Spirakis): key = log(u) / w, keep the max. Each
        // candidate's key is fixed, so raising the distance limit only ever adds
        // candidates: the choice changes only if a newly allowed one outranks it.
        const Candidate* best = nullptr;
        double bestKey = -1e300;
        for (const Candidate& c : cands)
        {
            if (c.distance > arr.maxDistance || c.distance <= 0)
                continue;
            const double w = shareOf(c.kind, t) / std::max(1, counts[size_t(c.kind)]);
            if (w <= 0)
                continue;
            const double key = std::log(toUnitOpen(hashKeys(p.seed, { kSaltCandidate, uint64_t(s), c.id }))) / w;
            if (key > bestKey)
            {
                bestKey = key;
                best = &c;
            }
        }
        if (!best)
            continue;
        d.kind = best->kind;
        d.srcStart = best->srcStart;
        d.distance = best->distance;
        d.length = slotLen * pickLengthFactor(s, p, arr.maxDistance, t);
    }

    // Repeat: a beat that has switched plays the pattern beat's slots.
    if (p.repeat > 0)
    {
        const std::vector<int> plan = repeatPlan(p, shape, t);
        const std::vector<SlotDecision> own = arr.slots;
        auto touched = [&](int beat) {
            for (int s = beat * p.stepsPerBeat; s < (beat + 1) * p.stepsPerBeat; ++s)
                if (own[size_t(s)].kind != MoveKind::None || own[size_t(s)].chunkShift != 0)
                    return true;
            return false;
        };
        for (int b = 0; b < int(plan.size()); ++b)
        {
            const int from = plan[size_t(b)];
            if (from == b || (!touched(b) && !touched(from)))
                continue;
            for (int s = 0; s < p.stepsPerBeat; ++s)
            {
                SlotDecision& d = arr.slots[size_t(b * p.stepsPerBeat + s)];
                const double destStart = d.destStart;
                d = own[size_t(from * p.stepsPerBeat + s)];
                d.destStart = destStart;
                if (d.kind == MoveKind::None)
                    d.kind = MoveKind::SamePos;
            }
        }
    }

    // Flatten into segments. A slice longer than its slot pushes the next one later
    // (it starts late, keeping its attack) and the late one is trimmed at its slot end.
    // A shorter slice leaves a gap of silence.
    double cursor = 0;
    for (const SlotDecision& d : arr.slots)
    {
        const double nominalEnd = d.destStart + slotLen;
        const double start = std::max(d.destStart, cursor);
        if (start >= nominalEnd - kEps)
            continue;
        const double playEnd = std::min(total, start + d.length);
        const double end = (d.length > slotLen) ? playEnd : std::min(playEnd, nominalEnd);
        pushSegment(arr.segments, { start, end, d.srcStart - start, false });
        if (end < nominalEnd - kEps)
        {
            pushSegment(arr.segments, { end, nominalEnd, 0.0, true });
            cursor = nominalEnd;
        }
        else
            cursor = end;
    }
    finalizeSegments(arr, total);
    if (analysis && analysis->numFrames > 0)
    {
        releaseSections(arr, *analysis, t);
        ringOut(arr, *analysis, t);
    }
    return arr;
}

std::string describe(const Arrangement& arr)
{
    std::string out;
    char line[256], a[32], b[32];
    std::snprintf(line, sizeof line, "seed %llu  mash %.3f  grid 1/%d  bars %d  maxDist %.2f  changeFrac %.2f\n",
                  (unsigned long long)arr.params.seed, arr.params.mash, arr.params.stepsPerBeat * 4, arr.shape.bars,
                  arr.maxDistance, arr.changeFraction);
    out += line;
    if (arr.params.mode == SliceMode::Hits)
    {
        std::snprintf(line, sizeof line, "  %s mode: phase %.2f  length %.2f  spread %.2f  autoGain %.2f  density %.2f  snap %.2f\n",
                      "hits", arr.params.phase, arr.params.length, arr.params.spread,
                      arr.params.autoGain, arr.params.density, arr.params.snap);
        out += line;
        for (size_t h = 0; h < arr.slots.size(); ++h)
        {
            const SlotDecision& d = arr.slots[h];
            char src[16];
            if (d.srcHit >= 0)
                std::snprintf(src, sizeof src, "hit %d", d.srcHit);
            else
                std::snprintf(src, sizeof src, "anywhere");
            std::snprintf(line, sizeof line, "  hit %-3zu %-9s <- %-9s @ %-11s %-11s len %.3f beats  gain %+.1f dB\n", h,
                          positionLabel(d.destStart, arr.shape, a, 32), src, positionLabel(d.srcStart, arr.shape, b, 32),
                          d.kind == MoveKind::None ? "" : moveKindName(d.kind), d.length, 20.0 * std::log10(std::max(1e-6f, d.gain)));
            out += line;
        }
        std::snprintf(line, sizeof line, "  %zu hits, %zu segments\n", arr.slots.size(), arr.segments.size());
        out += line;
        return out;
    }
    int changed = 0;
    for (const SlotDecision& d : arr.slots)
    {
        if (d.kind == MoveKind::None && d.chunkShift == 0)
            continue;
        ++changed;
        const double slotLen = 1.0 / arr.params.stepsPerBeat;
        std::snprintf(line, sizeof line, "  %-9s <- %-9s %-12s d=%.2f%s%s\n", positionLabel(d.destStart, arr.shape, a, 32),
                      positionLabel(d.srcStart, arr.shape, b, 32),
                      d.kind == MoveKind::None ? "chunk" : moveKindName(d.kind), d.distance,
                      std::abs(d.length - slotLen) > 1e-9 ? "  len*" : "",
                      std::abs(d.length - slotLen) > 1e-9 ? std::to_string(d.length / slotLen).substr(0, 4).c_str() : "");
        out += line;
    }
    std::snprintf(line, sizeof line, "  %d of %zu slots changed, %zu segments\n", changed, arr.slots.size(), arr.segments.size());
    out += line;
    return out;
}

} // namespace beat_rearranger
