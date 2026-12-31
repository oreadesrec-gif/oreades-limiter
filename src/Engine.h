#pragma once
#include "Clipper.h"
#include "Pulses.h"
#include "Fft.h"
#include "GainSmoother.h"
#include "Ring.h"
#include "TruePeak.h"
#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

namespace limiter
{
/** Stereo mastering limiter, in one of two styles.

    Transparent: each peak is taken down by a short pulse whose spectrum the music hides,
    and the level of the music does not move. When the music does not hide enough, a slow
    reduction of the whole signal takes a part of the work (see Pulses). A clip depth lets
    the pulses take that much of each peak closer to what can be heard.

    Selective: lowers only the bands that make a peak, after an optional clipper, which
    takes the top of the highest crests, by a set depth at most (see Clipper).
    1. A linear-phase bank splits the signal into bands whose sum is the signal.
    2. At each sample whose true peak passes the ceiling, the value of every band
       at that instant is its share of the peak. The reduction goes to the bands
       with the largest shares. In mid/side, the middle and the sides of each band
       are two parts, lowered separately.
    3. output = delayed input - sum (reduction x band): with no reduction the
       output is the input, bit for bit.

    In both, a wideband true-peak stage catches what is left. Both have the same
    latency, and a change of style applies from the sample where it is made.

    The bank is the costly part, and it is only needed around a peak and while a
    band is still lowered: the rest of the time it does not run. */
class Engine
{
public:
    static constexpr int kBands = 22;
    static constexpr int kParts = 2 * kBands;   // the middle of each band, then its sides

    enum Style { transparent, selective };

    /** All aligned with the output, sample by sample. The reductions, 0..1, are for the display and
        multiply: `whole`, what the entire signal loses; `part`, what the limiter takes besides, off the
        peaks alone (transparent) or the band that loses most (selective); `clipped`, what the clip takes off the peak. */
    struct Output { const float *original[2], *driven[2], *whole, *part, *clipped; };

    void prepare (double sampleRate, int maxBlock);
    void reset() noexcept;
    int latency() const noexcept { return totalLatency; }

    void setGain (float linear) noexcept        { gainTarget = linear; }
    void setCeiling (float linear) noexcept     { ceiling = linear; }
    void setStyle (int wanted) noexcept         { style = wanted; }
    /** Transparent: how far what the limiter adds stays under the masking threshold of the
        music. 0 = 3 dB under it, the level moves the least; 1 = 15 dB under it, the purest. */
    void setSmoothness (float amount) noexcept  { smoothness = amount; }
    /** Transparent: the smooth reduction, where it takes a part. Over how long it comes before a peak (0.002 to 0.020 s) and how fast it goes. */
    void setTimes (float attackSeconds, float releaseSeconds) noexcept { attack = attackSeconds; release_ = releaseSeconds; }
    /** Selective, like all that follows but the clipper: 0 = a wideband limiter, 1 = the bands that make the peak take all they can. */
    void setSelectivity (float amount) noexcept { selectivity = amount; }
    /** What the clipper leaves of a crest at most: 1 = off, 0.5 = up to 6 dB clipped. */
    void setClip (float keep) noexcept          { clipTarget = keep; }
    /** Selective. 0 = a hard clip, 1 = a curve as deep under the clip level as the crest is over it. */
    void setClipSoftness (float amount) noexcept { clipSoftness = amount; }
    /** Selective. Seconds over the ceiling, around a crest, up to which the clipper works at
        full depth, and from which it leaves the crest to the limiter. */
    void setClipTimes (float fullUpTo, float noneFrom) noexcept { clipShort = fullUpTo; clipLong = noneFrom; }
    /** Off: a band loses the same on both channels. On: its middle and its sides
        each lose according to their own share of the peak. */
    void setMidSide (bool on) noexcept          { midSide = on; }
    /** In mid/side, which part to spare: -1 = the middle is never lowered by the
        bands, 0 = each takes its share, +1 = the sides are never lowered. */
    void setMidSideBias (float bias) noexcept   { midSideBias = bias; }
    /** How the gain comes back after a short, lone crest: a ReleaseState::Return. */
    void setReturn (int style) noexcept         { returnStyle = style; }

