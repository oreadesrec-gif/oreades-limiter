#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include "Engine.h"
#include "Loudness.h"

class LimiterProcessor : public juce::AudioProcessor
{
public:
    enum Listen { master, original, delta };

    LimiterProcessor();

    void prepareToPlay (double, int) override;
    void releaseResources() override {}
    void reset() override { engine.reset(); }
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
    limiter::Loudness loudness;
    limiter::LoudnessMatch match;   // the master next to what enters the limiter

    // Listening choices. Not parameters and not saved: a session never reopens,
    // and a file is never rendered, on the delta or the original.
    std::atomic<int> listen { master };
    /** Master and original at the same loudness: the louder of the two is turned down. */
    std::atomic<bool> equalLevel { false };

private:
    std::atomic<float> *gain, *ceiling, *selectivity, *clip, *clipSoftness, *midSide, *midSideBias, *returnStyle, *bypass;
    float masterTrim = 1.0f, originalTrim = 1.0f;
    limiter::TruePeak meter;
    std::vector<float> meterTail[2];
    int lastMeterBlock = 0;
    std::atomic<float> outputPeak[2] {};
    juce::AudioBuffer<float> work;
    juce::AbstractFifo scopeFifo { 1 << 16 };
    std::vector<float> scope = std::vector<float> (1 << 16);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LimiterProcessor)
};
