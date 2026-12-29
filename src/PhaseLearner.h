#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include "Phase.h"

/** Listens to the music on its way to the limiter and works out its phase filters,
    away from the audio thread: it keeps the half minute that presses most on the
    ceiling, and starts the search when it is told that the music has been heard. */
class PhaseLearner : private juce::Thread
{
public:
    enum State { idle, listening, working };
    struct Found { limiter::PhaseShape shape; double pressing = 1.0; };   // what is left over the ceiling, as a part of what there was

    PhaseLearner() : Thread ("Oreades phase") {}
    ~PhaseLearner() override { stopThread (10000); }

    /** Called when a search is over, from its own thread. */
    std::function<void()> onFound;

    /** While nothing plays. What was being heard goes on, unless the rate has changed. */
    void prepare (double sampleRate)
    {
        if (juce::exactlyEqual (sampleRate, rate)) return;
        cancel();
        rate = sampleRate;
        const int size = (int) (2.0 * rate);
        for (auto& b : buffer) b.assign ((size_t) size, 0.0f);
        fifo.setTotalSize (size);
    }

    // Message thread.
    void start()
    {
        cancel();
        if (rate <= 0.0) return;
        fifo.reset();
        near = 0.0f; part = 0.0f; ended = false;
        state_ = listening;
        startThread (juce::Thread::Priority::low);
    }
    void finish() { ended = true; notify(); }
    void cancel() { stopThread (10000); state_ = idle; }

    int state() const noexcept { return state_; }
    /** Seconds heard so far that come near the ceiling. */
    float heard() const noexcept { return near; }
    float progress() const noexcept { return part; }
    /** The gentle filter, then the full one. */
    std::array<Found, 2> found() const { const juce::ScopedLock l (lock); return last; }

    /** Audio thread. `level`: the ceiling over the gain. Offline, waits rather than miss a part. */
    void push (const float* left, const float* right, int n, float newLevel, bool offline) noexcept
    {
        if (state_ != listening || ended) return;
        level = newLevel;
        for (int tries = 0; offline && fifo.getFreeSpace() < n && tries < 2000 && state_ == listening; ++tries) juce::Thread::sleep (1);
        if (fifo.getFreeSpace() < n) { ++missed; return; }
        const auto w = fifo.write (n);
        const float* in[] { left, right };
        for (size_t c = 0; c < 2; ++c)
        {
            std::copy_n (in[c], w.blockSize1, buffer[c].data() + w.startIndex1);
            std::copy_n (in[c] + w.blockSize1, w.blockSize2, buffer[c].data() + w.startIndex2);
        }
    }

private:
    void run() override
    {
        limiter::PhaseFinder finder (rate);
        const auto length = (size_t) finder.pieceLength(), step = (size_t) finder.step();
        std::vector<float> x[2];
        int gaps = missed;
        while (! threadShouldExit())
        {
            const bool last_ = ended;   // read before the buffer: nothing comes in after
            if (gaps != missed) { gaps = missed; for (auto& v : x) v.clear(); }   // a piece never spans a gap
            {
                const auto r = fifo.read (fifo.getNumReady());
                for (size_t c = 0; c < 2; ++c)
                {
                    x[c].insert (x[c].end(), buffer[c].data() + r.startIndex1, buffer[c].data() + r.startIndex1 + r.blockSize1);
                    x[c].insert (x[c].end(), buffer[c].data() + r.startIndex2, buffer[c].data() + r.startIndex2 + r.blockSize2);
                }
            }
            size_t at = 0;
            for (; at + length <= x[0].size(); at += step) finder.add (x[0].data() + at, x[1].data() + at, level);
            for (auto& v : x) v.erase (v.begin(), v.begin() + (std::ptrdiff_t) at);
            near = (float) ((double) finder.pieces() * (double) step / rate);
            if (last_) break;
            wait (40);
        }
        if (threadShouldExit()) return;
        state_ = working;
        std::array<Found, 2> now;
        for (int s = 0; s < 2 && ! threadShouldExit(); ++s)
        {
            const auto f = finder.find (s + 1, level, [this, s] (float p) { part = 0.5f * ((float) s + p); return ! threadShouldExit(); });
            now[(size_t) s] = { f.shape, f.left };
        }
        if (threadShouldExit()) return;
        { const juce::ScopedLock l (lock); last = now; }
        state_ = idle;
        if (onFound) onFound();
    }

    double rate = 0.0;
    juce::AbstractFifo fifo { 16 };
    std::array<std::vector<float>, 2> buffer;
    std::atomic<int> state_ { idle }, missed { 0 };
    std::atomic<bool> ended { false };
    std::atomic<float> level { 1.0f }, near { 0.0f }, part { 0.0f };
    juce::CriticalSection lock;
    std::array<Found, 2> last;
};
