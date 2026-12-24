#include "beat_rearranger/Renderer.h"
#include "beat_rearranger/Tails.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace beat_rearranger {

namespace {

constexpr double kHalfPi = 1.5707963267948966;

// 4-point cubic Hermite on a cyclic buffer.
inline float readCyclic(const std::vector<float>& x, double pos)
{
    const long n = long(x.size());
    const double fl = std::floor(pos);
    const float f = float(pos - fl);
    long i = long(fl) % n;
    if (i < 0)
        i += n;
    const float xm1 = x[size_t((i - 1 + n) % n)];
    const float x0 = x[size_t(i)];
    const float x1 = x[size_t((i + 1) % n)];
    const float x2 = x[size_t((i + 2) % n)];
    const float c1 = 0.5f * (x1 - xm1);
    const float c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
    const float c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
    return ((c3 * f + c2) * f + c1) * f + x0;
}

// Source position `pos` as this segment hears it: the loop, or past the splice of its last hit,
// that hit's continued tail.
inline float readSource(const Loop& loop, const Arrangement& arr, const Segment& s, double pos, int ch)
{
    if (s.tail >= 0 && arr.tails)
    {
        const HitTail& tail = arr.tails->tails[size_t(s.tail)];
        const double frames = double(loop.numFrames());
        const double length = double(arr.tails->length);
        double d = std::fmod(pos - tail.splice, frames);
        if (d < -1e-6)
            d += frames;
        // Exactly at the splice, rounding mustn't pick the side: the two differ by a hair there.
        d = d > frames - 1e-6 ? 0.0 : std::max(0.0, d);
        if (d < length) // otherwise it's before the splice
        {
            const std::vector<float>& x = tail.channels[size_t(ch)];
            return d + kTailContext + 2 < double(x.size()) ? readCyclic(x, d + kTailContext) : 0.0f;
        }
    }
    return readCyclic(loop.channels[size_t(ch)], pos);
}

struct Ctx
{
    const Loop& loop;
    const Arrangement& arr;
    double total;        // loop length in beats
    double framesPerBeat; // source frames per beat
    double halfFade;     // beats
    double beatsPerMs;

    double halfFadeFor(const Segment& a, const Segment& b) const
    {
        return std::max({ halfFade, 0.5 * double(a.fadeMs) * beatsPerMs, 0.5 * double(b.fadeMs) * beatsPerMs });
    }
};

// Segment `idx` (cyclic) evaluated at loop time t, which may lie a little outside it.
inline float segValue(const Ctx& c, int idx, double t, int ch)
{
    const Segment& s = c.arr.segments[size_t(idx)];
    if (s.silent)
        return 0.0f;
    float g = s.gain;
    if (s.decayMs > 0)
        g *= float(std::exp(-std::max(0.0, t - s.envStart) / (double(s.decayMs) * c.beatsPerMs)));
    if (s.relBeats > 0)
    {
        // Falls away like a natural decay (steepest first) and lands on zero with no corner.
        const double left = std::clamp((s.relEnd - t) / s.relBeats, 0.0, 1.0);
        g *= float(left * left);
    }
    return g * readSource(c.loop, c.arr, s, (t + s.srcOffset) * c.framesPerBeat, ch);
}

inline bool contiguous(const Segment& a, const Segment& b, double total)
{
    if (a.silent || b.silent)
        return a.silent && b.silent;
    if (a.gain != b.gain || a.decayMs != b.decayMs)
        return false;
    auto sameMod = [total](double x, double y) {
        const double d = std::fmod(std::abs(x - y), total);
        return d < 1e-9 || total - d < 1e-9;
    };
    // A released slice has ended, unless this edge is the loop end splitting it in two.
    if (a.relBeats > 0 && !(a.relBeats == b.relBeats && sameMod(a.relEnd, b.relEnd)))
        return false;
    // An envelope continues across the edge only if it's the same slice (split at the loop end).
    if (a.decayMs > 0 && !sameMod(a.envStart, b.envStart))
        return false;
    return sameMod(a.srcOffset, b.srcOffset);
}

struct Ring
{
    int seg;
    double t;
    double gain;
};

int findSegment(const std::vector<Segment>& segs, double t)
{
    auto it = std::upper_bound(segs.begin(), segs.end(), t, [](double v, const Segment& s) { return v < s.start; });
    return std::max(0, int(it - segs.begin()) - 1);
}

} // namespace

