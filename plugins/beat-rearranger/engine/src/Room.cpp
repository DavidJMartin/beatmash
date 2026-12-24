#include "beat_rearranger/Room.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>

namespace beat_rearranger {

namespace {

constexpr double kTwoPi = 6.283185307179586;

// One-pole low cut.
struct LowCut
{
    double a, low = 0;
    LowCut(double hz, double sr) : a(1.0 - std::exp(-kTwoPi * hz / sr)) {}
    double operator()(double x)
    {
        low += a * (x - low);
        return x - low;
    }
};

struct Delay
{
    std::vector<double> buf;
    size_t at = 0;
    explicit Delay(double frames) : buf(std::max<size_t>(1, size_t(std::lround(frames))), 0.0) {}
    double read() const { return buf[at]; }
    void write(double v)
    {
        buf[at] = v;
        if (++at == buf.size())
            at = 0;
    }
};

struct Allpass
{
    Delay d;
    double g;
    Allpass(double frames, double gain) : d(frames), g(gain) {}
    double operator()(double x)
    {
        const double z = d.read();
        const double v = x + g * z;
        d.write(v);
        return z - g * v;
    }
};

} // namespace

void addRoom(const Loop& loop, Arrangement& arr, const RenderSettings& settings)
{
    arr.room.reset();
    const double amount = std::clamp(arr.params.room, 0.0, 1.0);
    const size_t n = loop.numFrames();
    if (amount <= 0 || n < 64)
        return;
    const double sr = loop.sampleRate, ms = sr / 1000.0;
    const double total = arr.shape.totalBeats();
    std::vector<float> dryL(n), dryR(n);
    float* ptrs[2] = { dryL.data(), dryR.data() };
    render(loop, arr, 0.0, total / double(n), total * 60.0 / loop.seconds(), ptrs, 2, int(n), settings);

    // A small feedback delay network. Turning Room up makes it louder and a little longer.
    const double rt60 = 0.25 + 0.35 * amount;
    const double level = 0.45 * std::pow(amount, 1.1);
    constexpr std::array<double, 8> times { 11.3, 13.7, 16.9, 19.1, 23.3, 27.1, 31.9, 37.3 }; // ms
    std::vector<Delay> lines;
    std::array<double, 8> gain {}, damp {};
    for (size_t i = 0; i < times.size(); ++i)
    {
        lines.emplace_back(times[i] * ms);
        gain[i] = std::pow(10.0, -3.0 * times[i] / 1000.0 / rt60);
    }
    const double dampA = std::exp(-kTwoPi * 5500.0 / sr); // highs die away faster
    // The low end stays dry, so kicks keep their weight.
    LowCut cutL(220.0, sr), cutR(220.0, sr);
    std::array<Allpass, 3> apL { Allpass(3.1 * ms, 0.6), Allpass(5.3 * ms, 0.6), Allpass(8.9 * ms, 0.5) };
    std::array<Allpass, 3> apR { Allpass(3.7 * ms, 0.6), Allpass(4.9 * ms, 0.6), Allpass(9.7 * ms, 0.5) };

    auto wet = std::make_shared<std::vector<std::vector<float>>>(2, std::vector<float>(n));
    // Start far enough back in the loop that the reverb is already full of its end.
    const size_t settle = size_t(1.5 * rt60 * sr);
    for (size_t i = 0; i < settle + n; ++i)
    {
        const size_t src = (i + n * (settle / n + 1) - settle) % n;
        double l = cutL(double(dryL[src])), r = cutR(double(dryR[src]));
        for (auto& ap : apL)
            l = ap(l);
        for (auto& ap : apR)
            r = ap(r);
        std::array<double, 8> y {};
        double sum = 0;
        for (size_t k = 0; k < 8; ++k)
        {
            damp[k] += (1.0 - dampA) * (lines[k].read() - damp[k]);
            y[k] = damp[k] * gain[k];
            sum += y[k];
        }
        for (size_t k = 0; k < 8; ++k)
            lines[k].write((k % 2 == 0 ? l : r) * ((k / 2) % 2 == 0 ? 0.5 : -0.5) + y[k] - 0.25 * sum);
        if (i >= settle)
        {
            // Wide, but with enough in common to hold up in mono.
            const double wl = 0.35 * l + y[0] - y[2] + y[4] - y[6], wr = 0.35 * r + y[1] - y[3] + y[5] - y[7];
            (*wet)[0][i - settle] = float(level * (wl + 0.3 * wr));
            (*wet)[1][i - settle] = float(level * (wr + 0.3 * wl));
        }
    }
    arr.room = std::move(wet);
}

} // namespace beat_rearranger
