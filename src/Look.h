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
    juce::Font getTextButtonFont (juce::TextButton&, int) override;
    juce::Font getPopupMenuFont() override;
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool, bool) override;
    void drawTableHeaderBackground (juce::Graphics&, juce::TableHeaderComponent&) override;
    void drawTableHeaderColumn (juce::Graphics&, juce::TableHeaderComponent&, const juce::String&, int, int, int, bool, bool, int) override;
};

/** A few words to choose from. */
class Choices : public juce::Component
{
public:
    Choices (juce::StringArray names, juce::StringArray tips);
    void setIndex (int);                       // says nothing to onChange
    int index() const noexcept { return chosen; }
    void setChosenColours (juce::Array<juce::Colour> c) { colours = std::move (c); repaint(); }   // one per word; none: a plain highlight
    void resized() override;
    void paint (juce::Graphics&) override;
    std::function<void()> onChange;
private:
    struct Choice : juce::Button
    {
        Choice (const juce::String& n) : juce::Button (n) {}
        void paintButton (juce::Graphics&, bool, bool) override;
    };
    juce::OwnedArray<Choice> buttons;
    juce::Array<juce::Colour> colours;
    int chosen = 0;
};

namespace ui
{
/** The ground of a group of settings, with its place in the path of the signal. */
void drawCard (juce::Graphics&, juce::Rectangle<int>, const juce::String& number, const juce::String& title);
constexpr int kCardHead = 30, kCardPad = 12;
}
