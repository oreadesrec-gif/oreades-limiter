#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "Theme.h"

/** The look shared by the plugin and the application: knobs, small sliders, switches. */
class LimiterLook : public juce::LookAndFeel_V4
{
public:
    LimiterLook();
    void drawRotarySlider (juce::Graphics&, int, int, int, int, float, float, float, juce::Slider&) override;
    void drawLinearSlider (juce::Graphics&, int, int, int, int, float, float, float, juce::Slider::SliderStyle, juce::Slider&) override;
    void drawToggleButton (juce::Graphics&, juce::ToggleButton&, bool, bool) override;
    juce::Label* createSliderTextBox (juce::Slider&) override;
    juce::Slider::SliderLayout getSliderLayout (juce::Slider&) override;
};
