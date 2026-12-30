#pragma once
#include "Ring.h"
#include <atomic>
#include <cstdint>
#include <vector>

namespace limiter
{
/** A master recorded on tape and played back, ahead of the limiter: grain, for
    those who want some. Two machines, each with its tape, after what is published:

    vintage: a tube machine of the early sixties, after the manual of the Studer
    C37. Under 2 % of distortion in all at 320 nWb/m, of which under 0.1 % in the
    tubes; +1 and -2 dB from 30 Hz to 15 kHz; +-0.075 % of flutter at 15 ips.
    modern: a transistor machine of the late seventies, after what Ampex said of
    the ATR-100 (third harmonic under 0.3 % at 370 nWb/m), a response measured by
    Jack Endino on an ATR-102, and the data sheet of the SM911 for how the
    distortion grows from there (1 % at +9 dB, 3 % at +12.5 dB).

    Both are taken at these limits: a machine in good order is cleaner. Not
    published there, and chosen: how much the noise that rides on the music
    amounts to, how early the highs saturate, the flutter of the modern one. Not
    made: hiss, print-through, the leak from one track to the other.

    The tape bends the signal along a curve that always rises and levels off. The
    highs are raised before it and lowered after, so they saturate first. What the
    curve adds is worked out at 4 times the rate and laid over the signal, which
    does not go through the resampling. */
class Tape
{
public:
    enum Machine { off, vintage, modern };

    void prepare (double sampleRate);
    void reset() noexcept;
    /** The same for both machines, with flutter or without. */
    int latency() const noexcept { return centre + (times > 1 ? kReach : 0); }

    /** `level`: how far over 320 nWb/m a peak at full scale is recorded, linear. Faded to, all three, in a few hundredths of a second. */
    void set (Machine, float level, bool flutter) noexcept;
    /** In place. */
    void process (float* left, float* right, int n) noexcept;

    /** Highest peak recorded since the last call, as a part of 320 nWb/m. */
    float takePeak() noexcept { return peak.exchange (0.0f); }

    /** The curve of the tape, for a signal in parts of 320 nWb/m. */
    static float curve (Machine, float) noexcept;

private:
    static constexpr int kReach = 64, kMost = 4, kChunk = 128, kWide = 32, kSteps = 256;

    struct Biquad
    {
        double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0, x[2] {}, y[2] {};
        float process (float) noexcept;
        void clear() noexcept { x[0] = x[1] = y[0] = y[1] = 0.0; }
    };
    /** Noise that falls by 3 dB per octave between two frequencies, of a level of 1. */
    struct Pink
    {
        static constexpr int kPoles = 4;
        double pole[kPoles] {}, gain[kPoles] {}, state[kPoles] {}, last = 0.0, lastPole = 0.0;
        uint64_t seed = 1;
        void prepare (double low, double high, double rate);
        void reset (uint64_t s) noexcept;
        double shape (double white) noexcept;
        double next() noexcept;
    };
    /** One machine at work. */
    struct Deck
    {
        Machine machine = vintage;
        Ring in[2], bent[2], played[2];
        int inAt = 0, bentAt = 0, playedAt = 0;
        double bx[2] {}, by[2] {}, dx[2] {}, dy[2] {};   // the raising of the highs, and its undoing
        double b0 = 1.0, b1 = 0.0, a1 = 0.0, undo = 1.0;
        Biquad response[2][4];
        int filters = 0;
        Pink ride[2], drift;
        double moved = 0.0;                              // of the tape, samples
        float even = 0.0f, riding = 0.0f, speed = 0.0f;
        void clear() noexcept;
    };
    void load (Deck&, Machine);
    void run (Deck&, const float* const* in, float* const* out, const float* levels, const float* flutters, int n) noexcept;

    double rate = 48000.0;
    int times = 4, centre = 0;
    std::vector<float> up;       // by point between two samples, then by tap
    std::vector<float> down;
    std::vector<float> between;  // to read between two samples: by step, then by tap
    Deck decks[3];               // by machine; the first is never used
    double leak = 0.0;
    float glide = 0.0f, fadeStep = 0.0f;
    float level = 1.0f, levelTo = 1.0f, flutter = 0.0f, flutterTo = 0.0f, fade = 1.0f;
    Machine now = vintage, before = vintage;
    bool fresh = true;
    std::atomic<float> peak { 0.0f };
};
}
