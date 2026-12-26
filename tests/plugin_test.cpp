// The plugin as a host sees it. With a path, also writes a picture of the window.
#include "../src/PluginEditor.h"
#include <cstdio>

static int failures = 0;
static void check (bool ok, const char* what) { std::printf ("%s  %s\n", ok ? "ok  " : "FAIL", what); if (! ok) ++failures; }

static void music (juce::AudioBuffer<float>& b, double& t, double rate)
{
    for (int i = 0; i < b.getNumSamples(); ++i, t += 1.0 / rate)
    {
        const double beat = std::fmod (t, 0.8), env = std::exp (-beat * 2.5) * std::min (1.0, beat * 150.0);
        double v = 0.62 * env * std::sin (2 * juce::MathConstants<double>::pi * 98.0 * t);
        for (int h = 1; h < 26; ++h)
            for (double f : { 196.0, 293.7, 392.0, 587.3 })
                v += 0.075 / std::pow (h, 1.25) * std::sin (2 * juce::MathConstants<double>::pi * f * h * t + h * f + 0.5 * std::sin (2 * juce::MathConstants<double>::pi * 5.5 * t)) * (0.7 + 0.3 * std::sin (t * f * 0.01));
        b.setSample (0, i, (float) v);
        b.setSample (1, i, (float) (v * 0.93));
    }
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    LimiterProcessor p;
    const double rate = 48000;
    p.setRateAndBufferSizeDetails (rate, 512);
    p.prepareToPlay (rate, 512);
    juce::MidiBuffer midi;
    juce::AudioBuffer<float> b (2, 512);

    check (p.getLatencySamples() == p.engine.latency() && p.getLatencySamples() > 0, "latency is reported to the host");
    {
        // an impulse comes out where the host expects it
        const int lat = p.getLatencySamples();
        int found = -1;
        for (int block = 0; block * 512 < lat + 1024; ++block)
        {
            b.clear();
            if (block == 0) b.setSample (0, 100, 0.5f);
            p.processBlock (b, midi);
            for (int i = 0; i < 512; ++i) if (b.getSample (0, i) != 0.0f && found < 0) found = block * 512 + i;
        }
        check (found == lat + 100, "an impulse comes out exactly at the reported latency");
    }

    auto set = [&] (const char* id, float v) { auto* q = p.state.getParameter (id); q->setValueNotifyingHost (q->convertTo0to1 (v)); };
    set ("gain", 4.0f); set ("ceiling", -1.0f); set ("selectivity", 70.0f); set ("clip", 1.5f); set ("clipsoft", 40.0f);
    set ("midside", 1.0f); set ("msbias", 60.0f); set ("return", 2.0f);
    check (p.state.getParameter ("msbias")->getCurrentValueAsText() == "Side 60%"
           && std::abs (p.state.getParameter ("msbias")->getValueForText ("Mid 50%") - 0.25f) < 1.0e-4f, "the protected part reads as mid or side");
    check (p.state.getParameter ("ceiling")->getCurrentValueAsText() == "-1.0 dB", "values read with a decimal point");
    check (std::abs (p.state.getParameter ("ceiling")->getValueForText ("-0,3 dB") - 0.95f) < 1.0e-4f
           && std::abs (p.state.getParameter ("ceiling")->getValueForText ("-0.3 dB") - 0.95f) < 1.0e-4f, "a value typed with a point or a comma is understood");

    std::unique_ptr<juce::AudioProcessorEditor> base (p.createEditor());
    auto* editor = dynamic_cast<LimiterEditor*> (base.get());
    double t = 0;
    float top = 0, out = 0, removed = 0;
    for (int i = 0; i < 1300; ++i)
    {
        music (b, t, rate);
        top = juce::jmax (top, b.getMagnitude (0, 512) * juce::Decibels::decibelsToGain (4.0f));
        p.processBlock (b, midi);
        out = juce::jmax (out, b.getMagnitude (0, 512));
        if (i % 3 == 0) editor->refresh();
        if (i == 1209 && argc > 1)
        {
            juce::File f (juce::File::getCurrentWorkingDirectory().getChildFile (argv[1]));
            f.deleteFile();
            juce::FileOutputStream s (f);
            juce::PNGImageFormat().writeImageToStream (editor->createComponentSnapshot (editor->getLocalBounds(), true, 1.5f), s);
        }
    }
    std::printf ("      driven to %.1f dB, out at %.2f dB\n", juce::Decibels::gainToDecibels (top), juce::Decibels::gainToDecibels (out));
    check (top > 1.0f && out <= juce::Decibels::decibelsToGain (-1.0f) + 1.0e-6f, "the ceiling holds");

    {
        // Equal level: master and original at the same loudness, and neither is turned up.
        p.equalLevel = true;
        limiter::Loudness heard[2];
        float top[2] {};
        for (int mode = 0; mode < 2; ++mode)
        {
            heard[mode].prepare (rate);
            p.listen = mode == 0 ? LimiterProcessor::master : LimiterProcessor::original;
            for (int i = 0; i < 900; ++i)
            {
                music (b, t, rate);
                p.processBlock (b, midi);
                if (i >= 500) { heard[mode].process (b.getReadPointer (0), b.getReadPointer (1), 512); top[mode] = juce::jmax (top[mode], b.getMagnitude (0, 512)); }
            }
        }
        std::printf ("      equal level: master %.2f LUFS, original %.2f LUFS\n", heard[0].integrated.load(), heard[1].integrated.load());
        check (std::abs (heard[0].integrated.load() - heard[1].integrated.load()) < 0.3f, "equal level: master and original play at the same loudness");
        check (top[0] < juce::Decibels::decibelsToGain (-1.0f) && top[1] <= 0.9f, "the louder one is turned down, the other is left as it is");
        p.equalLevel = false;
        p.listen = LimiterProcessor::master;
        for (int i = 0; i < 4; ++i) { music (b, t, rate); p.processBlock (b, midi); }
    }

    p.listen = LimiterProcessor::delta;
    for (int i = 0; i < 100; ++i) { music (b, t, rate); p.processBlock (b, midi); removed = juce::jmax (removed, b.getMagnitude (0, 512)); }
    check (removed > 0.01f && removed < 0.8f, "delta plays only what is removed");
    p.setNonRealtime (true);
    float rendered = 0;
    for (int i = 0; i < 100; ++i) { music (b, t, rate); p.processBlock (b, midi); rendered = juce::jmax (rendered, b.getMagnitude (0, 512)); }
    check (rendered > 0.85f, "an offline render is always the master, even with delta selected");
    p.setNonRealtime (false);

    juce::MemoryBlock saved;
    p.getStateInformation (saved);
    LimiterProcessor q;
    q.setStateInformation (saved.getData(), (int) saved.getSize());
    check (std::abs (q.state.getRawParameterValue ("gain")->load() - 4.0f) < 0.01f && q.listen == LimiterProcessor::master
           && std::abs (q.state.getRawParameterValue ("clip")->load() - 1.5f) < 0.01f && q.state.getRawParameterValue ("midside")->load() > 0.5f
           && std::abs (q.state.getRawParameterValue ("clipsoft")->load() - 40.0f) < 0.01f && std::abs (q.state.getRawParameterValue ("msbias")->load() - 60.0f) < 0.01f
           && juce::roundToInt (q.state.getRawParameterValue ("return")->load()) == 2,
           "settings are saved, the listening choice is not");

    base.reset();
    std::printf ("\n%s\n", failures ? "FAILED" : "All good");
    return failures ? 1 : 0;
}
