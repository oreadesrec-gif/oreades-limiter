#pragma once
#include "PluginProcessor.h"
#include "Look.h"
#include "Fft.h"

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

/** The last seconds, all in one place: what is raised, what is taken, what comes out. */
class HistoryView : public juce::Component
{
public:
    struct Moment { float selective = 0.0f, wide = 0.0f, clip = 0.0f, raised = 0.0f, out = -100.0f; };   // dB; `out` is the peak
    void add (const Moment&);
    void set (bool ridingNow, float ceilingDb) { riding = ridingNow; ceiling = ceilingDb; }
    void paint (juce::Graphics&) override;
private:
    static constexpr int kPoints = 600;      // twenty seconds
    std::array<Moment, kPoints> moments {};
    bool riding = false;
    float ceiling = -1.0f;
    int pos = 0;
};

class MeterView : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit MeterView (LimiterProcessor&);
    float refresh();                          // the peak since the last time, dB
    void paint (juce::Graphics&) override;
    void mouseUp (const juce::MouseEvent&) override;
private:
    LimiterProcessor& processor;
    float shown[2] { -100.0f, -100.0f }, peakMax = -100.0f;
};

class LimiterEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit LimiterEditor (LimiterProcessor&);
    ~LimiterEditor() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    void refresh();
    void showAdvanced (bool);
    void showFrequency (bool);

private:
    void timerCallback() override { refresh(); }
    void choosePreset();
    void savePreset();

    struct Knob
    {
        juce::Slider slider;
        juce::Label name, hint;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> link;
    };
    struct Fine   // a setting of the advanced panel; its value says its name
    {
        juce::Slider slider;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> link;
    };

    static constexpr int kAdvanced = 142, kSimple = 562;

    LimiterProcessor& processor;
    LimiterLook look;
    SpectrumView spectrum;
    HistoryView history;
    MeterView meters;

    // in the head
    Choices listen, slots;
    juce::TextButton presets { "Presets" };
    juce::ToggleButton equal;

    // under the graph
    Choices graph;
    juce::TextButton advancedButton;

    std::array<Knob, 3> knobs;                // gain, ceiling, raise
    juce::ToggleButton liftOn;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> liftLink, midSideLink;

    // the advanced panel: three groups, in the order of the signal
    std::array<juce::Rectangle<int>, 3> cards;
    std::array<Fine, 4> lift;                 // under, strength, room, ahead
    Fine clip, softness, selectivity, spared;
    juce::ToggleButton midSide;
    juce::Label releaseName;
    Choices release;
    juce::ParameterAttachment releaseLink;

    std::unique_ptr<juce::AlertWindow> naming;
    juce::TooltipWindow tooltips { this, 600 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LimiterEditor)
};
