#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <vector>

namespace limiter
{
/** ITU-R BS.1770 / EBU R128 loudness of a stereo signal: momentary, short-term
    and gated integrated. */
class Loudness
{
public:
    static constexpr float kSilence = -100.0f;

    void prepare (double rate)
    {
        const double pi = 3.14159265358979323846;
        {
            const double k = std::tan (pi * 1681.974450955533 / rate), q = 0.7071752369554196;
            const double vh = std::pow (10.0, 3.999843853973347 / 20.0), vb = std::pow (vh, 0.4996667741545416);
            const double a0 = 1.0 + k / q + k * k;
            shelf = { (vh + vb * k / q + k * k) / a0, 2.0 * (k * k - vh) / a0, (vh - vb * k / q + k * k) / a0,
                      2.0 * (k * k - 1.0) / a0, (1.0 - k / q + k * k) / a0 };
        }
        {
            const double k = std::tan (pi * 38.13547087602444 / rate), q = 0.5003270373238773;
            const double a0 = 1.0 + k / q + k * k;
            highpass = { 1.0, -2.0, 1.0, 2.0 * (k * k - 1.0) / a0, (1.0 - k / q + k * k) / a0 };
        }
        hop = std::max (1, (int) std::lround (rate * 0.1));
        reset();
    }

    void reset() noexcept
    {
        for (auto& c : state) c = {};
        steps.fill (0.0);
        counts.fill (0);
        filled = stepPos = inHop = 0;
        sum = 0.0;
        momentary = shortTerm = integrated = kSilence;
    }

    void process (const float* l, const float* r, int n) noexcept
    {
        if (resetWanted.exchange (false)) reset();
        for (int i = 0; i < n; ++i)
        {
            const double a = run (state[0], l[i]), b = run (state[1], r[i]);
            sum += a * a + b * b;
            if (++inHop == hop) endHop();
        }
    }

    void requestReset() noexcept { resetWanted = true; }

    std::atomic<float> momentary { kSilence }, shortTerm { kSilence }, integrated { kSilence };

private:
    struct Coeff { double b0, b1, b2, a1, a2; };
    struct Channel { double s1 = 0, s2 = 0, h1 = 0, h2 = 0; };

    double run (Channel& c, double x) const noexcept
    {
        const double y = shelf.b0 * x + c.s1;
        c.s1 = shelf.b1 * x - shelf.a1 * y + c.s2;
        c.s2 = shelf.b2 * x - shelf.a2 * y;
        const double z = highpass.b0 * y + c.h1;
        c.h1 = highpass.b1 * y - highpass.a1 * z + c.h2;
        c.h2 = highpass.b2 * y - highpass.a2 * z;
        return z;
    }

    static float toLufs (double power) noexcept { return power > 1.0e-10 ? (float) (-0.691 + 10.0 * std::log10 (power)) : kSilence; }

    double mean (int count) const noexcept
    {
        double s = 0.0;
        for (int i = 1; i <= count; ++i) s += steps[(size_t) ((stepPos - i + 30) % 30)];
        return s / count;
    }

    void endHop() noexcept
    {
        steps[(size_t) stepPos] = sum / hop;
        stepPos = (stepPos + 1) % 30;
        filled = std::min (30, filled + 1);
        sum = 0.0;
        inHop = 0;
        for (auto& c : state)
            for (double* v : { &c.s1, &c.s2, &c.h1, &c.h2 }) if (std::abs (*v) < 1.0e-20) *v = 0.0;
        if (filled >= 4)
        {
            const float m = toLufs (mean (4));
            momentary = m;
            if (m >= -70.0f)
            {
                ++counts[(size_t) std::clamp ((int) ((m + 70.0f) * 20.0f), 0, kBins - 1)];
                integrate();
            }
        }
        if (filled >= 30) shortTerm = toLufs (mean (30));
    }

    static double binPower (int i) noexcept { return std::pow (10.0, (-70.0 + (i + 0.5) * 0.05 + 0.691) / 10.0); }

    void integrate() noexcept
    {
        double p = 0.0; long long n = 0;
        for (int i = 0; i < kBins; ++i) if (counts[(size_t) i]) { p += (double) counts[(size_t) i] * binPower (i); n += counts[(size_t) i]; }
        if (! n) return;
        const int from = std::max (0, (int) ((toLufs (p / (double) n) - 10.0f + 70.0f) * 20.0f));
        p = 0.0; n = 0;
        for (int i = from; i < kBins; ++i) if (counts[(size_t) i]) { p += (double) counts[(size_t) i] * binPower (i); n += counts[(size_t) i]; }
        if (n) integrated = toLufs (p / (double) n);
    }

    static constexpr int kBins = 1600;   // 0.05 LU from -70 to +10
    Coeff shelf {}, highpass {};
    std::array<Channel, 2> state;
    std::array<double, 30> steps {};
    std::array<long long, kBins> counts {};
    int hop = 4800, filled = 0, stepPos = 0, inHop = 0;
    double sum = 0.0;
    std::atomic<bool> resetWanted { false };
};
}
