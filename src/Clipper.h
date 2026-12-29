#pragma once
#include "GainSmoother.h"
#include "Ring.h"
#include "TruePeak.h"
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

/** Clips the highest crests before the limiter: by a set depth at most, and never
    below the floor. The depth is counted from the highest crest of the last seconds,
    not from each one: with a depth of 2 dB and a crest 5 dB over the floor, everything
    over 3 dB goes, and the crests that come after it and stay under that are left whole.
    To shave every crest a little is what makes a clipper heard: it distorts all the
    time, for a loudness that the highest crests alone were holding back.

    Only short crests are clipped. A clipper flattens everything that sits on a
    crest: on an attack that lasts a fraction of a millisecond nothing has time
    to be heard missing, but on a held low note the high notes above it are
    chopped at the rate of the low one. So the depth depends on how long the
    signal keeps coming over the floor around the crest, gaps of less than a
    millisecond included (a high note riding on a low crest comes over in many
    short tips): full depth up to one millisecond, none from three and a half,
    where the limiter does better.

    The clip level is read ahead and smoothed, and is flat around each crest. It comes
    down from the highest one by a decibel a second. With some softness the corner of the clip
    becomes a curve: it starts under the level, as far as the softness says of
    the height of the crest above it, and reaches the level where a hard clip
    would. The crest ends at the same height either way, and a signal that
    stays under the floor is never touched.

    The clipper works on what it removes. Near a crest the signal is oversampled
    16 times, and between two points what is removed is taken as a straight
    line. Such a shape passes through a low-pass filter exactly, corner by
    corner (each corner adds the same curve, the band-limited ramp). So the
    harmonics that would fold back are never made, whatever their order, and
    with nothing to clip the output is the input, bit for bit.

    Removing those harmonics lets the top of a clipped crest rise a little above
    the level again: up to half a decibel on dense material, next to nothing on a
    tone. The limiter takes it. (A second pass at the same level was tried: it
    took a third of that rise, and brought folded harmonics up from -130 to
    -70 dB, because it has to oversample a signal that the first pass has filled
    up to the Nyquist frequency.) */
class Clipper
{
public:
    static constexpr int kTaps = 64;           // of the oversampler, per phase
    static constexpr int kReach = kTaps / 2;   // of the low-pass filter, each side, in samples

    void prepare (double sampleRate)
    {
        fine = sampleRate < 50000.0 ? 16 : sampleRate < 100000.0 ? 8 : sampleRate < 200000.0 ? 4 : 2;
        truePeak.prepare (sampleRate);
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

        // Time over the floor: counted over the same `reach`, then averaged so
        // that it is centred on the same sample as the crest height.
        rate = sampleRate;
        forget = (float) std::pow (10.0, -kForget / (20.0 * sampleRate));
        gap = std::max (1, (int) std::lround (kGap * sampleRate));
        overFlags.assign ((size_t) reach, 0);
        overCounts.assign ((size_t) (2 * smooth - 1), 0);

        for (int c = 0; c < 2; ++c)
        {
            in[c].prepare (total + kTaps + 8);
            height[c].assign ((size_t) ahead + 1, 0.0f);
        }
        reset();
    }

    void reset() noexcept
    {
        for (int c = 0; c < 2; ++c)
        {
            in[c].clear();
            std::fill (height[c].begin(), height[c].end(), 0.0f);
            lastTop[c] = 0.0f;
        }
        std::fill (overFlags.begin(), overFlags.end(), 0);
        std::fill (overCounts.begin(), overCounts.end(), 0);
        flagPos = countPos = overCount = overSum = 0;
        sinceOver = 1 << 30;
        summit = 0.0f;
        pass.reset();
        highest.reset();
        level.reset();
        pos = overPos = 0;
        loudAge = 1 << 30;
        lastLevel = lastKnee = 0.0f;
    }

    int delay() const noexcept { return total; }

    /** Seconds over the floor, around a crest, up to which it is clipped at full
        depth, and from which it is not clipped at all. */
    void setTimes (float fullUpTo, float noneFrom) noexcept
    {
        shortTime = std::max (0.0f, fullUpTo);
        longTime = std::max (shortTime + 1.0e-5f, noneFrom);
    }

