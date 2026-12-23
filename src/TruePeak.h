#pragma once
#include <algorithm>
#include <cmath>

namespace limiter
{
/** Highest absolute value of the reconstructed waveform between two samples. */
class TruePeak
{
public:
    static constexpr int kTaps = 32, kHalf = kTaps / 2, kMaxPhases = 8;

    void prepare (double sampleRate)
    {
        phases = sampleRate < 50000.0 ? 8 : sampleRate < 100000.0 ? 4 : 2;
        const double pi = 3.14159265358979323846;
        for (int p = 0; p < kMaxPhases; ++p)
        {
            const double frac = p < phases ? (double) p / phases : 0.0;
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
    float between (const float* x) const noexcept
    {
        float acc[kMaxPhases] {};
        for (int t = 0; t < kTaps; ++t)
            for (int p = 0; p < kMaxPhases; ++p)
                acc[p] += x[t] * coeff[t][p];
        float peak = std::max (std::abs (x[kHalf - 1]), std::abs (x[kHalf]));
        for (int p = 0; p < kMaxPhases; ++p) peak = std::max (peak, std::abs (acc[p]));
        return peak;
    }

private:
    static double bessel (double x)
    {
        double sum = 1.0, term = 1.0;
        for (int k = 1; k < 40; ++k) { term *= (x / (2.0 * k)) * (x / (2.0 * k)); sum += term; }
        return sum;
    }

    int phases = 8;
    float coeff[kTaps][kMaxPhases] {};
};
}
