#pragma once
#include "GainSmoother.h"
#include "Masking.h"
#include "Ring.h"
#include <array>
#include <memory>
#include <vector>

namespace limiter
{
/** The peaks taken down by something the music hides.

    A gain that dips around a peak lowers everything that sounds at that instant, and
    leaves its trace all over the spectrum. Here each crest over the ceiling has a short
    pulse subtracted from it instead, ten milliseconds long and with the spectrum of what
    the music masks at that instant: it has its strength where the ear is busy, and next
    to nothing where it would be heard. The sizes of the pulses are found together, crest
    by crest and several times over, so that the sum just touches the ceiling (after
    Defraene et al., perception-based clipping). The level of the music does not move.

    When the pulses alone would come too close to being heard, a smooth reduction of the
    level takes a part of the work: a quarter, half, three quarters or all of it. The
    five ways are worked out side by side; every ten milliseconds, what each adds is
    measured against the masking threshold and the first that stays under it by the
    wanted margin is taken. It is measured twice: over 43 ms, as fine as the ear tells
    notes apart, and over 5 ms, as fine as it tells instants apart. The sparser the music,
    the more the second one matters: a pulse that hides in a chord may still show just
    before the attack that called for it. A held note alone hides nothing: it gets the
    smooth reduction alone, and stays a pure note.

    Each way brings every peak down on its own, so any mix of two of them does too:
    passing from one to the other never lets a peak through. The pulses are found for
    each channel; the smooth reduction is the same for both. */
class Pulses
{
public:
    static constexpr int kWays = 5;

    /** `room`: samples between the instant a sample comes in and the one its reduction is wanted. */
    void prepare (double sampleRate, int room);
    /** The least it can do with. */
    static int roomNeeded (double sampleRate) noexcept { return kDelay * hopAt (sampleRate); }
    void reset() noexcept;

    /** How far under the masking threshold what the limiter adds must stay, in dB (negative). */
    void setMargin (float decibels) noexcept { margin = decibels; }

    /** The clipping: up to this much of each peak (1 = none, 0.5 = 6 dB) is left to the pulses
        without asking for the margin, as long as they stay under the threshold itself. */
    void setClip (float keep) noexcept { clip = keep; }

    /** The smooth reduction, in seconds: over how long it comes, before the peak, and how fast it goes. */
    void setTimes (float attackSeconds, float releaseSeconds) noexcept;

    /** One sample: the signal, the reduction (0..1) wanted there for both channels, and the
        height to stay under. Gives what to subtract from the sample of `room` ago. */
    struct Taken { float left = 0.0f, right = 0.0f, peak = 0.0f, level = 0.0f, clipped = 0.0f; };   // 0..1, for the display. level: what the whole signal loses; peak: what the peak there loses besides; clipped: the part of that which it would have lost to the level without the clip
    Taken process (float left, float right, float need, float target) noexcept;

    /** What is in use, from 0 (the pulses alone) to kWays - 1 (the smooth reduction alone). For the tests. */
    float way() const noexcept { return shown; }

private:
    static constexpr int kPulsed = kWays - 1, kTaps = 32;
    static constexpr int kSpan = 11;                       // hops kept
    static constexpr int kFrames = 6;
    static constexpr int kDelay = 9;                       // hops
    static int hopAt (double sampleRate) noexcept          // 11 ms at 48 kHz
    {
        int n = 512;
        for (double r = 50000.0; sampleRate > r; r *= 2.0) n *= 2;
        return n;
    }
    enum { hear, sculpt, solveFirst, studyFirst = solveFirst + 2 * kPulsed, allDone = studyFirst + kPulsed };

    void turn() noexcept;
    void runUnit (int) noexcept;
    void sculptPulses() noexcept;
    void solve (int way, int channel) noexcept;
    void study (int way) noexcept;
    int at (int hopsBack) const noexcept { return (kSpan - 1 - hopsBack) * hop; }   // of a hop boundary, in the arrays kept at the sample rate
    Masking::Frame& frame (int hopsBack) noexcept { return frames[(size_t) ((turns - hopsBack + 8 * kFrames) % kFrames)]; }   // centred there

    int hop = 512, size = 2048, fine = 4, reach = 1024;    // reach: of a pulse, each side, in fine points
    int attack = 990;                                      // the longest one: what the smooth reduction comes in, and what it waits before
    Masking masking, closely;                              // over a frame, and over the length of an attack
    std::array<Masking::Frame, 4> moments;                 // of the second one, over a hop
    std::array<std::array<float, 2>, kPulsed> closest {};  // what each way adds by that measure, over the last two hops
    int brief = 256;
    float moment (int way) noexcept;
    std::array<Masking::Frame, kFrames> frames;
    std::unique_ptr<Fft> shaper;
    std::vector<float> shaperRe, shaperIm, taper, up;      // up: the points between two samples, [phase][tap]
    std::vector<int> bandBelow;                            // of each bin of the shaper, and how far to the next
    std::vector<float> bandAlong, top;
    std::array<std::array<std::vector<float>, 2>, kFrames> pulse;

    std::array<std::vector<float>, 2> signal;              // at the sample rate, the last kSpan hops
    std::vector<float> wanted, under;                      // the need, and the smooth reduction
    std::array<std::array<std::vector<float>, 2>, kPulsed> sum;     // of the pulses, at the sample rate
    std::array<std::array<std::vector<float>, 2>, kPulsed> left;    // what is left of the signal, on the fine grid: three hops
    std::array<std::array<std::vector<float>, 2>, kPulsed> height;  // of the pulse at each fine point
    std::array<std::array<std::vector<int>, 2>, kPulsed> crests;    // where it is not zero
    std::array<std::vector<float>, 2> points;              // the signal on the fine grid: the newest hop of `left`
    std::vector<float> takenL, takenR;

    Ring early[3];                                         // makes up for the room that is not needed
    int spare = 0, sparePos = 0;
    GainSmoother slowly;
    float steady = 0.0f, steadyDecay = 0.9999f;            // the smooth reduction before its attack is smoothed
    std::vector<float> asked;                              // the last of it, for when the attack changes
    int askedPos = 0, coming = 0;                          // coming: the attack in use, in samples
    float leap = 0.0f, leapDecay = 0.99f;                  // from one attack to another without a step
    float attackSeconds = 0.012f, releaseSeconds = 0.05f, releaseNow = 0.0f, fall = 0.5f;
    double rate = 48000.0;
    void newTimes() noexcept;
    int wait = 0, waiting = 0;                             // it holds from one crest to the next
    float level = 0.9f;

    int hopPos = 0, unit = allDone, turns = 0;
    int needAge = 1 << 29, slowAge = 1 << 29;              // samples since either was last above zero
    bool working = false;
    float margin = -9.0f, clip = 1.0f, found = 0.0f, nearly = 0.0f, before = 0.0f;
    struct Course { std::array<float, 3> raw {}; float from = 0.0f, to = 0.0f; void next (float wayFound, float fall) noexcept; };   // raw: the way found for the last frames, newest first
    Course course, unclipped;                              // the one in use, and the one there would be without the clip: for the display
    float plain = 0.0f, shown = 0.0f;
};
}