    /** One sample in, the sample of `delay()` ago out. `keep` is what is left of a
        crest at full depth (1 = nothing clipped), `floor` the level never clipped
        under, `softness` goes from 0, a hard clip, to 1. */
    void process (float& left, float& right, float keep, float floor, float softness) noexcept
    {
        float* io[2] = { &left, &right };
        depthNow = 0.0f;
        if (++pos >= in[0].size) pos = 0;
        const float quiet = floor * 0.3f;   // lowest sample level that could hide a crest above the floor
        for (int c = 0; c < 2; ++c)
        {
            in[c].write (pos, *io[c]);
            if (std::abs (*io[c]) > quiet) loudAge = 0;
        }

        // The height of the signal after the sample of kTaps / 2 ago: its true
        // peak, so that the reading does not depend on where the samples fall.
        loudAge = std::min (loudAge, 1 << 29) + 1;
        const bool loud = keep < 1.0f && loudAge <= kTaps + 1;
        float top = 0.0f;
        for (int c = 0; c < 2; ++c)
        {
            const float h = loud ? truePeak.between (in[c].at (pos, kTaps / 2 + TruePeak::kHalf - 1)) : 0.0f;
            height[c][(size_t) overPos] = h;
            top = std::max (top, h);
        }
        if (++overPos > ahead) overPos = 0;   // now on the sample read `ahead` ago

        // How long the signal is over the floor around that sample, and what
        // depth that leaves: all of it for a short crest, none for a long one.
        sinceOver = top > floor ? 0 : std::min (sinceOver, 1 << 29) + 1;
        const int over = sinceOver < gap ? 1 : 0;   // over the floor, or just back under it
        overCount += over - overFlags[(size_t) flagPos];
        overFlags[(size_t) flagPos] = (unsigned char) over;
        if (++flagPos >= (int) overFlags.size()) flagPos = 0;
        overSum += overCount - overCounts[(size_t) countPos];
        overCounts[(size_t) countPos] = overCount;
        if (++countPos >= (int) overCounts.size()) countPos = 0;
        const float overTime = std::max (0.0f, (float) ((double) overSum / ((double) overCounts.size() * rate)) - kGap);
        const float share = std::clamp ((longTime - overTime) / (longTime - shortTime), 0.0f, 1.0f);
        keep = 1.0f - share * (1.0f - keep);

        // The clip level for those points. It is never under the floor, so where
        // there is no crest nothing stands above it. The curve starts `knee`
        // under the level, and not so low that a quiet signal would reach it.
        const float near = highest.process (top > floor ? std::min (top, kHighest) : 0.0f);
        summit = std::max (near, summit * forget);
        const float crest = level.process (near > 0.0f ? summit : 0.0f);
        const bool clipping = crest > 0.0f && keep < 1.0f;   // else the level is the crest itself
        const float now = crest > 0.0f ? std::max (floor, keep * crest) : floor;
        const float knee = crest > 0.0f ? std::max (0.0f, std::min (softness * (crest - now), now - 0.45f * floor)) : 0.0f;
        const float from = lastLevel > 0.0f ? lastLevel : now, fromKnee = lastKnee;
        lastLevel = now;
        lastKnee = knee;

        pass.outPos = (pass.outPos + 1) & kMask;
        if (clipping || pass.open)
        {
            pass.open = false;
            const int nextSlot = overPos == ahead ? 0 : overPos + 1;
            const float start = std::min (from, now) - std::max (fromKnee, knee);   // of the curve
            for (int c = 0; c < 2; ++c)
            {
                // The fine points are worked out only where the signal comes near the curve.
                const float here = height[c][(size_t) overPos], next = height[c][(size_t) nextSlot];
                const bool hot = std::max ({ lastTop[c], here, next }) > 0.7f * start;
                lastTop[c] = here;
                shave (c, hot && clipping ? in[c].at (pos, kTaps - 1 + ahead) : nullptr, from, now, fromKnee, knee, keep);
            }
        }
        else pass.rest();

        for (int c = 0; c < 2; ++c)
        {
            double& r = pass.removed[c][(pass.outPos - kReach) & kMask];   // every corner that reaches it is in
            const float v = *in[c].at (pos, total);
            *io[c] = r != 0.0 ? (float) ((double) v - r) : v;
            r = 0.0;
        }
    }

    /** Deepest clip (0..1) since the last call. For the display. */
    float takeReduction() noexcept { return meter.exchange (0.0f, std::memory_order_relaxed); }
    /** The same for the last sample given alone, which comes out delay() - kReach samples later. */
    float reductionNow() const noexcept { return depthNow; }

private:
    static constexpr float kHighest = 64.0f;   // keeps the sums of the smoother within 64 bits
    static constexpr float kGap = 0.001f;      // seconds under the floor that still count as over it
    static constexpr double kForget = 1.0;     // dB per second: how fast the clip level comes down from the highest crest
    static constexpr int kSteps = 256;         // positions of a corner between two samples
    static constexpr int kMask = 127;          // samples being built, less one: more than 2 * kReach

    /** What is being removed: [channel][over the top, under the bottom]. */
    struct Pass
    {
        float above[2][2], cut[2][2], slope[2][2];   // at the last point: height above the start of the curve, what is removed, its slope
        double removed[2][kMask + 1];
        int outPos = 0;
        bool open = false;

        void rest() noexcept
        {
            for (int c = 0; c < 2; ++c)
                for (int s = 0; s < 2; ++s) { above[c][s] = -1.0f; cut[c][s] = 0.0f; }
        }
        void reset() noexcept
        {
            rest();
            for (int c = 0; c < 2; ++c)
            {
                slope[c][0] = slope[c][1] = 0.0f;
                std::fill (std::begin (removed[c]), std::end (removed[c]), 0.0);
            }
            outPos = 0;
            open = false;
        }
    };

