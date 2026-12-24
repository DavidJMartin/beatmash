// beat-rearranger-cli: batch renderer for tuning by ear.
// Renders seeds x mash positions x grids over one or more loops into a folder of WAVs.

#include "beat_rearranger/Room.h"
#include "beat_rearranger/Analysis.h"
#include "beat_rearranger/Arrangement.h"
#include "beat_rearranger/Metric.h"
#include "beat_rearranger/Renderer.h"
#include "beat_rearranger/WavIO.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace beat_rearranger {
Loop makeTestLoop(double bpm, double sampleRate);
}

using namespace beat_rearranger;

namespace {

void usage()
{
    std::puts(R"(usage: beat-rearranger-cli [options] <loop.wav | folder>...

  -o, --out DIR        output folder (default: renders)
  --seeds LIST         e.g. 1-8 or 1,5,9            (default: 1-4)
  --mash LIST          e.g. 0,0.5,1 or 0:1:0.1      (default: 0,0.2,0.4,0.6,0.8,1)
  --grid LIST          slice grid: 4, 8, 16         (default: 8; sections mode)
  --mode M             sections | hits              (default: sections)
  --phase LIST         hits: 0 onset .. 0.5 decay .. 1 quietest stretch (default: 0)
  --length LIST        hits: 0 = 15 ms grain .. 1 = rest of the gap    (default: 1)
  --spread LIST        hits: seeded jitter around the phase position   (default: 0)
  --density LIST       hits: 0.5 = the loop's hits; up adds, down removes (default: 0.5)
  --autogain X         hits: lift quiet slices toward their hit's level (default: 0.4)
  --snap X             hits: fast attack + decay on slices Phase moved off their attack (default: 0.5)
  --cuts               print how many slices end in a chop or start with a pop, instead of writing WAVs
  --smooth LIST        let slices ring on under the next ones, like a played beat (default: 0)
  --repeat LIST        how much later bars play the first bar's moves (default: 0)
  --room LIST          short shared reverb                      (default: 0)
  --seek X             hits: move those slices onto nearby micro-transients (default: 0)
  --sweep-axis A       axis --sweep puts back to back: mash, phase, length, spread, density, smooth, repeat, room (default: mash)
  --onsets             print the detected hits of each loop
  --bars N             loop length in bars          (default: guessed from length)
  --bpm X              loop tempo                   (default: implied by bars + length)
  --repeats N          loop passes per file         (default: 2)
  --fade MS            slice-edge crossfade         (default: 3)
  --sweep              one file per loop/seed/grid with every mash value back to back
  --map                print each arrangement
  --set NAME=VALUE     override a Tuning field (see --list-tuning)
  --list-tuning        print tuning fields and their values
  --make-test-loop F   write a synthetic 4-bar 120 BPM loop to F and exit)");
}

std::vector<double> parseList(const std::string& s)
{
    std::vector<double> out;
    if (s.find(':') != std::string::npos)
    {
        double a = 0, b = 1, step = 0.1;
        std::sscanf(s.c_str(), "%lf:%lf:%lf", &a, &b, &step);
        for (int i = 0; a + i * step <= b + 1e-9; ++i)
            out.push_back(a + i * step);
        return out;
    }
    std::stringstream ss(s);
    std::string item;
    while (std::getline(ss, item, ','))
    {
        const auto dash = item.find('-', 1);
        if (dash != std::string::npos)
        {
            const long a = std::stol(item.substr(0, dash)), b = std::stol(item.substr(dash + 1));
            for (long v = a; v <= b; ++v)
                out.push_back(double(v));
        }
        else if (!item.empty())
            out.push_back(std::stod(item));
    }
    return out;
}

std::map<std::string, double*> tuningFields(Tuning& t)
{
    return {
#define F(name) { #name, &t.name }
        F(minDistance), F(maxDistance), F(distanceCurve), F(maxChangeFraction), F(changeCurve),
        F(weightLoopStart), F(weightBarStart), F(weightBeat3), F(weightBackbeat), F(weightEighth), F(weightSixteenth), F(weightFine),
        F(samePosPaired), F(samePosUnpaired), F(sameFamily), F(unpairedExtra), F(crossFamily), F(crossFamilyStep), F(weightDiffScale),
        F(chunkBeats), F(chunkShift2), F(chunkShift1), F(chunkFractionScale),
        F(offset8), F(offset16), F(offsetTriplet), F(offsetFine), F(arbitrary), F(anchorFactor), F(anchorMaxDistance),
        F(oddLengthMinDistance), F(oddLengthProbability),
        F(shareSamePos), F(shareSameFamily), F(shareCrossFamily), F(shareOffset8), F(shareOffset16), F(shareTriplet), F(shareFine), F(shareArbitrary),
        F(hitGridTolerance), F(hitLoudnessScale), F(hitCentroidScale), F(sliceMinMs), F(spreadFraction), F(autoGainMaxDb), F(tailFadeMs), F(phaseRamp), F(repeatTwoBar), F(repeatFill), F(repeatMinGapMs), F(ringMaxMs), F(ringShare), F(ringFlamMs), F(releaseShare), F(releaseShareShort), F(releaseShortMs), F(tailMinMs), F(lengthMinMs), F(releaseMaxMs), F(releaseMinMs), F(releaseFloorDb), F(releaseFullDb), F(releaseMaskDb), F(snapFullPhase), F(snapDecayMaxMs), F(snapDecayMinMs), F(transientSearchMs), F(transientGuardMs), F(transientWindowMs), F(transientBackMs), F(transientMinRise), F(transientMinLevel), F(transientPrerollMs),
        F(addEighth), F(addSixteenth), F(addTriplet), F(addLate), F(lateBeats), F(addFraction), F(addRampDistance), F(addMinGapBeats), F(addThirtySecond), F(addScale16), F(addScale32), F(addScaleOff), F(addRankFocus), F(addFocusLoosen), F(swingMaxBeats), F(addOffCap),
        F(removeFractionMax), F(keepOffbeat), F(keepQuiet), F(keepBright), F(removeRandomMin), F(removeRandomMax),
#undef F
    };
}

// Audible chops: slice ends where the output drops by 12 dB or more within a few ms while it was
// still within 36 dB of the loudest moment.
struct CutCount
{
    int cuts = 0;
    int ends = 0;
    int pops = 0;
    int starts = 0;
};

CutCount countCuts(const Arrangement& arr, const std::vector<float>& x, const std::vector<float>& src, size_t loopFrames, double sampleRate)
{
    const long n = long(loopFrames);
    const double framesPerBeat = double(loopFrames) / arr.shape.totalBeats();
    const long ms = long(sampleRate / 1000.0);
    auto rms = [&](long from, long to) {
        double e = 0;
        for (long i = from; i < to; ++i)
        {
            const float v = x[size_t(((i % n) + n) % n)];
            e += double(v) * v;
        }
        return std::sqrt(e / double(std::max(1L, to - from)));
    };
    double loudest = 1e-9;
    for (long i = 0; i < n; i += 5 * ms)
        loudest = std::max(loudest, rms(i, i + 10 * ms));
    CutCount out;
    const auto& segs = arr.segments;
    // Pops: starts where the splice adds high-frequency energy the source doesn't have there.
    auto hf = [&](const std::vector<float>& y, long from, long to) {
        double e = 0;
        for (long i = from; i < to; ++i)
        {
            const double d = double(y[size_t(((i % n) + n) % n)]) - y[size_t((((i - 1) % n) + n) % n)];
            e += d * d;
        }
        return std::sqrt(e / double(to - from));
    };
    double loudestHf = 1e-9;
    for (long i = 0; i < n; i += 5 * ms)
        loudestHf = std::max(loudestHf, hf(src, i, i + 5 * ms));
    for (size_t i = 0; i < segs.size(); ++i)
    {
        const Segment& a = segs[(i + segs.size() - 1) % segs.size()];
        const Segment& b = segs[i];
        if (b.silent || (!a.silent && std::abs(a.srcOffset - b.srcOffset) < 1e-9))
            continue;
        const long e = std::lround(b.start * framesPerBeat), o = std::lround(b.srcOffset * framesPerBeat);
        const double got = hf(x, e - 2 * ms, e + 3 * ms);
        double had = b.gain * hf(src, e + o - 2 * ms, e + o + 3 * ms);
        if (!a.silent)
            had += a.gain * hf(src, e + std::lround(a.srcOffset * framesPerBeat) - 2 * ms, e + std::lround(a.srcOffset * framesPerBeat) + 3 * ms);
        ++out.starts;
        if (got > 2.0 * had && got > loudestHf * 0.0158)
            ++out.pops;
    }
    for (size_t i = 0; i < segs.size(); ++i)
    {
        const Segment& a = segs[i];
        const Segment& b = segs[(i + 1) % segs.size()];
        if (a.silent || (!b.silent && std::abs(a.srcOffset - b.srcOffset) < 1e-9 && a.gain == b.gain))
            continue;
        ++out.ends;
        const long e = std::lround(a.end * framesPerBeat);
        const double before = rms(e - 6 * ms, e - 2 * ms), after = rms(e + 3 * ms, e + 13 * ms);
        if (before > loudest * 0.0158 && after < before * 0.251)
            ++out.cuts;
    }
    return out;
}

} // namespace

