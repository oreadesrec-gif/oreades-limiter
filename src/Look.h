#pragma once
#include "Theme.h"

/** The look shared by the plugin and the application. One for what stands in
    front of the sky, one for what lies on the ground. */
class LimiterLook : public juce::LookAndFeel_V4
{
public:
    explicit LimiterLook (bool inFrontOfTheSky);
    void refresh();                                   // after the light has changed
    const ui::Inks& inks() const { return onSky ? ui::sky() : ui::ground(); }
    static const ui::Inks& of (const juce::Component&);

    void drawLinearSlider (juce::Graphics&, int, int, int, int, float, float, float, juce::Slider::SliderStyle, juce::Slider&) override;
    void drawToggleButton (juce::Graphics&, juce::ToggleButton&, bool, bool) override;
    juce::Label* createSliderTextBox (juce::Slider&) override;
    juce::Slider::SliderLayout getSliderLayout (juce::Slider&) override;
    juce::Font getTextButtonFont (juce::TextButton&, int) override;
    juce::Font getPopupMenuFont() override;
    void drawPopupMenuBackground (juce::Graphics&, int, int) override;
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool, bool) override;
    void drawTableHeaderBackground (juce::Graphics&, juce::TableHeaderComponent&) override;
    void drawTableHeaderColumn (juce::Graphics&, juce::TableHeaderComponent&, const juce::String&, int, int, int, bool, bool, int) override;
private:
    const bool onSky;
};

/** A few words to choose from: in a box, or as words with a line under the one chosen. */
class Choices : public juce::Component
{
public:
    Choices (juce::StringArray names, juce::StringArray tips, bool asWords = false);
    void setIndex (int);                       // says nothing to onChange
    int index() const noexcept { return chosen; }
    int idealWidth() const;                    // as words
    void resized() override;
    void paint (juce::Graphics&) override;
    std::function<void()> onChange;
private:
    struct Choice : juce::Button
    {
        Choice (const juce::String& n, bool w) : juce::Button (n), word (w) {}
        void paintButton (juce::Graphics&, bool, bool) override;
        const bool word;
    };
    static constexpr int kGap = 24;
    const bool words;
    juce::OwnedArray<Choice> buttons;
    int chosen = 0;
};

/** A setting that matters: its name, its value in large figures, a thin line to slide on. */
class Fader : public juce::Component, private juce::Slider::Listener
{
public:
    enum Tint { ember, leaf };
    Fader (juce::String name, juce::String unit, float figureHeight, Tint = ember);
    ~Fader() override { slider.removeListener (this); }
    /** After an attachment has set its own: the figure alone, the unit is drawn next to it. */
    void showFigure (int decimals);
    void setName (juce::String n, juce::String u) { name = std::move (n); unit = std::move (u); repaint(); }
    void paint (juce::Graphics&) override;
    void resized() override { slider.setBounds (getLocalBounds().withTrimmedTop (head())); }
    juce::Slider slider;
    static float figureOf (const juce::Slider&);       // 0: a small slider
private:
    void sliderValueChanged (juce::Slider*) override { repaint(); }
    int head() const { return getHeight() < 70 ? 0 : 18; }   // short of room, the figure goes before the name
    juce::String name, unit;
    const float figure;
};

/** Dusk or morning. */
class LightButton : public juce::Button
{
public:
    LightButton() : juce::Button ("Light") { setTooltip ("Dusk or morning light"); setWantsKeyboardFocus (false); }
    void paintButton (juce::Graphics&, bool, bool) override;
};

namespace ui
{
/** The ground of a group of settings, with its place in the path of the signal. */
void drawCard (juce::Graphics&, juce::Rectangle<int>, const juce::String& number, const juce::String& title);
constexpr int kCardHead = 30, kCardPad = 12;
}
