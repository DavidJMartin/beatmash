// Engine invariants. Plain asserts, no framework: run `beat_rearranger_tests`.

#include "beat_rearranger/Room.h"
#include "beat_rearranger/Analysis.h"
#include "beat_rearranger/Arrangement.h"
#include "beat_rearranger/Metric.h"
#include "beat_rearranger/Renderer.h"

#include <cmath>
#include <cstdio>
#include <algorithm>
#include <map>
#include <set>
#include <vector>

namespace beat_rearranger {
Loop makeTestLoop(double bpm, double sampleRate);
}
using namespace beat_rearranger;

static int failures = 0;
#define CHECK(cond, ...)                                                   \
    do                                                                     \
    {                                                                      \
        if (!(cond))                                                       \
        {                                                                  \
            ++failures;                                                    \
            std::printf("FAIL %s:%d: %s  ", __FILE__, __LINE__, #cond);    \
            std::printf(__VA_ARGS__);                                      \
            std::printf("\n");                                             \
        }                                                                  \
    } while (0)

static bool changed(const SlotDecision& d) { return d.kind != MoveKind::None || d.chunkShift != 0; }

static std::vector<float> renderMono(const Loop& loop, const Arrangement& arr, double startBeat, int frames)
{
    const double bpf = arr.shape.totalBeats() / double(loop.numFrames());
    const double bpm = arr.shape.totalBeats() * 60.0 / loop.seconds();
    std::vector<float> l(static_cast<size_t>(frames)), r(static_cast<size_t>(frames));
    float* ptrs[2] = { l.data(), r.data() };
    render(loop, arr, startBeat, bpf, bpm, ptrs, 2, frames);
    return l;
}

int main()
{
    LoopShape shape;
    shape.bars = 4;

    // Metric sanity.
    Tuning t;
    CHECK(metricWeight(0, shape, t) > metricWeight(4, shape, t), "loop start > bar start");
    CHECK(metricWeight(4, shape, t) > metricWeight(2, shape, t), "beat 1 > beat 3");
    CHECK(metricWeight(2, shape, t) > metricWeight(1, shape, t), "beat 3 > beat 2");
    CHECK(metricWeight(1, shape, t) > metricWeight(0.5, shape, t), "beat > 8th");
    CHECK(metricWeight(0.5, shape, t) > metricWeight(0.25, shape, t), "8th > 16th");
    CHECK(gridDistance(2, 10, shape, t) < gridDistance(2, 6, shape, t), "paired bar closer than unpaired");
    CHECK(gridDistance(2, 6, shape, t) < gridDistance(2, 0, shape, t), "same pos closer than same class");
    CHECK(gridDistance(2, 0, shape, t) < gridDistance(2, 1, shape, t), "same class closer than cross class");
    CHECK(gridDistance(5, 5, shape, t) == 0.0, "identity");

    for (int grid : { 1, 2, 4 })
    {
        for (uint64_t seed : { 1ull, 2ull, 77ull, 123456789ull })
        {
            Params p;
            p.seed = seed;
            p.stepsPerBeat = grid;

            // mash 0 is the loop as it is.
            p.mash = 0;
            CHECK(buildArrangement(p, shape).isIdentity(), "seed %llu grid %d", (unsigned long long)seed, grid);

            // Determinism.
            p.mash = 0.63;
            const Arrangement a1 = buildArrangement(p, shape), a2 = buildArrangement(p, shape);
            CHECK(a1.segments.size() == a2.segments.size(), "deterministic segment count");
            for (size_t i = 0; i < a1.segments.size() && i < a2.segments.size(); ++i)
                CHECK(a1.segments[i].start == a2.segments[i].start && a1.segments[i].srcOffset == a2.segments[i].srcOffset,
                      "deterministic segment %zu", i);

            // Segments are contiguous and cover the loop.
            for (double m = 0; m <= 1.0001; m += 0.05)
            {
                p.mash = m;
                const Arrangement a = buildArrangement(p, shape);
                CHECK(std::abs(a.segments.front().start) < 1e-9, "starts at 0");
                CHECK(std::abs(a.segments.back().end - shape.totalBeats()) < 1e-9, "ends at loop end");
                for (size_t i = 1; i < a.segments.size(); ++i)
                    CHECK(std::abs(a.segments[i].start - a.segments[i - 1].end) < 1e-9, "contiguous at %zu (m=%.2f)", i, m);
            }

            // Stability: turning the knob up only adds changed slots.
            Arrangement prev = buildArrangement(p, shape);
            p.mash = 0;
            prev = buildArrangement(p, shape);
            int switches = 0, steps = 0;
            for (int step = 1; step <= 100; ++step)
            {
                p.mash = step / 100.0;
                const Arrangement cur = buildArrangement(p, shape);
                for (size_t s = 0; s < cur.slots.size(); ++s)
                {
                    if (changed(prev.slots[s]) && prev.slots[s].kind != MoveKind::None)
                    {
                        CHECK(cur.slots[s].kind != MoveKind::None, "slot %zu unchanged again at mash %.2f", s, p.mash);
                        if (std::abs(cur.slots[s].srcStart - prev.slots[s].srcStart) > 1e-9)
                            ++switches;
                        ++steps;
                    }
                }
                prev = cur;
            }
            // Changed slots should mostly keep their source as the knob moves by 1%.
            CHECK(steps == 0 || switches < steps / 5, "too jumpy: %d source switches over %d slot-steps", switches, steps);
        }
    }

    // Rendering: mash 0 reproduces the loop; the result doesn't depend on where playback starts.
    const Loop loop = makeTestLoop(120.0, 44100.0);
    {
        Params p;
        p.mash = 0;
        const Arrangement a = buildArrangement(p, shape);
        const auto out = renderMono(loop, a, 0.0, int(loop.numFrames()));
        double maxErr = 0;
        for (size_t i = 0; i < out.size(); ++i)
            maxErr = std::max(maxErr, double(std::abs(out[i] - loop.channels[0][i])));
        CHECK(maxErr < 1e-4, "mash 0 differs from source by %g", maxErr);
    }
    {
        Params p;
        p.mash = 0.8;
        p.seed = 9;
        const Arrangement a = buildArrangement(p, shape);
        const int n = int(loop.numFrames());
        const auto whole = renderMono(loop, a, 0.0, n);
        const double bpf = shape.totalBeats() / double(n);
        const int offset = 33333;
        const auto part = renderMono(loop, a, offset * bpf, 1000);
        double maxErr = 0;
        for (int i = 0; i < 1000; ++i)
            maxErr = std::max(maxErr, double(std::abs(part[size_t(i)] - whole[size_t(offset + i)])));
        CHECK(maxErr < 1e-5, "start position changed the output by %g", maxErr);
        // A second pass of the loop equals the first.
        const auto second = renderMono(loop, a, shape.totalBeats(), 1000);
        maxErr = 0;
        for (int i = 0; i < 1000; ++i)
            maxErr = std::max(maxErr, double(std::abs(second[size_t(i)] - whole[size_t(i)])));
        CHECK(maxErr < 1e-4, "second pass differs by %g", maxErr);

        // No clicks: the biggest sample-to-sample jump shouldn't be much above the source's.
        auto maxJump = [](const std::vector<float>& x) {
            double m = 0;
            for (size_t i = 1; i < x.size(); ++i)
                m = std::max(m, double(std::abs(x[i] - x[i - 1])));
            return m;
        };
        const double srcJump = maxJump(loop.channels[0]);
        const double outJump = maxJump(whole);
        CHECK(outJump < srcJump * 1.5, "possible click: max jump %g vs source %g", outJump, srcJump);
    }

    // --- Hits mode -------------------------------------------------------------
    {
        const Analysis an = analyse(loop);
        const double fpb = double(loop.numFrames()) / shape.totalBeats();
        CHECK(an.hits.size() >= 50 && an.hits.size() <= 64, "test loop hit count %zu", an.hits.size());
        int offGrid = 0;
        for (const Hit& h : an.hits)
        {
            // Onsets sit just ahead of a 16th (by the 0.5 ms pre-roll), within 2 ms.
            const double beat = (h.onset + 0.0005 * loop.sampleRate) / fpb;
            const double err = std::abs(beat - std::round(beat * 4) / 4) * fpb / loop.sampleRate * 1000.0;
            offGrid += err > 2.0 ? 1 : 0;
            CHECK(h.onset <= h.peakPos && h.peakPos <= h.decay && h.decay <= h.quiet && h.quiet < h.end,
                  "hit anchors out of order at %.0f", h.onset);
        }
        CHECK(offGrid == 0, "%d onsets more than 2 ms off the 16th grid", offGrid);

        for (uint64_t seed : { 1ull, 5ull, 99ull })
        {
            Params p;
            p.seed = seed;
            p.mode = SliceMode::Hits;
            // Phase 0, full length, mash 0: the loop as it is.
            const Arrangement id = buildArrangement(p, shape, {}, &an);
            CHECK(id.params.mode == SliceMode::Hits && id.isIdentity(), "hits identity, seed %llu (%zu segments)",
                  (unsigned long long)seed, id.segments.size());

            for (double ph : { 0.0, 0.3, 0.7, 1.0 })
                for (double len : { 0.0, 0.5, 1.0 })
                    for (double m : { 0.0, 0.5, 1.0 })
                    {
                        p.phase = ph;
                        p.length = len;
                        p.mash = m;
                        p.spread = 0.5;
                        const Arrangement a = buildArrangement(p, shape, {}, &an);
                        const Arrangement b = buildArrangement(p, shape, {}, &an);
                        CHECK(a.segments.size() == b.segments.size(), "hits deterministic");
                        CHECK(std::abs(a.segments.front().start) < 1e-9 && std::abs(a.segments.back().end - shape.totalBeats()) < 1e-9,
                              "hits covers the loop (ph %.1f len %.1f m %.1f)", ph, len, m);
                        for (size_t i = 1; i < a.segments.size(); ++i)
                            CHECK(std::abs(a.segments[i].start - a.segments[i - 1].end) < 1e-9, "hits contiguous at %zu", i);
                        for (const auto& sg : a.segments)
                            CHECK(sg.gain >= 1.0f && sg.gain <= 16.0f, "gain %f in [0, +24 dB]", double(sg.gain));
                    }

            // Turning mash up only adds moved hits.
            p.phase = 0.6;
            p.length = 0.7;
            p.spread = 0;
            p.mash = 0;
            p.density = 0.8; // so there are added hits to keep track of
            // Keyed by destination time: added hits insert new destinations between the old ones.
            auto byTime = [](const Arrangement& a) {
                std::map<long long, MoveKind> m;
                for (const auto& d : a.slots)
                    m[std::llround(d.destStart * 1e6)] = d.kind;
                return m;
            };
            auto prev = byTime(buildArrangement(p, shape, {}, &an));
            size_t maxAdded = 0;
            for (int step = 1; step <= 50; ++step)
            {
                p.mash = step / 50.0;
                const Arrangement curArr = buildArrangement(p, shape, {}, &an);
                const auto cur = byTime(curArr);
                size_t added = 0;
                for (const auto& [time, kind] : cur)
                    added += kind == MoveKind::Added ? 1 : 0;
                maxAdded = std::max(maxAdded, added);
                for (const auto& [time, kind] : prev)
                {
                    const auto it = cur.find(time);
                    CHECK(it != cur.end(), "destination at %.3f beats vanished at mash %.2f", time / 1e6, p.mash);
                    if (it != cur.end() && kind != MoveKind::None)
                        CHECK(it->second != MoveKind::None, "destination at %.3f reverted at mash %.2f", time / 1e6, p.mash);
                    if (it != cur.end() && kind == MoveKind::Added)
                        CHECK(it->second == MoveKind::Added, "added hit at %.3f changed kind at mash %.2f", time / 1e6, p.mash);
                }
                prev = cur;
            }
            CHECK(maxAdded > 0, "density 0.8 adds hits at empty positions");
            p.density = 0.5;

            // Density: turning it up only adds destinations, turning it down only removes them.
            auto times = [](const Arrangement& a) {
                std::set<long long> ts;
                for (const auto& d : a.slots)
                    ts.insert(std::llround(d.destStart * 1e6));
                return ts;
            };
            for (double m : { 0.0, 0.4, 1.0 })
            {
                p.mash = m;
                p.density = 0.5;
                const auto base = times(buildArrangement(p, shape, {}, &an));
                CHECK(base.size() == an.hits.size(), "density 0.5 keeps every hit (mash %.1f)", m);
                auto prevUp = base, prevDown = base;
                for (int step = 1; step <= 25; ++step)
                {
                    p.density = 0.5 + step / 50.0;
                    const auto up = times(buildArrangement(p, shape, {}, &an));
                    CHECK(std::includes(up.begin(), up.end(), prevUp.begin(), prevUp.end()),
                          "density %.2f dropped a destination (mash %.1f)", p.density, m);
                    prevUp = up;
                    p.density = 0.5 - step / 50.0;
                    const auto down = times(buildArrangement(p, shape, {}, &an));
                    CHECK(std::includes(prevDown.begin(), prevDown.end(), down.begin(), down.end()),
                          "density %.2f brought a destination back (mash %.1f)", p.density, m);
                    prevDown = down;
                }
                CHECK(prevUp.size() > base.size(), "density 1 adds hits (mash %.1f)", m);
                CHECK(!prevDown.empty() && prevDown.size() < base.size() / 3, "density 0 leaves a few hits (%zu of %zu)",
                      prevDown.size(), base.size());
            }
            p.mash = 0;
            p.density = 0.5;
        }

        // Rendering is independent of the start position in hits mode too.
        Params p;
        p.mode = SliceMode::Hits;
        p.seed = 3;
        p.mash = 0.7;
        p.phase = 0.8;
        p.length = 0.4;
        p.spread = 0.3;
        const Arrangement a = buildArrangement(p, shape, {}, &an);
        const int n = int(loop.numFrames());
        const auto whole = renderMono(loop, a, 0.0, n);
        const auto part = renderMono(loop, a, 54321 * shape.totalBeats() / n, 2000);
        double maxErr = 0;
        for (int i = 0; i < 2000; ++i)
            maxErr = std::max(maxErr, double(std::abs(part[size_t(i)] - whole[size_t(54321 + i)])));
        CHECK(maxErr < 1e-5, "hits: start position changed the output by %g", maxErr);

        // ...including across the loop end, where a decaying slice is split in two.
        {
            const int k = 1500;
            const auto across = renderMono(loop, a, (n - k) * shape.totalBeats() / n, 2 * k);
            double err = 0;
            for (int i = 0; i < 2 * k; ++i)
                err = std::max(err, double(std::abs(across[size_t(i)] - whole[size_t((n - k + i) % n)])));
            CHECK(err < 1e-5, "hits: rendering across the loop end differs by %g", err);
        }

        // Smooth: slices ring on under the next ones.
        {
            auto biggestJump = [](const std::vector<float>& x) {
                double j = 0;
                for (size_t i = 1; i < x.size(); ++i)
                    j = std::max(j, double(std::abs(x[i] - x[i - 1])));
                return j;
            };
            // The continued tails die away: never louder than the hit was at its end (or a little over).
            CHECK(an.tails && an.tails->tails.size() == an.hits.size(), "one tail per hit");
            for (size_t h = 0; h < an.tails->tails.size(); ++h)
            {
                const auto& x = an.tails->tails[h].channels[0];
                const long sp = long(an.tails->tails[h].splice), w = long(0.015 * an.sampleRate);
                double before = 0, late = 0;
                for (long i = 0; i < w; ++i)
                    before += std::pow(double(loop.channels[0][size_t((sp - 1 - i + n) % n)]), 2.0);
                double most = 0;
                for (long i = 0; i + w <= long(x.size()); i += w)
                {
                    late = 0;
                    for (long j = 0; j < w; ++j)
                        late += double(x[size_t(i + j)]) * x[size_t(i + j)];
                    most = std::max(most, late);
                }
                CHECK(std::sqrt(most / double(w)) < 1.6 * std::sqrt(before / double(w)) + 1e-4, "tail %zu swells: %g after %g", h,
                      std::sqrt(most / double(w)), std::sqrt(before / double(w)));
                CHECK(std::sqrt(late / double(w)) < 0.2 * std::sqrt(before / double(w)) + 1e-4, "tail %zu doesn't die away", h);
            }

            for (SliceMode mode : { SliceMode::Sections, SliceMode::Hits })
            {
                Params q;
                q.mode = mode;
                q.seed = 5;
                q.smooth = 1.0;
                const auto plain = renderMono(loop, buildArrangement(q, shape, {}, &an), 0.0, n);
                double err = 0;
                for (int i = 0; i < n; ++i)
                    err = std::max(err, double(std::abs(plain[size_t(i)] - loop.channels[0][size_t(i)])));
                CHECK(err < 1e-6, "smooth 1 at mash 0 is still the loop (mode %d, off by %g)", int(mode), err);

                for (double phase : { 0.0, 0.7 })
                    for (double density : { 0.2, 0.5, 1.0 })
                    {
                        q.mash = 1.0;
                        q.phase = phase;
                        q.density = density;
                        q.smooth = 0.0;
                        const Arrangement dry = buildArrangement(q, shape, {}, &an);
                        CHECK(dry.maxRing == 0 && !dry.tails, "smooth 0 rings nothing");
                        q.smooth = 1.0;
                        const Arrangement wet = buildArrangement(q, shape, {}, &an);
                        CHECK(wet.maxRing > 0, "smooth 1 rings something (mode %d)", int(mode));
                        const auto a0 = renderMono(loop, dry, 0.0, n);
                        const auto a1 = renderMono(loop, wet, 0.0, n);
                        CHECK(a0 != a1, "smooth is audible");
                        float peak = 0;
                        for (float v : a1)
                            peak = std::max(peak, std::abs(v));
                        CHECK(peak <= an.loopPeak * 1.05f, "rings stay under the loop's peak: %g vs %g", peak, an.loopPeak);
                        CHECK(biggestJump(a1) < biggestJump(loop.channels[0]) * 1.2, "smooth adds a click: %g", biggestJump(a1));
                        // Same output wherever playback starts, the loop end included.
                        for (int from : { n / 3, n - 1500 })
                        {
                            const int len = 6000;
                            const auto part = renderMono(loop, wet, double(from) * shape.totalBeats() / n, len);
                            double diff = 0;
                            for (int i = 0; i < len; ++i)
                                diff = std::max(diff, double(std::abs(part[size_t(i)] - a1[size_t((from + i) % n)])));
                            CHECK(diff < 1e-4, "smooth: starting at frame %d differs by %g", from, diff);
                        }
                    }
            }
        }

        // Repeat and Room.
        for (SliceMode mode : { SliceMode::Sections, SliceMode::Hits })
        {
            auto worst = [&](const std::vector<float>& x, const std::vector<float>& y) {
                double e = 0;
                for (size_t i = 0; i < x.size(); ++i)
                    e = std::max(e, double(std::abs(x[i] - y[i])));
                return e;
            };
            Params q;
            q.mode = mode;
            q.seed = 5;
            q.repeat = 1.0;
            CHECK(worst(renderMono(loop, buildArrangement(q, shape, {}, &an), 0.0, n), loop.channels[0]) < 1e-6,
                  "repeat 1 at mash 0 is still the loop (mode %d)", int(mode));

            q.mash = 0.8;
            q.density = 0.6;
            // At repeat 1 every bar plays bar 1's slices; on the way up, beats only ever switch over.
            const int perBar = shape.beatsPerBar;
            auto barSlices = [&](const Arrangement& x, int beat) {
                std::vector<std::pair<long, long>> v; // position in the bar, source (tenths of a millibeat)
                for (const SlotDecision& d : x.slots)
                {
                    const double b = std::fmod(d.destStart + 0.06, shape.totalBeats());
                    if (int(std::floor(b)) == beat)
                        v.push_back({ std::lround(std::fmod(b, double(perBar)) * 1e3), std::lround(d.srcStart * 1e3) });
                }
                std::sort(v.begin(), v.end()); // a downbeat just ahead of the loop start is listed last
                return v;
            };
            int before = -1;
            for (double k : { 0.0, 0.2, 0.4, 0.6, 0.8, 0.9, 1.0 })
            {
                q.repeat = k;
                const Arrangement x = buildArrangement(q, shape, {}, &an);
                int same = 0;
                const int beats = shape.bars * perBar;
                for (int b = 2 * perBar; b < beats; ++b)
                    same += barSlices(x, b) == barSlices(x, b % (2 * perBar)) ? 1 : 0;
                if (k <= 0.6)
                {
                    CHECK(same >= before, "repeat %.1f undoes a repeat (%d after %d, mode %d)", k, same, before, int(mode));
                    before = same;
                }
                if (k == 0.6)
                    CHECK(same == beats - 2 * perBar, "repeat 0.6 is a two-bar pattern (%d beats match, mode %d)", same, int(mode));
                if (k == 1.0)
                    for (int b = perBar; b < beats; ++b)
                        CHECK(barSlices(x, b) == barSlices(x, b % perBar), "repeat 1: beat %d differs from bar 1 (mode %d)", b, int(mode));
            }

            // Everything on at once: under the ceiling, no clicks, same wherever playback starts.
            q.repeat = 0.5;
            q.length = 0.5;
            q.density = 0.8;
            q.smooth = 1.0;
            q.room = 1.0;
            Arrangement full = buildArrangement(q, shape, {}, &an);
            addRoom(loop, full);
            CHECK(full.room != nullptr, "room is built");
            const auto whole2 = renderMono(loop, full, 0.0, n);
            double peak = 0, jump = 0, srcJump2 = 0;
            for (int i = 0; i < n; ++i)
            {
                peak = std::max(peak, double(std::abs(whole2[size_t(i)])));
                jump = std::max(jump, double(std::abs(whole2[size_t(i)] - whole2[size_t((i + 1) % n)]))); // the loop's seam too
                srcJump2 = std::max(srcJump2, double(std::abs(loop.channels[0][size_t(i)] - loop.channels[0][size_t((i + 1) % n)])));
            }
            CHECK(peak <= an.loopPeak * 1.05, "everything on: peak %g vs %g", peak, an.loopPeak);
            CHECK(jump < srcJump2 * 1.2, "everything on: jump %g vs %g", jump, srcJump2);
            for (int from : { n / 3, n - 1500 })
            {
                const auto part = renderMono(loop, full, double(from) * shape.totalBeats() / n, 6000);
                double diff = 0;
                for (int i = 0; i < 6000; ++i)
                    diff = std::max(diff, double(std::abs(part[size_t(i)] - whole2[size_t((from + i) % n)])));
                CHECK(diff < 1e-4, "everything on: starting at frame %d differs by %g", from, diff);
            }
            q.room = 0;
            Arrangement off = buildArrangement(q, shape, {}, &an);
            addRoom(loop, off);
            CHECK(!off.room, "room 0 adds nothing");
        }

        // Phase moves slices one by one: partway up, some slices are still their hit's attack
        // and some have moved; at the top, all have.
        {
            Params q;
            q.mode = SliceMode::Hits;
            q.seed = 5;
            const Arrangement base = buildArrangement(q, shape, {}, &an);
            auto movedCount = [&](double phase) {
                q.phase = phase;
                const Arrangement x = buildArrangement(q, shape, {}, &an);
                int moved = 0;
                for (size_t i = 0; i < x.slots.size(); ++i)
                    moved += std::abs(x.slots[i].srcStart - base.slots[i].srcStart) > 1e-6 ? 1 : 0;
                return moved;
            };
            const int total = int(base.slots.size());
            const int m3 = movedCount(0.3), m6 = movedCount(0.6), m10 = movedCount(1.0);
            CHECK(m3 > 0 && m3 < total, "phase 0.3 moves some slices (%d of %d)", m3, total);
            CHECK(m6 > m3 && m6 < total, "phase 0.6 moves more (%d of %d)", m6, total);
            CHECK(m10 == total, "phase 1 moves every slice (%d of %d)", m10, total);
        }

        // No slice is chopped off: whatever the settings, one that stops into silence has faded
        // out by then. (Two ms before the end, so the edge crossfade can't be what hides it.)
        {
            const double fpbR = double(n) / shape.totalBeats();
            const int ms = int(an.sampleRate / 1000.0);
            auto rms = [&](const std::vector<float>& x, long from, long to) {
                double e = 0;
                for (long i = from; i < to; ++i)
                    e += double(x[size_t(((i % n) + n) % n)]) * x[size_t(((i % n) + n) % n)];
                return std::sqrt(e / double(to - from));
            };
            double loudest = 0;
            for (int i = 0; i < n; i += 5 * ms)
                loudest = std::max(loudest, rms(loop.channels[0], i, i + 10 * ms));
            int ends = 0;
            for (double mash : { 0.0, 1.0 })
                for (double phase : { 0.0, 0.5, 1.0 })
                    for (double density : { 0.1, 0.5, 1.0 })
                        for (double length : { 0.5, 1.0 })
                            for (double snapK : { 0.0, 1.0 })
                            {
                                Params q;
                                q.mode = SliceMode::Hits;
                                q.seed = 9;
                                q.mash = mash;
                                q.phase = phase;
                                q.density = density;
                                q.length = length;
                                q.snap = snapK;
                                const Arrangement x = buildArrangement(q, shape, {}, &an);
                                const auto out = renderMono(loop, x, 0.0, n);
                                for (size_t i = 0; i < x.segments.size(); ++i)
                                {
                                    const Segment& s = x.segments[i];
                                    if (s.silent || !x.segments[(i + 1) % x.segments.size()].silent)
                                        continue;
                                    ++ends;
                                    const long e = std::lround(s.end * fpbR);
                                    const double level = rms(out, e - 4 * ms, e - 2 * ms) / loudest;
                                    CHECK(level < 0.04, "slice at beat %.2f stops at %.0f dB (mash %.1f phase %.1f density %.1f length %.1f snap %.1f)",
                                          s.start, 20 * std::log10(level), mash, phase, density, length, snapK);
                                }
                            }
            CHECK(ends > 500, "enough slice ends checked (%d)", ends);
        }

        // Seek moves some tail slices onto micro-transients: the slice starts differ from
        // the same settings with the search turned off.
        {
            Params q;
            q.mode = SliceMode::Hits;
            q.phase = 0.8;
            q.seek = 1.0;
            Tuning noSearch;
            noSearch.transientSearchMs = 0;
            const Arrangement with = buildArrangement(q, shape, {}, &an);
            const Arrangement without = buildArrangement(q, shape, noSearch, &an);
            int differ = 0;
            for (size_t i = 0; i < with.slots.size() && i < without.slots.size(); ++i)
                differ += std::abs(with.slots[i].srcStart - without.slots[i].srcStart) > 1e-9 ? 1 : 0;
            std::printf("  seek moved %d of %zu tail slices onto micro-transients (test loop)\n", differ, with.slots.size());
            CHECK(differ > 0, "seek 1 moves some tail slices onto micro-transients");
            q.seek = 0.0;
            q.snap = 1.0;
            const Arrangement off = buildArrangement(q, shape, {}, &an);
            const Arrangement offNo = buildArrangement(q, shape, noSearch, &an);
            bool same = off.slots.size() == offNo.slots.size();
            for (size_t i = 0; same && i < off.slots.size(); ++i)
                same = off.slots[i].srcStart == offNo.slots[i].srcStart;
            CHECK(same, "seek 0 never searches for micro-transients, whatever Snap is");
        }

        // Snap leaves the loop alone at phase 0, and snapped tails don't click or overshoot.
        {
            auto maxJump = [](const std::vector<float>& x) {
                double m = 0;
                for (size_t i = 1; i < x.size(); ++i)
                    m = std::max(m, double(std::abs(x[i] - x[i - 1])));
                return m;
            };
            auto peak = [](const std::vector<float>& x) {
                double m = 0;
                for (float v : x)
                    m = std::max(m, double(std::abs(v)));
                return m;
            };
            Params q;
            q.mode = SliceMode::Hits;
            q.snap = 1.0;
            const auto same = renderMono(loop, buildArrangement(q, shape, {}, &an), 0.0, n);
            double err = 0;
            for (int i = 0; i < n; ++i)
                err = std::max(err, double(std::abs(same[size_t(i)] - loop.channels[0][size_t(i)])));
            CHECK(err < 1e-5, "snap 1 at phase 0 changed the loop by %g", err);
            for (double snap : { 0.3, 1.0 })
                for (double phase : { 0.5, 1.0 })
                {
                    q.snap = snap;
                    q.phase = phase;
                    // (Default auto-gain: at 1, +24 dB on the test loop's white-noise hat tails
                    // makes sample-to-sample jumps bigger than the source's, without any click.)
                    q.autoGain = 0.4;
                    const auto out = renderMono(loop, buildArrangement(q, shape, {}, &an), 0.0, n);
                    CHECK(maxJump(out) <= maxJump(loop.channels[0]) * 1.05, "snap %.1f phase %.1f: max jump %g vs source %g", snap,
                          phase, maxJump(out), maxJump(loop.channels[0]));
                    CHECK(peak(out) <= peak(loop.channels[0]) * 1.001, "snap %.1f phase %.1f: peak %g vs source %g", snap, phase,
                          peak(out), peak(loop.channels[0]));
                }
        }

        // Thinning the loop out leaves no clicks: removed hits' attacks don't leak through
        // the fade of the slice before them.
        auto maxJump = [](const std::vector<float>& x) {
            double m = 0;
            for (size_t i = 1; i < x.size(); ++i)
                m = std::max(m, double(std::abs(x[i] - x[i - 1])));
            return m;
        };
        Params thin;
        thin.mode = SliceMode::Hits;
        thin.density = 0.15;
        const auto sparse = renderMono(loop, buildArrangement(thin, shape, {}, &an), 0.0, n);
        CHECK(maxJump(sparse) <= maxJump(loop.channels[0]) * 1.05, "density 0.15: max jump %g vs source %g",
              maxJump(sparse), maxJump(loop.channels[0]));
    }

    if (failures == 0)
        std::printf("all engine tests passed\n");
    return failures == 0 ? 0 : 1;
}
