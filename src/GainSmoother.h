#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace limiter
{
/** Turns a reduction (0 = untouched) into a smooth curve that has reached at
    least the requested value `delay()` samples later: sliding maximum, then two
    moving averages. Sums are kept in integers, so the output returns to
    exactly zero and an idle limiter does not touch a single bit. */
class GainSmoother
{
public:
    void prepare (int holdSamples, int extraDelay)
    {
        hold = std::max (3, holdSamples);
        lenA = (hold + 1) / 2;
        lenB = hold + 1 - lenA;
        extra = std::max (0, extraDelay);
        lag.assign ((size_t) extra + 1, 0);
        held.assign ((size_t) lenA, 0);
        avg.assign ((size_t) lenB, 0);
        queueValue.assign ((size_t) hold + 1, 0);
        queueTime.assign ((size_t) hold + 1, 0);
        scale = 1.0 / ((double) lenA * lenB * kUnit);
        reset();
    }

    void reset() noexcept
    {
        std::fill (lag.begin(), lag.end(), 0);
        std::fill (held.begin(), held.end(), 0);
        std::fill (avg.begin(), avg.end(), 0);
        head = count = lagPos = posA = posB = quiet = 0;
        time = sumA = sumB = 0;
    }

    int delay() const noexcept { return hold - 1 + extra; }

    float process (float reduction) noexcept
    {
        const int64_t in = reduction > 0.0f ? (int64_t) ((double) reduction * kUnit) + 1 : 0;
        if (in == 0)
        {
            if (quiet > 2 * hold + extra + 2) return 0.0f;   // everything below is zero already
            ++quiet;
        }
        else quiet = 0;

        lag[(size_t) lagPos] = in;
        if (++lagPos > extra) lagPos = 0;
        const int64_t v = lag[(size_t) lagPos];

        const int cap = hold + 1;
        ++time;
        while (count > 0 && queueTime[(size_t) head] <= time - hold) { head = head + 1 == cap ? 0 : head + 1; --count; }
        while (count > 0 && queueValue[(size_t) ((head + count - 1) % cap)] <= v) --count;
        const int tail = (head + count) % cap;
        queueValue[(size_t) tail] = v;
        queueTime[(size_t) tail] = time;
        ++count;
        const int64_t top = queueValue[(size_t) head];

        sumA += top - held[(size_t) posA];
        held[(size_t) posA] = top;
        if (++posA == lenA) posA = 0;
        sumB += sumA - avg[(size_t) posB];
        avg[(size_t) posB] = sumA;
        if (++posB == lenB) posB = 0;
        return (float) ((double) sumB * scale);
    }

private:
    static constexpr double kUnit = 1073741824.0;   // 2^30
    int hold = 3, lenA = 2, lenB = 2, extra = 0;
    int head = 0, count = 0, lagPos = 0, posA = 0, posB = 0, quiet = 0;
    int64_t time = 0, sumA = 0, sumB = 0;
    double scale = 1.0;
    std::vector<int64_t> lag, held, avg, queueValue, queueTime;
};

/** Reduction with a programme-dependent return: isolated peaks recover fast,
    sustained reduction recovers slowly. The return waits a little more than
    half a period of the lowest notes: without that wait the gain moves between
    two crests of the same wave, which is distortion.

    The limiter reads the peaks long before it judges them, so it knows whether
    another one is coming. When none is, the wait serves nothing and is dropped;
    and after a short, lone crest the return can be much quicker (`shortened`),
    or the reduction can simply end with the crest (`fitted`: the smoother then
    brings the gain back the way it took it down). The longer the reduction has
    been held, the less of that: a held note still gets its slow return.

    A held sound asks for two more things. Two close notes, or one very low one,
    bring their crests up to 40 ms apart: once the reduction has lasted, the wait
    covers that. And the crests of a tempered chord rise and fall with the beats
    between its notes, over a second or more. Following them is what gives a
    limiter its loudness, and it is also the gain breathing with the chord:
    `steady` gives up the first to avoid the second, and holds the gain for as
    long as the sound is held. */
struct ReleaseState
{
    enum Return { steady, shortened, fitted };
    static constexpr float kFaint = 1.0e-3f;
    static constexpr float kHeld = 0.3f;   // of `now` reached by `slow`: about 125 ms of reduction, from where the return is the usual one
    float now = 0.0f, slow = 0.0f;
    float sustain = 0.0f;                  // 0..1: for how long, and how steadily, crests have kept coming over the ceiling
    float fastDecay = 0.999f, quickDecay = 0.99f, slowRise = 0.0001f, slowDecay = 0.9999f;
    float fastStep = 0.001f, steadyStep = 0.0001f, sustainRise = 0.0001f, sustainFall = 0.9999f;
    int hold = 0, longHold = 0, waiting = 0;

    void prepare (double sampleRate, double fastSeconds, double quickSeconds)
    {
        fastDecay  = (float) std::exp (-1.0 / (fastSeconds * sampleRate));
        quickDecay = (float) std::exp (-1.0 / (quickSeconds * sampleRate));
        slowRise  = (float) (1.0 - std::exp (-1.0 / (0.35 * sampleRate)));
        slowDecay = (float) std::exp (-1.0 / (1.1 * sampleRate));
        fastStep    = (float) (1.0 / (fastSeconds * sampleRate));
        steadyStep  = (float) (1.0 / (5.0 * sampleRate));
        sustainRise = (float) (1.0 - std::exp (-1.0 / (0.3 * sampleRate)));
        sustainFall = (float) std::exp (-1.0 / (0.6 * sampleRate));
        hold = (int) std::lround (0.020 * sampleRate);
        longHold = (int) std::lround (0.040 * sampleRate);
        reset();
    }
    void reset() noexcept { now = slow = sustain = 0.0f; waiting = 0; }
    /** The reduction in place is still needed. */
    void keep() noexcept { waiting = sustain > 0.25f ? longHold : hold; }

    /** `soon`: another peak above the ceiling comes within the wait. `later`: one
        comes within the look-ahead. */
    void decay (bool soon, bool later, int style) noexcept
    {
        if (now <= 0.0f && slow <= 0.0f) return;
        // Under kFaint (less than a hundredth of a decibel) the slow return has
        // nothing left to protect: it ends at the fast pace, and the filter bank,
        // which runs as long as a band is lowered, can stop seconds earlier.
        slow = now > slow ? slow + (now - slow) * slowRise : slow * (now < kFaint ? fastDecay : slowDecay);
        sustain = later ? sustain + (1.0f - sustain) * sustainRise : sustain * sustainFall;
        if (style == steady) soon = later = true;
        if (waiting > 0 && soon) { --waiting; return; }
        waiting = 0;
        float rate = fastDecay;
        if (style == steady)
        {
            const float free = 1.0f - std::min (1.0f, 1.5f * sustain);
            rate = 1.0f - (steadyStep + (fastStep - steadyStep) * free * free);
        }
        if (! later && now > 0.0f)
        {
            const float held = std::min (1.0f, slow / (kHeld * now));   // 0: a lone crest, 1: a held reduction
            rate = (style == fitted ? 0.0f : quickDecay) * (1.0f - held) + fastDecay * held;
            slow *= held + (1.0f - held) * rate;                        // a lone crest leaves no slow return behind
        }
        now = std::max (now * rate, 0.75f * slow);
        if (now < 1.0e-5f) now = slow = sustain = 0.0f;
    }
};
}
