#include "beat_rearranger/Tails.h"

#include "beat_rearranger/Analysis.h"
#include "beat_rearranger/Hash.h"

#include <algorithm>
#include <cmath>

namespace beat_rearranger {

namespace {

// Linear prediction by Burg's method (always stable): x[n] is about -sum a[k] x[n-1-k].
// Leaves the prediction error in `err`.
std::vector<double> burg(const std::vector<double>& x, int order, std::vector<double>& err)
{
    const size_t n = x.size();
    std::vector<double> f = x, b = x, a;
    for (int m = 0; m < order; ++m)
    {
        const size_t first = size_t(m) + 1;
        double num = 0, den = 1e-18;
        for (size_t i = first; i < n; ++i)
        {
            num += f[i] * b[i - 1];
            den += f[i] * f[i] + b[i - 1] * b[i - 1];
        }
        const double k = -2.0 * num / den;
        std::vector<double> next(a.size() + 1);
        for (size_t i = 0; i < a.size(); ++i)
            next[i] = a[i] + k * a[a.size() - 1 - i];
        next.back() = k;
        a.swap(next);
        for (size_t i = n - 1; i >= first; --i)
        {
            const double fi = f[i];
            f[i] = fi + k * b[i - 1];
            b[i] = b[i - 1] + k * fi;
        }
    }
    err.swap(f);
    return a;
}

double rmsOf(const std::vector<double>& x, size_t from, size_t to)
{
    double e = 0;
    for (size_t i = from; i < to; ++i)
        e += x[i] * x[i];
    return std::sqrt(e / double(std::max<size_t>(1, to - from)));
}

} // namespace

std::vector<std::vector<float>> continueSound(const std::vector<std::vector<double>>& x, size_t length, double sampleRate,
                                              uint64_t key)
{
    std::vector<std::vector<float>> out(x.size(), std::vector<float>(length, 0.0f));
    if (x.empty() || x[0].size() < 64)
        return out;
    const size_t n = x[0].size();
    const int order = int(std::min<size_t>(96, n / 4));

    // Noise with a roughly normal distribution, one stream per channel.
    auto noise = [&](size_t ch, size_t i) {
        double v = 0;
        for (uint64_t j = 0; j < 3; ++j)
            v += toUnit(hashKeys(key, { uint64_t(ch), uint64_t(i), j })) * 2.0 - 1.0;
        return v; // three uniforms on [-1, 1): variance 1
    };

    std::vector<double> firstErr;
    for (size_t ch = 0; ch < x.size(); ++ch)
    {
        const auto& in = x[ch];
        if (ch > 0 && in == x[0])
        {
            out[ch] = out[0];
            continue;
        }
        std::vector<double> err;
        const std::vector<double> a = burg(in, order, err);
        const size_t endFrom = n - n / 4;
        const double sigma = rmsOf(err, endFrom, n);

        // Keep the noise as wide as the original: correlated between channels as much as it was.
        double rho = 0;
        if (ch == 0)
            firstErr = err;
        else
        {
            double xy = 0, xx = 1e-18, yy = 1e-18;
            for (size_t i = size_t(order); i < n; ++i)
            {
                xy += err[i] * firstErr[i];
                xx += firstErr[i] * firstErr[i];
                yy += err[i] * err[i];
            }
            rho = std::clamp(xy / std::sqrt(xx * yy), -1.0, 1.0);
        }

        // How fast it was dying away; a steady sound still fades, slowly.
        const double r1 = rmsOf(in, 0, n / 2), r2 = rmsOf(in, n / 2, n);
        const double drop = std::log((r1 + 1e-9) / (r2 + 1e-9));
        const double tau = std::clamp(drop > 1e-3 ? 0.5 * double(n) / sampleRate / drop : 1.0, 0.04, 0.18) * sampleRate;

        // What it must not rise above: the sound's level right at the end.
        const double endLevel = rmsOf(in, n - std::min(n, size_t(0.015 * sampleRate)), n) + 1e-6;
        std::vector<double> y(in.end() - order, in.end());
        y.reserve(size_t(order) + length);
        for (size_t i = 0; i < length; ++i)
        {
            const double e = ch == 0 ? noise(0, i) : rho * noise(0, i) + std::sqrt(1.0 - rho * rho) * noise(ch, i);
            double v = sigma * e;
            const double* past = y.data() + y.size() - 1;
            for (int k = 0; k < order; ++k)
                v -= a[size_t(k)] * past[-k];
            y.push_back(v);
            out[ch][i] = float(v * std::exp(-double(i) / tau));
        }

        // A tail dies away. When the model swells instead (the stretch it learned from was nearly
        // silent at the end, or changing), hold each 5 ms down to the end level, gliding between.
        const size_t block = std::max<size_t>(16, size_t(0.005 * sampleRate));
        std::vector<double> hold;
        for (size_t i = 0; i < length; i += block)
        {
            double e = 0;
            const size_t from = i >= block ? i - block : 0, to = std::min(length, i + 2 * block);
            for (size_t j = from; j < to; ++j)
                e += double(out[ch][j]) * out[ch][j];
            hold.push_back(std::min(1.0, 1.4 * endLevel / (std::sqrt(e / double(to - from)) + 1e-9)));
        }
        hold.push_back(hold.back());
        for (size_t i = 0; i < length; ++i)
        {
            const size_t b = i / block;
            const double f = double(i % block) / double(block);
            out[ch][i] *= float(hold[b] + (hold[b + 1] - hold[b]) * f);
        }
    }
    return out;
}

TailBank buildTails(const Loop& loop, const std::vector<Hit>& hits, double lengthMs)
{
    TailBank bank;
    const long n = long(loop.numFrames());
    const double ms = loop.sampleRate / 1000.0;
    // Never longer than half the loop, so a slice and its tail can't meet themselves.
    bank.length = size_t(std::min(lengthMs * ms, 0.5 * double(n)));
    if (hits.size() < 2)
        return bank;
    for (size_t h = 0; h < hits.size(); ++h)
    {
        const Hit& hit = hits[h];
        HitTail tail;
        tail.splice = std::max(std::floor(hit.end - 2.5 * ms), std::floor(hit.onset + 0.5 * hit.gap()));
        // Learn from the last 60 ms, but not from the attack unless there's little else.
        double from = std::max(hit.peakPos + 3.0 * ms, tail.splice - 60.0 * ms);
        if (tail.splice - from < 15.0 * ms)
            from = std::max(hit.onset, tail.splice - 15.0 * ms);
        std::vector<std::vector<double>> x;
        for (const auto& ch : loop.channels)
        {
            std::vector<double> part;
            for (long i = long(std::ceil(from)); i < long(tail.splice); ++i)
                part.push_back(double(ch[size_t(((i % n) + n) % n)]));
            x.push_back(std::move(part));
        }
        const auto cont = continueSound(x, bank.length, loop.sampleRate, uint64_t(h));
        for (size_t c = 0; c < cont.size(); ++c)
        {
            std::vector<float> buf;
            buf.reserve(bank.length + kTailContext);
            for (int k = kTailContext; k > 0; --k)
                buf.push_back(loop.channels[c][size_t((((long(tail.splice) - k) % n) + n) % n)]);
            buf.insert(buf.end(), cont[c].begin(), cont[c].end());
            tail.channels.push_back(std::move(buf));
        }
        bank.tails.push_back(std::move(tail));
    }
    return bank;
}

} // namespace beat_rearranger