    /** In place, any block size up to maxBlock. The returned pointers hold the
        input before and after the gain, aligned with the output. */
    Output process (float* left, float* right, int numSamples) noexcept;

    float bandCentre (int band) const noexcept { return (float) centres[(size_t) band]; }

    /** The display readings are taken before the samples they concern come out:
        by how many samples, for each stage of the style in use. */
    struct Leads { int clip, bands, wide; };
    Leads meterLeads() const noexcept
    {
        return { style.load (std::memory_order_relaxed) == selective ? totalLatency - (clipper.delay() - Clipper::kReach) : 0, totalLatency - clipper.delay() - bankDelay - look, 0 };
    }

    // Largest reductions (0..1) since the last call. For the display. In the transparent
    // style the clip is what the pulses take off the peaks, the wideband what the whole signal loses.
    float takeBandReduction (int band) noexcept { return bandMeter[(size_t) band].exchange (0.0f, std::memory_order_relaxed); }
    float takeSideReduction (int band) noexcept { return bandMeter[(size_t) (kBands + band)].exchange (0.0f, std::memory_order_relaxed); }
    float takeClipReduction() noexcept          { return std::max (clipper.takeReduction(), peakMeter.exchange (0.0f, std::memory_order_relaxed)); }
    float takeWideReduction() noexcept          { return wideMeter.exchange (0.0f, std::memory_order_relaxed); }

private:
    static constexpr float kMaxSelective = 0.5f;   // a band never loses more than 6 dB to selectivity
    static constexpr uint32_t kAllBands = (1u << kBands) - 1;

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
    int bandRingPos = 0, emptySlots = 0;
    uint32_t blockBands = 0, nextBands = 0, wantedBands = 0;   // bands held by bandBlock and nextBlock; being computed

    std::array<Ring, 2> peaks;       // true peak after each sample of `wet`, read as it comes in; -1: not read
    int overAge = 1 << 30;           // samples since a peak above the ceiling came in
    Ring overs;                      // 1 where that peak was above the ceiling
    int soonSpan = 0, laterSpan = 0; // how far ahead the release looks: its wait, and all that is known
    int bandSoon = 0, bandLater = 0, wideSoon = 0, wideLater = 0;   // peaks above the ceiling ahead of the bands, and of the wideband stage
    int wideDoubt = 0;               // samples during which the wideband stage does not trust that count
    int restAge = 0;                 // samples since a band was last lowered
    int restSpan = 0;                // after which the smoothers hold nothing

    Pulses pulses;
    Ring theirs;                     // 1 where the sample came in under the selective style: its peaks are for the bands
    // For the display, on their way through the last stage: what the peaks lost to the pulses, how much of it for the clip, the whole signal to the smooth reduction, and the band that loses most.
    std::vector<float> peakTrail, sharedTrail, levelTrail, bandTrail;
    Ring clips;                      // what the clipper takes, as it takes it
    std::array<ReleaseState, kParts> release;
    std::array<GainSmoother, kParts> smoother;
    std::array<float, kParts> reduction {};
    TruePeak truePeak;

    int stagePos = 0, stageSize = 0, stageHold = 0;
    std::array<float, 2> stagePrev {};
    int loudAge = 1 << 30, stageLoudAge = 1 << 30;
    int plainAge = 0;                // samples since the bands last took something
    ReleaseState wideRelease;
    GainSmoother wideSmoother;

    float gain = 1.0f, clip = 1.0f;
    std::atomic<float> gainTarget { 1.0f }, ceiling { 0.891f }, selectivity { 0.6f }, clipTarget { 1.0f }, clipSoftness { 0.0f }, clipShort { 0.001f }, clipLong { 0.0035f };
    std::atomic<float> midSideBias { 0.0f };
    std::atomic<bool> midSide { false };
    std::atomic<int> style { transparent };
    std::atomic<float> smoothness { 0.25f }, attack { 0.012f }, release_ { 0.05f };
    std::atomic<int> returnStyle { ReleaseState::shortened };
    std::vector<float> outOriginal[2], outDriven[2], outWhole, outPart, outClipped;
    std::array<std::atomic<float>, kParts> bandMeter {};
    std::atomic<float> wideMeter { 0.0f }, peakMeter { 0.0f };
};
}
