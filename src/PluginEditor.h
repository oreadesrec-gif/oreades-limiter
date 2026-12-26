#pragma once
#include "PluginProcessor.h"
#include "Theme.h"
#include "Fft.h"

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

/** Spectrum entering the limiter, and what is being taken from it. */
class SpectrumView : public juce::Component
{
public:
    explicit SpectrumView (LimiterProcessor&);
    void refresh();
    void paint (juce::Graphics&) override;

    /** Reductions in dB, positive. */
    float selectiveDb() const { return mostSelective; }
    float wideDb() const      { return wideNow; }
    float clipDb() const      { return clipNow; }

private:
    float xFor (float hz) const;
    static constexpr int kSize = 8192, kPoints = 240;
    LimiterProcessor& processor;
    limiter::Fft fft { kSize };
    std::vector<float> history = std::vector<float> (kSize), re, im, window;
    std::array<float, kPoints> level;
    std::array<float, limiter::Engine::kBands> bands {}, sides {};
    float wideShown = 0.0f, wideNow = 0.0f, mostSelective = 0.0f, clipNow = 0.0f;
    int writePos = 0;
};

/** Reduction over the last seconds. */
class HistoryView : public juce::Component
{
public:
    void add (float selectiveDb, float wideDb, float clipDb);
    void paint (juce::Graphics&) override;
private:
    static constexpr int kPoints = 360;
    std::array<float, kPoints> selective {}, wide {}, clip {};
    int pos = 0;
};

class MeterView : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit MeterView (LimiterProcessor&);
    void refresh();
    void paint (juce::Graphics&) override;
    void mouseUp (const juce::MouseEvent&) override;
private:
    LimiterProcessor& processor;
    float shown[2] { -100.0f, -100.0f }, peakMax = -100.0f;
};

class ListenSwitch : public juce::Component
{
public:
    explicit ListenSwitch (LimiterProcessor&);
    void resized() override;
    void paint (juce::Graphics&) override;
    std::function<void()> onChange;
private:
    struct Choice : juce::Button
    {
        Choice (const juce::String& n) : juce::Button (n) {}
        void paintButton (juce::Graphics&, bool, bool) override;
    };
    LimiterProcessor& processor;
    juce::OwnedArray<Choice> choices;
};

/** How the gain comes back after a short, lone crest: a saved setting with three choices. */
class ReturnSwitch : public juce::Component
{
public:
    explicit ReturnSwitch (LimiterProcessor&);
    void resized() override;
    void paint (juce::Graphics&) override;
private:
    struct Choice : juce::Button
    {
        Choice (const juce::String& n) : juce::Button (n) {}
        void paintButton (juce::Graphics&, bool, bool) override;
    };
    juce::OwnedArray<Choice> choices;
    juce::ParameterAttachment link;
};

class LimiterEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit LimiterEditor (LimiterProcessor&);
    ~LimiterEditor() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    void refresh();

private:
    void timerCallback() override { refresh(); }
    struct Knob
    {
        juce::Slider slider;
        juce::Label name, hint;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> link;
    };
    struct Fine   // a small setting under a knob
    {
        juce::Slider slider;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> link;
    };

    LimiterProcessor& processor;
    LimiterLook look;
    SpectrumView spectrum;
    HistoryView history;
    MeterView meters;
    ListenSwitch listen;
    juce::ToggleButton equal, midSide;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> midSideLink;
    std::array<Knob, 4> knobs;
    Fine softness, spared;
    juce::Label softnessName, returnName;
    ReturnSwitch returnStyle;
    juce::TooltipWindow tooltips { this, 600 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LimiterEditor)
};
