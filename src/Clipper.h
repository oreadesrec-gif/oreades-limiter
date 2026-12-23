#pragma once
#include "GainSmoother.h"
#include "Ring.h"
#include <atomic>
#include <cmath>

namespace limiter
{
/** Highest value over the last `length` samples. */
class SlidingMax
{
public:
    void prepare (int lengthSamples)
    {
        length = std::max (1, lengthSamples);
        value.assign ((size_t) length + 1, 0.0f);
        time.assign ((size_t) length + 1, 0);
        reset();
    }
    void reset() noexcept { head = count = 0; now = 0; quiet = length; }

    float process (float v) noexcept
    {
        if (v <= 0.0f)
        {
            if (quiet >= length) return 0.0f;   // nothing but zeros in the window
            ++quiet;
        }
        else quiet = 0;

        const int cap = length + 1;
        ++now;
        while (count > 0 && time[(size_t) head] <= now - length) { head = head + 1 == cap ? 0 : head + 1; --count; }
        while (count > 0 && value[(size_t) ((head + count - 1) % cap)] <= v) --count;
        const int tail = (head + count) % cap;
        value[(size_t) tail] = v;
        time[(size_t) tail] = now;
        ++count;
        return value[(size_t) head];
    }

private:
    int length = 1, head = 0, count = 0, quiet = 0;
    int64_t now = 0;
    std::vector<float> value;
    std::vector<int64_t> time;
};

/** Clips the top of each crest before the limiter: by a set depth at most, and
    never below the floor. A crest 5 dB over the floor with a depth of 2 dB loses
    2 dB here and leaves 3 dB to the limiter; a crest 1 dB over is clipped whole.

    The clip level follows the height of each crest, read ahead and smoothed, and
    is flat around the crest itself.

    The clipper works on what it removes. Near a crest the signal is oversampled
    16 times, and between two points it is taken as a straight line: what stands
    above the clip level is then made of straight pieces, and such a shape passes
    through a low-pass filter exactly, corner by corner (each corner adds the
    same curve, the band-limited ramp). So the harmonics that would fold back are
    never made, whatever their order, and with nothing to clip the output is the
    input, bit for bit. */
class Clipper
{
public:
    static constexpr int kTaps = 64;           // of the oversampler, per phase
    static constexpr int kReach = kTaps / 2;   // of the low-pass filter, each side, in samples

    void prepare (double sampleRate)
    {
        factor = sampleRate < 50000.0 ? 4 : sampleRate < 100000.0 ? 2 : 1;   // to read the crests
        fine = sampleRate < 200000.0 ? 4 * factor : 2;                       // to clip them
        const double pi = 3.14159265358979323846;
        const auto window = [] (double u) { return std::abs (u) >= 1.0 ? 0.0 : bessel (10.0 * std::sqrt (1.0 - u * u)) / bessel (10.0); };
        const auto sinc = [pi] (double x) { return std::abs (x) < 1.0e-9 ? 1.0 : std::sin (pi * x) / (pi * x); };

        // Oversampler: the points between two samples. [phase][tap], taps in the order of the samples.
        up.assign ((size_t) (fine * kTaps), 0.0f);
        for (int p = 1; p < fine; ++p)
        {
            double h[kTaps], sum = 0.0;
            for (int i = 0; i < kTaps; ++i)
            {
                const double x = (i - (kTaps / 2 - 1)) - (double) p / fine;
                sum += h[i] = sinc (x) * window (x / (kTaps / 2));
            }
            for (int i = 0; i < kTaps; ++i) up[(size_t) (p * kTaps + i)] = (float) (h[i] / sum);
        }

        // Band-limited ramp: a corner through the low-pass filter, less the corner
        // itself. It is the filter integrated twice, even, and zero beyond kReach.
        // [position of the corner between two samples][sample]
        constexpr int grid = 4 * kSteps;
        std::vector<double> ramp ((size_t) (kReach * grid + 1));
        {
            double once = 0.0, twice = 0.0, before = 0.0;
            for (int k = 1; k <= kReach * grid; ++k)
            {
                const double x = -kReach + (double) k / grid, now = sinc (x) * window (x / kReach);
                const double next = once + 0.5 * (before + now) / grid;
                twice += 0.5 * (once + next) / grid;
                once = next; before = now;
                ramp[(size_t) k] = twice;
            }
            for (auto& v : ramp) v *= 0.5 / once;   // the whole filter adds up to one
        }
        corner.resize ((size_t) ((kSteps + 1) * 2 * kReach));
        for (int q = 0; q <= kSteps; ++q)
            for (int i = 0; i < 2 * kReach; ++i)
            {
                const int at = (i - kReach + 1) * grid - q * (grid / kSteps);   // distance to the corner
                corner[(size_t) (q * 2 * kReach + i)] = (float) ramp[(size_t) (kReach * grid - std::abs (at))];
            }

        // Crest height: highest value over `reach`, then averaged over `smooth`.
        const int smooth = std::max (4, (int) std::lround (0.003 * sampleRate));
        const int reach = std::max (9, (int) std::lround (0.009 * sampleRate)) | 1;
        highest.prepare (reach);
        level.prepare (smooth, 0);
        ahead = smooth - 1 + (reach - 1) / 2;
        total = kTaps / 2 + ahead + kReach;

        for (int c = 0; c < 2; ++c)
        {
            in[c].prepare (total + kTaps + 8);
            over[c].assign ((size_t) ((ahead + 1) * factor), 0.0f);
        }
        reset();
    }

