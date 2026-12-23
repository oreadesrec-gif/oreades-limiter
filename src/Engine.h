#pragma once
#include "Clipper.h"
#include "Fft.h"
#include "GainSmoother.h"
#include "Ring.h"
#include "TruePeak.h"
#include <array>
#include <atomic>
#include <memory>
#include <vector>

namespace limiter
{
/** Stereo mastering limiter that lowers only the bands that make a peak.

    0. An optional clipper takes the top of each crest, by a set depth at most.
    1. A linear-phase bank splits the signal into bands whose sum is the signal.
    2. At each sample whose true peak passes the ceiling, the value of every band
       at that instant is its share of the peak. The reduction goes to the bands
       with the largest shares. In mid/side, the middle and the sides of each band
       are two parts, lowered separately.
    3. output = delayed input - sum (reduction x band): with no reduction the
       output is the input, bit for bit.
    4. A wideband true-peak stage catches what is left. */
class Engine
{
public:
    static constexpr int kBands = 22;
    static constexpr int kParts = 2 * kBands;   // the middle of each band, then its sides

    struct Output { const float *original[2], *driven[2]; };

    void prepare (double sampleRate, int maxBlock);
    void reset() noexcept;
    int latency() const noexcept { return totalLatency; }

    void setGain (float linear) noexcept        { gainTarget = linear; }
    void setCeiling (float linear) noexcept     { ceiling = linear; }
    /** 0 = a wideband limiter, 1 = the bands that make the peak take all they can. */
    void setSelectivity (float amount) noexcept { selectivity = amount; }
    /** What the clipper leaves of a crest at most: 1 = off, 0.5 = up to 6 dB clipped. */
    void setClip (float keep) noexcept          { clipTarget = keep; }
    /** Off: a band loses the same on both channels. On: its middle and its sides
        each lose according to their own share of the peak. */
    void setMidSide (bool on) noexcept          { midSide = on; }

    /** In place, any block size up to maxBlock. The returned pointers hold the
        input before and after the gain, aligned with the output. */
    Output process (float* left, float* right, int numSamples) noexcept;

    float bandCentre (int band) const noexcept { return (float) centres[(size_t) band]; }

    // Largest reductions (0..1) since the last call. For the display.
    float takeBandReduction (int band) noexcept { return bandMeter[(size_t) band].exchange (0.0f, std::memory_order_relaxed); }
    float takeSideReduction (int band) noexcept { return bandMeter[(size_t) (kBands + band)].exchange (0.0f, std::memory_order_relaxed); }
    float takeClipReduction() noexcept          { return clipper.takeReduction(); }
    float takeWideReduction() noexcept          { return wideMeter.exchange (0.0f, std::memory_order_relaxed); }

private:
    static constexpr float kMaxSelective = 0.5f;   // a band never loses more than 6 dB to selectivity

    void designBands();
    void startBlock() noexcept;
    void runUnit (int unit) noexcept;
    void share (int channel, float sample, const float* bands, float peak, float target) noexcept;

    double rate = 48000.0;
    int block = 1024, fftSize = 8192, half = 2048, look = 672, bankDelay = 3072, totalLatency = 0;
    std::unique_ptr<Fft> fft;
    std::vector<std::vector<float>> response;
    std::array<double, kBands> centres {};
    std::vector<float> specRe, specIm, workRe, workIm;

    Clipper clipper;
    std::array<Ring, 2> dry, pre, wet, stage;   // input; with the gain; clipped; after the bands
    int ringSize = 0, pos = 0, blockPos = 0, unitsDone = kBands + 1;
    std::vector<float> bandBlock;    // [sample][channel][band], the block being read
    std::vector<float> nextBlock;    // the same, being computed
    std::vector<float> bandRing;     // [sample][channel][band], delayed by the look-ahead
    int bandRingPos = 0;

    std::array<ReleaseState, kParts> release;
    std::array<GainSmoother, kParts> smoother;
    std::array<float, kParts> reduction {};
    TruePeak truePeak;

    int stagePos = 0, stageSize = 0, stageHold = 0;
    std::array<float, 2> stagePrev {}, bankPrev {};
    int loudAge = 1 << 30, stageLoudAge = 1 << 30;
    ReleaseState wideRelease;
    GainSmoother wideSmoother;

    float gain = 1.0f, clip = 1.0f;
    std::atomic<float> gainTarget { 1.0f }, ceiling { 0.891f }, selectivity { 0.6f }, clipTarget { 1.0f };
    std::atomic<bool> midSide { false };
    std::vector<float> outOriginal[2], outDriven[2];
    std::array<std::atomic<float>, kParts> bandMeter {};
    std::atomic<float> wideMeter { 0.0f };
};
}