void render(const Loop& loop, const Arrangement& arr, double startBeat, double beatsPerFrame, double bpm,
            float* const* out, int numOutChannels, int numFrames, const RenderSettings& settings)
{
    const int srcCh = loop.numChannels();
    if (srcCh == 0 || loop.numFrames() < 4 || arr.segments.empty())
    {
        for (int ch = 0; ch < numOutChannels; ++ch)
            std::fill(out[ch], out[ch] + numFrames, 0.0f);
        return;
    }

    const double total = arr.shape.totalBeats();
    Ctx c { loop, arr, total, double(loop.numFrames()) / total, 0.5 * settings.fadeMs / 1000.0 * bpm / 60.0, bpm / 60000.0 };
    const auto& segs = arr.segments;
    const int n = int(segs.size());

    // Half-width of the crossfade between segment i and the one after it.
    auto halfFadeAfter = [&](int i) {
        const Segment& a = segs[size_t(i)];
        const Segment& b = segs[size_t((i + 1) % n)];
        return std::min({ c.halfFadeFor(a, b), 0.5 * (a.end - a.start), 0.5 * (b.end - b.start) });
    };

    int idx = 0;
    for (int i = 0; i < numFrames; ++i)
    {
        double t = std::fmod(startBeat + i * beatsPerFrame, total);
        if (t < 0)
            t += total;
        if (!(t >= segs[size_t(idx)].start && t < segs[size_t(idx)].end))
            idx = findSegment(segs, t);

        const Segment& s = segs[size_t(idx)];
        const int prev = (idx - 1 + n) % n;
        const int next = (idx + 1) % n;
        const Segment& sp = segs[size_t(prev)];
        const Segment& sn = segs[size_t(next)];
        const double len = s.end - s.start;
        const double lenPrev = sp.end - sp.start;
        const double lenNext = sn.end - sn.start;

        // Raised-cosine crossfade centred on each non-contiguous edge. The gains sum to 1, so
        // the output never peaks above the louder slice (equal-power added up to +3 dB on
        // overlapping hits and clipped full-scale loops).
        // Each edge fades over the longest of the global fade and the two segments' own.
        const double hStart = std::min({ c.halfFadeFor(sp, s), 0.5 * len, 0.5 * lenPrev });
        const double hEnd = std::min({ c.halfFadeFor(s, sn), 0.5 * len, 0.5 * lenNext });
        const double dStart = t - s.start;
        const double dEnd = s.end - t;

        int other = -1;
        double otherT = t;
        double gMain = 1.0, gOther = 0.0;
        if (n > 1 && dStart < hStart && !contiguous(sp, s, total))
        {
            const double x = (dStart + hStart) / (2.0 * hStart); // 0.5 .. 1
            gMain = std::pow(std::sin(x * kHalfPi), 2.0);
            gOther = 1.0 - gMain;
            other = prev;
            otherT = (prev > idx) ? t + total : t; // wrapping back across the loop end
        }
        else if (n > 1 && dEnd < hEnd && !contiguous(s, sn, total))
        {
            const double x = (hEnd - dEnd) / (2.0 * hEnd); // 0 .. 0.5
            gMain = std::pow(std::cos(x * kHalfPi), 2.0);
            gOther = 1.0 - gMain;
            other = next;
            otherT = (next < idx) ? t - total : t;
        }

        // Smooth: earlier slices still ringing. Each takes over from its slice across the same
        // crossfade, so the two together play straight through the edge.
        std::array<Ring, 16> rings;
        int numRings = 0;
        if (arr.maxRing > 0)
        {
            for (int back = 0; back < n && numRings < int(rings.size()); ++back)
            {
                const int k = (idx - back + n) % n;
                const Segment& r = segs[size_t(k)];
                const double rt = k > idx ? t + total : t;
                if (rt - r.end > arr.maxRing)
                    break;
                if (!r.rings || rt >= r.relEnd)
                    continue;
                const double h = halfFadeAfter(k);
                if (rt <= r.end - h)
                    continue;
                const double x = h > 0 ? std::min(1.0, (rt - r.end + h) / (2.0 * h)) : 1.0;
                rings[size_t(numRings++)] = { k, rt, std::pow(std::sin(x * kHalfPi), 2.0) };
            }
        }

        for (int ch = 0; ch < numOutChannels; ++ch)
        {
            const int sc = std::min(ch, srcCh - 1);
            float v = segValue(c, idx, t, sc);
            if (other >= 0)
                v = float(gMain) * v + float(gOther) * segValue(c, other, otherT, sc);
            if (numRings > 0 || arr.room)
            {
                float ring = 0;
                for (int k = 0; k < numRings; ++k)
                    ring += float(rings[size_t(k)].gain) * segValue(c, rings[size_t(k)].seg, rings[size_t(k)].t, sc);
                if (arr.room)
                    ring += readCyclic((*arr.room)[size_t(std::min(ch, 1))], t * c.framesPerBeat);
                // Squeeze what is laid on top into the space left under the loop's own peak, so stacked
                // tails can't clip. Quiet ones pass untouched.
                const float room = std::max(0.0f, arr.ceiling - (ring >= 0 ? v : -v));
                if (room > 0)
                    v += room * std::tanh(ring / room);
            }
            out[ch][i] = v;
        }
    }
}

} // namespace beat_rearranger
