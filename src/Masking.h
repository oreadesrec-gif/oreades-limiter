#pragma once
#include "Fft.h"
#include <array>
#include <memory>
#include <vector>

namespace limiter
{
/** What the music hides, frame by frame: the level under which something added to it is
    not heard, in each ear band of each channel.

    Bands one ERB wide; masking spreads 27 dB per bark downwards and 12 upwards, under an
    offset of 3 dB in the low bands and up to 6 in the high ones, from levels weighted by
    the sensitivity of the ear (all three as PEAQ does): a low note does not hide its own
    harmonics, which are heard much better than it is. A tone hides less than a noise. */
class Masking
{
public:
    /** The spectrum of a frame, both channels in one, and what it hides. */
    struct Frame
    {
        std::vector<float> re, im;
        std::array<std::vector<float>, 2> power, threshold;
        std::array<std::vector<float>, 2> shade;      // the threshold there would be for an ear that hears the highest notes as well as the others: it follows the music down, where the ear gives up
        bool known = false;
    };

    void prepare (double sampleRate, int frameSize, int hop);
    void prepare (Frame&) const;
    /** The next frame does not follow the last one: nothing is left ringing in the ear. */
    void forget() noexcept { trailing = false; }

    /** `left` and `right`: frameSize samples. */
    void listen (const float* left, const float* right, Frame&) noexcept;
    /** What is taken away from that frame, in dB over the threshold in the band where it is
        most exposed. A band that merely loses some level has nothing added to it: only the
        part of the change that is not the band itself, lowered, counts. */
    float audible (const float* left, const float* right, const Frame&) noexcept;

    int bands() const noexcept { return count; }
    int width (int band) const noexcept { return edge[(size_t) band + 1] - edge[(size_t) band]; }   // in bins
    /** Middle of a band, in ERB. */
    double place (int band) const noexcept { return places[(size_t) band]; }
    static double erb (double hz);

private:
    static constexpr int kLowBins = 14;                   // 330 Hz: up to there a band is a bin or two
    void transform (const float* left, const float* right, std::vector<float>& re, std::vector<float>& im) noexcept;

    int size = 2048, count = 0, high = 0;                 // high: the first band where the shade is not the threshold
    std::unique_ptr<Fft> fft;
    std::vector<float> window, eRe, eIm, quiet, spread, close;   // spread: [masked][masker], offset included. close: the same for the shade
    std::vector<int> edge;
    std::vector<double> places;
    std::array<std::vector<float>, 2> trail;
    std::vector<float> hiding;                            // what a band has to hide others with
    std::vector<float> shape;                             // sum of the bins in dB, to tell a tone from a noise
    std::array<float, 2 * kLowBins> leak {};              // of a bin into another, by distance: what a window leaves of a low note where it is not
    float trailDecay = 0.5f;
    bool trailing = false;
};
}
