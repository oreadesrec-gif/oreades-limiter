#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <vector>

namespace limiter
{
/** The K weighting of ITU-R BS.1770: a high shelf, then a high-pass. */
struct KWeighting
{
    struct Channel { double s1 = 0, s2 = 0, h1 = 0, h2 = 0; };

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
    }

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

    static void settle (Channel& c) noexcept   // keeps a silent filter out of denormal numbers
    {
        for (double* v : { &c.s1, &c.s2, &c.h1, &c.h2 }) if (std::abs (*v) < 1.0e-20) *v = 0.0;
    }

private:
    struct Coeff { double b0, b1, b2, a1, a2; };
    Coeff shelf {}, highpass {};
};

/** Loudness range, EBU Tech 3342: how far apart the quiet and the loud passages
    of a programme are. Short-term loudness values (three seconds each) under
    -70 LUFS are left out, then those more than 20 LU under the mean of the
    rest; the range is the distance from the 10th to the 95th percentile. */
struct LoudnessRange
{
    double range = 0.0, low = -100.0, high = -100.0;   // LU, LUFS, LUFS

    static double toLufs (double power) noexcept { return power > 1.0e-10 ? -0.691 + 10.0 * std::log10 (power) : -100.0; }

    /** From the mean-square power of every short-term window. */
    static LoudnessRange of (std::vector<double> powers)
    {
        powers.erase (std::remove_if (powers.begin(), powers.end(), [] (double p) { return toLufs (p) < -70.0; }), powers.end());
        if (powers.empty()) return {};
        double mean = 0.0;
        for (double p : powers) mean += p;
        mean /= (double) powers.size();
        powers.erase (std::remove_if (powers.begin(), powers.end(), [mean] (double p) { return p < mean * 0.01; }), powers.end());
        if (powers.size() < 2) return {};
        std::sort (powers.begin(), powers.end());
        const auto at = [&] (double part) { return toLufs (powers[(size_t) ((double) (powers.size() - 1) * part + 0.5)]); };
        return { at (0.95) - at (0.10), at (0.10), at (0.95) };
    }
};

/** ITU-R BS.1770 / EBU R128 loudness of a stereo signal: momentary, short-term
    and gated integrated, and its loudness range. */
class Loudness
{
public:
    static constexpr float kSilence = -100.0f;

    void prepare (double rate)
    {
        weighting.prepare (rate);
        hop = std::max (1, (int) std::lround (rate * 0.1));
        reset();
    }

    void reset() noexcept
    {
        for (auto& c : state) c = {};
        steps.fill (0.0);
        counts.fill (0);
        ranges.fill (0);
        filled = stepPos = inHop = 0;
        sum = 0.0;
        momentary = shortTerm = integrated = range = kSilence;
    }

    void process (const float* l, const float* r, int n) noexcept
    {
        if (resetWanted.exchange (false)) reset();
        for (int i = 0; i < n; ++i)
        {
            const double a = weighting.run (state[0], l[i]), b = weighting.run (state[1], r[i]);
            sum += a * a + b * b;
            if (++inHop == hop) endHop();
        }
    }

    void requestReset() noexcept { resetWanted = true; }

    std::atomic<float> momentary { kSilence }, shortTerm { kSilence }, integrated { kSilence };
    std::atomic<float> range { kSilence };   // in LU; kSilence until there is one

private:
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
        for (auto& c : state) KWeighting::settle (c);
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
        if (filled >= 30)
        {
            const float s = toLufs (mean (30));
            shortTerm = s;
            if (s >= -70.0f)
            {
                ++ranges[(size_t) std::clamp ((int) ((s + 70.0f) * 20.0f), 0, kBins - 1)];
                spread();
            }
        }
    }

    /** The loudness range so far, from the short-term values sorted into bins of 0.05 LU. */
    void spread() noexcept
    {
        double p = 0.0; long long n = 0;
        for (int i = 0; i < kBins; ++i) if (ranges[(size_t) i]) { p += (double) ranges[(size_t) i] * binPower (i); n += ranges[(size_t) i]; }
        if (! n) return;
        const int from = std::max (0, (int) ((toLufs (p / (double) n) - 20.0f + 70.0f) * 20.0f));
        n = 0;
        for (int i = from; i < kBins; ++i) n += ranges[(size_t) i];
        if (n < 2) return;
        const long long lowAt = (long long) ((double) (n - 1) * 0.10 + 0.5), highAt = (long long) ((double) (n - 1) * 0.95 + 0.5);
        int low = from, high = from; long long seen = 0;
        for (int i = from; i < kBins; ++i)
        {
            if (seen <= lowAt && lowAt < seen + ranges[(size_t) i]) low = i;
            if (seen <= highAt && highAt < seen + ranges[(size_t) i]) high = i;
            seen += ranges[(size_t) i];
        }
        range = (float) (high - low) * 0.05f;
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
    KWeighting weighting;
    std::array<KWeighting::Channel, 2> state;
    std::array<double, 30> steps {};
    std::array<long long, kBins> counts {}, ranges {};   // momentary values for the integrated loudness; short-term values for the range
    int hop = 4800, filled = 0, stepPos = 0, inHop = 0;
    double sum = 0.0;
    std::atomic<bool> resetWanted { false };
};

/** How loud the master is next to the signal it was made from, over the last
    seconds and as the ear weighs it: what a comparison at equal loudness has to
    make up for. The two are read together, so the figure follows what the
    limiter does and not the music. */
class LoudnessMatch
{
public:
    void prepare (double rate)
    {
        weighting.prepare (rate);
        step = 1.0 - std::exp (-1.0 / (3.0 * rate));
        hop = std::max (1, (int) std::lround (rate * 0.1));
        reset();
    }

    void reset() noexcept
    {
        for (auto& c : state) c = {};
        before = after = 0.0;
        inHop = 0;
        ratio = 1.0f;
    }

    /** `before`: what enters the limiter. `after`: the master. Same instants. */
    void process (const float* beforeL, const float* beforeR, const float* afterL, const float* afterR, int n) noexcept
    {
        for (int i = 0; i < n; ++i)
        {
            const double a = weighting.run (state[0], beforeL[i]), b = weighting.run (state[1], beforeR[i]);
            const double c = weighting.run (state[2], afterL[i]),  d = weighting.run (state[3], afterR[i]);
            before += (a * a + b * b - before) * step;
            after  += (c * c + d * d - after) * step;
            if (++inHop == hop)
            {
                inHop = 0;
                for (auto& s : state) KWeighting::settle (s);
                if (before > 1.0e-9) ratio = (float) std::sqrt (after / before);   // else silence: keep the last figure
            }
        }
    }

    /** Master over source, as an amplitude: under 1 when the limiter took loudness away. */
    std::atomic<float> ratio { 1.0f };

private:
    KWeighting weighting;
    std::array<KWeighting::Channel, 4> state;
    double before = 0.0, after = 0.0, step = 0.0;
    int hop = 4800, inHop = 0;
};
}
