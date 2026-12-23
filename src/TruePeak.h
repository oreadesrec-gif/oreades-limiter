#pragma once
#include <algorithm>
#include <cmath>

namespace limiter
{
/** Highest absolute value of the reconstructed waveform between two samples.
    A parabola through the highest oversampled point and its neighbours gives the
    crest itself: a reading that depends on where the points fall would make the
    gain flutter on a steady note. */
class TruePeak
{
public:
    static constexpr int kTaps = 32, kHalf = kTaps / 2, kLanes = 12;

    void prepare (double sampleRate)
    {
        phases = sampleRate < 50000.0 ? 8 : sampleRate < 100000.0 ? 4 : 2;
        const double pi = 3.14159265358979323846;
        for (int p = 0; p < kLanes; ++p)   // from one step before the interval to its end
        {
            const double frac = (double) (std::min (p, phases + 1) - 1) / phases;
            double sum = 0.0;
            double h[kTaps];
            for (int t = 0; t < kTaps; ++t)
            {
                const double x = (t - (kHalf - 1)) - frac;
                const double sinc = std::abs (x) < 1.0e-9 ? 1.0 : std::sin (pi * x) / (pi * x);
                const double u = x / kHalf;
                const double w = std::abs (u) >= 1.0 ? 0.0 : bessel (8.0 * std::sqrt (1.0 - u * u)) / bessel (8.0);
                h[t] = sinc * w;
                sum += h[t];
            }
            for (int t = 0; t < kTaps; ++t) coeff[t][p] = (float) (h[t] / sum);
        }
    }

    /** x points at the 32 samples around the interval; the interval is between x[kHalf - 1] and x[kHalf]. */
    float between (const float* x) const noexcept { return phases > 6 ? read<12> (x) : read<8> (x); }

private:
    template <int lanes>
    float read (const float* x) const noexcept
    {
        float acc[lanes] {};
        for (int t = 0; t < kTaps; ++t)
            for (int p = 0; p < lanes; ++p)
                acc[p] += x[t] * coeff[t][p];

        int top = 1;
        for (int p = 2; p <= phases; ++p) if (std::abs (acc[p]) > std::abs (acc[top])) top = p;
        const float sign = acc[top] < 0.0f ? -1.0f : 1.0f;
        const float a = sign * acc[top - 1], b = sign * acc[top], c = sign * acc[top + 1];
        const float bend = a - 2.0f * b + c;
        const float crest = b >= a && b >= c && bend < 0.0f ? b - (a - c) * (a - c) / (8.0f * bend) : b;
        return std::max ({ crest, std::abs (x[kHalf - 1]), std::abs (x[kHalf]) });
    }

    static double bessel (double x)
    {
        double sum = 1.0, term = 1.0;
        for (int k = 1; k < 40; ++k) { term *= (x / (2.0 * k)) * (x / (2.0 * k)); sum += term; }
        return sum;
    }

    int phases = 8;
    float coeff[kTaps][kLanes] {};
};
}
