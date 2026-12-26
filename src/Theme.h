#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <BinaryData.h>

namespace ui
{
const juce::Colour bg { 0xff11191b }, field { 0xff162124 }, line { 0xff27363a }, text { 0xffe6edeb },
                   dim { 0xff8aa0a2 }, music { 0xff6d9ea1 }, cut { 0xffff8358 }, wide { 0xfff2c879 }, clipped { 0xffc3a6f2 }, raised { 0xffa3d28f };

inline juce::Font font (float height, int weight = 400)
{
    static const auto regular  = juce::Typeface::createSystemTypefaceFor (BinaryData::FigtreeRegular_ttf,  BinaryData::FigtreeRegular_ttfSize);
    static const auto medium   = juce::Typeface::createSystemTypefaceFor (BinaryData::FigtreeMedium_ttf,   BinaryData::FigtreeMedium_ttfSize);
    static const auto semibold = juce::Typeface::createSystemTypefaceFor (BinaryData::FigtreeSemiBold_ttf, BinaryData::FigtreeSemiBold_ttfSize);
    return juce::Font (juce::FontOptions (weight >= 600 ? semibold : weight >= 500 ? medium : regular).withPointHeight (height));
}

inline juce::String utf8 (const char* text) { return juce::String::fromUTF8 (text); }

inline juce::String number (float v, int decimals = 1)
{
    auto s = juce::String (std::abs (v) < 0.5f * std::pow (10.0f, (float) -decimals) ? 0.0f : v, decimals);
    return s.replace ("-", utf8 ("\xe2\x88\x92"));   // a true minus sign
}
}
