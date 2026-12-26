// The application as a person uses it: a file is opened, read, processed, and
// the results are there. With a path, also writes a picture of the window.
#include "../app/FileComponent.h"
#include <cstdio>
#include <random>

static int failures = 0;
static void check (bool ok, const char* what) { std::printf ("%s  %s\n", ok ? "ok  " : "FAIL", what); if (! ok) ++failures; }

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    using namespace limiter::offline;
    const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory);
    const auto source = dir.getChildFile ("oreades-app-test.wav");
    {
        // 40 s: quiet music, a louder middle, and attacks here and there
        const double rate = 48000.0;
        const int n = (int) rate * 40;
        WavOut out;
        #ifdef _WIN32
        out.open (fs::path (source.getFullPathName().toWideCharPointer()), rate, 2, true);
       #else
        out.open (fs::path (source.getFullPathName().toStdString()), rate, 2, true);
       #endif
        std::mt19937 rng (2);
        std::normal_distribution<float> noise (0.0f, 1.0f);
        std::uniform_real_distribution<float> uniform (0.0f, 1.0f);
        std::vector<float> l ((size_t) n), r ((size_t) n);
        float a = 0, b = 0;
        for (int i = 0; i < n; ++i)
        {
            const double t = i / rate;
            const float level = 0.04f + 0.10f * (float) std::exp (-std::pow ((t - 22.0) / 6.0, 2.0));
            a += 0.08f * (noise (rng) - a); b += 0.08f * (noise (rng) - b);
            const float notes = (float) (std::sin (2 * 3.14159265 * 110 * t) + 0.5 * std::sin (2 * 3.14159265 * 660 * t));
            l[(size_t) i] = level * (0.8f * notes + 2.5f * a); r[(size_t) i] = level * (0.8f * notes + 2.5f * b);
        }
        for (int hit = 0; hit < 22; ++hit)
        {
            const int at = (int) (rate * (1.0 + 38.0 * uniform (rng)));
            const float height = 0.5f + 0.5f * uniform (rng);
            for (int i = 0; i < 2400; ++i)
            {
                const float v = height * (float) (std::exp (-i / 300.0) * std::sin (2 * 3.14159265 * 1500 * i / rate) + 0.6 * std::exp (-i / 1500.0) * std::sin (2 * 3.14159265 * 90 * i / rate));
                l[(size_t) (at + i)] += v; r[(size_t) (at + i)] += 0.8f * v;
            }
        }
        for (int i = 0; i < n; i += kBlock) out.write (l.data() + i, r.data() + i, std::min (kBlock, n - i));
        out.close();
    }

    app::FileComponent window;
    const auto wait = [&] { for (int i = 0; i < 3000 && window.busy(); ++i) { juce::Thread::sleep (10); window.poll(); } };
    window.open (source);
    wait();
    check (! window.busy() && window.lastResult() == nullptr, "a file is read");
    window.setGain (3.0);
    window.process();
    wait();
    const auto* result = window.lastResult();
    check (result != nullptr && result->peakOut <= -1.0 + 0.02 && ! result->events.empty(), "it is processed: the ceiling holds and the events are listed");
    check (window.masterFile().existsAsFile() && window.masterFile().withFileExtension ("txt").existsAsFile(), "the master and its report are written next to the file");
    if (result != nullptr) std::printf ("      %d events, true peak %.2f dBTP\n", (int) result->events.size(), result->peakOut);

    const auto picture = [&] (const juce::String& name)
    {
        if (argc < 2) return;
        juce::File f (juce::File::getCurrentWorkingDirectory().getChildFile (juce::String (argv[1]) + name));
        f.deleteFile();
        juce::FileOutputStream stream (f);
        juce::PNGImageFormat().writeImageToStream (window.createComponentSnapshot (window.getLocalBounds(), true, 1.5f), stream);
    };
    picture (".png");
    if (result != nullptr && result->events.size() > 3)
    {
        window.chooseEvent (3);   // a click in the list: the waveform goes there
        picture ("-event.png");
    }
    window.setGain (2.0);
    check (window.lastResult() == nullptr, "a setting moved: the results of the old settings are put away");

    for (auto f : { source, window.masterFile(), window.masterFile().withFileExtension ("txt") }) f.deleteFile();
    std::printf ("\n%s\n", failures ? "FAILED" : "All good");
    return failures ? 1 : 0;
}
