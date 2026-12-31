// The plugin as a host sees it. With a path, also writes pictures of the window; with a second one, a WAV file, of the window at work on it.
#include <complex>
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

static void write (juce::Component& window, const juce::String& path)
{
    juce::File f (juce::File::getCurrentWorkingDirectory().getChildFile (path));
    f.deleteFile();
    juce::FileOutputStream s (f);
    juce::PNGImageFormat().writeImageToStream (window.createComponentSnapshot (window.getLocalBounds(), true, 1.5f), s);
}

/** The window at the end of a piece, in both styles. */
static int portrait (const juce::String& path, const juce::File& piece, float gain, float clip, float grain)
{
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::AudioFormatReader> in (wav.createReaderFor (piece.createInputStream().release(), true));
    if (in == nullptr) return 1;
    juce::AudioBuffer<float> all (2, (int) in->lengthInSamples), b (2, 512);
    in->read (&all, 0, all.getNumSamples(), 0, true, true);
    for (const int style : { 0, 1 })
    {
        LimiterProcessor p;
        juce::MidiBuffer midi;
        for (const auto& [id, v] : { std::pair<const char*, float> { "style", (float) style }, { "gain", gain }, { "clip", clip }, { "grain", grain } }) { auto* x = p.state.getParameter (id); x->setValueNotifyingHost (x->convertTo0to1 (v)); }
        p.setRateAndBufferSizeDetails (in->sampleRate, 512);
        p.prepareToPlay (in->sampleRate, 512);
        std::unique_ptr<juce::AudioProcessorEditor> window (p.createEditor());
        if (grain > 0.0f) dynamic_cast<LimiterEditor*> (window.get())->showAdvanced (true);
        for (int i = 0, n = 0; i + 512 <= all.getNumSamples(); i += 512, ++n)
        {
            for (int c = 0; c < 2; ++c) b.copyFrom (c, 0, all, c, i, 512);
            p.processBlock (b, midi);
            if (n % 3 == 0) { dynamic_cast<LimiterEditor*> (window.get())->refresh(); juce::Thread::sleep (6); }
        }
        write (*window, path.replace (".png", style == 0 ? "-transparent.png" : "-selective.png"));
        std::printf ("%s: limiter %.2f dB, clipper %.2f dB at most\n", style == 0 ? "transparent" : "selective", p.trace.mostLimiter.load(), p.trace.mostClipper.load());
    }
    return 0;
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    if (argc > 2) return portrait (argv[1], juce::File::getCurrentWorkingDirectory().getChildFile (juce::String (argv[2])), argc > 3 ? (float) std::atof (argv[3]) : 5.0f, argc > 4 ? (float) std::atof (argv[4]) : 3.0f, argc > 5 ? (float) std::atof (argv[5]) : 0.0f);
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
            const auto picture = [&] (const juce::String& name) { write (*editor, juce::String (argv[1]).replace (".png", name + ".png")); };
            picture ("-opened");           // as it opens, before anything is touched
            editor->setMorning (false);
            picture ({});
            editor->setMorning (true);
            picture ("-morning");
            editor->showAdvanced (true);
            picture ("-advanced");
            const auto size = editor->getLocalBounds();
            editor->setMorning (false);
            editor->setSize (980, 640 + 246);   // as small as it goes
            picture ("-small");
            editor->showAdvanced (false);
            set ("lift", 0.0f); set ("clip", 0.0f);
            editor->refresh();
            picture ("-plain");
            set ("lift", 1.0f); set ("clip", 1.5f);
            {
                juce::Image canvas (juce::Image::ARGB, 1620, 1200, true, juce::SoftwareImageType());
                for (auto* child : editor->getChildren())
                {
                    if (dynamic_cast<ReductionView*> (child) == nullptr && dynamic_cast<ReliefView*> (child) == nullptr) continue;
                    const double begin = juce::Time::getMillisecondCounterHiRes();
                    for (int k = 0; k < 60; ++k) { juce::Graphics g (canvas); g.addTransform (juce::AffineTransform::scale (1.5f)); child->paint (g); }
                    std::printf ("      %s, %d x %d: %.2f ms to draw\n", dynamic_cast<ReductionView*> (child) != nullptr ? "the reductions" : "the landscape", child->getWidth(), child->getHeight(), (juce::Time::getMillisecondCounterHiRes() - begin) / 60.0);
                    const auto from = child->getLocalPoint (editor, juce::Point<int>()).toFloat();
                    child->mouseMove ({ juce::Desktop::getInstance().getMainMouseSource(), from + juce::Point<float> (420.0f, (float) child->getBottom() - 90.0f), {}, 0, 0, 0, 0, 0, child, child, {}, {}, {}, 0, false });
                }
                picture ("-pointed");
            }
            editor->showAdvanced (true);
            editor->setSize (size.getWidth(), size.getHeight());
            editor->showAdvanced (false);
        }
    }
    {
        // What is taken is kept moment by moment, at its place, and told apart.
        LimiterProcessor one;
        const auto put = [&] (const char* id, float v) { auto* x = one.state.getParameter (id); x->setValueNotifyingHost (x->convertTo0to1 (v)); };
        put ("ceiling", -1.0f); put ("style", 1.0f); put ("clip", 1.0f);
        one.setRateAndBufferSizeDetails (rate, 512);
        one.prepareToPlay (rate, 512);
        const int at = 30000, blocks = 200;
        for (int i = 0; i < blocks; ++i)
        {
            b.clear();
            for (int k = 0; k < 24; ++k)   // half a millisecond, some 5 dB over the ceiling
                if (const int n = at + k - i * 512; n >= 0 && n < 512)
                    for (int c = 0; c < 2; ++c) b.setSample (c, n, 1.8f * (float) (std::sin (juce::MathConstants<double>::twoPi * k / 24.0) * (0.5 - 0.5 * std::cos (juce::MathConstants<double>::twoPi * (k + 0.5) / 24.0))));
            one.processBlock (b, midi);
        }
        int where = -1, loudest = -1, many = 0; float limiter = 0.0f, clipper = 0.0f, out_ = -100.0f;
        for (int i = 0; i < (int) one.trace.written(); ++i)
        {
            const auto m = one.trace.at (i);
            many += m.limiter > 0.05f || m.clipper > 0.05f;
            if (m.limiter > limiter) { limiter = m.limiter; where = i; }
            if (m.out > out_) { out_ = m.out; loudest = i; }
            clipper = juce::jmax (clipper, m.clipper);
        }
        const int expected = (at + one.getLatencySamples()) / 480;
        std::printf ("      an attack over the ceiling: limiter %.2f dB, clipper %.2f dB, at %.2f s (comes out at %.2f s), told in %d slices of 10 ms\n", limiter, clipper, where * 0.01, expected * 0.01, many);
        check (std::abs (where - expected) <= 1 && std::abs (loudest - expected) <= 1 && many <= 6, "a reduction is shown where the peak comes out, and nowhere else");
        check (clipper > 0.9f && clipper < 1.01f && limiter > 0.3f && std::abs (one.trace.mostLimiter - limiter) < 1.0e-4f && std::abs (one.trace.mostClipper - clipper) < 1.0e-4f, "the limiter and the clipper each have their own figure");
        one.trace.forget();
        check (one.trace.mostLimiter == 0.0f && one.trace.at (where).limiter == limiter, "the maximums start again, the graph stays");
        check (ReductionView::deepFor (0.5f, 0.0f, 0.5f) == 3.0f && ReductionView::deepFor (4.0f, 0.5f, 0.5f) == 6.0f && ReductionView::deepFor (4.0f, 4.0f, 0.5f) == 12.0f && ReductionView::deepFor (18.0f, 0.0f, 0.5f) == 24.0f, "the scale holds what is taken, by either of them");
    }
    {
        // 20 Hz to 20 kHz are in the window, and a note is drawn at its place, at any sample rate.
        check (Relief::place (20.0f) > 0.02f && Relief::place (20.0f) < 0.04f && Relief::place (20000.0f) > 0.85f && Relief::place (20000.0f) < 0.95f, "20 Hz and 20 kHz are inside the window");
        for (const double sr : { 48000.0, 192000.0 })
            for (const double hz : { 20.0, 41.2, 440.0, 19000.0 })
            {
                LimiterProcessor one;
                one.setRateAndBufferSizeDetails (sr, 512);
                one.prepareToPlay (sr, 512);
                ReliefView view (one);
                view.setSize (1000, 400);
                double t_ = 0;
                for (int i = 0; i < (int) (1.2 * sr / 512); ++i)
                {
                    for (int k = 0; k < 512; ++k, t_ += 1.0 / sr) for (int c = 0; c < 2; ++c) b.setSample (c, k, 0.25f * (float) std::sin (juce::MathConstants<double>::twoPi * hz * t_));
                    one.processBlock (b, midi);
                    if (i % 4 == 0) view.refresh();
                }
                const auto& l = view.levels();
                const auto top_ = (int) (std::max_element (l.begin(), l.end()) - l.begin());
                const float found = Relief::frequencyAt ((float) top_ / (float) (Relief::kPoints - 1)), away = l[(size_t) (top_ > Relief::kPoints / 2 ? 40 : Relief::kPoints - 40)];
                std::printf ("      %.0f Hz at %.0f kHz: highest at %.0f Hz, %.1f dB; far from it %.0f dB\n", hz, sr / 1000, found, l[(size_t) top_], away);
                check (std::abs (std::log2 (found / hz)) < 0.13 && std::abs (l[(size_t) top_] + 12.0f) < 1.5f && away < -70.0f, "the note is at its place, at its level");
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
        two.seconds = 30;
        two.windowSize = { 1200, 900 };
        juce::MemoryBlock both;
        two.getStateInformation (both);
        LimiterProcessor again;
        again.setStateInformation (both.getData(), (int) both.getSize());
        const bool first = std::abs (value (again, "gain") - 2.0f) < 0.01f && again.advanced && again.seconds == 30 && again.windowSize == juce::Point<int> (1200, 900);
        again.switchSlot();
        check (backToA && first && std::abs (value (again, "gain") - 5.0f) < 0.01f, "A and B keep their own settings, and both are saved with the session, with the size of the window");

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
        put (now, "style", 1.0f); put (now, "smooth", 30.0f); put (now, "attack", 5.0f); put (now, "release", 250.0f); put (now, "gain", 7.0f);
        juce::MemoryBlock kept;
        now.getStateInformation (kept);
        LimiterProcessor back;
        back.setStateInformation (kept.getData(), (int) kept.getSize());
        const bool same = value (back, "style") > 0.5f && std::abs (value (back, "smooth") - 30.0f) < 0.01f
                          && std::abs (value (back, "attack") - 5.0f) < 0.01f && std::abs (value (back, "release") - 250.0f) < 0.5f;
        auto xml = juce::AudioProcessor::getXmlFromBinary (kept.getData(), (int) kept.getSize());
        for (const char* id : { "style", "smooth", "attack", "release" }) if (auto* e = xml->getChildByAttribute ("id", id)) xml->removeChildElement (e, true);
        juce::MemoryBlock before;
        juce::AudioProcessor::copyXmlToBinary (*xml, before);
        put (old, "style", 1.0f);
        old.setStateInformation (before.getData(), (int) before.getSize());
        std::printf ("      from before: style %.0f, smoothness %.0f, gain %.1f\n", value (old, "style"), value (old, "smooth"), value (old, "gain"));
        check (same, "the style, the attack and the release are saved with the session");
        check (std::abs (value (old, "attack") - 12.0f) < 0.01f && std::abs (value (old, "release") - 50.0f) < 0.5f, "a session from before them takes the usual attack and release");
        check (value (old, "style") < 0.5f && std::abs (value (old, "smooth") - 25.0f) < 0.01f && std::abs (value (old, "gain") - 7.0f) < 0.01f, "a session from before the styles opens in the transparent one, with its gain");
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

    {
        // The phase filter: found by listening, away from the audio thread, then at work, saved, and never on the original.
        LimiterProcessor live;
        live.setRateAndBufferSizeDetails (rate, 512);
        const auto put = [] (LimiterProcessor& x, const char* id, float v) { auto* y = x.state.getParameter (id); y->setValueNotifyingHost (y->convertTo0to1 (v)); };
        put (live, "gain", 4.0f);
        live.prepareToPlay (rate, 512);
        const int plain = live.getLatencySamples();
        const int total = (int) rate * 6 / 512 * 512;
        std::vector<float> in[2];
        for (int i = 0; i < total; ++i)
        {
            float l = 0, r = 0;
            for (int k = 1; k <= 24; ++k)
            {
                l += 0.045f * (float) std::cos (juce::MathConstants<double>::twoPi * 196.0 * k * i / rate);
                r += 0.045f * (float) std::cos (juce::MathConstants<double>::twoPi * 294.0 * k * i / rate);
            }
            in[0].push_back (l); in[1].push_back (r);
        }
        const auto play = [&] (LimiterProcessor& x)
        {
            std::vector<float> out;
            for (int i = 0; i < total; i += 512)
            {
                for (int c = 0; c < 2; ++c) b.copyFrom (c, 0, in[c].data() + i, 512);
                if (i == total / 512 / 3 * 512) x.trace.forget();   // from here on, neither the start nor the change of filter
                x.processBlock (b, midi);
                out.insert (out.end(), b.getReadPointer (0), b.getReadPointer (0) + 512);
                if (x.learner.state() == PhaseLearner::listening) juce::Thread::sleep (1);
            }
            return out;
        };
        const auto strongest = [&] (LimiterProcessor& x) { play (x); return x.trace.mostLimiter.load(); };
        const float before = strongest (live);
        put (live, "phase", 1.0f);
        live.applyAhead();
        const int latency = live.getLatencySamples();
        check (! live.phaseKnown (1) && latency > plain && latency < plain + 0.06 * rate, "the phase filter adds its latency, and is to be learned");
        live.learner.start();
        play (live);
        live.learner.finish();
        for (int i = 0; i < 2000 && live.learner.state() != PhaseLearner::idle; ++i) juce::Thread::sleep (10);
        live.takeLearned();
        live.applyAhead();
        const auto gentle = live.phaseFound (1), full = live.phaseFound (2);
        const float after = strongest (live);
        std::printf ("      left over the ceiling: gentle %.0f%%, full %.0f%%; deepest reduction %.2f dB, then %.2f dB; latency %.0f ms more\n", 100 * gentle.pressing, 100 * full.pressing, before, after, 1000.0 * (latency - plain) / rate);
        check (live.phaseKnown (1) && live.phaseKnown (2) && ! gentle.shape.flat() && gentle.pressing < 0.8 && full.pressing <= gentle.pressing + 0.02 && live.getLatencySamples() == latency && after < 0.7f * before,
               "once learned, it leaves the limiter less to do, and the latency does not move");
        live.listen = LimiterProcessor::original;
        live.reset();
        const auto dry = play (live);
        long notDry = 0;
        for (int i = 0; i + latency < total; ++i) notDry += dry[(size_t) (i + latency)] != in[0][(size_t) i];
        check (notDry == 0, "the original is the input, not the input once filtered");
        live.listen = LimiterProcessor::master;

        juce::MemoryBlock kept;
        live.getStateInformation (kept);
        LimiterProcessor back;
        back.setRateAndBufferSizeDetails (rate, 512);
        back.setStateInformation (kept.getData(), (int) kept.getSize());
        back.prepareToPlay (rate, 512);
        live.prepareToPlay (rate, 512);
        check (back.phaseFound (1).shape == gentle.shape && back.phaseFound (2).shape == full.shape && back.getLatencySamples() == latency && play (back) == play (live), "the filters are saved with the session, and sound the same once it is opened again");
        back.switchSlot();
        check (back.phaseFound (1).shape == gentle.shape, "A and B are for the same piece: both have its filters");
        auto xml = juce::AudioProcessor::getXmlFromBinary (kept.getData(), (int) kept.getSize());
        xml->removeAttribute ("phaseGentle"); xml->removeAttribute ("phaseFull");
        if (auto* e = xml->getChildByAttribute ("id", "phase")) xml->removeChildElement (e, true);
        juce::MemoryBlock old;
        juce::AudioProcessor::copyXmlToBinary (*xml, old);
        back.setStateInformation (old.getData(), (int) old.getSize());
        check (back.state.getRawParameterValue ("phase")->load() < 0.5f && ! back.phaseKnown (1) && back.getLatencySamples() == plain, "a session from before it opens without it, at its former latency");
    }

    {
        // The grain: a tape ahead of the limiter, that is never on the original, adds its delay, and is saved.
        LimiterProcessor x;
        x.setRateAndBufferSizeDetails (rate, 512);
        const auto put = [&] (const char* id, float v) { auto* y = x.state.getParameter (id); y->setValueNotifyingHost (y->convertTo0to1 (v)); };
        x.prepareToPlay (rate, 512);
        const int plain = x.getLatencySamples(), total = (int) rate * 3 / 512 * 512;
        std::vector<float> in;
        for (int i = 0; i < total; ++i) in.push_back (0.5f * (float) std::sin (juce::MathConstants<double>::twoPi * 1000.0 * i / rate));
        const auto play = [&] (LimiterProcessor& y)
        {
            std::vector<float> out;
            for (int i = 0; i < total; i += 512)
            {
                for (int c = 0; c < 2; ++c) b.copyFrom (c, 0, in.data() + i, 512);
                y.processBlock (b, midi);
                out.insert (out.end(), b.getReadPointer (0), b.getReadPointer (0) + 512);
            }
            return out;
        };
        const auto third = [&] (const std::vector<float>& y, double hz)
        {
            std::complex<double> sum;
            const int from = (int) rate;
            for (int i = from; i < from * 2; ++i) sum += (double) y[(size_t) i] * std::polar (1.0, -juce::MathConstants<double>::twoPi * hz * i / rate);
            return 20.0 * std::log10 (2.0 * std::abs (sum) / rate + 1.0e-9);
        };
        const auto before = play (x);
        put ("grain", 1.0f);
        put ("grainlevel", 6.0f);
        x.applyAhead();
        const int latency = x.getLatencySamples();
        const auto vintage = play (x);
        const float hot = juce::Decibels::gainToDecibels (x.tape.takePeak());
        std::printf ("      grain: %.1f ms more; third harmonic %.0f dB without, %.1f dB with; peaks on the tape %+.1f dB\n", 1000.0 * (latency - plain) / rate, third (before, 3000.0) - third (before, 1000.0), third (vintage, 3000.0) - third (vintage, 1000.0), hot);
        check (latency == plain + x.tape.latency() && third (before, 3000.0) < -110.0 && std::abs (third (vintage, 3000.0) - third (vintage, 1000.0) + 34.0) < 1.0 && std::abs (hot) < 0.05f, "peaks at 320 nWb/m come out with the 2% of the vintage machine");
        put ("phase", 1.0f);
        x.applyAhead();
        x.listen = LimiterProcessor::original;
        const int both = x.getLatencySamples();
        x.reset();
        const auto dry = play (x);
        long notDry = 0;
        for (int i = 0; i + both < total; ++i) notDry += dry[(size_t) (i + both)] != in[(size_t) i];
        check (both > latency && notDry == 0, "the original is the input, not the input once recorded");
        x.listen = LimiterProcessor::master;
        put ("phase", 0.0f);
        put ("grain", 2.0f);
        put ("flutter", 1.0f);
        juce::MemoryBlock kept;
        x.getStateInformation (kept);
        LimiterProcessor back;
        back.setRateAndBufferSizeDetails (rate, 512);
        back.setStateInformation (kept.getData(), (int) kept.getSize());
        back.prepareToPlay (rate, 512);
        x.prepareToPlay (rate, 512);
        check (back.getLatencySamples() == latency && play (back) == play (x), "machine, level and flutter are saved with the session, and sound the same once it is opened again");
        auto xml = juce::AudioProcessor::getXmlFromBinary (kept.getData(), (int) kept.getSize());
        for (const auto* id : { "grain", "grainlevel", "flutter" }) if (auto* e = xml->getChildByAttribute ("id", id)) xml->removeChildElement (e, true);
        juce::MemoryBlock old;
        juce::AudioProcessor::copyXmlToBinary (*xml, old);
        back.setStateInformation (old.getData(), (int) old.getSize());
        back.applyAhead();
        check (back.state.getRawParameterValue ("grain")->load() < 0.5f && back.getLatencySamples() == plain, "a session from before it opens without it, at its former latency");
        back.reset();
        x.loadPreset (LimiterProcessor::presetNames().indexOf ("Grain of a vintage tape"));
        check (x.state.getRawParameterValue ("grain")->load() == 1.0f && x.state.getRawParameterValue ("grainlevel")->load() == 12.0f, "there is a preset for it");
        const auto former = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("oreades-former-preset.xml");
        former.replaceWithText ("<OreadesLimiterPreset style=\"1.0\" clip=\"2.0\"/>");
        x.loadPreset (former);
        former.deleteFile();
        check (x.state.getRawParameterValue ("grain")->load() == 0.0f && x.state.getRawParameterValue ("style")->load() == 1.0f && x.state.getRawParameterValue ("clip")->load() == 2.0f, "a preset from before it has none");
        x.loadPreset (0);
        check (x.state.getRawParameterValue ("grain")->load() == 0.0f, "and the default has none");
    }

    base.reset();
    std::printf ("\n%s\n", failures ? "FAILED" : "All good");
    return failures ? 1 : 0;
}
