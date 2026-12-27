#pragma once
#include "PluginProcessor.h"
#include "Look.h"
#include "Relief.h"
#include "Fft.h"

/** The window's landscape: the music entering the limiter as mountains, and in
    ember what is taken from each crest. */
class ReliefView : public juce::Component
{
public:
    explicit ReliefView (LimiterProcessor&);
    void refresh();
    void paint (juce::Graphics&) override;

    /** Reductions of the moment, in dB, positive. */
    float selectiveDb() const { return mostSelective; }
    float wideDb() const      { return wideNow; }
    float clipDb() const      { return clipNow; }

    static constexpr int kFoot = 40;             // under the nearest crest: the frequencies
private:
    static constexpr int kSize = 8192, kPoints = Relief::kPoints;
    static constexpr double kEvery = 0.16;       // seconds from one crest to the next
    LimiterProcessor& processor;
    limiter::Fft fft { kSize };
    std::vector<float> history = std::vector<float> (kSize), re, im, window;
    Relief relief;
    Relief::Line level, taken;
    std::array<float, limiter::Engine::kBands> bands {}, sides {};
    float wideShown = 0.0f, wideNow = 0.0f, mostSelective = 0.0f, clipNow = 0.0f;
    int writePos = 0, silent = 0;
    double lastPush = 0.0, step = 0.0;
    juce::Image picture;
    // the place where the bands take most: named, and not too nervous
    float markDb = 0.0f, markHz = 0.0f, markX = 0.0f;
    bool markSide = false;
    int markHold = 0;
};

/** The figures. A click starts them again. */
class Readings : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit Readings (LimiterProcessor&);
    void refresh (float takenDb, float clipDb);
    void notePeak (float dB) { peakMax = juce::jmax (peakMax, dB); }
    void paint (juce::Graphics&) override;
    void mouseUp (const juce::MouseEvent&) override;
private:
    LimiterProcessor& processor;
    float peakMax = -100.0f, taken = 0.0f, clip = 0.0f;
    int since = 0;
};

/** The peaks that come out, and the ceiling, which is moved on them. */
class PeakView : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit PeakView (LimiterProcessor&);
    float refresh();                             // the peak since the last time, dB
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void lookAndFeelChanged() override;
private:
    static constexpr float kLow = -36.0f;
    float yFor (float dB) const;
    void place();
    LimiterProcessor& processor;
    juce::ParameterAttachment link;
    juce::Label pill;
    float ceiling = -1.0f, startedAt = -1.0f;
    float shown[2] { -100.0f, -100.0f };
};

class LimiterEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit LimiterEditor (LimiterProcessor&);
    ~LimiterEditor() override;
    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override;
    void resized() override;
    void refresh();
    void showAdvanced (bool);
    void setMorning (bool);

private:
    void timerCallback() override { refresh(); }
    void choosePreset();
    void savePreset();

    using Attachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    struct Fine   // a setting of the advanced panel; its value says its name
    {
        juce::Slider slider;
        std::unique_ptr<Attachment> link;
    };

    static constexpr int kAdvanced = 138, kSimple = 664, kControls = 114;

    LimiterProcessor& processor;
    LimiterLook skyLook { true }, groundLook { false };
    ReliefView relief;
    Readings readings;
    PeakView peaks;

    // in the sky
    Choices listen, slots;
    juce::TextButton presets { "Presets" };
    juce::ToggleButton equal;
    LightButton light;

    // on the ground
    Fader gain { "Gain", "dB", 42.0f }, raise { "Raise quiet passages", "dB at most", 42.0f, Fader::leaf }, selectivity { "Selectivity", "%", 42.0f };
    std::unique_ptr<Attachment> gainLink, raiseLink, selectivityLink;
    juce::ToggleButton liftOn;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> liftLink, midSideLink;
    juce::TextButton advancedButton;

    // the advanced panel: three groups, in the order of the signal
    std::array<juce::Rectangle<int>, 3> cards;
    std::array<Fine, 4> lift;                 // under, strength, room, ahead
    Fine clip, softness, spared;
    juce::ToggleButton midSide;
    juce::Label releaseName;
    Choices release;
    juce::ParameterAttachment releaseLink;

    std::unique_ptr<juce::AlertWindow> naming;
    juce::TooltipWindow tooltips { this, 600 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LimiterEditor)
};