    float between (const float* x, int phase) const noexcept
    {
        const float* h = up.data() + (size_t) (phase * kTaps);
        float s = 0.0f;
        for (int i = 0; i < kTaps; ++i) s += x[i] * h[i];
        return s;
    }

    /** One sample further. `x` points at the kTaps samples around it, or is null
        where the signal stays clear of the curve. */
    void shave (int c, const float* x, float fromLevel, float level_, float fromKnee, float knee, float keep) noexcept
    {
        if (x == nullptr)
        {
            for (int s = 0; s < 2; ++s) advance (c, s, 0, -1.0f, 0.0f);
            return;
        }
        for (int p = 0; p < fine; ++p)
        {
            const float v = p == 0 ? x[kTaps / 2 - 1] : between (x, p);
            const float along = (float) (p + 1) / (float) fine;
            // Where a crest stands a little higher than it was read, the level follows: never more than the depth.
            const float at = std::max (fromLevel + (level_ - fromLevel) * along, keep * std::abs (v));
            const float w = fromKnee + (knee - fromKnee) * along;
            for (int s = 0; s < 2; ++s)
            {
                // Under at - w: untouched. Up to at + w: the curve. Beyond: held at the level.
                const float beyond = (s == 0 ? v : -v) - at, above = beyond + w;
                const float cut = above <= 0.0f ? 0.0f : beyond < w ? above * above / (4.0f * w) : beyond;
                advance (c, s, p, above, cut);
                if (cut > 0.0f)
                {
                    const float depth = cut / (beyond + at);
                    depthNow = std::max (depthNow, depth);
                    if (depth > meter.load (std::memory_order_relaxed)) meter.store (depth, std::memory_order_relaxed);
                }
            }
        }
    }

    /** One more fine point: the straight piece of what is removed since the last
        point, with a corner where the signal crosses the start of the curve. */
    void advance (int c, int s, int point, float above, float cut) noexcept
    {
        const float before = pass.above[c][s], cutBefore = pass.cut[c][s], sign = s == 0 ? 1.0f : -1.0f;
        float& slope = pass.slope[c][s];
        pass.above[c][s] = above;
        pass.cut[c][s] = cut;
        if (before <= 0.0f && above <= 0.0f && slope == 0.0f) return;

        float start = 0.0f, then = 0.0f, crossing = -1.0f;
        if (before > 0.0f && above > 0.0f) start = then = (cut - cutBefore) * (float) fine;
        else if (before > 0.0f)
        {
            crossing = before / (before - above);
            start = -cutBefore * (float) fine / crossing;
        }
        else if (above > 0.0f)
        {
            crossing = -before / (above - before);
            then = cut * (float) fine / (1.0f - crossing);
        }
        if (start != slope) addCorner (c, point - 1, 0.0f, sign * (start - slope));
        if (crossing >= 0.0f) addCorner (c, point - 1, crossing, sign * (then - start));
        slope = then;
        if (above > 0.0f)
        {
            pass.open = true;
            if (point == 0) pass.removed[c][pass.outPos] += (double) (sign * cut);
        }
    }

    /** A change of slope, `point + along` fine points after the sample being read. */
    void addCorner (int c, int point, float along, float change) noexcept
    {
        float place = ((float) point + along) / (float) fine;   // in samples, from -1 / fine up to 1
        int sample = pass.outPos;
        if (place < 0.0f) { place += 1.0f; sample = (sample - 1) & kMask; }
        const float where = std::clamp (place, 0.0f, 1.0f) * (float) kSteps;
        const int q = std::min ((int) where, kSteps - 1);
        const float mix = where - (float) q;
        const float* a = corner.data() + (size_t) (q * 2 * kReach);
        const float* b = a + 2 * kReach;
        double* r = pass.removed[c];
        for (int i = 0; i < 2 * kReach; ++i)
            r[(sample - kReach + 1 + i) & kMask] += (double) (change * (a[i] + mix * (b[i] - a[i])));
    }

    static double bessel (double x)
    {
        double sum = 1.0, term = 1.0;
        for (int k = 1; k < 60; ++k) { term *= (x / (2.0 * k)) * (x / (2.0 * k)); sum += term; }
        return sum;
    }

    int fine = 16, ahead = 0, total = 0;
    double rate = 48000.0;
    float shortTime = 0.001f, longTime = 0.0035f;
    int gap = 48, sinceOver = 1 << 30;
    float summit = 0.0f, forget = 1.0f;
    std::vector<unsigned char> overFlags;   // was each of the last samples over the floor?
    std::vector<int> overCounts;            // how many were, at each of the last samples
    int flagPos = 0, countPos = 0, overCount = 0, overSum = 0;
    int pos = 0, overPos = 0, loudAge = 1 << 30;
    float lastLevel = 0.0f, lastKnee = 0.0f, lastTop[2] {};
    Pass pass;
    std::vector<float> up, corner, height[2];
    TruePeak truePeak;
    Ring in[2];
    SlidingMax highest;
    GainSmoother level;
    std::atomic<float> meter { 0.0f };
    float depthNow = 0.0f;
};
}
