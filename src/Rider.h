#pragma once
#include "Loudness.h"
#include "Ring.h"

namespace limiter
{
/** Raises the quiet passages in real time, ahead of the limiter, and leaves the
    loud ones alone: a hand on a fader that knows what comes next, because the
    sound is delayed by the look-ahead.

    Every tenth of a second, the loudness around it says how much it asks to be
    raised: a part of the distance to `below`, up to `most`. The gain takes the
    least that is asked for around it, then smooths over the same length, so it
    never goes over what any instant asks for and is back at zero before a loud
    passage starts. It comes up again more slowly than it goes down. Under
    `floor` there is only the room: the gain is held. */
class Rider
{
public:
    struct Settings { float most = 6.0f, below = -28.0f, strength = 0.5f, floor = -55.0f; };   // dB, LUFS, 0..1, LUFS

    /** The look-ahead is a latency: it is only changed here. */
    void prepare (double sampleRate, double lookAheadSeconds)
    {
        weighting.prepare (sampleRate);
        hop = std::max (1, (int) std::lround (sampleRate * 0.1));
        const int blocks = std::clamp ((int) std::lround (lookAheadSeconds * 10.0), 8, 100);
        around = std::max (2, blocks * 3 / 10);
        half = std::max (1, (blocks - 2 - around) / 2);
        delay = (2 * half + around) * hop + hop * 3 / 2;   // so that each gain falls on the middle of its block
        for (auto& r : dry) r.prepare (delay + 8);
        weight.resize ((size_t) (2 * half + 1));
        double sum = 0.0;
        for (int i = -half; i <= half; ++i) sum += weight[(size_t) (i + half)] = 0.5 + 0.5 * std::cos (3.14159265358979323846 * i / (half + 1.0));
        for (auto& w : weight) w /= sum;
        reset();
    }

    void reset() noexcept
    {
        for (auto& r : dry) r.clear();
        for (auto& c : state) c = {};
        power.fill (0.0); asked.fill (0.0f); least.fill (0.0f);
        sum = 0.0;
        pos = filled = 0;
        count = 0;
        lastAsked = gainDb = 0.0f;
        from = to = 1.0f;
        shown = 0.0f;
    }

    int latency() const noexcept { return delay; }

    /** In place; `rawLeft` and `rawRight` receive the same samples without the gain. */
    void process (float* left, float* right, float* rawLeft, float* rawRight, int n, const Settings& s) noexcept
    {
        float* io[2] = { left, right };
        float* raw[2] = { rawLeft, rawRight };
        for (int i = 0; i < n; ++i)
        {
            if (++pos >= dry[0].size) pos = 0;
            float in[2];
            for (int c = 0; c < 2; ++c)
            {
                in[c] = std::abs (io[c][i]) < 1.0e6f ? io[c][i] : 0.0f;   // NaN, infinity
                dry[c].write (pos, in[c]);
            }
            const double a = weighting.run (state[0], in[0]), b = weighting.run (state[1], in[1]);
            sum += a * a + b * b;

            // Between the middles of two blocks the gain goes in a straight line.
            const float part = (float) filled / (float) hop;
            const float g = from == to ? to : from + (to - from) * part;
            for (int c = 0; c < 2; ++c)
            {
                raw[c][i] = *dry[c].at (pos, delay);
                io[c][i] = raw[c][i] * g;
            }
            if (++filled == hop) endBlock (s);
        }
    }

    /** The gain of the moment, in dB. For the display. */
    float gain() const noexcept { return shown.load (std::memory_order_relaxed); }

private:
    static constexpr int kKept = 256;        // blocks remembered: more than any window
    static constexpr float kRise = 0.15f;    // dB per block on the way up: 1.5 dB per second

    template <typename T> static T& slot (std::array<T, kKept>& a, long long k) noexcept { return a[(size_t) (((k % kKept) + kKept) % kKept)]; }

    void endBlock (const Settings& s) noexcept
    {
        slot (power, count) = sum / hop;
        sum = 0.0;
        filled = 0;
        for (auto& c : state) KWeighting::settle (c);

        // what the newest block with a full window around it asks for
        const long long k = count - around;
        double p = 0.0;
        for (long long i = k - around; i <= k + around; ++i) p += slot (power, i);
        const float loudness = (float) LoudnessRange::toLufs (p / (2 * around + 1));
        if (loudness >= s.floor) lastAsked = std::clamp ((s.below - loudness) * s.strength, 0.0f, s.most);
        slot (asked, k) = lastAsked;

        float low = lastAsked;
        for (long long i = k - 2 * half; i <= k; ++i) low = std::min (low, slot (asked, i));
        slot (least, k - half) = low;

        double g = 0.0;
        for (int i = -half; i <= half; ++i) g += weight[(size_t) (i + half)] * slot (least, k - 2 * half + i);
        gainDb = std::min ((float) g, gainDb + kRise);
        if (gainDb < 1.0e-4f) gainDb = 0.0f;
        from = to;
        to = gainDb > 0.0f ? std::pow (10.0f, gainDb / 20.0f) : 1.0f;
        shown.store (gainDb, std::memory_order_relaxed);
        ++count;
    }

    KWeighting weighting;
    KWeighting::Channel state[2];
    Ring dry[2];
    std::array<double, kKept> power {};
    std::array<float, kKept> asked {}, least {};
    std::vector<double> weight;
    double sum = 0.0;
    int hop = 4800, around = 8, half = 10, delay = 0, pos = 0, filled = 0;
    long long count = 0;
    float lastAsked = 0.0f, gainDb = 0.0f, from = 1.0f, to = 1.0f;
    std::atomic<float> shown { 0.0f };
};
}
