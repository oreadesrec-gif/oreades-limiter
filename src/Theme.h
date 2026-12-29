#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <BinaryData.h>

/** The colours. The window is a landscape: some things stand in front of its sky,
    the settings lie on its ground. Each has its own inks, and there are two
    lights, dusk and morning. The ground is dark in both. */
namespace ui
{
struct Inks
{
    juce::Colour text, dim, line, field, bg;                    // bg: a veil, to read a label over a drawing
    juce::Colour music, cut, wide, clipped, raised;
};

/** The light chosen, for every window: kept from one session to the next. */
bool isMorning();
void setMorning (bool);

const Inks& sky();
const Inks& ground();
juce::Colour groundColour();
void drawSky (juce::Graphics&, juce::Rectangle<float>);         // the air alone, for a window without mountains

inline juce::Font font (float height, int weight = 400)
{
    static const auto light    = juce::Typeface::createSystemTypefaceFor (BinaryData::FigtreeLight_ttf,    BinaryData::FigtreeLight_ttfSize);
    static const auto regular  = juce::Typeface::createSystemTypefaceFor (BinaryData::FigtreeRegular_ttf,  BinaryData::FigtreeRegular_ttfSize);
    static const auto medium   = juce::Typeface::createSystemTypefaceFor (BinaryData::FigtreeMedium_ttf,   BinaryData::FigtreeMedium_ttfSize);
    static const auto semibold = juce::Typeface::createSystemTypefaceFor (BinaryData::FigtreeSemiBold_ttf, BinaryData::FigtreeSemiBold_ttfSize);
    return juce::Font (juce::FontOptions (weight >= 600 ? semibold : weight >= 500 ? medium : weight >= 400 ? regular : light).withPointHeight (height));
}

inline float widthOf (const juce::Font& f, const juce::String& s) { return juce::GlyphArrangement::getStringWidth (f, s); }
inline juce::String utf8 (const char* text) { return juce::String::fromUTF8 (text); }

inline juce::String number (float v, int decimals = 1)
{
    if (decimals == 0) v = std::round (v);   // else JUCE writes them all
    auto s = juce::String (std::abs (v) < 0.5f * std::pow (10.0f, (float) -decimals) ? 0.0f : v, decimals);
    return s.replace ("-", utf8 ("\xe2\x88\x92"));   // a true minus sign
}
}
