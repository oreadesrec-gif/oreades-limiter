#pragma once
#include "PluginProcessor.h"
#include "Look.h"
#include "Relief.h"
#include "Fft.h"

/** The window's landscape: the music entering the limiter as mountains, from 20 Hz to
    20 kHz, and in ember what is taken from each crest. */
class ReliefView : public juce::Component
{
public:
    explicit ReliefView (LimiterProcessor&);
    void refresh();
    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent& e) override { pointed = e.position; repaint(); }
    void mouseExit (const juce::MouseEvent&) override   { pointed.x = -1.0f; repaint(); }
    bool playing() const { return silent <= 8; }
    const Relief::Line& levels() const { return level; }   // dB, at each point of the nearest crest

    static constexpr int kFoot = 36;             // under the nearest crest: the frequencies
    static constexpr float kClear = 154.0f;      // at the top: the figures
private:
    static constexpr int kSize = 8192, kLong = 2 * kSize, kPoints = Relief::kPoints;   // the longer one, for the low notes
    static constexpr double kEvery = 0.16;       // seconds from one crest to the next
    void listen (const float*, int);             // brings the high sample rates down to about 48 kHz
    void analyse();
    LimiterProcessor& processor;
    limiter::Fft fft { kSize }, longFft { kLong };
    std::vector<float> history = std::vector<float> (kLong), re = history, im = history, window = history, longWindow = history, sums = history, narrow, tail;
    int factor = 1, phase = 0;
    Relief relief;
    Relief::Line level, taken;
    std::array<float, limiter::Engine::kBands> bands {}, sides {};
    float wideShown = 0.0f;
    int writePos = 0, silent = 0;
    double lastPush = 0.0, step = 0.0;
    juce::Image picture;
    juce::Point<float> pointed { -1.0f, 0.0f };
    // the place where the bands take most: named, and not too nervous
    float markDb = 0.0f, markHz = 0.0f, markX = 0.0f;
    bool markSide = false;
    int markHold = 0;
};

/** The reductions of the last seconds, scrolling. What the limiter takes hangs from the
    top of its lane, what the clip takes from the top of its own, to the same scale; the
    gain given to quiet passages has a third one when it is in use. On the right, the
    moment, the most since the last reset, and the scale. */
class ReductionView : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit ReductionView (LimiterProcessor&);
    void refresh();
    void resized() override;
    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent& e) override { pointed = e.position; repaint(); }
    void mouseExit (const juce::MouseEvent&) override   { pointed.x = -1.0f; repaint(); }
    void mouseUp (const juce::MouseEvent&) override;

    /** Where a lane is, and how many dB from its top to its bottom. */
    struct Lane { float y = 0.0f, height = 0.0f, deep = 6.0f; };
    struct Lanes { Lane limiter, clipper, raised; };
    Lanes lanes() const;
    juce::Rectangle<float> plot() const { return { 0.0f, (float) kHead, (float) (getWidth() - kFigures), (float) (getHeight() - kHead) }; }
    /** How many dB the limiter's lane must hold for what is taken now to be seen whole. */
    static float deepFor (float limiterDb, float clipperDb, float clipperShare);

    static constexpr int kHead = 26, kFigures = 178;
private:
    LimiterProcessor& processor;
    Choices span;
    juce::Image picture;
    juce::Point<float> pointed { -1.0f, 0.0f };
    double shownEnd = 0.0, lastTime = 0.0;       // the slice at the right edge: it moves with the clock, not with the blocks of the host
    float deepLimiter = 0.0f, deepClipper = 0.0f, limiterNow = 0.0f, clipperNow = 0.0f, raisedNow = 0.0f;
    float limiterFigure = 0.0f, clipperFigure = 0.0f;
    int64_t seen = 0;
    int turn = 0;
};

/** The figures. A click starts them again. */
class Readings : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit Readings (LimiterProcessor&);
    void refresh() { if (++since % 3 == 0) repaint(); }   // ten times a second: figures one can read
    void notePeak (float dB) { peakMax = juce::jmax (peakMax, dB); }
    void paint (juce::Graphics&) override;
    void mouseUp (const juce::MouseEvent&) override;
private:
    LimiterProcessor& processor;
    float peakMax = -100.0f;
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
    void showStyle (int);
    int roomFor (int height) const;           // what the screen allows of it
    int given = 0;                            // of the landscape, to the advanced settings, on a small screen
    void timerCallback() override { refresh(); }
    void choosePreset();
    void savePreset();

    using Attachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    struct Fine   // a setting of the advanced panel; its value says its name
    {
        juce::Slider slider;
        std::unique_ptr<Attachment> link;
    };

    static constexpr int kAdvanced = 246, kControls = 114, kLeast = 640, kUsual = 800;

    LimiterProcessor& processor;
    LimiterLook skyLook { true }, groundLook { false };
    ReliefView relief;
    Readings readings;
    PeakView peaks;
    ReductionView reductions;

    // in the sky
    Choices listen, slots;
    juce::TextButton presets { "Presets" };
    juce::ToggleButton equal;
    LightButton light;

    // on the ground
    Fader gain { "Gain", "dB", 42.0f }, raise { "Raise quiet passages", "dB at most", 42.0f, Fader::leaf }, smoothness { "", "% smoothness", 42.0f }, selectivity { "", "% selectivity", 42.0f };
    std::unique_ptr<Attachment> gainLink, raiseLink, smoothnessLink, selectivityLink;
    Choices style;
    juce::ParameterAttachment styleLink;
    juce::ToggleButton liftOn;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> liftLink, midSideLink;
    juce::TextButton advancedButton;

    // the advanced panel: three groups, in the order of the signal
    std::array<juce::Rectangle<int>, 3> cards;
    juce::Rectangle<int> grainCard, phaseCard;   // over them, a line each
    Choices grain;
    juce::ParameterAttachment grainLink;
    Fine grainLevel;
    juce::ToggleButton flutter;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> flutterLink;
    juce::Label grainStatus;
    float onTape = -100.0f;                   // the highest peak of the last moments, dB
    void showGrain();
    Choices phase;
    juce::ParameterAttachment phaseLink;
    juce::TextButton learnButton { "Learn" };
    juce::Label phaseStatus;
    void showPhase();
    std::array<Fine, 4> lift;                 // under, strength, room, ahead
    Fine clip, softness, spared, attack, letGo;
    juce::ToggleButton midSide;
    juce::Label releaseName;
    Choices release;
    juce::ParameterAttachment releaseLink;

    std::unique_ptr<juce::AlertWindow> naming;
    juce::TooltipWindow tooltips { this, 600 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LimiterEditor)
};
