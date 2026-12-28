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
    set ("midside", 1.0f); set ("msbias", 60.0f); set ("return", 2.0f); set ("lift", 1.0f); set ("liftbelow", -20.0f);
    p.prepareToPlay (rate, 512);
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
        if (i % 3 == 0) { editor->refresh(); if (argc > 1) juce::Thread::sleep (8); }   // time passes: the history has something to show
        if (i == 1209 && argc > 1)
        {
            const auto picture = [&] (const juce::String& name)
            {
                juce::File f (juce::File::getCurrentWorkingDirectory().getChildFile (juce::String (argv[1]).replace (".png", name + ".png")));
                f.deleteFile();
                juce::FileOutputStream s (f);
                juce::PNGImageFormat().writeImageToStream (editor->createComponentSnapshot (editor->getLocalBounds(), true, 1.5f), s);
            };
            picture ("-opened");           // as it opens, before anything is touched
            editor->setMorning (false);
            picture ({});
            editor->setMorning (true);
            picture ("-morning");
            editor->showAdvanced (true);
            picture ("-advanced");
            const auto size = editor->getLocalBounds();
            editor->setMorning (false);
            editor->setSize (980, 570 + 138);   // as small as it goes
            picture ("-small");
            editor->setSize (size.getWidth(), size.getHeight());
            editor->showAdvanced (false);
        }
    }
    {
        // The last minute: a short event is still there, at its place, and a pause is not drawn.
        HistoryView h;
        double now = 100.0;
        h.setSize (1024, 46);
        for (int i = 0; i < 1800; ++i, now += 1.0 / 30.0) h.add ({ 2.0f + (float) (i % 7), 1.0f, 1.0f, 0.0f, -6.0f }, now);
        juce::Image canvas (juce::Image::ARGB, 1536, 69, true, juce::SoftwareImageType());
        const double begin = juce::Time::getMillisecondCounterHiRes();
        for (int i = 0; i < 200; ++i) { juce::Graphics g (canvas); g.addTransform (juce::AffineTransform::scale (1.5f)); h.paint (g); }
        std::printf ("      the history, full: %.2f ms to draw\n", (juce::Time::getMillisecondCounterHiRes() - begin) / 200.0);
        for (int i = 0; i < 1800; ++i, now += 1.0 / 30.0) h.add ({ i == 900 ? 3.0f : 0.0f, 0.0f, 0.0f, 0.0f, -10.0f }, now);
        float most = 0.0f; double when = 0.0;
        for (double s = 0.0; s < 60.0; s += 0.05) if (h.ago (s).selective > most) { most = h.ago (s).selective; when = s; }
        h.add ({ 1.0f, 0.0f, 0.0f, 0.0f, -10.0f }, now + 500.0);
        check (most == 3.0f && std::abs (when - 30.0) < 0.2 && h.ago (0.0).selective == 1.0f && h.ago (0.1).out == -10.0f, "the history keeps a short event at its place for a minute, and skips the pauses");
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

    {
        // Two sets of settings, and presets.
        const auto value = [] (LimiterProcessor& x, const char* id) { return x.state.getRawParameterValue (id)->load(); };
        LimiterProcessor two;
        const auto put = [&] (const char* id, float v) { auto* x = two.state.getParameter (id); x->setValueNotifyingHost (x->convertTo0to1 (v)); };
        put ("gain", 2.0f);
        two.switchSlot();
        check (std::abs (value (two, "gain") - 2.0f) < 0.01f && two.slot == 1, "B starts as a copy of A");
        put ("gain", 5.0f);
        two.switchSlot();
        const bool backToA = std::abs (value (two, "gain") - 2.0f) < 0.01f && two.slot == 0;
        two.advanced = true;
        juce::MemoryBlock both;
        two.getStateInformation (both);
        LimiterProcessor again;
        again.setStateInformation (both.getData(), (int) both.getSize());
        const bool first = std::abs (value (again, "gain") - 2.0f) < 0.01f && again.advanced;
        again.switchSlot();
        check (backToA && first && std::abs (value (again, "gain") - 5.0f) < 0.01f, "A and B keep their own settings, and both are saved with the session");

        put ("gain", 3.5f); put ("ceiling", -0.5f); put ("liftbelow", -33.0f);
        bool kept = true, sound = true;
        for (int i = 0; i < LimiterProcessor::presetNames().size(); ++i)
        {
            two.loadPreset (i);
            kept &= std::abs (value (two, "gain") - 3.5f) < 0.01f && std::abs (value (two, "ceiling") + 0.5f) < 0.01f && std::abs (value (two, "liftbelow") + 33.0f) < 0.01f;
        }
        put ("clip", 2.5f); put ("return", 2.0f); put ("msbias", -40.0f); put ("midside", 1.0f);
        const auto file = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("oreades-preset-test.xml");
        sound &= two.savePreset (file);
        two.loadPreset (0);
        sound &= value (two, "clip") == 0.0f && value (two, "midside") < 0.5f;
        two.loadPreset (file);
        sound &= std::abs (value (two, "clip") - 2.5f) < 0.01f && juce::roundToInt (value (two, "return")) == 2 && std::abs (value (two, "msbias") + 40.0f) < 0.01f && value (two, "midside") > 0.5f;
        file.deleteFile();
        check (kept, "a preset leaves the gain, the ceiling and the level of the piece alone");
        check (sound, "a preset of one's own is saved and comes back");
    }
    {
        // The style is saved. A session from before there were styles opens in the transparent one, wherever it is opened.
        const auto value = [] (LimiterProcessor& x, const char* id) { return x.state.getRawParameterValue (id)->load(); };
        const auto put = [] (LimiterProcessor& x, const char* id, float v) { auto* y = x.state.getParameter (id); y->setValueNotifyingHost (y->convertTo0to1 (v)); };
        LimiterProcessor now, old;
        put (now, "style", 1.0f); put (now, "smooth", 30.0f); put (now, "gain", 7.0f);
        juce::MemoryBlock kept;
        now.getStateInformation (kept);
        LimiterProcessor back;
        back.setStateInformation (kept.getData(), (int) kept.getSize());
        const bool same = value (back, "style") > 0.5f && std::abs (value (back, "smooth") - 30.0f) < 0.01f;
        auto xml = juce::AudioProcessor::getXmlFromBinary (kept.getData(), (int) kept.getSize());
        for (const char* id : { "style", "smooth" }) if (auto* e = xml->getChildByAttribute ("id", id)) xml->removeChildElement (e, true);
        juce::MemoryBlock before;
        juce::AudioProcessor::copyXmlToBinary (*xml, before);
        put (old, "style", 1.0f);
        old.setStateInformation (before.getData(), (int) before.getSize());
        std::printf ("      from before: style %.0f, smoothness %.0f, gain %.1f\n", value (old, "style"), value (old, "smooth"), value (old, "gain"));
        check (same, "the style is saved with the session");
        check (value (old, "style") < 0.5f && std::abs (value (old, "smooth") - 50.0f) < 0.01f && std::abs (value (old, "gain") - 7.0f) < 0.01f, "a session from before the styles opens in the transparent one, with its gain");
    }
    {
        // The ride, in real time: loud, quiet, loud. The quiet is raised, the loud is not, the latency is told.
        LimiterProcessor live;
        live.setRateAndBufferSizeDetails (rate, 512);
        const auto put = [&] (const char* id, float v) { auto* x = live.state.getParameter (id); x->setValueNotifyingHost (x->convertTo0to1 (v)); };
        put ("lift", 1.0f); put ("liftstrength", 100.0f); put ("liftbelow", -26.0f);
        live.prepareToPlay (rate, 512);
        const int latency = live.getLatencySamples();
        check (latency == live.engine.latency() + live.rider.latency() && latency > 2.0 * rate && latency < 3.2 * rate, "raising the quiet passages adds its look-ahead to the latency told to the host");
        const int part = (int) rate * 12, total = part * 3;
        std::vector<float> in, out, dry;
        juce::Random random (4);
        float smooth = 0;
        for (int pass = 0; pass < 2; ++pass)   // the master, then the original
        {
            live.listen = pass == 0 ? LimiterProcessor::master : LimiterProcessor::original;
            live.prepareToPlay (rate, 512);
            if (pass == 0) for (int i = 0; i < total + latency + 512; ++i)
            {
                smooth += 0.2f * (random.nextFloat() - 0.5f - smooth);
                in.push_back (i < total ? smooth * (i / part == 1 ? 0.12f : 1.2f) : 0.0f);
            }
            auto& heard = pass == 0 ? out : dry;
            for (int i = 0; i + 512 <= (int) in.size(); i += 512)
            {
                for (int c = 0; c < 2; ++c) b.copyFrom (c, 0, in.data() + i, 512);
                live.processBlock (b, midi);
                heard.insert (heard.end(), b.getReadPointer (0), b.getReadPointer (0) + 512);
            }
        }
        const auto gainOver = [&] (double from, double to)
        {
            double a = 0, z = 0;
            for (int i = (int) (from * rate); i < (int) (to * rate); ++i) { a += in[(size_t) i] * in[(size_t) i]; z += out[(size_t) (i + latency)] * out[(size_t) (i + latency)]; }
            return 10 * std::log10 (z / a);
        };
        long moved = 0, notDry = 0;
        for (int i = 0; i < part; ++i) moved += out[(size_t) (i + latency)] != in[(size_t) i];
        for (int i = part * 2; i < total; ++i) moved += out[(size_t) (i + latency)] != in[(size_t) i];
        for (int i = 0; i < total; ++i) notDry += dry[(size_t) (i + latency)] != in[(size_t) i];
        std::printf ("      latency %.2f s; quiet passage raised by %.2f dB; %ld samples of the loud ones changed\n", latency / rate, gainOver (18.0, 21.0), moved);
        check (std::abs (gainOver (18.0, 21.0) - 6.0) < 0.1, "the quiet passage is raised");
        check (moved == 0, "the loud passages come out bit for bit: the gain is back down before they start");
        check (notDry == 0, "the original is the input, not the input once raised");
    }

    base.reset();
    std::printf ("\n%s\n", failures ? "FAILED" : "All good");
    return failures ? 1 : 0;
}
