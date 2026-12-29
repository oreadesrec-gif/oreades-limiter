#pragma once
#include "Fft.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <memory>
#include <vector>

namespace limiter
{
/** A filter that changes no level at any frequency, only when each one comes: the
    crests of a recording are then built differently, and fewer of them pass the
    ceiling. There is no shape that suits every work: it is found for each.

    `values` are a delay at each of kKnots frequencies, as a part (-1..1) of the
    longest one allowed there, then a turn of the phase, the same at all frequencies,
    in half turns. */
struct PhaseShape
{
    static constexpr int kKnots = 10, kValues = kKnots + 1;

    /** gentle: no two frequencies move apart by more than the lowest average threshold of a published listening test (0.56 ms, 500 Hz to 4 kHz, on
        artificial pulses: Liski, Mäkivirta and Välimäki 2021), and the phase is not turned.
        full: up to the thresholds of Blauert and Laws (1978), and any turn. It can be heard on sharp attacks. */
    enum Strength { off, gentle, full };

    int strength = off;
    std::array<float, kValues> values {};

    bool flat() const noexcept
    {
        if (strength == off) return true;
        for (float v : values) if (std::abs (v) > 0.0f) return false;
        return true;
    }
    bool operator== (const PhaseShape&) const = default;

    static float frequency (int knot) noexcept;
    /** Longest delay allowed there, seconds, either way. */
    static float bound (int strength, int knot) noexcept;
    /** What each value, at 1, does to the phase at this frequency, radians. */
    static void basis (int strength, const std::vector<double>& frequencies, std::array<std::vector<double>, kValues>& out);
};

/** Applies a shape to a stereo signal as it comes. Off or flat, it is a plain delay. */
class PhaseFilter
{
public:
    /** The filter, ready to be used: takes a few milliseconds to work out, so never on the audio thread. */
    struct Response { std::vector<float> re, im; };
    static Response design (const PhaseShape&, double sampleRate);
    static int length (double sampleRate) noexcept;     // of the filter, samples

    void prepare (double sampleRate);
    void reset() noexcept;
    int latency() const noexcept { return taps / 2 + part; }
    /** The next response, faded to over a fiftieth of a second. Not while process() runs. The one it replaces is left in `r`. */
    void set (Response& r) noexcept { std::swap (waiting, r); pending = true; }
    /** In place. */
    void process (float* left, float* right, int n) noexcept;

private:
    static constexpr int kParts = 16;
    void runPart() noexcept;
    void convolve (const Response&, std::vector<float>& re, std::vector<float>& im) noexcept;

    int taps = 4096, part = 256, at = 0, newest = 0, fade = 0;
    std::unique_ptr<Fft> fft;
    Response current, next, waiting;
    bool pending = false;
    std::vector<float> in[2], out[2], pastRe, pastIm, re, im, re2, im2;
};

/** Finds the shape that leaves the least over the ceiling, on the loudest pieces of a recording. */
class PhaseFinder
{
public:
    static constexpr int kPiece = 8192, kEdge = 1024, kStep = kPiece - 2 * kEdge;   // at 44.1 or 48 kHz; a piece is longer at higher rates, by factor()

    explicit PhaseFinder (double sampleRate, double seconds = 30.0);
    int factor() const noexcept { return times; }
    int pieceLength() const noexcept { return kPiece * times; }
    int step() const noexcept { return kStep * times; }        // from one piece to the next

    /** Keeps the piece if it is one of those that press most on the ceiling: how much passes half of `level`. */
    void add (const float* left, const float* right, float level);
    int pieces() const noexcept { return (int) kept.size(); }

    struct Found { PhaseShape shape; double left = 1.0; };     // what is left over the ceiling, as a part of what there was
    /** `level` is the ceiling over the gain. Returns a flat shape where there is nothing to gain. */
    Found find (int strength, float level, const std::function<bool (float)>& progress = {}) const;

    /** What passes `level` in one piece, without the shape and with it: to check a whole file. */
    void weigh (const float* left, const float* right, float level, const PhaseShape&, double& before, double& after);

private:
    struct Piece { double score; std::vector<float> re, im; };
    void read (const float* left, const float* right, Piece&) const;
    double slope (const std::array<double, PhaseShape::kValues>&, const std::vector<const Piece*>&, float level, std::array<double, PhaseShape::kValues>*, Fft&) const;
    void prepareShape (int strength) const;

    double rate;
    int times = 1;
    size_t most;
    std::vector<Piece> kept;
    std::unique_ptr<Fft> big;
    mutable int ready = -1;
    mutable std::array<std::vector<double>, PhaseShape::kValues> basis;
};
}
