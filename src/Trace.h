#pragma once
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <vector>

namespace limiter
{
/** What the limiter did, hundredth of a second by hundredth, for more than the last
    minute. It is kept whether or not a window looks: one thread writes, another reads. */
class Trace
{
public:
    static constexpr int kSlices = 8192;             // a power of two; the newest 7000 can be read while it is written
    static constexpr double kEvery = 0.01;           // seconds

    /** In dB, positive, the most of each over the slice. */
    struct Moment
    {
        float limiter = 0.0f;                        // all that the limiter takes
        float whole = 0.0f;                          // what of it the entire signal loses, not only its peaks or a band
        float clipper = 0.0f;
        float raised = 0.0f;                         // the gain given to quiet passages
        float out = -100.0f;                         // the peak that comes out
    };

    void prepare (double sampleRate) { length = std::max (1, (int) std::lround (kEvery * sampleRate)); start(); }

    /** One sample: what is left after each reduction (1 = nothing taken), and the height that came out. */
    void add (float afterWhole, float afterLimiter, float afterClipper, float height, float raisedDb) noexcept
    {
        whole = std::min (whole, afterWhole);
        limited = std::min (limited, afterLimiter);
        clipped = std::min (clipped, afterClipper);
        top = std::max (top, height);
        if (++count < length) return;
        const Moment m { down (limited), down (whole), down (clipped), raisedDb, top > 1.0e-5f ? 20.0f * std::log10 (top) : -100.0f };
        const uint32_t n = total.load (std::memory_order_relaxed);
        auto& s = slices[n & (kSlices - 1)];
        s.limiter.store (m.limiter, std::memory_order_relaxed);
        s.whole.store (m.whole, std::memory_order_relaxed);
        s.clipper.store (m.clipper, std::memory_order_relaxed);
        s.raised.store (m.raised, std::memory_order_relaxed);
        s.out.store (m.out, std::memory_order_relaxed);
        total.store (n + 1, std::memory_order_release);
        if (startAgain.exchange (false, std::memory_order_relaxed)) { mostLimiter = 0.0f; mostClipper = 0.0f; }
        if (m.limiter > mostLimiter.load (std::memory_order_relaxed)) mostLimiter = m.limiter;
        if (m.clipper > mostClipper.load (std::memory_order_relaxed)) mostClipper = m.clipper;
        start();
    }

    /** How many slices there have been: the last one is number written() - 1. */
    uint32_t written() const noexcept { return total.load (std::memory_order_acquire); }
    /** An empty moment if there never was one, or if it is no longer kept. */
    Moment at (int64_t number) const noexcept
    {
        const int64_t last = (int64_t) written();
        if (number < 0 || number >= last || last - number > kSlices - 1000) return {};
        const auto& s = slices[(size_t) (number & (kSlices - 1))];
        return { s.limiter.load (std::memory_order_relaxed), s.whole.load (std::memory_order_relaxed), s.clipper.load (std::memory_order_relaxed),
                 s.raised.load (std::memory_order_relaxed), s.out.load (std::memory_order_relaxed) };
    }

    /** The most taken since the last call to forget(). */
    std::atomic<float> mostLimiter { 0.0f }, mostClipper { 0.0f };
    void forget() noexcept { startAgain = true; mostLimiter = 0.0f; mostClipper = 0.0f; }

private:
    static float down (float left) noexcept { return left < 1.0f ? -20.0f * std::log10 (std::max (left, 1.0e-3f)) : 0.0f; }
    void start() noexcept { count = 0; whole = limited = clipped = 1.0f; top = 0.0f; }
    struct Slice { std::atomic<float> limiter { 0.0f }, whole { 0.0f }, clipper { 0.0f }, raised { 0.0f }, out { -100.0f }; };
    std::vector<Slice> slices = std::vector<Slice> (kSlices);
    std::atomic<uint32_t> total { 0 };
    std::atomic<bool> startAgain { false };
    int length = 480, count = 0;
    float whole = 1.0f, limited = 1.0f, clipped = 1.0f, top = 0.0f;
};
}