    void reset() noexcept
    {
        for (int c = 0; c < 2; ++c)
        {
            in[c].clear();
            std::fill (over[c].begin(), over[c].end(), 0.0f);
            std::fill (std::begin (removed[c]), std::end (removed[c]), 0.0);
            for (int s = 0; s < 2; ++s) { above[c][s] = -1.0f; slope[c][s] = 0.0f; }
            lastTop[c] = 0.0f;
        }
        highest.reset();
        level.reset();
        pos = overPos = outPos = 0;
        loudAge = 1 << 30;
        lastLevel = 0.0f;
        open = false;
    }

    int delay() const noexcept { return total; }

    /** One sample in, the sample of `delay()` ago out. `keep` is what is left of a
        crest at full depth (1 = nothing clipped), `floor` the level never clipped under. */
    void process (float& left, float& right, float keep, float floor) noexcept
    {
        float* io[2] = { &left, &right };
        if (++pos >= in[0].size) pos = 0;
        const float quiet = floor * 0.3f;   // lowest sample level that could hide a crest above the floor
        for (int c = 0; c < 2; ++c)
        {
            in[c].write (pos, *io[c]);
            if (std::abs (*io[c]) > quiet) loudAge = 0;
        }

        // Oversample, kTaps / 2 samples late, and read the height of the signal.
        loudAge = std::min (loudAge, 1 << 29) + 1;
        const bool loud = keep < 1.0f && loudAge <= kTaps + 1;
        float top = 0.0f;
        for (int c = 0; c < 2; ++c)
        {
            float* o = over[c].data() + (size_t) (overPos * factor);
            if (! loud) { std::fill (o, o + factor, 0.0f); continue; }
            const float* x = in[c].at (pos, kTaps - 1);
            o[0] = x[kTaps / 2 - 1];
            for (int p = 1; p < factor; ++p) o[p] = between (x, p * (fine / factor));
            for (int p = 0; p < factor; ++p) top = std::max (top, std::abs (o[p]));
        }
        if (++overPos > ahead) overPos = 0;   // now on the points read `ahead` ago

        // The clip level for those points. It is never under the floor, so where
        // there is no crest nothing stands above it.
        const float crest = level.process (highest.process (top > floor ? std::min (top, kHighest) : 0.0f));
        const float now = crest > 0.0f ? std::max (floor, keep * crest) : floor;
        const float from = lastLevel > 0.0f ? lastLevel : now;
        lastLevel = now;

        outPos = (outPos + 1) & kMask;
        if (crest > 0.0f || open)
        {
            open = false;
            const int nextSlot = overPos == ahead ? 0 : overPos + 1;
            for (int c = 0; c < 2; ++c)
            {
                // The fine points are worked out only where the signal comes near the level.
                float here = 0.0f, next = 0.0f;
                for (int p = 0; p < factor; ++p)
                {
                    here = std::max (here, std::abs (over[c][(size_t) (overPos * factor + p)]));
                    next = std::max (next, std::abs (over[c][(size_t) (nextSlot * factor + p)]));
                }
                const bool hot = std::max ({ lastTop[c], here, next }) > 0.7f * std::min (from, now);
                lastTop[c] = here;
                if (! hot)
                {
                    for (int s = 0; s < 2; ++s) advance (c, s, 0, -1.0f, now);
                    continue;
                }
                const float* x = in[c].at (pos, kTaps - 1 + ahead);
                for (int p = 0; p < fine; ++p)
                {
                    const float v = p == 0 ? x[kTaps / 2 - 1] : between (x, p);
                    const float at = from + (now - from) * (float) (p + 1) / (float) fine;
                    advance (c, 0, p, v - at, at);    // over the top
                    advance (c, 1, p, -v - at, at);   // under the bottom
                }
            }
        }
        else
            for (int c = 0; c < 2; ++c) { above[c][0] = above[c][1] = -1.0f; lastTop[c] = 0.0f; }

        for (int c = 0; c < 2; ++c)
        {
            double& r = removed[c][(outPos - kReach) & kMask];   // every corner that reaches it is in
            *io[c] = r != 0.0 ? (float) ((double) *in[c].at (pos, total) - r) : *in[c].at (pos, total);
            r = 0.0;
        }
    }

