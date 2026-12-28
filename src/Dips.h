#pragma once
#include "Fft.h"
#include "GainSmoother.h"
#include "Ring.h"
#include <array>
#include <memory>
#include <vector>

namespace limiter
{
/** The gain of a limiter that stays out of the way: one gain for the whole signal, made
    of short dips around the peaks and, under them, a slow and steady reduction.

    A short dip leaves the level and the balance of the music alone, but it adds
    something to it: distortion. A slow reduction adds nothing, and is heard as the level
    giving way. So the same peaks are brought down in several ways, from dips of half a
    millisecond alone to the slow reduction alone; every few milliseconds, what each
    would add is measured against the masking threshold of the music at that instant, ear
    band by ear band, and the first that stays under it by the wanted margin is taken. A
    chord with its attack hides short dips; a held note alone hides nothing, and gets a
    gain that does not move from one crest to the next.

    Each way brings every peak down on its own, so any mix of two of them does too:
    passing from one to the other never lets a peak through. */
class Dips
{
public:
    static constexpr int kWays = 7;

    /** `room`: samples between a true peak known and the instant the gain is applied. */
    void prepare (double sampleRate, int room);
    void reset() noexcept;

    /** How far under the masking threshold what the limiter adds must stay, in dB (negative). */
    void setMargin (float decibels) noexcept { margin = decibels; }

    /** `need`: reduction (0..1) wanted at the newest sample. `left` and `right` point at the
        signal `delay()` samples earlier, with span() - 1 samples before it. Returns the reduction for the sample `room` samples before the newest. */
    float process (float need, const float* left, const float* right) noexcept;

    /** Between a need and the first reduction that covers it. */
    int delay() const noexcept { return attack + shortest - 2; }
    /** Longest window read behind left and right. */
    int span() const noexcept { return size; }
    /** What is in use, from 0 (the shortest dips alone) to kWays - 1 (the slow reduction alone). For the tests. */
    float way() const noexcept { return shown; }

private:
    void begin() noexcept;
    void runUnit (int unit) noexcept;
    float audible (int which) noexcept;
    void transform (const float* reduction, std::vector<float>& re, std::vector<float>& im) noexcept;

    int size = 2048, hop = 512, apply = 0, ringSize = 0;
    int attack = 1073, shortest = 96;                      // of the slow reduction, and of the dips that go with it: in samples
    std::unique_ptr<Fft> fft;
    std::vector<float> window, frameL, frameR, frameCut;   // the frame under study: the signal, and the reduction by each way
    std::vector<float> xRe, xIm, eRe, eIm;

    int bands = 0;
    std::vector<int> edge;
    std::vector<float> spread, quiet;                      // [masked][masker], offset included
    std::array<std::vector<float>, 2> power, shape, trail, threshold;   // shape: sum of the bins in dB, to tell a tone from a noise
    float trailDecay = 0.5f;

    std::array<GainSmoother, 3> alone;                     // dips that do all the work
    std::array<GainSmoother, 3> over;                      // dips over a part of the slow reduction
    GainSmoother slowly;
    Ring needs, slow;                                      // on their way through the smoothers
    float steady = 0.0f, steadyDecay = 0.9999f;            // the slow reduction before its attack is smoothed
    int wait = 0, waiting = 0;                             // it holds from one crest to the next
    std::vector<float> cuts;                               // [sample][way]
    int pos = 0, hopPos = 0, unit = kWays + 2, needPos = 0;
    int restAge = 0, dipAge = 0;                           // samples since any reduction, and since a dip, was last above zero
    float margin = -6.0f, found = 0.0f, before = 0.0f;
    std::array<float, 4> raw {};                           // way found for the last frames, newest first
    float from = 0.0f, to = 0.0f, shown = 0.0f;
    bool trailing = false;
};
}
