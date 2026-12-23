#pragma once
#include "Fft.h"
#include "GainSmoother.h"
#include "TruePeak.h"
#include <array>
#include <atomic>
#include <memory>
#include <vector>

namespace limiter
{
/** Stereo mastering limiter that lowers only the bands that make a peak.

    1. A linear-phase bank splits the signal into bands whose sum is the signal.
    2. At each sample whose true peak passes the ceiling, the value of every band
       at that instant is its share of the peak. The reduction goes to the bands
       with the largest shares.
    3. output = delayed input - sum (reduction x band): with no reduction the
       output is the input, bit for bit.
    4. A wideband true-peak stage catches what is left. */
class Engine
{
public:
    static constexpr int kBands = 22;

    struct Output { const float *original[2], *driven[2]; };

    void prepare (double sampleRate, int maxBlock);
    void reset() noexcept;
    int latency() const noexcept { return totalLatency; }

    void setGain (float linear) noexcept        { gainTarget = linear; }
    void setCeiling (float linear) noexcept     { ceiling = linear; }
    /** 0 = a wideband limiter, 1 = the bands that make the peak take all they can. */
    void setSelectivity (float amount) noexcept { selectivity = amount; }

    /** In place, any block size up to maxBlock. The returned pointers hold the
        input before and after the gain, aligned with the output. */
    Output process (float* left, float* right, int numSamples) noexcept;

    float bandCentre (int band) const noexcept { return (float) centres[(size_t) band]; }

    // Largest reductions (0..1) since the last call. For the display.
    float takeBandReduction (int band) noexcept { return bandMeter[(size_t) band].exchange (0.0f, std::memory_order_relaxed); }
    float takeWideReduction() noexcept          { return wideMeter.exchange (0.0f, std::memory_order_relaxed); }

private:
    static constexpr float kMaxSelective = 0.5f;   // a band never loses more than 6 dB to selectivity

    void designBands();
    void startBlock() noexcept;
    void runUnit (int unit) noexcept;
    void share (const float* x, const float* bands, float peak, float target) noexcept;

    struct Ring   // written twice, so any window can be read in one piece
    {
        std::vector<float> data;
        int size = 0;
        void prepare (int s) { size = s; data.assign ((size_t) s * 2, 0.0f); }
        void clear() noexcept { std::fill (data.begin(), data.end(), 0.0f); }
        void write (int pos, float v) noexcept { data[(size_t) pos] = data[(size_t) (pos + size)] = v; }
        /** Points at the sample written `age` samples ago (0 = just now), with at least `age` valid after it. */
        const float* at (int pos, int age) const noexcept { int p = pos - age; if (p < 0) p += size; return data.data() + p; }
    };

    double rate = 48000.0;
    int block = 1024, fftSize = 8192, half = 2048, look = 672, bankDelay = 3072, totalLatency = 0;
    std::unique_ptr<Fft> fft;
    std::vector<std::vector<float>> response;
    std::array<double, kBands> centres {};
    std::vector<float> specRe, specIm, workRe, workIm;

    std::array<Ring, 2> dry, wet, stage;
    int ringSize = 0, pos = 0, blockPos = 0, unitsDone = kBands + 1;
    std::vector<float> bandBlock;    // [sample][channel][band], the block being read
    std::vector<float> nextBlock;    // the same, being computed
    std::vector<float> bandRing;     // [sample][channel][band], delayed by the look-ahead
    int bandRingPos = 0;

    std::array<ReleaseState, kBands> release;
    std::array<GainSmoother, kBands> smoother;
    std::array<float, kBands> reduction {};
    TruePeak truePeak;

    int stagePos = 0, stageSize = 0, stageHold = 0;
    std::array<float, 2> stagePrev {}, bankPrev {};
    int loudAge = 1 << 30, stageLoudAge = 1 << 30;
    ReleaseState wideRelease;
    GainSmoother wideSmoother;

    float gain = 1.0f;
    std::atomic<float> gainTarget { 1.0f }, ceiling { 0.891f }, selectivity { 0.6f };
    std::vector<float> outOriginal[2], outDriven[2];
    std::array<std::atomic<float>, kBands> bandMeter {};
    std::atomic<float> wideMeter { 0.0f };
};
}
