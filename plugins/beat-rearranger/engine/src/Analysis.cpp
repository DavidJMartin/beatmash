#include "beat_rearranger/Analysis.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <numeric>

namespace beat_rearranger {

namespace {

constexpr double kPi = 3.14159265358979323846;

// In-place iterative radix-2 FFT. n must be a power of two.
void fft(std::vector<std::complex<double>>& a)
{
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i)
    {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if (i < j)
            std::swap(a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1)
    {
        const double ang = -2.0 * kPi / double(len);
        const std::complex<double> wl(std::cos(ang), std::sin(ang));
        for (size_t i = 0; i < n; i += len)
        {
            std::complex<double> w(1.0);
            for (size_t k = 0; k < len / 2; ++k)
            {
                const auto u = a[i + k];
                const auto v = a[i + k + len / 2] * w;
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
                w *= wl;
            }
        }
    }
}

inline long wrapIndex(long i, long n)
{
    i %= n;
    return i < 0 ? i + n : i;
}

// Magnitude spectrum of a Hann-windowed frame centred on `centre` (cyclic).
void spectrum(const std::vector<float>& x, long centre, int size, const std::vector<double>& window,
              std::vector<std::complex<double>>& buf, std::vector<double>& mag)
{
    const long n = long(x.size());
    buf.assign(size_t(size), {});
    for (int i = 0; i < size; ++i)
        buf[size_t(i)] = x[size_t(wrapIndex(centre - size / 2 + i, n))] * window[size_t(i)];
    fft(buf);
    mag.resize(size_t(size / 2 + 1));
    for (int k = 0; k <= size / 2; ++k)
        mag[size_t(k)] = std::abs(buf[size_t(k)]);
}

} // namespace

// Mean of a per-frame quantity over [start, start + length) on the cyclic signal, from its prefix sums.
static double cyclicMean(const std::vector<double>& prefix, size_t numFrames, double start, double length)
{
    if (numFrames == 0 || length <= 0 || prefix.size() != numFrames + 1)
        return 0.0;
    const double n = double(numFrames);
    const double total = prefix.back();
    auto cumulative = [&](double pos) {
        // Cumulative sum from frame 0 to pos on the unrolled (cyclic) signal.
        const double loops = std::floor(pos / n);
        const double r = pos - loops * n;
        const size_t i = std::min(size_t(r), numFrames);
        return loops * total + prefix[i];
    };
    return std::max(0.0, (cumulative(start + length) - cumulative(start)) / length);
}

double Analysis::meanSquare(double start, double length) const
{
    return cyclicMean(energyPrefix, numFrames, start, length);
}

double Analysis::hfMean(double start, double length) const
{
    return cyclicMean(hfPrefix, numFrames, start, length);
}

float Analysis::peakIn(double start, double length) const
{
    if (numFrames == 0 || length <= 0)
        return 0.0f;
    const long n = long(numFrames);
    long i = long(std::floor(start)) % n;
    if (i < 0)
        i += n;
    float m = 0.0f;
    for (long k = 0; k < long(std::ceil(length)); ++k)
        m = std::max(m, absPeak[size_t((i + k) % n)]);
    return m;
}

Analysis analyse(const Loop& loop, const AnalysisSettings& s)
{
    Analysis a;
    a.sampleRate = loop.sampleRate;
    a.numFrames = loop.numFrames();
    a.hop = s.hop;
    if (a.numFrames < size_t(s.fftSize) || loop.numChannels() == 0)
        return a;

    const long n = long(a.numFrames);
    const double sr = loop.sampleRate;

    // Mono mix and energy prefix sums.
    std::vector<float> x(a.numFrames, 0.0f);
    for (const auto& ch : loop.channels)
        for (size_t i = 0; i < a.numFrames; ++i)
            x[i] += ch[i] / float(loop.numChannels());
    a.absPeak.assign(a.numFrames, 0.0f);
    for (const auto& ch : loop.channels)
        for (size_t i = 0; i < a.numFrames; ++i)
            a.absPeak[i] = std::max(a.absPeak[i], std::abs(ch[i]));
    a.loopPeak = *std::max_element(a.absPeak.begin(), a.absPeak.end());
    a.energyPrefix.assign(a.numFrames + 1, 0.0);
    for (size_t i = 0; i < a.numFrames; ++i)
        a.energyPrefix[i + 1] = a.energyPrefix[i] + double(x[i]) * double(x[i]);

    // Spectral flux on log-compressed magnitudes, cyclic so a hit at frame 0 is found.
    std::vector<double> window(size_t(s.fftSize));
    for (int i = 0; i < s.fftSize; ++i)
        window[size_t(i)] = 0.5 - 0.5 * std::cos(2.0 * kPi * i / s.fftSize);
    const long frames = (n + s.hop - 1) / s.hop;
    std::vector<std::complex<double>> buf;
    std::vector<double> mag, prev;
    spectrum(x, -long(s.hop), s.fftSize, window, buf, prev);
    for (double& m : prev)
        m = std::log1p(100.0 * m);
    a.flux.assign(size_t(frames), 0.0f);
    for (long t = 0; t < frames; ++t)
    {
        spectrum(x, t * s.hop, s.fftSize, window, buf, mag);
        double f = 0;
        for (size_t k = 0; k < mag.size(); ++k)
        {
            const double l = std::log1p(100.0 * mag[k]);
            f += std::max(0.0, l - prev[k]);
            prev[k] = l;
        }
        a.flux[size_t(t)] = float(f);
    }

    // Adaptive threshold + local-maximum peak picking (cyclic).
    const float maxFlux = *std::max_element(a.flux.begin(), a.flux.end());
    const long m = std::max(1L, long(std::lround(s.thresholdWindowMs / 1000.0 * sr / s.hop)));
    std::vector<long> peaks;
    for (long t = 0; t < frames; ++t)
    {
        double mean = 0;
        for (long k = -m; k <= m; ++k)
            mean += a.flux[size_t(wrapIndex(t + k, frames))];
        mean /= double(2 * m + 1);
        const double thr = s.thresholdScale * mean + s.thresholdFloor * maxFlux;
        const float f = a.flux[size_t(t)];
        if (f <= thr)
            continue;
        bool isMax = true;
        for (long k = -3; k <= 3 && isMax; ++k)
            if (k != 0 && a.flux[size_t(wrapIndex(t + k, frames))] > f)
                isMax = false;
        if (isMax)
            peaks.push_back(t);
    }

    // Short-term (0.5 ms) envelope of the first difference of the signal, for pinning attacks to
    // the sample. Differencing keeps the broadband attack and drops low end, so a kick's
    // ringing sine doesn't put ripples in the envelope that look like attacks.
    std::vector<double> hfPrefix(a.numFrames + 1, 0.0);
    for (size_t i = 0; i < a.numFrames; ++i)
    {
        const double d = double(x[i]) - double(x[(i + a.numFrames - 1) % a.numFrames]);
        hfPrefix[i + 1] = hfPrefix[i] + d * d;
    }
    const long envLen = std::max(1L, long(sr * 0.0005));
    auto env = [&](long i) {
        const long s0 = wrapIndex(i - envLen / 2, n);
        const long s1 = s0 + envLen;
        double e = s1 <= n ? hfPrefix[size_t(s1)] - hfPrefix[size_t(s0)]
                           : (hfPrefix[size_t(n)] - hfPrefix[size_t(s0)]) + hfPrefix[size_t(s1 - n)];
        return e / double(envLen);
    };

    a.hfPrefix = hfPrefix;

    std::vector<double> onsets;
    for (long t : peaks)
    {
        const long centre = t * s.hop;
        // Loudest point near the flux peak.
        // the envelope falls below 10% of the way from the local floor to the peak.
        long peakPos = centre;
        double peakVal = -1;
        for (long i = centre - s.fftSize / 4; i <= centre + s.fftSize / 2; i += 4)
        {
            const double e = env(wrapIndex(i, n));
            if (e > peakVal)
            {
                peakVal = e;
                peakPos = i;
            }
        }
        // Quietest point before the peak (just ahead of the attack, even when the previous
        // hit's tail is still ringing), then forward to where the rise passes 10%.
        long minPos = peakPos;
        double floor = peakVal;
        for (long i = peakPos - s.fftSize / 2; i < peakPos; i += 2)
        {
            const double e = env(wrapIndex(i, n));
            if (e < floor)
            {
                floor = e;
                minPos = i;
            }
        }
        const double level = floor + 0.1 * (peakVal - floor);
        long start = minPos;
        while (start < peakPos && env(wrapIndex(start, n)) <= level)
            ++start;
        double onset = double(start) - s.preRollMs / 1000.0 * sr;
        onset = std::fmod(onset, double(n));
        if (onset < 0)
            onset += double(n);
        onsets.push_back(onset);
    }

    // Sort and merge onsets closer than minGap (cyclically).
    std::sort(onsets.begin(), onsets.end());
    const double minGap = s.minGapMs / 1000.0 * sr;
    std::vector<double> merged;
    for (double o : onsets)
        if (merged.empty() || o - merged.back() >= minGap)
            merged.push_back(o);
    if (merged.size() > 1 && merged.front() + double(n) - merged.back() < minGap)
        merged.pop_back();
    if (merged.empty())
        merged.push_back(0.0); // no hits found: treat the whole loop as one

    // Per-hit features.
    std::vector<double> mag2;
    for (size_t h = 0; h < merged.size(); ++h)
    {
        Hit hit;
        hit.onset = merged[h];
        hit.end = (h + 1 < merged.size()) ? merged[h + 1] : merged[0] + double(n);
        const double gap = hit.gap();

        const double attackSpan = std::min(0.03 * sr, gap);
        double best = -1;
        for (double p = hit.onset; p < hit.onset + attackSpan; p += 4)
        {
            const double e = env(wrapIndex(long(p), n));
            if (e > best)
            {
                best = e;
                hit.peakPos = p;
            }
        }
        hit.peak = float(std::sqrt(std::max(0.0, best)));
        hit.loudness = float(std::sqrt(a.meanSquare(std::fmod(hit.onset, double(n)), std::min(0.05 * sr, gap))));

        const double decayLevel = best * std::pow(10.0, -s.decayDb / 10.0);
        hit.decay = std::min(hit.onset + 0.5 * gap, hit.end);
        for (double p = hit.peakPos; p < hit.onset + 0.5 * gap; p += 8)
        {
            if (env(wrapIndex(long(p), n)) < decayLevel)
            {
                hit.decay = p;
                break;
            }
        }

        const double w = std::clamp(0.2 * gap, s.quietWindowMinMs / 1000.0 * sr, s.quietWindowMaxMs / 1000.0 * sr);
        const double margin = 0.002 * sr;
        hit.quiet = hit.decay;
        double quietest = 1e300;
        for (double p = hit.decay; p + w <= hit.end - margin; p += 32)
        {
            const double e = a.meanSquare(std::fmod(p, double(n)), w);
            if (e < quietest)
            {
                quietest = e;
                hit.quiet = p;
            }
        }

        spectrum(x, long(hit.onset) + s.fftSize / 2, s.fftSize, window, buf, mag2);
        double num = 0, den = 0;
        for (size_t k = 1; k < mag2.size(); ++k)
        {
            num += double(k) * mag2[k];
            den += mag2[k];
        }
        hit.centroid = den > 0 ? float(num / den / double(mag2.size())) : 0.0f;
        a.hits.push_back(hit);
    }

    // Loudness ranks, 0 = quietest.
    std::vector<size_t> order(a.hits.size());
    std::iota(order.begin(), order.end(), size_t(0));
    std::stable_sort(order.begin(), order.end(), [&](size_t i, size_t j) { return a.hits[i].loudness < a.hits[j].loudness; });
    for (size_t r = 0; r < order.size(); ++r)
        a.hits[order[r]].loudnessRank = order.size() > 1 ? float(r) / float(order.size() - 1) : 1.0f;
    a.tails = std::make_shared<const TailBank>(buildTails(loop, a.hits));
    return a;
}

} // namespace beat_rearranger