int main(int argc, char** argv)
{
    std::string outDir = "renders";
    std::vector<double> seeds = { 1, 2, 3, 4 };
    std::vector<double> mashes = { 0, 0.2, 0.4, 0.6, 0.8, 1.0 };
    std::vector<double> grids = { 8 };
    int barsArg = 0, repeats = 2;
    double bpmArg = 0, fadeMs = 3;
    bool sweep = false, printMap = false, printOnsets = false;
    std::string mode = "sections", sweepAxis = "mash";
    std::vector<double> phases = { 0 }, lengths = { 1 }, spreads = { 0 }, densities = { 0.5 }, smooths = { 0 }, repeatAmts = { 0 }, rooms = { 0 };
    double autoGain = 0.4;
    double snap = 0.5;
    double seek = 0.0;
    bool cuts = false;
    Tuning tuning;
    auto fields = tuningFields(tuning);
    std::vector<std::string> inputs;

    for (int i = 1; i < argc; ++i)
    {
        const std::string a = argv[i];
        auto next = [&]() -> std::string {
            if (i + 1 >= argc)
            {
                std::fprintf(stderr, "missing value for %s\n", a.c_str());
                std::exit(2);
            }
            return argv[++i];
        };
        if (a == "-h" || a == "--help") { usage(); return 0; }
        else if (a == "-o" || a == "--out") outDir = next();
        else if (a == "--seeds") seeds = parseList(next());
        else if (a == "--mash") mashes = parseList(next());
        else if (a == "--grid") grids = parseList(next());
        else if (a == "--bars") barsArg = std::stoi(next());
        else if (a == "--bpm") bpmArg = std::stod(next());
        else if (a == "--repeats") repeats = std::max(1, std::stoi(next()));
        else if (a == "--fade") fadeMs = std::stod(next());
        else if (a == "--sweep") sweep = true;
        else if (a == "--map") printMap = true;
        else if (a == "--mode") mode = next();
        else if (a == "--phase") phases = parseList(next());
        else if (a == "--length") lengths = parseList(next());
        else if (a == "--spread") spreads = parseList(next());
        else if (a == "--density") densities = parseList(next());
        else if (a == "--autogain") autoGain = std::stod(next());
        else if (a == "--snap") snap = std::stod(next());
        else if (a == "--seek") seek = std::stod(next());
        else if (a == "--smooth") smooths = parseList(next());
        else if (a == "--repeat") repeatAmts = parseList(next());
        else if (a == "--room") rooms = parseList(next());
        else if (a == "--cuts") cuts = true;
        else if (a == "--sweep-axis") sweepAxis = next();
        else if (a == "--onsets") printOnsets = true;
        else if (a == "--set")
        {
            const std::string kv = next();
            const auto eq = kv.find('=');
            auto it = fields.find(kv.substr(0, eq));
            if (eq == std::string::npos || it == fields.end())
            {
                std::fprintf(stderr, "unknown tuning field in '%s' (try --list-tuning)\n", kv.c_str());
                return 2;
            }
            *it->second = std::stod(kv.substr(eq + 1));
        }
        else if (a == "--list-tuning")
        {
            for (auto& [name, ptr] : fields)
                std::printf("%-22s %g\n", name.c_str(), *ptr);
            return 0;
        }
        else if (a == "--make-test-loop")
        {
            const std::string path = next();
            Loop l = makeTestLoop(120.0, 44100.0);
            std::string err;
            if (!writeWav(path, l.channels, l.sampleRate, 24, err))
            {
                std::fprintf(stderr, "%s\n", err.c_str());
                return 1;
            }
            std::printf("wrote %s (4 bars, 120 BPM)\n", path.c_str());
            return 0;
        }
        else if (!a.empty() && a[0] == '-')
        {
            std::fprintf(stderr, "unknown option %s\n", a.c_str());
            usage();
            return 2;
        }
        else
            inputs.push_back(a);
    }

    std::vector<fs::path> files;
    for (const auto& in : inputs)
    {
        if (fs::is_directory(in))
        {
            for (const auto& e : fs::directory_iterator(in))
            {
                auto ext = e.path().extension().string();
                for (auto& ch : ext) ch = char(std::tolower(ch));
                if (e.is_regular_file() && ext == ".wav")
                    files.push_back(e.path());
            }
        }
        else
            files.push_back(in);
    }
    std::sort(files.begin(), files.end());
    if (files.empty())
    {
        usage();
        return 2;
    }

    fs::create_directories(outDir);
    std::ofstream manifest(fs::path(outDir) / "manifest.csv");
    manifest << "file,loop,seed,grid,mash,changed_slots,segments\n";
    int written = 0;

    if (mode != "sections" && mode != "hits")
    {
        std::fprintf(stderr, "--mode must be sections or hits\n");
        return 2;
    }
    if (sweepAxis != "mash" && sweepAxis != "phase" && sweepAxis != "length" && sweepAxis != "spread" && sweepAxis != "density" && sweepAxis != "smooth"
        && sweepAxis != "repeat" && sweepAxis != "room")
    {
        std::fprintf(stderr, "--sweep-axis must be mash, phase, length, spread, density, smooth, repeat or room\n");
        return 2;
    }
    const bool hits = mode == "hits";
    if (hits)
        grids = { grids.front() }; // the grid doesn't apply to hits mode

    // Every combination, with the sweep axis innermost so a sweep's sections are consecutive.
    struct Combo
    {
        double grid, seed, mash, phase, length, spread, density, smooth, repeat, room;
    };
    std::vector<Combo> combos;
    {
        std::vector<double> axisValues = sweepAxis == "phase" ? phases : sweepAxis == "length" ? lengths
                                       : sweepAxis == "spread"                      ? spreads
                                       : sweepAxis == "density"                     ? densities
                                       : sweepAxis == "smooth"                      ? smooths
                                       : sweepAxis == "repeat"                      ? repeatAmts
                                       : sweepAxis == "room"                        ? rooms
                                                                                    : mashes;
        auto others = [&](const std::string& name) -> const std::vector<double>& {
            static const std::vector<double> one = { 0 };
            if (name == sweepAxis)
                return one; // placeholder, filled from axisValues
            if (name == "mash") return mashes;
            if (name == "phase") return phases;
            if (name == "length") return lengths;
            if (name == "density") return densities;
            if (name == "smooth") return smooths;
            if (name == "repeat") return repeatAmts;
            if (name == "room") return rooms;
            return spreads;
        };
        for (double g : grids)
            for (double sd : seeds)
                for (double m : others("mash"))
                    for (double ph : others("phase"))
                        for (double len : others("length"))
                            for (double sp : others("spread"))
                                for (double dn : others("density"))
                                  for (double sm : others("smooth"))
                                   for (double rp : others("repeat"))
                                     for (double rm : others("room"))
                                    for (double v : axisValues)
                                    {
                                        Combo c { g, sd, m, ph, len, sp, dn, sm, rp, rm };
                                        if (sweepAxis == "mash") c.mash = v;
                                        else if (sweepAxis == "phase") c.phase = v;
                                        else if (sweepAxis == "length") c.length = v;
                                        else if (sweepAxis == "density") c.density = v;
                                        else if (sweepAxis == "smooth") c.smooth = v;
                                        else if (sweepAxis == "repeat") c.repeat = v;
                                        else if (sweepAxis == "room") c.room = v;
                                        else c.spread = v;
                                        combos.push_back(c);
                                    }
    }
    auto tag = [](const char* prefix, double v) {
        char buf[24];
        std::snprintf(buf, sizeof buf, "%s%03d", prefix, int(std::lround(v * 100)));
        return std::string(buf);
    };
    // File name for a combo; the sweep axis is left out when sweeping.
    auto nameFor = [&](const Combo& c, bool forSweep) {
        std::string n = "s" + std::to_string(uint64_t(c.seed));
        if (hits)
        {
            n += "_hits";
            if (!(forSweep && sweepAxis == "phase")) n += "_" + tag("p", c.phase);
            if (!(forSweep && sweepAxis == "length")) n += "_" + tag("l", c.length);
            if (!(forSweep && sweepAxis == "spread")) n += "_" + tag("sp", c.spread);
            if (!(forSweep && sweepAxis == "density")) n += "_" + tag("d", c.density);
            n += "_" + tag("sn", snap);
            if (seek > 0) n += "_" + tag("sk", seek);
        }
        else
            n += "_g" + std::to_string(int(c.grid));
        if (!(forSweep && sweepAxis == "smooth") && c.smooth > 0) n += "_" + tag("sm", c.smooth);
        if (!(forSweep && sweepAxis == "repeat") && c.repeat > 0) n += "_" + tag("rp", c.repeat);
        if (!(forSweep && sweepAxis == "room") && c.room > 0) n += "_" + tag("rm", c.room);
        if (!(forSweep && sweepAxis == "mash")) n += "_" + tag("m", c.mash);
        if (forSweep) n += "_sweep-" + sweepAxis;
        return n;
    };

    for (const auto& file : files)
    {
        Loop loop;
        std::string err;
        if (!readWav(file.string(), loop, err))
        {
            std::fprintf(stderr, "skip: %s\n", err.c_str());
            continue;
        }
        LoopShape shape;
        double bpm = bpmArg;
        if (barsArg > 0)
            shape.bars = barsArg;
        else if (bpmArg > 0)
            shape.bars = guessBars(loop.seconds(), bpmArg, shape.beatsPerBar);
        else
            shape.bars = guessBarsNoTempo(loop.seconds(), shape.beatsPerBar, &bpm);
        bpm = shape.totalBeats() * 60.0 / loop.seconds(); // the tempo the file actually plays at
        std::printf("%s: %.2fs, %d bars, %.2f BPM, %d ch, %.0f Hz\n", file.filename().string().c_str(), loop.seconds(),
                    shape.bars, bpm, loop.numChannels(), loop.sampleRate);

        const Analysis analysis = analyse(loop);
        const double framesPerBeat = double(loop.numFrames()) / shape.totalBeats();
        if (hits || printOnsets)
            std::printf("  %zu hits\n", analysis.hits.size());
        if (printOnsets)
        {
            char lab[32];
            for (size_t h = 0; h < analysis.hits.size(); ++h)
            {
                const Hit& hit = analysis.hits[h];
                const double ms = 1000.0 / loop.sampleRate;
                std::printf("  %3zu  %-10s onset %8.1f ms  gap %6.1f ms  decay +%5.1f  quiet +%6.1f  peak %5.3f  rms %5.3f  bright %4.2f  rank %4.2f\n",
                            h, positionLabel(hit.onset / framesPerBeat, shape, lab, 32), hit.onset * ms, hit.gap() * ms,
                            (hit.decay - hit.onset) * ms, (hit.quiet - hit.onset) * ms, hit.peak, hit.loudness, hit.centroid,
                            hit.loudnessRank);
            }
        }

        const std::string stem = file.stem().string();
        const fs::path dir = fs::path(outDir) / stem;
        fs::create_directories(dir);
        const size_t loopFrames = loop.numFrames();
        const double beatsPerFrame = shape.totalBeats() / double(loopFrames);
        const int outCh = std::max(2, loop.numChannels());
        RenderSettings rs;
        rs.fadeMs = fadeMs;

        std::vector<std::vector<float>> sweepBuf(static_cast<size_t>(outCh));
        for (size_t ci = 0; ci < combos.size(); ++ci)
        {
            const Combo& c = combos[ci];
            Params p;
            p.seed = uint64_t(c.seed);
            p.mash = c.mash;
            p.stepsPerBeat = std::max(1, int(std::lround(c.grid / 4.0)));
            p.mode = hits ? SliceMode::Hits : SliceMode::Sections;
            p.phase = c.phase;
            p.length = c.length;
            p.spread = c.spread;
            p.density = c.density;
            p.autoGain = autoGain;
            p.snap = snap;
            p.seek = seek;
            p.smooth = c.smooth;
            p.repeat = c.repeat;
            p.room = c.room;
            Arrangement arr = buildArrangement(p, shape, tuning, &analysis);
            addRoom(loop, arr, rs);
            if (printMap)
                std::printf("%s", describe(arr).c_str());

            const size_t frames = loopFrames * size_t(repeats);
            std::vector<std::vector<float>> buf(static_cast<size_t>(outCh), std::vector<float>(frames));
            std::vector<float*> ptrs;
            for (auto& ch : buf)
                ptrs.push_back(ch.data());
            render(loop, arr, 0.0, beatsPerFrame, bpm, ptrs.data(), outCh, int(frames), rs);

            if (cuts)
            {
                const CutCount cc = countCuts(arr, buf[0], loop.channels[0], loopFrames, loop.sampleRate);
                std::printf("cuts %d of %d ends  pops %d of %d starts  %s\n", cc.cuts, cc.ends, cc.pops, cc.starts, nameFor(c, false).c_str());
                continue;
            }

            int changed = 0;
            for (const auto& d : arr.slots)
                changed += (d.kind != MoveKind::None || d.chunkShift != 0) ? 1 : 0;

            const std::string name = nameFor(c, false);
            if (sweep)
            {
                const size_t gap = size_t(0.5 * loop.sampleRate);
                for (int ch = 0; ch < outCh; ++ch)
                {
                    sweepBuf[size_t(ch)].insert(sweepBuf[size_t(ch)].end(), buf[size_t(ch)].begin(), buf[size_t(ch)].end());
                    sweepBuf[size_t(ch)].insert(sweepBuf[size_t(ch)].end(), gap, 0.0f);
                }
                const bool lastOfGroup = ci + 1 == combos.size() || nameFor(combos[ci + 1], true) != nameFor(c, true);
                if (lastOfGroup)
                {
                    const fs::path out = dir / (nameFor(c, true) + ".wav");
                    if (!writeWav(out.string(), sweepBuf, loop.sampleRate, 24, err))
                        std::fprintf(stderr, "%s\n", err.c_str());
                    else
                        ++written;
                    for (auto& ch : sweepBuf)
                        ch.clear();
                }
            }
            else
            {
                const fs::path out = dir / (name + ".wav");
                if (!writeWav(out.string(), buf, loop.sampleRate, 24, err))
                    std::fprintf(stderr, "%s\n", err.c_str());
                else
                    ++written;
            }
            manifest << (sweep ? "" : (stem + "/" + name + ".wav")) << ',' << stem << ',' << p.seed << ',' << int(c.grid) << ','
                     << c.mash << ',' << changed << ',' << arr.segments.size() << '\n';
        }
    }
    std::printf("wrote %d files to %s\n", written, outDir.c_str());
    return 0;
}
