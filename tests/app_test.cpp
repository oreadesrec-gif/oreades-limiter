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
    const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getNonexistentChildFile ("oreades-app-test", {});
    dir.createDirectory();   // its own: two of these can run together
    const auto source = dir.getChildFile ("oreades-app-test.wav");
    {
        // 40 s: quiet music, a louder middle, and attacks here and there. Then 4 s of the room alone.
        const double rate = 48000.0;
        const int n = (int) rate * 44;
        WavOut out;
        #ifdef _WIN32
        out.open (fs::path (source.getFullPathName().toWideCharPointer()), rate, 2, 24);
       #else
        out.open (fs::path (source.getFullPathName().toStdString()), rate, 2, 24);
       #endif
        std::mt19937 rng (2);
        std::normal_distribution<float> noise (0.0f, 1.0f);
        std::uniform_real_distribution<float> uniform (0.0f, 1.0f);
        std::vector<float> l ((size_t) n), r ((size_t) n);
        float a = 0, b = 0;
        for (int i = 0; i < n; ++i)
        {
            const double t = i / rate;
            const float level = t < 40.0 ? 0.04f + 0.10f * (float) std::exp (-std::pow ((t - 22.0) / 6.0, 2.0)) : 0.0f, still = 0.004f;
            a += 0.08f * (noise (rng) - a); b += 0.08f * (noise (rng) - b);
            const float notes = (float) (std::sin (2 * 3.14159265 * 110 * t) + 0.5 * std::sin (2 * 3.14159265 * 660 * t));
            l[(size_t) i] = level * (0.8f * notes + 2.5f * a) + still * a; r[(size_t) i] = level * (0.8f * notes + 2.5f * b) + still * b;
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

    app::FileComponent window (false);
    if (argc > 1)   // the window before any file
    {
        juce::File f (juce::File::getCurrentWorkingDirectory().getChildFile (juce::String (argv[1]) + "-empty.png"));
        f.deleteFile();
        juce::FileOutputStream stream (f);
        juce::PNGImageFormat().writeImageToStream (window.createComponentSnapshot (window.getLocalBounds()), stream);
    }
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
    if (result == nullptr) { std::printf ("FAIL  no master: the rest cannot be tested\n"); return 1; }
    if (result != nullptr) std::printf ("      %d events, true peak %.2f dBTP\n", (int) result->events.size(), result->peakOut);

    const auto picture = [&] (const juce::String& name)
    {
        if (argc < 2) return;
        juce::File f (juce::File::getCurrentWorkingDirectory().getChildFile (juce::String (argv[1]) + name));
        f.deleteFile();
        juce::FileOutputStream stream (f);
        juce::PNGImageFormat().writeImageToStream (window.createComponentSnapshot (window.getLocalBounds(), true, 1.5f), stream);
    };
    {
        const auto plain = result->lufsOut;
        for (int strength = 1; strength <= 2; ++strength)
        {
            window.setPhase (strength);
            window.process();
            wait();
            const auto* r = window.lastResult();
            std::printf ("      phase %d: %.0f%% left over the ceiling, %.2f LUFS (%.2f without)\n", strength, r != nullptr ? 100.0 * r->pressing : -1.0, r != nullptr ? r->lufsOut : 0.0, plain);
            check (r != nullptr && r->peakOut <= -1.0 + 0.02 && r->shape.flat() == (r->pressing >= 1.0) && r->pressing > 0.0 && r->pressing <= 1.0 && std::abs (r->lufsOut - plain) < 0.5, "with the phase filter the ceiling holds, at the same loudness");
            window.masterFile().withFileExtension ("txt").deleteFile();
            window.masterFile().deleteFile();
            if (strength == 2) picture ("-phase.png");
        }
        window.setPhase (0);

        // The grain: the file goes through the tape, under the same ceiling.
        for (int machine : { 1, 2 })
        {
            window.setGrain (machine, 14.0);
            window.process();
            wait();
            const auto* r = window.lastResult();
            std::printf ("      grain %d: peaks on the tape %+.1f dB, %.2f LUFS (%.2f without)\n", machine, r != nullptr ? r->onTape : 0.0, r != nullptr ? r->lufsOut : 0.0, plain);
            check (r != nullptr && r->peakOut <= -1.0 + 0.02 && r->onTape > 6.0 && r->changed >= 0.0 && window.settings().grain == machine && window.settings().grainLevel == 14.0 && r->lufsOut < plain + 0.3 && r->lufsOut > plain - 4.0, "with the grain of a tape the ceiling holds");
            window.masterFile().withFileExtension ("txt").deleteFile();
            window.masterFile().deleteFile();
            if (machine == 1) picture ("-grain.png");
        }
        window.setGrain (0);
        window.process();
        wait();
        result = window.lastResult();
    }
    window.setMorning (true);
    picture ("-morning.png");
    window.setMorning (false);
    picture (".png");
    if (result != nullptr && result->events.size() > 3)
    {
        window.showList (true);
        window.chooseEvent (3);   // a click in the list: the waveform goes there
        picture ("-event.png");
    }
    // --- listening, read as a sound card would
    {
        auto& player = window.audio();
        const double rate = 48000.0;
        const auto listen = [&] (double at, int n, double deviceRate)
        {
            std::array<std::vector<float>, 2> out { std::vector<float> ((size_t) n), std::vector<float> ((size_t) n) };
            player.stop();
            std::vector<float> a (4096), b (4096);
            player.render (a.data(), b.data(), 4096, deviceRate);   // fades out
            player.seek (at);
            player.waitUntilReady (2000);
            player.play();
            for (int i = 0; i < n; i += 512)
            {
                player.render (out[0].data() + i, out[1].data() + i, std::min (512, n - i), deviceRate);
                juce::Thread::sleep (1);
            }
            return out;
        };
        const auto read = [&] (const juce::File& f, double at, int n)
        {
            WavIn in;
           #ifdef _WIN32
            in.open (fs::path (f.getFullPathName().toWideCharPointer()));
           #else
            in.open (fs::path (f.getFullPathName().toStdString()));
           #endif
            in.seek ((uint64_t) std::llround (at * rate));
            std::vector<float> l, a (kBlock), b (kBlock);
            for (int got; (int) l.size() < n && (got = in.next (a.data(), b.data())) > 0;) l.insert (l.end(), a.begin(), a.begin() + got);
            l.resize ((size_t) n);
            return l;
        };
        const auto apart = [] (const std::vector<float>& a, const std::vector<float>& b, int from)
        {
            float worst = 0; for (size_t i = (size_t) from; i < a.size(); ++i) worst = std::max (worst, std::abs (a[i] - b[i]));
            return worst;
        };
        const int n = 24000, settled = 1500;
        const auto original = read (source, 5.0, n), master = read (window.masterFile(), 5.0, n);
        player.setEqualLoudness (false);
        player.setListen (app::Player::original);
        const auto heardOriginal = listen (5.0, n, rate);
        player.setListen (app::Player::master);
        const auto heardMaster = listen (5.0, n, rate);
        player.setListen (app::Player::delta);
        const auto heardDelta = listen (5.0, n, rate);
        check (player.hasMaster() && apart (heardOriginal[0], original, settled) == 0.0f && apart (heardMaster[0], master, settled) == 0.0f,
               "original and master are played sample for sample, from the place asked for");
        std::vector<float> sum ((size_t) n), gained ((size_t) n);
        for (size_t i = 0; i < (size_t) n; ++i) { sum[i] = heardMaster[0][i] + heardDelta[0][i]; gained[i] = original[i] * std::pow (10.0f, 3.0f / 20.0f); }
        check (apart (sum, gained, settled) < 1.0e-5f && std::abs (player.position() - 5.5) < 0.02, "the delta is what is missing from the master, and the position follows");

        player.setListen (app::Player::master);
        player.setEqualLoudness (true);
        const auto matched = listen (5.0, n, rate);
        const double drop = result->lufsOut - window.item (0).analysis->integrated;
        std::vector<float> turned = master;
        for (auto& v : turned) v *= (float) std::pow (10.0, -drop / 20.0);
        check (drop > 1.0 && apart (matched[0], turned, settled) < 1.0e-5f, "at equal loudness the master is turned down by what it gained");
        player.setEqualLoudness (false);

        player.setLoop (5.0, 5.25);
        const auto round = listen (5.0, n, rate);
        float loopError = 0;
        for (int i = 1500; i < 12000 - 300; ++i) loopError = std::max (loopError, std::abs (round[0][(size_t) (i + 12000)] - round[0][(size_t) i]));
        check (loopError == 0.0f && player.position() >= 5.0 && player.position() <= 5.25, "a loop goes round the same quarter of a second");
        player.setLoop (0.0, 0.0);

        const auto other = listen (5.0, 22050, 44100.0);   // half a second on a device at 44.1 kHz
        double inPower = 0, outPower = 0;
        for (int i = 1500; i < n; ++i) inPower += master[(size_t) i] * master[(size_t) i];
        for (int i = 1400; i < 22050; ++i) outPower += other[0][(size_t) i] * other[0][(size_t) i];
        check (std::abs (10 * std::log10 ((outPower / 20650) / (inPower / 22500))) < 0.2 && std::abs (player.position() - 5.5) < 0.03, "a device at another rate plays at the right speed and level");
        player.stop();
    }
    {
        app::BlindTest blind;
        blind.start();
        int masters = 0;
        for (int i = 0; i < 200; ++i) { masters += blind.xIsMaster(); blind.answer (blind.xIsMaster()); }
        check (blind.correct() == 200 && blind.chance() < 1.0e-9 && masters > 60 && masters < 140, "blind test: X is drawn at random, and right answers are counted");
        blind.start();
        for (int i = 0; i < 10; ++i) blind.answer (i < 8 ? blind.xIsMaster() : ! blind.xIsMaster());
        check (std::abs (blind.chance() - 56.0 / 1024.0) < 1.0e-6, "8 right out of 10: chance does as well 5.5% of the time");
        window.startBlindTest (true);
        picture ("-blind.png");
        window.startBlindTest (false);
        window.showList (false);
    }

    // --- on the picture: the mouse moves the levels
    {
        auto& view = window.view();
        using View = app::WaveView;
        const auto mouse = [&] (juce::Point<float> from, juce::Point<float> to, bool dragged)
        {
            const auto now = juce::Time::getCurrentTime();
            return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), to, juce::ModifierKeys::leftButtonModifier, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &view, &view, now, from, now, 1, dragged);
        };
        const auto drag = [&] (View::Handle h, float dy)
        {
            const auto a = view.pill (h).getCentre(), b = a.translated (0.0f, dy);
            view.mouseMove (mouse (a, a, false)); view.mouseDown (mouse (a, a, false));
            view.mouseDrag (mouse (a, a.translated (0.0f, dy * 0.5f), true)); view.mouseDrag (mouse (a, b, true)); view.mouseUp (mouse (a, b, true));
        };
        window.showWhole();
        const auto& room = window.item (0).analysis->room;
        std::printf ("      room heard at %.1f s for %.1f s, %.1f LUFS\n", room.from, room.length, room.loudness);
        check (room.found() && std::abs (room.from - 40.0) < 0.4 && ! view.roomMark().isEmpty(), "the room at the end of the file is found, and marked");
        check (view.pill (View::quiet).isEmpty() && ! view.pill (View::top).isEmpty(), "the levels of the quiet passages are only there when they are raised");
        window.setLift (6.0);
        const auto before = window.settings();
        check (before.liftFloor > room.loudness && before.liftFloor < room.loudness + 4.5, "the level of the room starts just over it");
        picture ("-levels.png");
        drag (View::top, 12.0f);
        drag (View::quiet, 10.0f);
        drag (View::room, -10.0f);
        const auto after = window.settings();
        std::printf ("      ceiling %.1f to %.1f, quiet %.0f to %.0f, room %.0f to %.0f\n", before.ceiling, after.ceiling, before.liftBelow, after.liftBelow, before.liftFloor, after.liftFloor);
        check (after.ceiling < before.ceiling && after.liftBelow < before.liftBelow && after.liftFloor > before.liftFloor, "dragged on the picture, each level follows the mouse");
        drag (View::room, -400.0f);
        check (window.settings().liftFloor <= window.settings().liftBelow - 3.0, "the room stays under what is quiet");
        view.enter (View::top, "-1,5"); view.enter (View::room, "58"); view.enter (View::quiet, "-19 LUFS");
        const auto typed = window.settings();
        check (typed.ceiling == -1.5 && typed.liftFloor == -58.0 && typed.liftBelow == -19.0, "and each can be typed");
        view.look (6.0, 0.02);
        picture ("-near.png");
        check (view.showsSignal() && ! view.pill (View::top).isEmpty(), "seen from near, the samples themselves are drawn");
        {
            const double was = window.settings().ceiling;
            drag (View::top, 10.0f);
            check (window.settings().ceiling < was, "and the ceiling can still be dragged");
            view.enter (View::top, "-1.5");
        }
        window.showWhole();
        check (! view.showsSignal(), "and the whole file is mountains again");
        const auto mark = view.roomMark().getCentre();
        view.mouseMove (mouse (mark, mark, false)); view.mouseDown (mouse (mark, mark, false)); view.mouseUp (mouse (mark, mark, false));
        check (std::abs (view.selectionFrom() - room.from) < 1.0e-6 && view.selectionLength() == room.length, "a click on the mark of the room selects it, to listen to it");
        window.audio().stop();
        window.setLift (0.0);
        view.enter (View::top, "1.0");
    }

    // --- raising the quiet passages: seen before rendering, and found in the master
    window.showWhole();
    window.setLift (6.0, -17.0, 80.0);
    window.process();
    wait();
    picture ("-lift.png");
    {
        const auto* lifted = window.lastResult();
        check (lifted != nullptr && lifted->ride.lift > 1.0 && lifted->ride.lifted > 5.0 && lifted->peakOut <= -1.0 + 0.02 && window.audio().hasMaster(), "the quiet passages are raised, under the same ceiling");
    }
    window.setLift (0.0);
    window.process();
    wait();

    window.setGain (2.0);
    check (window.lastResult() == nullptr && ! window.audio().hasMaster(), "a setting moved: the results of the old settings are put away");

    // --- an album: two files, one loudness
    const auto second = dir.getChildFile ("oreades-app-test 2.wav");
    source.copyFileTo (second);
    window.open ({ source, second, window.masterFile() });
    wait();
    check (window.size() == 2 && window.item (0).file == source, "a folder with its own masters: the two files are read, not the master");
    window.takeSuggestion();
    check (window.settings().gain >= 0.0 && window.settings().ceiling <= -1.0, "the suggestion sets the gain and the ceiling");
    window.setLoudness (-17.0);
    window.process();
    wait();
    check (window.lastResult() != nullptr && std::abs (window.albumLoudness() + 17.0) < 0.15, "the album is brought to the loudness wanted");
    check (window.masterFile (0).existsAsFile() && window.masterFile (1).existsAsFile(), "each file has its master");
    window.chooseTrack (1);
    check (window.audio().hasMaster(), "choosing a track brings its master to the player");
    picture ("-album.png");
    window.setSize (1240, 820);   // as small as it goes
    picture ("-small.png");

    // --- delivery, and the project
    const auto bytes = [] (const juce::File& f) { juce::MemoryBlock b; f.loadFileAsData (b); return b; };
    const auto kept = window.masterFile (0);
    const auto before = bytes (kept);
    const auto out = dir.getChildFile ("Masters");
    out.createDirectory();
    window.setBits (24);
    window.setFolder (out);
    window.setWritesDelta (true);
    window.process();
    wait();
    {
        WavIn in;
       #ifdef _WIN32
        in.open (fs::path (window.masterFile (0).getFullPathName().toWideCharPointer()));
       #else
        in.open (fs::path (window.masterFile (0).getFullPathName().toStdString()));
       #endif
        check (window.lastResult() != nullptr && window.masterFile (0).getParentDirectory() == out && in.bits == 24 && ! in.isFloat && out.getNumberOfChildFiles (juce::File::findFiles) == 6,
               "24-bit masters, deltas and reports go to the folder chosen");
    }
    const auto delivered = bytes (window.masterFile (0));
    window.process();
    wait();
    check (window.masterFile (0).getFileName() == "oreades-app-test.master 2.wav" && window.masterFile (1).getFileName() == "oreades-app-test 2.master 2.wav"
           && bytes (kept) == before && out.getNumberOfChildFiles (juce::File::findFiles) == 12, "a second render is numbered: nothing is written over");

    window.setLift (4.0, -19.0, 70.0);
    window.setLift (0.0);
    const auto project = dir.getChildFile (juce::String ("Op. 12") + app::FileComponent::kProject);
    const auto asked = window.settings();
    check (window.saveProject (project) && ! window.hasUnsavedChanges(), "the project is saved");
    window.setBits (16);
    const bool noticed = window.hasUnsavedChanges();
    window.setBits (24);
    check (noticed && ! window.hasUnsavedChanges(), "a setting that moves is a change, and one that moves back is not");
    {
        app::FileComponent again (false);
        const auto waitFor = [&] { for (int i = 0; i < 3000 && again.busy(); ++i) { juce::Thread::sleep (10); again.poll(); } };
        const bool opened = again.openProject (project);
        waitFor();
        auto now = again.settings();
        now.gain = asked.gain;   // looked for again
        check (opened && again.size() == 2 && now == asked && again.projectFile() == project && ! again.hasUnsavedChanges(), "opened in another window: the same files, the same settings");
        again.process();
        waitFor();
        check (again.masterFile (0).getFileName() == "oreades-app-test.master 3.wav" && bytes (again.masterFile (0)) == delivered, "and the same master, to the last bit");

        // the whole folder, moved
        const auto moved = dir.getSiblingFile (dir.getFileName() + " moved");
        dir.copyDirectoryTo (moved);
        again.openProject (moved.getChildFile (project.getFileName()));
        waitFor();
        check (again.size() == 2 && again.item (0).file == moved.getChildFile (source.getFileName()) && ! again.hasUnsavedChanges(), "a folder that was copied opens with its own files");
        again.open (juce::Array<juce::File>());   // lets go of the files: Windows does not replace one that is being played
        waitFor();
        check (moved.getChildFile (second.getFileName()).deleteFile()
               && source.getSiblingFile ("oreades-app-test.master.wav").copyFileTo (moved.getChildFile (source.getFileName())), "      (a file is replaced and another taken away)");
        again.openProject (moved.getChildFile (project.getFileName()));
        waitFor();
        check (again.size() == 2 && again.item (1).file == second && again.hasUnsavedChanges(), "a file that has changed since is noticed");
        const auto text = project.loadFileAsString();
        project.replaceWithText (text.replace ("style=\"0\"", "style=\"1\"").replace ("smoothness=\"25.0\"", "smoothness=\"30.0\"").replace ("attackMs=\"12.0\"", "attackMs=\"5.0\"").replace ("releaseMs=\"50.0\"", "releaseMs=\"250.0\"").replace ("phase=\"0\"", "phase=\"2\"")
                                      .replace ("grain=\"0\"", "grain=\"1\"").replace ("grainLevel=\"12.0\"", "grainLevel=\"18.0\"").replace ("flutter=\"0\"", "flutter=\"1\""));
        again.openProject (project);
        waitFor();
        const bool chosen = again.settings().style == 1 && again.settings().smoothness == 30.0 && again.settings().attack == 5.0 && again.settings().release == 250.0 && again.settings().phase == 2
                         && again.settings().grain == 1 && again.settings().grainLevel == 18.0 && again.settings().flutter;
        again.setSize (argc > 1 ? 1240 : 1320, argc > 1 ? 820 : 900);
        if (argc > 1) { juce::File f (juce::File::getCurrentWorkingDirectory().getChildFile (juce::String (argv[1]) + "-selective.png")); f.deleteFile(); juce::FileOutputStream s (f); juce::PNGImageFormat().writeImageToStream (again.createComponentSnapshot (again.getLocalBounds(), true, 1.5f), s); }
        project.replaceWithText (text.replace ("style=\"0\" ", "").replace ("smoothness=\"25.0\" ", "").replace ("attackMs=\"12.0\" ", "").replace ("releaseMs=\"50.0\" ", "").replace ("phase=\"0\" ", "")
                                      .replace ("grain=\"0\" ", "").replace ("grainLevel=\"12.0\" ", "").replace ("flutter=\"0\" ", ""));
        again.openProject (project);
        waitFor();
        check (chosen && again.settings().style == 0 && again.settings().smoothness == 25.0 && again.settings().attack == 12.0 && again.settings().release == 50.0 && again.settings().phase == 0
               && again.settings().grain == 0 && again.settings().grainLevel == 12.0 && ! again.settings().flutter, "the style and the grain are kept in the project, and one from before opens in the transparent style, without a tape");
        project.replaceWithText ("not a project");
        check (! again.openProject (project) && again.size() == 2, "a damaged project is refused, and the work in progress stays");
        again.open (juce::Array<juce::File>());
        waitFor();
        moved.deleteRecursively();
    }
    window.setLift (4.0);
    picture ("-delivery.png");
    window.audio().setSources ({}, false);
    dir.deleteRecursively();
    std::printf ("\n%s\n", failures ? "FAILED" : "All good");
    return failures ? 1 : 0;
}
