#pragma once
#include <juce_graphics/juce_graphics.h>
#include <array>
#include <vector>

/** The music as a range of mountains: low notes on the left, high ones on the
    right, now in front and the past behind. What the limiter took from each
    crest stands above it, in ember.

    Drawn column by column into an image: every crest hides what is behind it,
    so each pixel is painted about once, whatever the number of crests. */
class Relief
{
public:
    static constexpr int kPoints = 150, kRidges = 30;
    static constexpr float kLow = 38.0f, kHigh = 16500.0f;   // Hz, across the whole width of a crest

    struct Light   // the colours of an hour of the day
    {
        juce::Colour skyTop, skyMiddle, skyLow, horizon, sun;
        juce::Colour far, farMiddle, nearMiddle, ground;      // the mountains, from the back to the front
        juce::Colour crest, ember, emberDeep;
        float crestAlpha;
    };
    static const Light& dusk();
    static const Light& morning();

    /** One instant: heights from 0 to 1, and what was taken from each point, in dB. */
    using Line = std::array<float, kPoints>;

    /** A new crest in front; the others step back. */
    void push (const Line& height, const Line& taken);
    /** The crest in front, while it is still being made. */
    void setFront (const Line& height, const Line& taken);
    void clear();

    /** `step`: how far the crests are on their way to the next place, 0..1.
        `horizonY` and `groundY`: where the furthest and the nearest crest stand, in pixels. */
    void draw (juce::Image&, const Light&, float step, float horizonY, float groundY, float scale);

    /** Where a frequency is on the nearest crest, 0..1 across the image (may fall outside). */
    static float place (float hz) noexcept;

private:
    struct Ridge { Line height {}, taken {}; };
    std::array<Ridge, kRidges + 1> ridges;       // 0: the front
    juce::Image sky;                             // kept: it only changes with the light and the size
    const Light* skyLight = nullptr;
    float skyHorizon = 0.0f;
    std::vector<float> tops, cuts;               // [ridge][column]
};
