// A synthetic 4-bar drum loop for testing without reference audio. Deterministic.
// Bars differ a little (extra kicks, ghost snares, an open hat) so moves are audible.

#include "beat_rearranger/Hash.h"
#include "beat_rearranger/Loop.h"

#include <algorithm>
#include <cmath>

namespace beat_rearranger {

namespace {
constexpr double kPi = 3.14159265358979323846;

double noise(uint64_t i, uint64_t salt) { return toUnit(hashKeys(salt, { i })) * 2.0 - 1.0; }

void addKick(std::vector<float>& x, double sr, size_t at, double gain)
{
    const size_t len = size_t(0.45 * sr);
    double phase = 0;
    for (size_t i = 0; i < len && at + i < x.size(); ++i)
    {
        const double t = i / sr;
        const double f = 45.0 + 110.0 * std::exp(-t * 28.0);
        phase += 2 * kPi * f / sr;
        const double env = std::exp(-t * 7.0);
        const double click = std::exp(-t * 400.0) * 0.4;
        x[at + i] += float(gain * (std::sin(phase) * env + click * noise(i, 11)));
    }
}

void addSnare(std::vector<float>& x, double sr, size_t at, double gain, uint64_t salt)
{
    const size_t len = size_t(0.3 * sr);
    double lp = 0;
    for (size_t i = 0; i < len && at + i < x.size(); ++i)
    {
        const double t = i / sr;
        const double n = noise(i, salt);
        lp += 0.45 * (n - lp);
        const double body = std::sin(2 * kPi * 190.0 * t) * std::exp(-t * 30.0);
        x[at + i] += float(gain * (0.8 * (n - 0.5 * lp) * std::exp(-t * 16.0) + 0.6 * body));
    }
}

void addHat(std::vector<float>& x, double sr, size_t at, double gain, double decay, uint64_t salt)
{
    const size_t len = size_t(std::min(0.6, 6.0 / decay) * sr);
    double prev = 0;
    for (size_t i = 0; i < len && at + i < x.size(); ++i)
    {
        const double t = i / sr;
        const double n = noise(i, salt);
        const double hp = n - prev; // crude high-pass
        prev = n;
        x[at + i] += float(gain * 0.5 * hp * std::exp(-t * decay));
    }
}
} // namespace

Loop makeTestLoop(double bpm, double sampleRate)
{
    Loop loop;
    loop.sampleRate = sampleRate;
    const int bars = 4, beatsPerBar = 4;
    const double framesPerBeat = sampleRate * 60.0 / bpm;
    const size_t frames = size_t(std::lround(bars * beatsPerBar * framesPerBeat));
    std::vector<float> mono(frames, 0.0f);
    auto at = [&](double beat) { return size_t(std::lround(beat * framesPerBeat)); };

    for (int bar = 0; bar < bars; ++bar)
    {
        const double b0 = bar * beatsPerBar;
        // Kicks: 1, 3, plus the "a" of 3 in bars 2 and 4, and the "and" of 4 in bar 4.
        addKick(mono, sampleRate, at(b0 + 0), 0.9);
        addKick(mono, sampleRate, at(b0 + 2), 0.8);
        if (bar % 2 == 1)
            addKick(mono, sampleRate, at(b0 + 2.75), 0.6);
        if (bar == 3)
            addKick(mono, sampleRate, at(b0 + 3.5), 0.55);
        // Snares on 2 and 4, ghost notes in bars 1 and 3.
        addSnare(mono, sampleRate, at(b0 + 1), 0.7, 100 + uint64_t(bar) * 2);
        addSnare(mono, sampleRate, at(b0 + 3), 0.75, 101 + uint64_t(bar) * 2);
        if (bar % 2 == 0)
        {
            addSnare(mono, sampleRate, at(b0 + 1.75), 0.15, 200 + uint64_t(bar));
            addSnare(mono, sampleRate, at(b0 + 3.25), 0.12, 300 + uint64_t(bar));
        }
        // 16th hats with an accent pattern; an open hat on the "and" of 4 in bar 2.
        for (int s = 0; s < 16; ++s)
        {
            const double beat = b0 + s * 0.25;
            if (bar == 1 && s == 14)
            {
                addHat(mono, sampleRate, at(beat), 0.35, 9.0, 999);
                continue;
            }
            const double accent = (s % 4 == 2) ? 0.32 : (s % 2 == 0 ? 0.2 : 0.11);
            addHat(mono, sampleRate, at(beat), accent, 60.0, 500 + uint64_t(bar * 16 + s));
        }
    }
    // Quiet room bed, so tails and gaps aren't digital silence.
    for (size_t i = 0; i < frames; ++i)
        mono[i] += float(0.004 * noise(i, 77));

    float peak = 0.0f;
    for (float v : mono)
        peak = std::max(peak, std::abs(v));
    if (peak > 0)
        for (float& v : mono)
            v *= 0.7f / peak;

    loop.channels = { mono, mono };
    // Slight stereo difference on the hats via a tiny delay on the right.
    const size_t d = size_t(0.0007 * sampleRate);
    for (size_t i = frames; i-- > d;)
        loop.channels[1][i] = 0.85f * mono[i] + 0.15f * mono[i - d];
    return loop;
}

} // namespace beat_rearranger