    /** Deepest clip (0..1) since the last call. For the display. */
    float takeReduction() noexcept { return meter.exchange (0.0f, std::memory_order_relaxed); }

private:
    static constexpr float kHighest = 64.0f;   // keeps the sums of the smoother within 64 bits
    static constexpr int kSteps = 256;         // positions of a corner between two samples
    static constexpr int kMask = 127;          // samples being built, less one: more than 2 * kReach

    float between (const float* x, int phase) const noexcept
    {
        const float* h = up.data() + (size_t) (phase * kTaps);
        float s = 0.0f;
        for (int i = 0; i < kTaps; ++i) s += x[i] * h[i];
        return s;
    }

    /** One more fine point, `here` above the level (s = 0) or under minus the level
        (s = 1): the piece of line since the last point, and where it crosses the level. */
    void advance (int c, int s, int point, float here, float at) noexcept
    {
        const float before = above[c][s], sign = s == 0 ? 1.0f : -1.0f;
        above[c][s] = here;
        if (before <= 0.0f && here <= 0.0f && slope[c][s] == 0.0f) return;

        const float line = (here - before) * (float) fine;
        const float first = before > 0.0f ? line : 0.0f, then = here > 0.0f ? line : 0.0f;
        if (first != slope[c][s]) addCorner (c, point - 1, 0.0f, sign * (first - slope[c][s]));
        if (then != first) addCorner (c, point - 1, before / (before - here), sign * (then - first));
        slope[c][s] = then;
        if (here > 0.0f)
        {
            open = true;
            if (point == 0) removed[c][outPos] += (double) (sign * here);
            const float depth = here / (here + at);
            if (depth > meter.load (std::memory_order_relaxed)) meter.store (depth, std::memory_order_relaxed);
        }
    }

    /** A change of slope, `point + along` fine points after the sample being read. */
    void addCorner (int c, int point, float along, float change) noexcept
    {
        float place = ((float) point + along) / (float) fine;   // in samples, from -1 / fine up to 1
        int sample = outPos;
        if (place < 0.0f) { place += 1.0f; sample = (sample - 1) & kMask; }
        const float step = std::clamp (place, 0.0f, 1.0f) * (float) kSteps;
        const int q = std::min ((int) step, kSteps - 1);
        const float mix = step - (float) q;
        const float* a = corner.data() + (size_t) (q * 2 * kReach);
        const float* b = a + 2 * kReach;
        double* r = removed[c];
        for (int i = 0; i < 2 * kReach; ++i)
            r[(sample - kReach + 1 + i) & kMask] += (double) (change * (a[i] + mix * (b[i] - a[i])));
    }

    static double bessel (double x)
    {
        double sum = 1.0, term = 1.0;
        for (int k = 1; k < 60; ++k) { term *= (x / (2.0 * k)) * (x / (2.0 * k)); sum += term; }
        return sum;
    }

    int factor = 4, fine = 16, ahead = 0, total = 0;
    int pos = 0, overPos = 0, outPos = 0, loudAge = 1 << 30;
    float lastLevel = 0.0f, above[2][2] {}, slope[2][2] {}, lastTop[2] {};
    bool open = false;
    double removed[2][kMask + 1] {};
    std::vector<float> up, corner, over[2];
    Ring in[2];
    SlidingMax highest;
    GainSmoother level;
    std::atomic<float> meter { 0.0f };
};
}
