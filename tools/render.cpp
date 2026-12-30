// Runs the limiter on a WAV file from the command line: writes the master and
// what was removed, and prints what the limiter did. No JUCE.
#include "Engine.h"
#include "offline/Offline.h"
#include "GainSmoother.h"
#include <cstdio>
#include <random>

using namespace limiter;
using namespace limiter::offline;

#ifdef _WIN32
extern "C" __declspec (dllimport) int __stdcall SetConsoleOutputCP (unsigned int);
#endif

namespace
{
constexpr double kPi = 3.14159265358979323846;

/** Analyses, renders and prints. */
std::string run (const fs::path& input, const fs::path& masterPath, const fs::path& deltaPath, const Settings& set, Analysis& file, Result& result, bool print = true)
{
    if (const auto error = analyse (input, file); ! error.empty()) return error;
    if (const auto error = process (input, masterPath, deltaPath, set, file, result); ! error.empty()) return error;
    if (print)
        std::fputs (describe (shown (input.filename()), shown (masterPath.filename()), deltaPath.empty() ? std::string() : shown (deltaPath.filename()), set, file, result).c_str(), stdout);
    return {};
}

/** Renders two made-up files and checks what comes back. */
int selfTest()
{
    const auto dir = fs::temp_directory_path();
    const auto source = dir / "oreades-self-test.wav", masterPath = dir / "oreades-self-test.master.wav", deltaPath = dir / "oreades-self-test.delta.wav";
    const double rate = 48000.0;
    const int n = (int) rate * 4;
    int failures = 0;
    const auto check = [&] (bool ok, const char* what) { std::printf ("%s  %s\n", ok ? "ok  " : "FAIL", what); if (! ok) ++failures; };
    {
        WavOut out;
        out.open (source, rate, 2, 24);
        std::mt19937 rng (3);
        std::normal_distribution<float> noise (0.0f, 1.0f);
        std::vector<float> l ((size_t) n), r ((size_t) n);
        float a = 0, b = 0;
        for (int i = 0; i < n; ++i)
        {
            a += 0.2f * (noise (rng) - a); b += 0.2f * (noise (rng) - b);
            const float tone = 0.35f * (float) std::sin (2 * kPi * 110.0 * i / rate) * (i % 24000 < 6000 ? 1.0f : 0.3f);
            l[(size_t) i] = tone + 0.25f * a; r[(size_t) i] = tone + 0.25f * b;
        }
        // one attack, alone, two seconds in
        for (int i = 0; i < 24; ++i) { const float v = 0.9f * (float) (std::sin (2 * kPi * i / 24.0) * (0.5 - 0.5 * std::cos (2 * kPi * (i + 0.5) / 24.0))); l[(size_t) (n / 2 + 9000 + i)] += v; r[(size_t) (n / 2 + 9000 + i)] += v; }
        for (int i = 0; i < n; i += kBlock) out.write (l.data() + i, r.data() + i, std::min (kBlock, n - i));
        out.close();
    }
    {
        Settings set;
        set.gain = 4.0; set.clip = 1.5; set.midSide = true;
        Analysis file; Result res;
        const auto error = run (source, masterPath, deltaPath, set, file, res);
        if (! error.empty()) std::printf ("      %s\n", error.c_str());
        check (error.empty(), "a 24-bit file is read and rendered");
        if (error.empty())
        {
            WavIn m, d, s;
            check (m.open (masterPath).empty() && d.open (deltaPath).empty() && s.open (source).empty() && m.frames == (uint64_t) n && d.frames == (uint64_t) n,
                   "the master and the delta are as long as the file");
            check (res.peakOut <= -1.0 + 0.02 && res.changed > 0.0 && res.changed < 1.0, "the master holds the ceiling, and only part of it is changed");
            std::vector<float> ml (kBlock), mr (kBlock), dl (kBlock), dr (kBlock), sl (kBlock), sr (kBlock);
            double worst = 0.0;
            const float g = (float) std::pow (10.0, set.gain / 20.0);
            for (int i = 0; i < n; i += kBlock)
            {
                const int got = m.next (ml.data(), mr.data());
                d.next (dl.data(), dr.data()); s.next (sl.data(), sr.data());
                for (int k = 0; k < got; ++k) worst = std::max (worst, (double) std::abs (ml[(size_t) k] + dl[(size_t) k] - g * sl[(size_t) k]));
            }
            check (worst < 1.0e-5, "master + delta = the file with its gain, sample for sample");

            // every place where master and file differ is inside a listed event, and the lone attack is one of them
            WavIn m2, s2;
            m2.open (masterPath); s2.open (source);
            long outside = 0;
            for (int i = 0; i < n; i += kBlock)
            {
                const int got = m2.next (ml.data(), mr.data());
                s2.next (sl.data(), sr.data());
                for (int k = 0; k < got; ++k)
                {
                    if (std::abs (ml[(size_t) k] - g * sl[(size_t) k]) < 2.0e-2f) continue;   // more than 0.2 dB at full scale
                    const double t = (i + k) / rate;
                    bool listed = false;
                    for (const auto& e : res.events) listed |= t >= e.start - 0.012 && t <= e.start + e.length + 0.012;
                    if (! listed) ++outside;
                }
            }
            const double attack = (n / 2 + 9000) / rate;
            bool found = false;
            for (const auto& e : res.events) found |= attack >= e.start - 0.02 && attack <= e.start + e.length + 0.02 && e.over > 0.0f;
            std::printf ("      %d events, %ld changed samples outside them\n", (int) res.events.size(), outside);
            check (! res.events.empty() && outside == 0 && found, "the list of events covers every change, at the right place in the file");

            const auto guess = estimate (file, set.gain, set.ceiling);
            check (guess.peaks > 0 && guess.highest > 0.0 && guess.seconds > 0.0 && estimate (file, -20.0, set.ceiling).peaks == 0,
                   "the estimate counts the peaks over the ceiling without rendering");
        }
    }
    {
        // Three attacks over quiet music: three events, each where its attack is.
        WavOut out;
        out.open (source, rate, 2, 32);
        std::mt19937 rng (9);
        std::normal_distribution<float> noise (0.0f, 1.0f);
        std::vector<float> l ((size_t) n), r ((size_t) n);
        float a = 0, b = 0;
        for (int i = 0; i < n; ++i) { a += 0.1f * (noise (rng) - a); b += 0.1f * (noise (rng) - b); l[(size_t) i] = 0.1f * a; r[(size_t) i] = 0.1f * b; }
        const double times[] { 1.0, 2.0, 3.0 };
        for (double t : times)
            for (int i = 0; i < 24; ++i)
            {
                const float v = 1.8f * (float) (std::sin (2 * kPi * i / 24.0) * (0.5 - 0.5 * std::cos (2 * kPi * (i + 0.5) / 24.0)));
                l[(size_t) ((int) (t * rate) + i)] += v; r[(size_t) ((int) (t * rate) + i)] += v;
            }
        for (int i = 0; i < n; i += kBlock) out.write (l.data() + i, r.data() + i, std::min (kBlock, n - i));
        out.close();
        Settings set;
        Analysis file; Result res;
        const auto error = run (source, masterPath, fs::path(), set, file, res);
        bool placed = error.empty() && res.events.size() == 3;
        for (size_t k = 0; placed && k < 3; ++k)
            placed = std::abs (res.events[k].start - times[k]) < 0.03 && res.events[k].length < 0.5 && res.events[k].over > 0.5f && res.events[k].deepest() > 0.3f;
        check (placed && estimate (file, 0.0, set.ceiling).peaks == 3, "three attacks give three events, each at its place, and the estimate had counted three");
    }
    {
        // Loud, quiet, silence, quiet, loud: the quiet is raised, the loud is untouched to the bit.
        WavOut out;
        out.open (source, rate, 2, 32);
        std::mt19937 rng (12);
        std::normal_distribution<float> noise (0.0f, 1.0f);
        const float levels[] { 0.2f, 0.02f, 0.00005f, 0.02f, 0.2f };   // about 20 dB apart
        const int part = (int) rate * 15, total = part * 5;
        std::vector<float> l ((size_t) kBlock), r ((size_t) kBlock);
        float a = 0, b = 0;
        for (int i = 0; i < total; i += kBlock)
        {
            for (int k = 0; k < kBlock; ++k)
            {
                a += 0.2f * (noise (rng) - a); b += 0.2f * (noise (rng) - b);
                const float level = levels[std::min (4, (i + k) / part)];
                const int into = (i + k) - part - (int) rate * 7;   // an accent in the middle of the first quiet passage: 50 ms, 14 dB up
                const float accent = into >= 0 && into < (int) (rate * 0.05) ? 5.0f : 1.0f;
                l[(size_t) k] = level * accent * a; r[(size_t) k] = level * accent * b;
            }
            out.write (l.data(), r.data(), std::min (kBlock, total - i));
        }
        out.close();
        Analysis file; Result res;
        analyse (source, file);
        Settings set;
        const auto quiet = quietOf ({ &file });
        set.lift = 6.0; set.liftStrength = 100.0; set.liftBelow = quiet.below; set.liftFloor = quiet.floor;
        const auto error = run (source, masterPath, fs::path(), set, file, res);
        const auto gainAt = [&] (double t) { return 20.0 * std::log10 (res.ride.gain.empty() ? 1.0 : (double) res.ride.at ((uint64_t) (t * rate))); };
        check (error.empty() && std::abs (gainAt (22.0) - 6.0) < 0.05 && std::abs (gainAt (37.0) - 6.0) < 0.05 && std::abs (gainAt (52.0) - 6.0) < 0.05,
               "a quiet passage is raised as asked, accent included, and the gain is held through a silence");
        WavIn m, s;
        m.open (masterPath); s.open (source);
        std::vector<float> ml (kBlock), mr (kBlock);
        long moved = 0;
        for (int i = 0; i < total; i += kBlock)
        {
            const int got = m.next (ml.data(), mr.data());
            s.next (l.data(), r.data());
            for (int k = 0; k < got; ++k) if (i + k < part - (int) (0.3 * rate) || i + k > 4 * part + (int) (0.3 * rate)) moved += ml[(size_t) k] != l[(size_t) k] || mr[(size_t) k] != r[(size_t) k];
        }
        check (moved == 0 && res.ride.fastest < 3.0, "the loud passages around it come out bit for bit, and no move is faster than 3 dB per second");
    }
    {
        // An album: the file above, and the same 6 dB lower. One gain, a loudness for the two together.
        const auto second = dir / "oreades-self-test-2.wav", secondMaster = dir / "oreades-self-test-2.master.wav";
        std::vector<Track> tracks (2);
        Analysis files[2];
        {
            WavIn in; WavOut out;
            in.open (source);
            out.open (second, rate, 2, 32);
            std::vector<float> l (kBlock), r (kBlock);
            for (int got; (got = in.next (l.data(), r.data())) > 0;)
            {
                for (int i = 0; i < got; ++i) { l[(size_t) i] *= 0.5f; r[(size_t) i] *= 0.5f; }
                out.write (l.data(), r.data(), got);
            }
            out.close();
        }
        analyse (source, files[0]); analyse (second, files[1]);
        tracks[0].input = source; tracks[0].master = masterPath; tracks[0].file = &files[0];
        tracks[1].input = second; tracks[1].master = secondMaster; tracks[1].file = &files[1];
        Settings set;
        set.loudness = std::round (integratedOf ({ &files[0].blocks, &files[1].blocks })) + 3.0;
        double album = 0.0;
        const auto error = processAlbum (tracks, set, album);
        std::printf ("      album wanted at %.1f LUFS: %.2f with %.1f dB; tracks %.1f and %.1f LUFS\n", set.loudness, album, set.gain, tracks[0].result.lufsOut, tracks[1].result.lufsOut);
        check (error.empty() && std::abs (album - set.loudness) <= 0.1, "an album reaches the loudness asked for");
        check (std::abs (tracks[0].result.lufsDriven - tracks[1].result.lufsDriven - 6.02) < 0.1 && std::abs (integratedOf ({ &files[0].blocks }) - files[0].integrated) < 0.1,
               "with one gain for all: the level between the tracks is kept");
        const auto s = suggest ({ &files[0], &files[1] });
        const auto e = estimate (files[0], s.gain, s.ceiling);
        check (s.gain >= 0.0 && e.highest <= 3.05, "the suggestion leaves no peak more than 3 dB over the ceiling");
        tracks[1].input = masterPath;
        check (! processAlbum (tracks, set, album).empty(), "a master is not written over a file of the album");
        for (const auto& p : { second, secondMaster }) { std::error_code ignored; fs::remove (p, ignored); }
    }
    {
        // The room: music, a pause with the room alone, a held note softer than the room, a fade to nothing.
        const double lengths[] { 6.0, 3.0, 6.0, 4.0, 4.0, 5.0 };
        std::mt19937 rng (9);
        std::normal_distribution<float> noise (0.0f, 1.0f);
        std::vector<float> l;
        float a = 0.0f;
        for (int part = 0; part < 6; ++part)
        {
            const int count = (int) (lengths[part] * rate);
            for (int i = 0; i < count; ++i)
            {
                a += 0.05f * (noise (rng) - a);
                const double t = (double) l.size() / rate, music = 0.1 * std::sin (2 * kPi * 440 * t) * (0.6 + 0.4 * std::sin (2 * kPi * 3 * t));
                l.push_back (part == 1 ? 0.003f * a : part == 3 ? 0.0002f * (float) std::sin (2 * kPi * 440 * t)
                           : part == 5 ? 0.003f * a * (float) std::pow (10.0, -3.0 * i / count * 1.5) : (float) music + 0.003f * a);
            }
        }
        { WavOut out; out.open (source, rate, 2, 32); for (int i = 0; i < (int) l.size(); i += kBlock) out.write (l.data() + i, l.data() + i, std::min (kBlock, (int) l.size() - i)); out.close(); }
        Analysis file;
        analyse (source, file);
        const auto quiet = quietOf ({ &file });
        std::printf ("      room: %.1f LUFS from %.1f s for %.1f s; held under %.0f\n", file.room.loudness, file.room.from, file.room.length, quiet.floor);
        double drawn = 0.0, power = 0.0;
        for (float p : file.power) drawn += (double) p * file.bucket;
        for (float v : l) power += (double) v * v;
        check (std::abs (drawn / power - 1.0) < 1.0e-4, "the average level that is drawn is that of the file");
        check (file.room.found() && std::abs (file.room.from - 6.0) < 0.35 && std::abs (file.room.length - 3.0) < 0.6 && quiet.floor > file.room.loudness + 2.9 && quiet.floor < file.room.loudness + 4.1,
               "the room is found in the pause: not in a softer note, nor in the fade");
    }
    {
        // Delivery: 16 and 24 bits. A tone far under the last bit of 16 must survive, and its error must be plain hiss.
        const int count = (int) rate * 4;
        std::vector<float> l ((size_t) count);
        for (int i = 0; i < count; ++i) l[(size_t) i] = 0.4f / 32768.0f * (float) std::sin (2 * kPi * 1000.0 * i / rate);
        { WavOut out; out.open (source, rate, 2, 32); for (int i = 0; i < count; i += kBlock) out.write (l.data() + i, l.data() + i, std::min (kBlock, count - i)); out.close(); }
        const auto read = [&] (const fs::path& p)
        {
            WavIn in; in.open (p);
            std::vector<float> all, a (kBlock), b (kBlock);
            for (int got; (got = in.next (a.data(), b.data())) > 0;) all.insert (all.end(), a.begin(), a.begin() + got);
            return all;
        };
        const auto tone = [&] (const std::vector<float>& x, double hz)   // amplitude, in steps of 16 bits
        {
            double re = 0, im = 0;
            for (size_t i = 0; i < x.size(); ++i) { re += x[i] * std::cos (2 * kPi * hz * (double) i / rate); im += x[i] * std::sin (2 * kPi * hz * (double) i / rate); }
            return 2.0 * std::hypot (re, im) / (double) x.size() * 32768.0;
        };
        Settings set; Analysis file; Result res;
        set.bits = 16;
        const auto e1 = run (source, masterPath, {}, set, file, res, false);
        const auto out16 = read (masterPath);
        double power = 0; bool whole = true;
        for (size_t i = 0; i < out16.size(); ++i) { const double e = (out16[i] - l[i]) * 32768.0; power += e * e; whole &= std::abs (out16[i] * 32768.0 - std::round (out16[i] * 32768.0)) < 1.0e-6; }
        power /= (double) std::max<size_t> (1, out16.size());
        std::printf ("      16 bits: tone of 0.40 steps comes out at %.3f, third harmonic %.3f, noise %.3f steps squared (triangular dither: 0.25)\n", tone (out16, 1000.0), tone (out16, 3000.0), power);
        check (e1.empty() && whole && out16.size() == l.size() && res.dithered && std::abs (tone (out16, 1000.0) - 0.4) < 0.02 && tone (out16, 3000.0) < 0.01 && std::abs (power - 0.25) < 0.01,
               "16 bits: what is under the last bit is kept, without distortion, in a steady hiss");
        const auto first = out16;
        run (source, masterPath, {}, set, file, res, false);
        check (read (masterPath) == first, "a master made twice is the same file");
        // that 16-bit file again, into 24 and 16 bits: nothing to do, nothing is done
        fs::rename (masterPath, source);
        bool same = true;
        for (const int bits : { 16, 24, 32 }) { set.bits = bits; run (source, masterPath, {}, set, file, res, false); same &= read (masterPath) == first && ! res.dithered; }
        check (same, "a file that needs nothing is not dithered: it comes out bit for bit");

        // names, and what is left after a failure
        const auto folder = dir / "oreades-self-test";
        std::error_code ignored;
        fs::create_directory (folder, ignored);
        std::vector<Track> two (2);
        two[0].input = source; two[1].input = dir / "other" / "Oreades-Self-Test.wav";
        nameOutputs (two, folder, true);
        const bool apart = shown (two[0].master) != shown (two[1].master) && shown (two[1].master.filename()) == "Oreades-Self-Test (track 2).master.wav";
        std::ofstream (two[1].report) << "a report";
        nameOutputs (two, folder, true);
        check (apart && shown (two[0].master.filename()) == "oreades-self-test.master 2.wav" && shown (two[1].delta.filename()) == "Oreades-Self-Test (track 2).delta 2.wav",
               "nothing is written over: the whole album takes the next number");
        two[0].file = two[1].file = &file;   // the second one cannot be read
        double loudness = 0.0;
        const auto error = processAlbum (two, set, loudness);
        check (! error.empty() && ! fs::exists (two[0].master) && ! fs::exists (two[0].delta) && ! fs::exists (two[1].master), "an album that fails leaves no half of it behind");
        fs::remove_all (folder, ignored);
    }
    {
        // Loud and quiet passages, 24 LU apart, to bring within 12 LU.
        WavOut out;
        out.open (source, rate, 2, 32);
        std::mt19937 rng (5);
        std::normal_distribution<float> noise (0.0f, 1.0f);
        const float levels[] { 0.25f, 0.016f, 0.07f, 0.016f, 0.25f, 0.03f };
        std::vector<float> l ((size_t) kBlock), r ((size_t) kBlock);
        float a = 0, b = 0, level = levels[0];
        const int total = (int) rate * 72;
        for (int i = 0; i < total; i += kBlock)
        {
            for (int k = 0; k < kBlock; ++k)
            {
                level += 0.0002f * (levels[std::min (5, (i + k) / ((int) rate * 12))] - level);
                a += 0.2f * (noise (rng) - a); b += 0.2f * (noise (rng) - b);
                l[(size_t) k] = level * a; r[(size_t) k] = level * b;
            }
            out.write (l.data(), r.data(), std::min (kBlock, total - i));
        }
        out.close();
        Settings wide, narrow;
        narrow.range = 12.0;
        Analysis file; Result before, after;
        const auto e1 = run (source, masterPath, deltaPath, wide, file, before, false);
        const auto e2 = run (source, masterPath, deltaPath, narrow, file, after);
        check (e1.empty() && e2.empty() && before.rangeOut > 18.0 && std::abs (before.rangeOut - file.range) < 0.2, "without a target the loudness range is left as it is");
        check (after.rangeOut <= 12.0 + 0.005 && after.rangeOut > 11.0, "with a target of 12 LU the master is within it, and not far under");
        check (after.ride.up > 3.0 && after.ride.down > -0.05 && after.ride.fastest < 5.0 && after.peakOut <= -1.0 + 0.02, "by raising the quiet passages, over seconds, under the same ceiling");
    }
    {
        // Peaks built by harmonics in step: a phase filter takes them apart, changes no level, and is left out where it is of no use.
        WavOut out;
        out.open (source, rate, 2, 32);
        std::vector<float> l ((size_t) n), r ((size_t) n);
        for (int i = 0; i < n; ++i)
            for (int k = 1; k <= 24; ++k)
            {
                const double t = i / rate;
                l[(size_t) i] += (float) (0.045 * std::cos (2 * kPi * 196.0 * k * t)); r[(size_t) i] += (float) (0.045 * std::cos (2 * kPi * 294.0 * k * t));
            }
        for (int i = 0; i < n; i += kBlock) out.write (l.data() + i, r.data() + i, std::min (kBlock, n - i));
        out.close();
        Settings set;
        set.gain = 4.0;
        Analysis file; Result plain, res[2];
        std::string error = run (source, masterPath, deltaPath, set, file, plain, false);
        double worst = 0.0;
        for (int s = 0; s < 2 && error.empty(); ++s)
        {
            set.phase = s == 0 ? PhaseShape::gentle : PhaseShape::full;
            error = run (source, masterPath, deltaPath, set, file, res[s], false);
            WavIn m, d;
            if (! error.empty() || ! m.open (masterPath).empty() || ! d.open (deltaPath).empty()) { error = "not written"; break; }
            std::vector<float> ml (kBlock), mr (kBlock), dl (kBlock), dr (kBlock);
            double power[2] {}, was[2] {};
            for (int i = 0; i < n; i += kBlock)
            {
                const int got = m.next (ml.data(), mr.data());
                d.next (dl.data(), dr.data());
                for (int k = 0; k < got; ++k)
                {
                    if (i + k < 9600 || i + k >= n - 9600) continue;   // away from the ends
                    const double a = ml[(size_t) k] + dl[(size_t) k], b = mr[(size_t) k] + dr[(size_t) k];
                    power[0] += a * a; power[1] += b * b;
                    was[0] += std::pow (l[(size_t) (i + k)], 2.0); was[1] += std::pow (r[(size_t) (i + k)], 2.0);
                }
            }
            for (int c = 0; c < 2; ++c) worst = std::max (worst, std::abs (10.0 * std::log10 (power[c] / was[c]) - set.gain));
        }
        std::printf ("      %s left over the ceiling: gentle %.0f%%, full %.0f%%; taken by the limiter %.2f, %.2f and %.2f LU; levels within %.4f dB\n", error.c_str(), 100 * res[0].pressing, 100 * res[1].pressing,
                     plain.lufsDriven - plain.lufsOut, res[0].lufsDriven - res[0].lufsOut, res[1].lufsDriven - res[1].lufsOut, worst);
        check (error.empty() && plain.shape.flat() && ! res[0].shape.flat() && res[0].pressing < 0.8 && res[1].pressing < res[0].pressing && worst < 0.01
               && res[1].lufsDriven - res[1].lufsOut < plain.lufsDriven - plain.lufsOut && res[1].peakOut <= set.ceiling + 0.02, "the phase filter leaves the limiter less to do, and changes no level");
        set.gain = -12.0;
        error = run (source, masterPath, fs::path(), set, file, res[0], false);
        check (error.empty() && res[0].shape.flat() && res[0].changed == 0.0, "nothing over the ceiling: no phase filter");

        // The grain: the file goes through the tape, comes out in its place, and the ceiling still holds. With the phase filter behind it too.
        double worstFit = 1.0, lost[2] {}, residue[2] {};
        for (int m = 0; m < 2 && error.empty(); ++m)
        {
            set = Settings();
            set.gain = 2.0;
            set.grain = m == 0 ? Tape::vintage : Tape::modern;
            set.grainLevel = 0.0;   // these peaks are far over the rest
            set.phase = m == 0 ? PhaseShape::off : PhaseShape::gentle;
            error = run (source, masterPath, deltaPath, set, file, res[m], false);
            WavIn in, d;
            if (! error.empty() || ! in.open (masterPath).empty() || ! d.open (deltaPath).empty()) { error = "not written"; break; }
            std::vector<float> ml (kBlock), mr (kBlock), dl (kBlock), dr (kBlock);
            double both = 0.0, one = 0.0, other = 0.0;
            for (int i = 0; i < n; i += kBlock)
            {
                const int got = in.next (ml.data(), mr.data());
                d.next (dl.data(), dr.data());
                for (int k = 0; k < got; ++k)
                {
                    const double a = ml[(size_t) k] + dl[(size_t) k], b = l[(size_t) (i + k)];
                    both += a * b; one += a * a; other += b * b;
                }
            }
            const double fit = both / std::sqrt (one * other);
            if (m == 0) worstFit = fit;   // the phase filter moves the other one
            lost[m] = 10.0 * std::log10 (one / other) - set.gain; residue[m] = res[m].onTape;
        }
        std::printf ("      %s through the tape: alike at %.4f, levels moved by %.2f and %.2f dB, peaks at %+.1f and %+.1f dB (%+.1f in the file), %.2f and %.2f dBTP out\n", error.c_str(), worstFit, lost[0], lost[1], residue[0], residue[1], file.truePeak, res[0].peakOut, res[1].peakOut);
        check (error.empty() && worstFit > 0.99 && worstFit < 0.99999 && std::abs (lost[1]) < 0.6 && res[0].peakOut <= set.ceiling + 0.02 && res[1].peakOut <= set.ceiling + 0.02 && std::abs (residue[0] - residue[1]) < 0.01
               && residue[0] <= file.truePeak && residue[0] > file.truePeak - 1.5, "the tape gives its grain, in time with the file, under the same ceiling");
        const auto said = describe ("a", "b", "", set, file, res[1]);
        check (said.find ("grain of a modern tape recorded at 0.0 dB") != std::string::npos && ! copies (file, set, false), "and the report says so");
    }
    for (const auto& p : { source, masterPath, deltaPath }) { std::error_code ignored; fs::remove (p, ignored); }
    std::printf ("\n%s\n", failures ? "FAILED" : "All good");
    return failures ? 1 : 0;
}

void usage()
{
    std::printf ("\nOreades Limiter, rendering WAV files\n\n"
                 "  oreades-render file.wav [more files.wav] [settings]\n\n"
                 "Several files are an album: the same settings and the same gain for all.\n\n"
                 "  --gain 4            gain in dB (default 0)\n"
                 "  --loudness -16      integrated loudness wanted, in LUFS, for all the files together: finds the one gain that gives it\n"
                 "  --suggest           takes the gain and the ceiling from the files: the most gain that leaves the limiter a light task\n"
                 "  --ceiling -1        maximum true peak in dBTP (default -1)\n"
                 "  --style transparent transparent (default): peaks taken down by short pulses that the music hides, the level left alone;\n"
                 "                      selective: lowers only the bands that make the peak. The settings marked (selective) choose it\n"
                 "  --smoothness 50     transparent style, from 0 (the level moves the least) to 100%% (what is added is the best hidden) (default 50)\n"
                 "  --attack 12         transparent style, in ms: over how long the level comes down before a peak (2 to 20, default 12)\n"
                 "  --release-time 50   transparent style, in ms: how fast the level comes back after a peak (10 to 1000, default 50)\n"
                 "  --grain vintage     plays the file through a tape machine before the limiter, for its grain: off (default), vintage (a tube\n"
                 "                      machine of the early sixties) or modern (a transistor machine of the late seventies)\n"
                 "  --grain-level 12    how hot the tape is, in dB: how far over 320 nWb/m a peak at full scale is recorded (0 to 30, default 12)\n"
                 "  --flutter           lets the speed of the tape drift, as it did\n"
                 "  --phase gentle      rebuilds the peaks before the limiter with a filter found for each file, that changes no level at any frequency\n"
                 "                      but moves some of them by a fraction of a millisecond: off (default), gentle (0.56 ms from 500 Hz\n"
                 "                      up, the lowest published threshold) or full (more effect, up to 3 ms in the low end)\n"
                 "  --selectivity 60    (selective) from 0 to 100%% (default 60)\n"
                 "  --clip 2            how much of a peak may be shaved rather than turned down, in dB (default 0)\n"
                 "  --softness 50       (selective) softness of the clip, from 0 to 100%% (default 0: hard)\n"
                 "  --short-peak 1      (selective) time over the ceiling, in ms, up to which a peak is clipped at full depth\n"
                 "  --long-peak 3.5     (selective) time, in ms, from which it is left to the limiter\n"
                 "  --release short     (selective) how the gain comes back: short (default) or fitted after a short, isolated peak; steady holds it through held chords\n"
                 "  --lift 6            raises the quiet passages by this much at most, in dB (default 0: off); the loud ones are untouched\n"
                 "  --lift-below -28    loudness under which a passage is quiet, in LUFS (default: from the files)\n"
                 "  --lift-strength 50  part of the distance to that loudness that is made up, in %% (default 50)\n"
                 "  --lift-floor -55    loudness under which there is only the room, in LUFS: the gain is held (default: from the files)\n"
                 "  --lift-time 6       seconds a gain move takes (default 6)\n"
                 "  --range 20          loudness range wanted at most, in LU (EBU Tech 3342): a slow gain ride before the limiter\n"
                 "  --range-from quiet  what the ride moves: quiet (raises the quiet passages, default), loud (lowers the loud ones) or both\n"
                 "  --range-time 6      seconds a gain move takes (default 6)\n"
                 "  --mid-side          (selective) mid and side processed separately\n"
                 "  --protect 60        (selective) in mid/side: from -100 (mid protected) to 100 (side protected)\n"
                 "  --events 10         how many of the places where the limiter worked are listed, deepest first (default 10)\n"
                 "  --out path          start of the names of the files written (one file only; default: next to the file)\n"
                 "  --folder path       where the files are written (default: next to each file)\n"
                 "  --overwrite         writes over the files of a former render, instead of numbering the new ones\n"
                 "  --bits 24           of the master: 32 (float, default), 24 or 16, with triangular dither; the delta is always 32-bit float\n"
                 "  --no-delta          does not write the file of what is removed\n\n"
                 "Writes file.master.wav and file.delta.wav (master + delta = the file with its gain, its ride, its grain and its phase filter),\n"
                 "or file.master 2.wav if there is already one,\n"
                 "and prints what the limiter did. Mono or stereo files, PCM or float, RF64 included.\n\n");
}

int main_ (const std::vector<fs::path>& args)
{
    bool styleGiven = false, implied = false;   // a setting of the selective style chooses it
    Settings set;
    fs::path prefix, folder;
    std::vector<fs::path> inputs;
    bool wantDelta = true, overwrite = false, wantSuggestion = false, belowGiven = false, floorGiven = false;
    double events = 10.0;
    for (size_t i = 0; i < args.size(); ++i)
    {
        const auto a = shown (args[i]);
        const auto value = [&] (double low, double high, double& into)
        {
            if (i + 1 >= args.size()) return false;
            auto text = shown (args[++i]);
            for (auto& c : text) if (c == ',') c = '.';
            char* end = nullptr;
            const double v = std::strtod (text.c_str(), &end);
            if (end == text.c_str() || v < low || v > high) return false;
            into = v;
            return true;
        };
        const auto word = [&] { return i + 1 < args.size() ? shown (args[++i]) : std::string(); };
        bool ok = true;
        if (a == "--self-test") return selfTest();
        else if (a == "--gain") ok = value (-24.0, 24.0, set.gain);
        else if (a == "--loudness") ok = value (-40.0, -5.0, set.loudness);
        else if (a == "--suggest") wantSuggestion = true;
        else if (a == "--ceiling") ok = value (-12.0, 0.0, set.ceiling);
        else if (a == "--style")
        {
            const auto which = word();
            if (which == "transparent") set.style = limiter::Engine::transparent;
            else if (which == "selective") set.style = limiter::Engine::selective;
            else ok = false;
            styleGiven = true;
        }
        else if (a == "--smoothness") ok = value (0.0, 100.0, set.smoothness);
        else if (a == "--attack") ok = value (2.0, 20.0, set.attack);
        else if (a == "--release-time") ok = value (10.0, 1000.0, set.release);
        else if (a == "--grain")
        {
            const auto which = word();
            if (which == "off") set.grain = limiter::Tape::off;
            else if (which == "vintage") set.grain = limiter::Tape::vintage;
            else if (which == "modern") set.grain = limiter::Tape::modern;
            else ok = false;
        }
        else if (a == "--grain-level") ok = value (0.0, 30.0, set.grainLevel);
        else if (a == "--flutter") set.flutter = true;
        else if (a == "--phase")
        {
            const auto which = word();
            if (which == "off") set.phase = PhaseShape::off;
            else if (which == "gentle") set.phase = PhaseShape::gentle;
            else if (which == "full") set.phase = PhaseShape::full;
            else ok = false;
        }
        else if (a == "--selectivity") { ok = value (0.0, 100.0, set.selectivity); implied = true; }
        else if (a == "--clip") ok = value (0.0, 6.0, set.clip);
        else if (a == "--softness") ok = value (0.0, 100.0, set.softness);
        else if (a == "--short-peak") ok = value (0.0, 1000.0, set.shortCrest);
        else if (a == "--long-peak") ok = value (0.0, 1000.0, set.longCrest);
        else if (a == "--protect") { ok = value (-100.0, 100.0, set.protect); implied = true; }
        else if (a == "--lift") ok = value (0.0, 18.0, set.lift);
        else if (a == "--lift-below") { ok = value (-60.0, -8.0, set.liftBelow); belowGiven = true; }
        else if (a == "--lift-strength") ok = value (0.0, 100.0, set.liftStrength);
        else if (a == "--lift-floor") { ok = value (-90.0, -20.0, set.liftFloor); floorGiven = true; }
        else if (a == "--lift-time") ok = value (1.0, 30.0, set.liftTime);
        else if (a == "--range") ok = value (1.0, 60.0, set.range);
        else if (a == "--range-time") ok = value (1.0, 60.0, set.rangeTime);
        else if (a == "--events") ok = value (0.0, 100000.0, events);
        else if (a == "--range-from")
        {
            const auto which = word();
            if (which == "quiet") set.rangeFromQuiet = 1.0;
            else if (which == "loud") set.rangeFromQuiet = 0.0;
            else if (which == "both") set.rangeFromQuiet = 0.5;
            else ok = false;
        }
        else if (a == "--release")
        {
            implied = true;
            const auto which = word();
            if (which == "steady") set.returnStyle = ReleaseState::steady;
            else if (which == "short") set.returnStyle = ReleaseState::shortened;
            else if (which == "fitted") set.returnStyle = ReleaseState::fitted;
            else ok = false;
        }
        else if (a == "--mid-side") set.midSide = implied = true;
        else if (a == "--24") set.bits = 24;   // its former name
        else if (a == "--bits") { double bits = 0.0; ok = value (16.0, 32.0, bits) && (bits == 16.0 || bits == 24.0 || bits == 32.0); if (ok) set.bits = (int) bits; }
        else if (a == "--no-delta") wantDelta = false;
        else if (a == "--overwrite") overwrite = true;
        else if (a == "--folder") { if (i + 1 < args.size()) folder = args[++i]; else ok = false; }
        else if (a == "--out") { if (i + 1 < args.size()) prefix = args[++i]; else ok = false; }
        else if (a.rfind ("--", 0) == 0) ok = false;
        else inputs.push_back (args[i]);
        if (! ok) { std::printf ("\nSetting not understood: %s\n", a.c_str()); usage(); return 2; }
    }
    if (implied && ! styleGiven) set.style = limiter::Engine::selective;
    if (inputs.empty() || (inputs.size() > 1 && ! prefix.empty())) { usage(); return 2; }

    std::vector<Analysis> files (inputs.size());
    std::vector<Track> tracks (inputs.size());
    std::vector<const Analysis*> all;
    for (size_t i = 0; i < inputs.size(); ++i)
    {
        if (const auto error = analyse (inputs[i], files[i]); ! error.empty())
        {
            std::printf ("\n%s: %s\n\n", shown (inputs[i]).c_str(), error.c_str());
            return 1;
        }
        tracks[i].input = inputs[i];
        tracks[i].file = &files[i];
        all.push_back (&files[i]);
    }
    if (prefix.empty()) nameOutputs (tracks, folder, wantDelta, overwrite);
    else   // named by hand: that name
    {
        std::error_code ignored;
        tracks[0].master = prefix; tracks[0].master += ".master.wav";
        if (wantDelta) { tracks[0].delta = prefix; tracks[0].delta += ".delta.wav"; }
        if (! overwrite && (fs::exists (tracks[0].master, ignored) || (wantDelta && fs::exists (tracks[0].delta, ignored))))
        {
            std::printf ("\n%s is already there: choose another name, or add --overwrite\n\n", shown (tracks[0].master).c_str());
            return 1;
        }
    }
    const auto quiet = quietOf (all);
    if (! belowGiven) set.liftBelow = quiet.below;
    if (! floorGiven) set.liftFloor = quiet.floor;
    if (wantSuggestion)
    {
        const auto s = suggest (all);
        set.gain = s.gain; set.ceiling = s.ceiling;
        std::printf ("\n  suggested  : gain %s dB, ceiling %s dBTP\n", num (s.gain).c_str(), num (s.ceiling).c_str());
    }

    double albumLoudness = -100.0;
    if (const auto error = processAlbum (tracks, set, albumLoudness); ! error.empty())
    {
        std::printf ("\n%s\n\n", error.c_str());
        return 1;
    }
    bool inRange = true;
    for (size_t i = 0; i < tracks.size(); ++i)
    {
        const auto& t = tracks[i];
        std::fputs (describe (shown (t.input.filename()), shown (t.master.filename()), t.delta.empty() ? std::string() : shown (t.delta.filename()), set, files[i], t.result, (int) events).c_str(), stdout);
        inRange &= set.range <= 0.0 || t.result.rangeOut <= set.range + 0.005;
    }
    const bool loudEnough = set.loudness >= 0.0 || std::abs (albumLoudness - set.loudness) <= 0.15;
    if (tracks.size() > 1 || set.loudness < 0.0)
        std::printf ("  %s : %s LUFS integrated, gain %s dB%s\n\n", tracks.size() > 1 ? "album     " : "all       ", num (albumLoudness).c_str(), num (set.gain).c_str(),
                     loudEnough ? "" : "   THE LOUDNESS WANTED IS NOT REACHED (the gain goes from -12 to 18 dB)");
    return inRange && loudEnough ? 0 : 3;
}
}

#ifdef _WIN32
int wmain (int argc, wchar_t** argv)
{
    SetConsoleOutputCP (65001);
#else
int main (int argc, char** argv)
{
#endif
    std::vector<fs::path> args;
    for (int i = 1; i < argc; ++i) args.emplace_back (argv[i]);
    return main_ (args);
}
