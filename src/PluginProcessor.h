#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include "Engine.h"
#include "Loudness.h"
#include "Phase.h"
#include "PhaseLearner.h"
#include "Rider.h"
#include "Tape.h"
#include "Trace.h"

class LimiterProcessor : public juce::AudioProcessor, private juce::AudioProcessorValueTreeState::Listener, private juce::AsyncUpdater
{
public:
    enum Listen { master, original, delta };

    LimiterProcessor();
    ~LimiterProcessor() override;

    void prepareToPlay (double, int) override;
    void releaseResources() override {}
    void reset() override { engine.reset(); rider.reset(); tape.reset(); phase.reset(); for (auto& r : rawDelay) r.clear(); }
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "Oreades Limiter"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;
    juce::AudioProcessorParameter* getBypassParameter() const override { return state.getParameter ("bypass"); }

    /** Samples of the signal entering the limiter, aligned with the output. Message thread. */
    int readScope (float* dest, int max);
    float takeOutputPeak (int channel) { return outputPeak[channel].exchange (0.0f); }

    juce::AudioProcessorValueTreeState state;
    limiter::Engine engine;
    limiter::Rider rider;           // raises the quiet passages, ahead of the limiter
    limiter::Tape tape;             // grain, for those who want some: a tape machine ahead of the limiter
    limiter::Loudness loudness;
    limiter::Trace trace;           // what the limiter and the clip took, moment by moment
    limiter::LoudnessMatch match;   // the master next to what enters the limiter

    // Listening choices. Not parameters and not saved: a session never reopens,
    // and a file is never rendered, on the delta or the original.
    std::atomic<int> listen { master };
    /** Master and original at the same loudness: the louder of the two is turned down. */
    std::atomic<bool> equalLevel { false };

    // Two sets of settings to go between, both saved with the session. Message thread.
    void switchSlot();
    void copyToOtherSlot() { other = state.copyState(); }
    int slot = 0;                    // 0: A, 1: B
    bool advanced = false;           // whether the window shows the advanced settings
    juce::Point<int> windowSize;     // as it was left, without the advanced settings; 0: never opened
    int seconds = 10;                // shown by the graph of the reductions

    /** The character of the limiter: everything but what depends on the piece
        (gain, ceiling, where it is quiet) and the bypass. */
    static const juce::StringArray& presetNames();
    void loadPreset (int factoryIndex);
    static juce::File presetFolder();
    void loadPreset (const juce::File&);
    bool savePreset (const juce::File&) const;

    /** What comes before the limiter, the rider, the tape and the phase filter: switches it as the settings
        say, and tells the host the new latency. Message thread, or while nothing plays. */
    void applyAhead();

    /** The phase filters are found for each piece, by listening to it, and saved with the session,
        one for each strength. Message thread. */
    PhaseLearner learner;
    bool phaseKnown (int strength) const;                    // whether the piece has been listened to
    PhaseLearner::Found phaseFound (int strength) const;
    void takeLearned();                                      // what the learner has just found goes into the session
    bool riding() const noexcept { return riderOn; }

private:
    std::atomic<float> *gain, *ceiling, *style, *smoothness, *attack, *release, *selectivity, *clip, *clipSoftness, *midSide, *midSideBias, *returnStyle, *phaseStrength, *grain, *grainLevel, *flutter, *liftOn, *liftMost, *liftBelow, *liftStrength, *liftFloor, *liftAhead, *bypass;
    void setTape() noexcept;
    void setParameter (const juce::String& id, float value);
    juce::ValueTree other;
    void parameterChanged (const juce::String&, float) override { triggerAsyncUpdate(); }
    void handleAsyncUpdate() override;
    std::atomic<bool> learned { false };
    limiter::PhaseFilter phase;
    limiter::PhaseShape phaseShape;  // the one in use
    std::atomic<bool> phaseOn { false };
    std::atomic<bool> riderOn { false }, tapeOn { false };
    float riderAhead = 0.0f;
    limiter::Ring rawDelay[2];      // the input without the ride, the tape and the phase filter, brought to the output of the limiter
    int rawPos = 0;
    juce::AudioBuffer<float> raw;
    float masterTrim = 1.0f, originalTrim = 1.0f;
    limiter::TruePeak meter;
    std::vector<float> meterTail[2], heights;
    int lastMeterBlock = 0;
    std::atomic<float> outputPeak[2] {};
    juce::AudioBuffer<float> work;
    juce::AbstractFifo scopeFifo { 1 << 16 };
    std::vector<float> scope = std::vector<float> (1 << 16);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LimiterProcessor)
};
