// The engine on synthetic signals, without JUCE.
#include "Engine.h"
#include "Phase.h"
#include "Loudness.h"
#include "Tape.h"
#include <chrono>
#include <complex>
#include <cstdio>
#include <cstring>
#include <random>
#include <string>

using namespace limiter;
using Stereo = std::array<std::vector<float>, 2>;

static int failures = 0;
static void check (bool ok, const char* what) { std::printf ("%s  %s\n", ok ? "ok  " : "FAIL", what); if (! ok) ++failures; }
static double dB (double v) { return 20.0 * std::log10 (std::max (v, 1.0e-12)); }
constexpr double kPi = 3.14159265358979323846;

struct Result { Stereo out, driven, original; std::vector<float> whole, part, clipped; float band[Engine::kBands] {}; float wide = 0; };

static Result run (Engine& e, const Stereo& in, int block = 512)
{
    Result r;
    const int n = (int) in[0].size();
    for (int c = 0; c < 2; ++c) { r.out[c] = in[c]; r.driven[c].resize ((size_t) n); r.original[c].resize ((size_t) n); }
    r.whole.resize ((size_t) n); r.part = r.clipped = r.whole;
    for (int i = 0; i < n; i += block)
    {
        const int len = std::min (block, n - i);
        auto o = e.process (r.out[0].data() + i, r.out[1].data() + i, len);
        for (int c = 0; c < 2; ++c)
        {
            std::copy (o.driven[c], o.driven[c] + len, r.driven[c].begin() + i);
            std::copy (o.original[c], o.original[c] + len, r.original[c].begin() + i);
        }
        std::copy (o.whole, o.whole + len, r.whole.begin() + i);
        std::copy (o.part, o.part + len, r.part.begin() + i);
        std::copy (o.clipped, o.clipped + len, r.clipped.begin() + i);
        for (int b = 0; b < Engine::kBands; ++b) r.band[b] = std::max (r.band[b], e.takeBandReduction (b));
        r.wide = std::max (r.wide, e.takeWideReduction());
    }
    return r;
}

/** True peak measured independently of the engine: 16 points per sample, 128 taps. */
static double truePeak (const std::vector<float>& x)
{
    constexpr int half = 64, phases = 16;
    static std::vector<double> h;
    if (h.empty())
        for (int p = 0; p < phases; ++p)
            for (int t = -half + 1; t <= half; ++t)
            {
                const double d = t - (double) p / phases;
                h.push_back ((std::abs (d) < 1e-9 ? 1.0 : std::sin (kPi * d) / (kPi * d)) * std::pow (std::cos (kPi * d / (2.0 * half + 1)), 2));
            }
    double sample = 0, peak = 0;
    for (float v : x) sample = std::max (sample, (double) std::abs (v));
    for (int i = half; i + half < (int) x.size(); ++i)
    {
        if (std::max (std::abs (x[(size_t) i]), std::abs (x[(size_t) i + 1])) < 0.5 * sample) continue;
        for (int p = 0; p < phases; ++p)
        {
            double s = 0;
            for (int t = 0; t < 2 * half; ++t) s += x[(size_t) (i - half + 1 + t)] * h[(size_t) (p * 2 * half + t)];
            peak = std::max (peak, std::abs (s));
        }
    }
    return std::max (peak, sample);
}

/** The readings for the display: at each sample over the ceiling, do they tell what it took to bring it down, there and then? */
static void readings (const Result& r, float ceiling, double depth, bool selective)
{
    long over = 0, missed = 0;
    double needed = 0, total = 0, limiter = 0, clip = 0;
    const int n = (int) r.whole.size();
    for (int i = 0; i < n; ++i)
    {
        limiter = std::max (limiter, -dB ((1 - r.whole[(size_t) i]) * (1 - r.part[(size_t) i])));
        clip = std::max (clip, -dB (1 - r.clipped[(size_t) i]));
        total = std::max (total, -dB ((1 - r.whole[(size_t) i]) * (1 - r.part[(size_t) i]) * (1 - r.clipped[(size_t) i])));
        const double need = dB (std::max (std::abs (r.driven[0][(size_t) i]), std::abs (r.driven[1][(size_t) i])) / ceiling);
        if (need < 0.05 || i < 2 || i + 2 >= n) continue;
        ++over; needed = std::max (needed, need);
        double told = 0;
        for (int j = i - 2; j <= i + 2; ++j) told = std::max (told, -dB ((1 - r.whole[(size_t) j]) * (1 - r.part[(size_t) j]) * (1 - r.clipped[(size_t) j])));
        missed += told < need - 0.1;
    }
    std::printf ("      %s, clip %.0f dB: up to %.2f dB over; told: limiter %.2f dB, clip %.2f dB, both %.2f dB; %ld of %ld samples not told\n",
                 selective ? "selective" : "transparent", depth, needed, limiter, clip, total, missed, over);
    check (over > 50 && missed == 0, "the readings tell what each peak loses, at the sample where it loses it");
    check (depth > 0 ? clip > 0.1 && clip < depth + 0.01 : clip == 0, "the clip is told apart, and never more than its depth");
    if (! selective) check (total < needed + 0.6, "and no more than the peaks lose");
}

static Stereo ensemble (double sr, double seconds, float level)
{
    std::mt19937 rng (7);
    std::uniform_real_distribution<double> u (0.0, 1.0);
    const int n = (int) (sr * seconds);
    std::array<std::vector<double>, 2> mix { std::vector<double> ((size_t) n), std::vector<double> ((size_t) n) };
    for (int note = 0; note < (int) (seconds * 14); ++note)
    {
        const int start = (int) (u (rng) * n);
        const double f = 55.0 * std::pow (2.0, u (rng) * 4.8), pan = u (rng), amp = 0.1 + 0.4 * u (rng) * u (rng), decay = 0.15 + u (rng);
        const int len = std::min (n - start, (int) (sr * decay * 4));
        for (int h = 1; h <= 14 && f * h < 0.45 * sr; ++h)
        {
            const double ph = u (rng) * 6.28, w = 2 * kPi * f * h / sr, a = amp / std::pow (h, 1.3);
            for (int i = 0; i < len; ++i)
            {
                const double v = a * std::sin (w * i + ph) * std::exp (-i / (sr * decay)) * std::min (1.0, i / (0.004 * sr));
                mix[0][(size_t) (start + i)] += v * (1 - pan);
                mix[1][(size_t) (start + i)] += v * pan;
            }
        }
    }
    double top = 0;
    for (auto& c : mix) for (double v : c) top = std::max (top, std::abs (v));
    Stereo s;
    for (int c = 0; c < 2; ++c) for (double v : mix[(size_t) c]) s[(size_t) c].push_back ((float) (v / top * level));
    return s;
}

static double toneLevel (const std::vector<float>& x, double hz, double sr, int from, int len)
{
    double re = 0, im = 0;
    for (int i = 0; i < len; ++i)
    {
        const double w = 0.5 - 0.5 * std::cos (2 * kPi * i / len);
        re += w * x[(size_t) (from + i)] * std::cos (2 * kPi * hz * i / sr);
        im += w * x[(size_t) (from + i)] * std::sin (2 * kPi * hz * i / sr);
    }
    return 4.0 * std::sqrt (re * re + im * im) / len;
}

/** What is heard of the limiter behind the music, worst of all instants, in dB over the masking threshold. */
static double heard (const Stereo& driven, const Stereo& out, double sr, int size = 2048)
{
    const int hop = size / 4, n = (int) out[0].size();
    Masking m; m.prepare (sr, size, hop);
    Masking::Frame f; m.prepare (f);
    std::vector<float> l ((size_t) size), r = l;
    double worst = -200;
    for (int at = 0; at + size <= n; at += hop)
    {
        m.listen (driven[0].data() + at, driven[1].data() + at, f);
        for (int i = 0; i < size; ++i) { l[(size_t) i] = driven[0][(size_t) (at + i)] - out[0][(size_t) (at + i)]; r[(size_t) i] = driven[1][(size_t) (at + i)] - out[1][(size_t) (at + i)]; }
        worst = std::max (worst, (double) m.audible (l.data(), r.data(), f));
    }
    return worst;
}

/** The transparent style: peaks taken down by pulses that the music hides. */
static void transparentStyle (float ceiling)
{
    std::printf ("\n-- transparent style\n");
    const auto make = [ceiling] (Engine& e, double sr) { e.prepare (sr, 4096); e.setCeiling (ceiling); };
    const auto loudnessOf = [] (const Stereo& s, double sr) { Loudness l; l.prepare (sr); l.process (s[0].data(), s[1].data(), (int) s[0].size()); return (double) l.integrated.load(); };

    for (double sr : { 32000.0, 44100.0, 48000.0, 64000.0, 96000.0, 192000.0 })
    {
        Engine e; make (e, sr);
        const int lat = e.latency();
        const double secs = sr > 100000 ? 3 : 6;
        const auto calm = ensemble (sr, secs, 0.88f * ceiling);
        const auto r = run (e, calm);
        bool same = true;
        for (int c = 0; c < 2; ++c)
            for (size_t i = (size_t) lat; i < calm[0].size(); ++i) same &= std::memcmp (&r.out[c][i], &calm[c][i - (size_t) lat], 4) == 0;
        check (same, "nothing above the ceiling: output is the input, bit for bit");
        for (float over : { 3.0f, 9.0f })
        {
            e.reset();
            const auto loud = ensemble (sr, secs, ceiling * std::pow (10.0f, over / 20.0f));
            const auto t0 = std::chrono::steady_clock::now();
            const auto q = run (e, loud);
            const double cpu = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count() / secs;
            const double tp = std::max (truePeak (q.out[0]), truePeak (q.out[1]));
            std::printf ("      %.0f Hz, +%.0f dB: true peak %.3f dBTP, the level %.2f dB at most, cpu %.1f%%\n", sr, over, dB (tp), dB (1 - q.wide), 100 * cpu);
            check (dB (tp) <= -1.0 + 0.02, "true peak under the ceiling");
            if (over > 4) continue;
            const double lost = loudnessOf (q.driven, sr) - loudnessOf (q.out, sr);
            e.reset(); e.setSmoothness (0.0f);
            const auto still = run (e, loud);
            e.setSmoothness (0.5f);
            std::printf ("      %.2f LU lost; at 0%% smoothness the level is %.2f dB down at most\n", lost, dB (1 - still.wide));
            check (lost < 0.35 && dB (1 - still.wide) > -1.2, "peaks 3 dB over hardly cost any loudness, and at 0% smoothness the level almost stays still");
        }
    }

    const double sr = 48000.0;
    const int n = (int) sr * 4;
    for (double hz : { 30.0, 40.0, 220.0, 1000.0 })
    {
        Stereo tone;
        for (int i = 0; i < n * 2; ++i) tone[0].push_back ((float) (1.4 * ceiling * std::sin (2 * kPi * hz * i / sr)));
        tone[1] = tone[0];
        Engine e; make (e, sr);
        const auto r = run (e, tone);
        const double third = dB (toneLevel (r.out[0], 3 * hz, sr, n, (int) sr * 2) / toneLevel (r.out[0], hz, sr, n, (int) sr * 2));
        std::printf ("      a tone of %.0f Hz held 3 dB over: third harmonic at %.0f dB\n", hz, third);
        check (third < -110, "a tone alone hides nothing: it gets a steady gain, and stays pure");
    }
    {
        // An attack of a hundredth of a second over quiet music
        Stereo music = ensemble (sr, 4, 0.2f);
        const int at = (int) sr * 2, len = 480;
        for (int i = 0; i < len; ++i)
            for (auto& ch : music) ch[(size_t) (at + i)] += (float) (1.3 * std::exp (-i / 60.0) * std::sin (2 * kPi * 900 * i / sr));
        // From when to when, around the attack, is the level more than 0.05 dB down?
        const auto around = [&] (float attack, float release)
        {
            Engine e; make (e, sr); e.setSmoothness (1.0f); e.setTimes (attack, release); e.reset();
            const auto r = run (e, music);
            int first = -1, last = 0;
            for (int i = 0; i < (int) r.whole.size(); ++i) if (dB (1 - r.whole[(size_t) i]) < -0.05) { if (first < 0) first = i; last = i; }
            const int there = at + e.latency();
            std::printf ("      a lone attack, attack %.0f ms, release %.0f ms: the level is down from %.1f ms before it to %.1f ms after\n", 1000 * attack, 1000 * release, 1000.0 * (there - first) / sr, 1000.0 * (last - there) / sr);
            return std::array<double, 2> { 1000.0 * (there - first) / sr, 1000.0 * (last - there) / sr };
        };
        const auto quick = around (0.003f, 0.02f), usual = around (0.012f, 0.05f), slow = around (0.02f, 0.4f);
        check (quick[0] < 4 && usual[0] > quick[0] + 3 && usual[0] < 13 && slow[0] > usual[0] + 3 && slow[0] < 21, "the attack is how long before the peak the level comes down");
        check (quick[1] < 0.75 * usual[1] && usual[1] < 250 && slow[1] > 2.5 * usual[1], "the release is how fast it comes back");
    }
    {
        const auto loud = ensemble (sr, 8, ceiling * std::pow (10.0f, 5.0f / 20.0f));
        double lost[2], step[2];
        const auto roughest = [&] (const Stereo& out, int late)   // largest change of what is removed, from one sample to the next
        {
            double most = 0, before = 0;
            for (int i = late; i < (int) out[0].size(); ++i) { const double d = (double) loud[0][(size_t) (i - late)] - out[0][(size_t) i]; most = std::max (most, std::abs (d - before)); before = d; }
            return most;
        };
        for (int style : { 0, 1 })
        {
            Engine e; make (e, sr); e.setStyle (style);
            const auto q = run (e, loud);
            lost[style] = loudnessOf (q.driven, sr) - loudnessOf (q.out, sr);
            step[style] = roughest (q.out, e.latency());
        }
        std::printf ("      +5 dB: %.2f LU lost, %.2f in the selective style\n", lost[0], lost[1]);
        check (lost[0] < 0.6 * lost[1], "it takes much less loudness away than the selective style");

        // What it adds stays hidden, further the higher the smoothness; a clip leaves the level more still
        double under[3], level[3], loud_[3];
        const struct { float smoothness, clip; } sets[3] { { 0.5f, 1.0f }, { 1.0f, 1.0f }, { 1.0f, 0.5f } };
        for (int k = 0; k < 3; ++k)
        {
            Engine e; make (e, sr); e.setSmoothness (sets[k].smoothness); e.setClip (sets[k].clip);
            const auto q = run (e, loud);
            const double briefly = heard (q.driven, q.out, sr, 256);
            under[k] = heard (q.driven, q.out, sr); level[k] = -dB (1 - q.wide); loud_[k] = loudnessOf (q.driven, sr) - loudnessOf (q.out, sr);
            std::printf ("      smoothness %.0f%%, clip %.0f dB: at worst %.1f dB over the masking threshold, %.1f dB over 5 ms, the level %.2f dB down at most, %.2f LU lost\n", 100 * sets[k].smoothness, -dB (sets[k].clip), under[k], briefly, level[k], loud_[k]);
            check (std::max (truePeak (q.out[0]), truePeak (q.out[1])) <= ceiling * 1.0024, "true peak under the ceiling");
            readings (q, ceiling, -dB (sets[k].clip), false);
        }
        check (under[0] < -5 && under[1] < -10 && under[1] < under[0], "what it adds stays under what the music hides");
        check (under[2] < 0 && loud_[2] < loud_[1], "a clip gives loudness back, and stays under it too");

        // Music with nothing above 9 kHz: the pulses must not put there what the ear is too deaf to forbid
        Stereo dull;
        for (int c = 0; c < 2; ++c)
        {
            constexpr int half = 200;
            double taps[2 * half + 1];
            for (int i = -half; i <= half; ++i) taps[i + half] = (i == 0 ? 2 * 8500.0 / sr : std::sin (2 * kPi * 8500.0 * i / sr) / (kPi * i)) * (0.42 + 0.5 * std::cos (kPi * i / half) + 0.08 * std::cos (2 * kPi * i / half));
            for (int i = 0; i + 2 * half < (int) loud[0].size(); ++i) { double v = 0; for (int j = 0; j <= 2 * half; ++j) v += taps[j] * loud[(size_t) c][(size_t) (i + j)]; dull[(size_t) c].push_back ((float) v); }
        }
        const auto above = [sr] (const std::vector<float>& x, double hz)   // power there, against all of it, in dB
        {
            constexpr int size = 4096;
            Fft fft (size);
            double high = 0, all = 0;
            for (int at = 0; at + size <= (int) x.size(); at += size / 2)
            {
                std::vector<float> re ((size_t) size), im ((size_t) size);
                for (int i = 0; i < size; ++i) re[(size_t) i] = x[(size_t) (at + i)] * (float) (0.42 - 0.5 * std::cos (2 * kPi * i / size) + 0.08 * std::cos (4 * kPi * i / size));
                fft.forward (re.data(), im.data());
                for (int k = 1; k < size / 2; ++k) { const double p = (double) re[(size_t) k] * re[(size_t) k] + (double) im[(size_t) k] * im[(size_t) k]; all += p; if (k * sr / size >= hz) high += p; }
            }
            return 10 * std::log10 (high / all + 1.0e-20);
        };
        for (float smooth : { 0.0f, 0.25f, 0.5f })
        {
            Engine e; make (e, sr); e.setSmoothness (smooth);
            const auto q = run (e, dull);
            const double was = above (q.driven[0], 12000), now = above (q.out[0], 12000);
            std::printf ("      nothing above 9 kHz, smoothness %.0f%%: %.0f dB there before, %.0f dB after\n", 100 * smooth, was, now);
            check (now < -85, "and next to nothing after the limiter");
        }

        Engine a, b; make (a, sr); make (b, sr);
        const auto one = run (a, loud, 4096), two = run (b, loud, 37);
        check (one.out == two.out, "the same output whatever the size of the blocks");

        // From one style to the other and back while it plays
        Engine e; make (e, sr);
        Stereo moved = loud;
        for (int i = 0, turn = 0; i < (int) moved[0].size(); i += 4096, ++turn)
        {
            e.setStyle (turn / 7 % 2);
            e.process (moved[0].data() + i, moved[1].data() + i, std::min (4096, (int) moved[0].size() - i));
        }
        const double tp = std::max (truePeak (moved[0]), truePeak (moved[1]));
        std::printf ("      style changed every 0.6 s: true peak %.3f dBTP\n", dB (tp));
        const double jump = roughest (moved, e.latency());
        std::printf ("      largest step of what is removed: %.3f, against %.3f and %.3f in one style\n", jump, step[0], step[1]);
        check (dB (tp) <= -1.0 + 0.02, "and the ceiling still holds");
        check (jump < 1.2 * std::max (step[0], step[1]), "without a jump");

        // The attack and the release turned while it plays
        Engine t; make (t, sr);
        moved = loud;
        for (int i = 0, turn = 0; i < (int) moved[0].size(); i += 700, ++turn)
        {
            t.setTimes (0.002f + 0.018f * (float) (turn * 37 % 100) / 100.0f, 0.01f + 0.5f * (float) (turn * 53 % 100) / 100.0f);
            t.process (moved[0].data() + i, moved[1].data() + i, std::min (700, (int) moved[0].size() - i));
        }
        const double top = dB (std::max (truePeak (moved[0]), truePeak (moved[1]))), rough = roughest (moved, t.latency());
        std::printf ("      attack and release changed every 15 ms: true peak %.3f dBTP, largest step %.3f\n", top, rough);
        check (top <= -1.0 + 0.02 && rough < 1.2 * std::max (step[0], step[1]), "the attack and the release can be turned while it plays: no overshoot, no jump");
    }
}

static void selectiveRates (float ceiling, std::initializer_list<double> rates)
{
    for (double sr : rates)
    {
        std::printf ("\n-- %.0f Hz\n", sr);
        Engine e;
        e.prepare (sr, 4096);
        e.setCeiling (ceiling); e.setStyle (Engine::selective);
        e.setSelectivity (0.6f);
        const int lat = e.latency();
        std::printf ("      latency %d samples, %.1f ms\n", lat, 1000.0 * lat / sr);

        const double secs = sr > 100000 ? 3 : 6;
        auto calm = ensemble (sr, secs, 0.88f * ceiling);
        auto r = run (e, calm);
        bool same = true;
        for (int c = 0; c < 2; ++c)
            for (size_t i = (size_t) lat; i < calm[0].size(); ++i) same &= std::memcmp (&r.out[c][i], &calm[c][i - (size_t) lat], 4) == 0;
        check (same, "nothing above the ceiling: output is the input, bit for bit");

        for (float over : { 3.0f, 9.0f })
            for (float sel : { 0.0f, 0.6f, 1.0f })
            {
                e.setSelectivity (sel);
                e.reset();
                auto loud = ensemble (sr, secs, ceiling * std::pow (10.0f, over / 20.0f));
                const auto t0 = std::chrono::steady_clock::now();
                auto q = run (e, loud);
                const double cpu = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count() / secs;
                const double tp = std::max (truePeak (q.out[0]), truePeak (q.out[1]));
                double err = 0, ref = 0;
                for (int c = 0; c < 2; ++c) for (size_t i = 0; i < q.out[c].size(); ++i) { err += std::pow (q.out[c][i] - q.driven[c][i], 2); ref += std::pow (q.driven[c][i], 2); }
                float most = 0; for (float b : q.band) most = std::max (most, b);
                std::printf ("      +%.0f dB, selectivity %.1f: true peak %.3f dBTP, bands %.1f dB, wide %.2f dB, removed %.1f dB, cpu %.1f%%\n",
                             over, sel, dB (tp), dB (1 - most), dB (1 - q.wide), 10 * std::log10 (err / ref), 100 * cpu);
                check (dB (tp) <= -1.0 + 0.02, "true peak under the ceiling");
            }
    }

}

/** No argument: everything. With one, a part only, to run them side by side. */
/** The tape, ahead of the limiter: grain. */
static void tape()
{
    const auto amplitude = [] (const std::vector<float>& x, double hz, double rate, size_t from, size_t count)   // of one frequency, through a window that shuts the others out
    {
        std::complex<double> sum; double whole = 0.0;
        for (size_t i = 0; i < count; ++i)
        {
            const double u = 2.0 * kPi * ((double) i + 0.5) / (double) count, w = 0.35875 - 0.48829 * std::cos (u) + 0.14128 * std::cos (2.0 * u) - 0.01168 * std::cos (3.0 * u);
            sum += w * (double) x[from + i] * std::polar (1.0, -2.0 * kPi * hz * (double) i / rate);
            whole += w;
        }
        return 2.0 * std::abs (sum) / whole;
    };
    const auto linear = [] (double decibels) { return (float) std::pow (10.0, decibels / 20.0); };
    for (double rate : { 44100.0, 48000.0, 96000.0, 192000.0 })
    {
        std::printf ("\n-- tape, %.1f kHz\n", rate / 1000.0);
        const size_t half = (size_t) (0.5 * rate);
        const auto play = [&] (Tape& t, Stereo x, int block = 512)
        {
            const int n = (int) x[0].size();
            for (int i = 0; i < n; i += block) t.process (x[0].data() + i, x[1].data() + i, std::min (block, n - i));
            return x;
        };
        const auto sine = [&] (double hz, double level, size_t count)
        {
            Stereo x;
            for (size_t i = 0; i < count; ++i) for (auto& c : x) c.push_back ((float) (level * std::sin (2.0 * kPi * hz * (double) i / rate)));
            return x;
        };
        Tape t;
        t.prepare (rate);

        // Its distortion, against what is published. The tone is at full scale, so the setting is the level on the tape.
        const auto third = [&] (Tape::Machine m, double level, int harmonic)
        {
            t.set (m, linear (level), false); t.reset(); t.set (m, linear (level), false);
            const auto y = play (t, sine (1000.0, 1.0, 3 * half));
            return dB (amplitude (y[0], 1000.0 * harmonic, rate, half, 2 * half) / amplitude (y[0], 1000.0, rate, half, 2 * half));
        };
        const double v0 = third (Tape::vintage, 0.0, 3), v0second = third (Tape::vintage, 0.0, 2), m1 = third (Tape::modern, 1.3, 3), m9 = third (Tape::modern, 9.0, 3), m12 = third (Tape::modern, 12.5, 3);
        std::printf ("      third harmonic: vintage %.1f dB at 320 nWb/m (second %.1f); modern %.1f, %.1f and %.1f dB at +1.3, +9 and +12.5\n", v0, v0second, m1, m9, m12);
        check (std::abs (v0 + 34.0) < 1.0 && std::abs (v0second + 60.0) < 2.0, "vintage: 2% in all at 320 nWb/m, of which 0.1% from the tubes");
        check (std::abs (m1 + 50.5) < 1.0 && std::abs (m9 + 40.0) < 2.5 && std::abs (m12 + 30.5) < 1.0, "modern: 0.3% at 370 nWb/m, about 1% at +9 dB, 3% at +12.5 dB");

        // Its response, at a level where nothing bends.
        for (auto m : { Tape::vintage, Tape::modern })
        {
            double low = 100.0, high = -100.0, latency = 0.0;
            const double top = m == Tape::vintage ? 15000.0 : 20000.0, bottom = m == Tape::vintage ? 30.0 : 35.0;
            for (double hz = bottom; hz <= top * 1.0001; hz *= std::pow (top / bottom, 1.0 / 14.0))
            {
                t.set (m, linear (-30.0), false); t.reset(); t.set (m, linear (-30.0), false);
                const auto y = play (t, sine (hz, 0.5, 3 * half));
                const double g = dB (amplitude (y[0], hz, rate, half, 2 * half) / 0.5);
                low = std::min (low, g); high = std::max (high, g);
            }
            {   // the delay it tells, on a click
                Stereo click;
                for (auto& c : click) c.assign (half, 0.0f);
                click[0][100] = click[1][100] = 0.5f;
                t.reset(); t.set (m, 1.0f, false);
                const auto y = play (t, click);
                latency = (double) (std::max_element (y[0].begin(), y[0].end()) - y[0].begin()) - 100.0;
            }
            std::printf ("      %s: %+.2f to %+.2f dB, %.0f samples late (says %d)\n", m == Tape::vintage ? "vintage, 30 Hz to 15 kHz" : "modern, 35 Hz to 20 kHz", low, high, latency, t.latency());
            check (m == Tape::vintage ? low > -2.3 && high < 1.2 && high > 0.7 : low > -0.9 && high < 0.6, "the response is that of the machine");
            check (std::abs (latency - t.latency()) <= 1.0, "and the delay the one it tells");
        }

        // A high note recorded hot: what is over the rate must not fold back among the notes.
        {
            t.reset(); t.set (Tape::vintage, linear (3.0), false);
            const double hz = 9000.0;
            const auto y = play (t, sine (hz, 1.0, 3 * half));
            const double whole = amplitude (y[0], hz, rate, half, 2 * half);
            double worst = -200.0, where = 0.0;
            for (int h = 2; h < 40; ++h)
            {
                double f = std::fmod (h * hz, rate);
                if (f > 0.5 * rate) f = rate - f;
                bool own = f < 200.0;
                for (int k = 1; k * hz < 0.5 * rate; ++k) own |= std::abs (f - k * hz) < 300.0;
                if (own || h * hz < 0.5 * rate) continue;
                const double a = dB (amplitude (y[0], f, rate, half, 2 * half) / whole);
                if (a > worst) { worst = a; where = f; }
            }
            std::printf ("      9 kHz at +3 dB: the highest tone folded back is at %.1f dB (%.0f Hz)\n", worst, where);
            check (worst < -80.0, "what is over the rate does not fold back");   // the noise that rides on the note is about there
        }

        // However hot, it levels off and never folds.
        {
            bool rises = true; double last = 0.0, highest = 0.0;
            for (double level = -10.0; level <= 30.0; level += 5.0)
            {
                t.reset(); t.set (Tape::vintage, linear (level), false);
                const auto y = play (t, sine (300.0, 1.0, half));
                double top = 0.0;
                for (size_t i = half / 2; i < half; ++i) top = std::max (top, (double) std::abs (y[0][i]));
                top *= linear (level);
                rises &= top > 0.99 * last && std::isfinite (top);   // the noise that rides on it moves the top a little
                last = highest = top;
            }
            for (auto m : { Tape::vintage, Tape::modern }) for (float x = 0.0f; x < 200.0f; x += 0.05f) rises &= Tape::curve (m, x + 0.05f) > Tape::curve (m, x) - 1.0e-5f && Tape::curve (m, -x) == -Tape::curve (m, x);
            std::printf ("      at +30 dB the tape gives %+.1f dB\n", dB (highest));
            check (rises, "the louder it is recorded, the louder it plays, up to where it levels off");
        }

        // The noise rides on the music: none in a silence. And blocks of any size give the same thing.
        {
            std::mt19937 rng (3);
            std::uniform_real_distribution<float> any (-0.5f, 0.5f);
            Stereo x;
            for (size_t i = 0; i < half; ++i) for (auto& c : x) c.push_back (i < half / 2 ? any (rng) : 0.0f);
            t.reset(); t.set (Tape::vintage, linear (12.0), true);
            const auto one = play (t, x, 512);
            t.reset(); t.set (Tape::vintage, linear (12.0), true);
            const auto two = play (t, x, 77);
            check (one == two, "the same whatever the size of the blocks");
            t.reset(); t.set (Tape::vintage, linear (12.0), true);
            Stereo none; for (auto& c : none) c.assign (half, 0.0f);
            check (play (t, none) == none, "a silence stays a silence, to the bit");
            t.reset(); t.set (Tape::modern, linear (-20.0), false);
            const auto y = play (t, sine (1000.0, 0.5, 5 * half));
            const double a = amplitude (y[0], 1000.0, rate, half, 4 * half);
            double power = 0.0; std::complex<double> phase;
            for (size_t i = half; i < 5 * half; ++i) phase += (double) y[0][i] * std::polar (1.0, -2.0 * kPi * 1000.0 * (double) i / rate);
            const double angle = std::arg (phase);
            for (size_t i = half; i < 5 * half; ++i) { const double e = y[0][i] - a * std::cos (2.0 * kPi * 1000.0 * (double) i / rate + angle); power += e * e; }
            const double riding = 10.0 * std::log10 (power / (double) (4 * half) / (0.5 * a * a));
            std::printf ("      modern: the noise that rides on a note is %.1f dB under it\n", -riding);
            check (std::abs (riding + 56.0) < 1.5, "at the level of the data sheet");
        }

        // Flutter: a speed that moves by what it says; and from one machine to the other without a jump.
        {
            t.reset(); t.set (Tape::vintage, linear (-30.0), true);
            const size_t count = 20 * half;
            const auto y = play (t, sine (3000.0, 0.5, count));
            std::vector<double> speeds; double before = 0.0; bool first = true;
            const size_t span = (size_t) (0.004 * rate);
            for (size_t i = half; i + span < count; i += span)
            {
                std::complex<double> sum;
                for (size_t k = 0; k < span; ++k) sum += (double) y[0][i + k] * std::polar (1.0, -2.0 * kPi * 3000.0 * (double) (i + k) / rate);
                const double angle = std::arg (sum);
                if (! first) speeds.push_back (std::abs (std::remainder (angle - before, 2.0 * kPi)) / (2.0 * kPi * 3000.0 * (double) span / rate));
                before = angle; first = false;
            }
            std::sort (speeds.begin(), speeds.end());
            const double passed = 100.0 * speeds[speeds.size() * 95 / 100];
            std::printf ("      vintage, flutter: within %.3f%% nineteen times out of twenty\n", passed);
            check (passed > 0.045 && passed < 0.09, "the flutter is that of the manual");

            t.reset(); t.set (Tape::vintage, 1.0f, false);
            auto note = sine (440.0, 0.5, 2 * half);
            for (size_t i = 0; i < 2 * half; i += 256)
            {
                t.set (i > half ? Tape::modern : Tape::vintage, i > half / 2 ? 2.0f : 1.0f, i > half * 3 / 2);
                t.process (note[0].data() + i, note[1].data() + i, (int) std::min<size_t> (256, 2 * half - i));
            }
            double step = 0.0;
            for (size_t i = half / 4; i + 1 < 2 * half; ++i) step = std::max (step, (double) std::abs (note[0][i + 1] - note[0][i]));
            std::printf ("      changes: the steepest step is %.2f times that of the note\n", step / (0.5 * 2.0 * kPi * 440.0 / rate));
            check (step < 1.1 * 0.5 * 2.0 * kPi * 440.0 / rate, "machine, level and flutter change without a jump");
            check (t.takePeak() > 0.99f && t.takePeak() == 0.0f, "and it says how hot the tape is");
        }
        {
            const auto begin = std::chrono::steady_clock::now();
            t.reset(); t.set (Tape::vintage, 4.0f, true);
            play (t, sine (500.0, 0.5, 10 * half));
            std::printf ("      %.0f times real time\n", 5.0 / std::chrono::duration<double> (std::chrono::steady_clock::now() - begin).count());
        }
    }
}

int main (int argc, char** argv)
{
    const float ceiling = std::pow (10.0f, -1.0f / 20.0f);
    const std::string part = argc > 1 ? argv[1] : "";
    const auto end = [] { std::printf ("\n%s\n", failures ? "FAILED" : "All good"); return failures ? 1 : 0; };
    if (part.empty() || part == "transparent") transparentStyle (ceiling);
    if (part.empty() || part == "low-rates") selectiveRates (ceiling, { 44100.0, 48000.0 });
    if (part.empty() || part == "high-rates") selectiveRates (ceiling, { 96000.0, 192000.0 });
    if (part.empty() || part == "tape") tape();
    if (! part.empty() && part != "rest") return end();

    const double sr = 48000.0;
    const int n = (int) sr * 4;
    for (double rate : { 44100.0, 48000.0, 96000.0, 192000.0 })
    {
        std::printf ("\n-- phase filter, %.1f kHz\n", rate / 1000.0);
        const int length = (int) (rate * 0.6);
        PhaseFilter f;
        f.prepare (rate);
        std::mt19937 rng (5);
        std::uniform_real_distribution<float> any (-1.0f, 1.0f);
        Stereo x;
        for (int i = 0; i < length; ++i) for (auto& c : x) c.push_back (0.5f * any (rng));
        const auto through = [&] (Stereo y, int block)
        {
            for (int i = 0; i < length; i += block) f.process (y[0].data() + i, y[1].data() + i, std::min (block, length - i));
            return y;
        };
        const auto y = through (x, 137);
        double worst = 0.0;
        for (int i = 0; i + f.latency() < length; ++i) for (size_t c = 0; c < 2; ++c) worst = std::max (worst, (double) std::abs (y[c][(size_t) (i + f.latency())] - x[c][(size_t) i]));
        check (worst < 1.0e-6, "without a shape it is a plain delay, of its latency");

        // Any shape, at its extremes: every level is kept, and no two frequencies move apart by more than they may.
        double level = 0.0, low = 0.0, spread[2] {};
        float crossed = 0.0f;
        for (int strength : { (int) PhaseShape::gentle, (int) PhaseShape::full })
            for (int t = 0; t < 6; ++t)
            {
                PhaseShape s;
                s.strength = strength;
                for (int v = 0; v < PhaseShape::kValues; ++v) s.values[(size_t) v] = t == 0 ? (v % 2 ? 1.0f : -1.0f) : any (rng) > 0 ? 1.0f : -1.0f;
                auto r = PhaseFilter::design (s, rate);
                f.set (r); f.reset();
                Stereo click;
                for (auto& c : click) c.assign ((size_t) length, 0.0f);
                click[0][0] = 1.0f;
                const auto h = through (click, 512);
                double least = 1.0, most = -1.0;
                for (double hz = 25.0; hz < 19000.0; hz *= 1.09)
                {
                    const auto at = [&] (double w)
                    {
                        std::complex<double> sum;
                        for (int i = 0; i < 2 * f.latency() && i < length; ++i) sum += (double) h[0][(size_t) i] * std::polar (1.0, -2.0 * kPi * w * (i - f.latency()) / rate);
                        return sum;
                    };
                    const auto a = at (hz), b = at (hz + 0.5);
                    (hz < 100.0 ? low : level) = std::max (hz < 100.0 ? low : level, std::abs (dB (std::abs (a))));
                    const double delay = -std::arg (b / a) / (2.0 * kPi * 0.5);
                    if (hz >= 500.0 && hz <= 4000.0) { least = std::min (least, delay); most = std::max (most, delay); }
                }
                auto& widest = spread[strength - 1];
                widest = std::max (widest, most - least);
                for (float v : h[1]) crossed = std::max (crossed, std::abs (v));
            }
        std::printf ("      levels within %.4f dB (%.3f dB under 100 Hz); 500 Hz to 4 kHz apart by %.2f ms at most, and %.2f ms\n", level, low, spread[0] * 1000.0, spread[1] * 1000.0);
        check (level < 0.02 && low < 0.2 && crossed < 1.0e-6f, "it changes no level, and mixes no channel into the other");
        check (spread[0] < 0.00058 && spread[1] < 0.0034, "and moves no frequency further than it says");

        // From one shape to another while a note is held: no jump.
        f.prepare (rate);
        Stereo note;
        for (int i = 0; i < length; ++i) for (auto& c : note) c.push_back (0.5f * (float) std::sin (2.0 * kPi * 440.0 * i / rate));
        double step = 0.0;
        for (int i = 0; i < length; i += 256)
        {
            if (i / 256 == (int) (length / 512)) { PhaseShape s; s.strength = PhaseShape::full; s.values.fill (0.5f); auto r = PhaseFilter::design (s, rate); f.set (r); }
            f.process (note[0].data() + i, note[1].data() + i, std::min (256, length - i));
        }
        for (int i = f.latency() + 300; i + 1 < length; ++i) step = std::max (step, (double) std::abs (note[0][(size_t) i + 1] - note[0][(size_t) i]));
        check (step < 1.5 * 0.5 * 2.0 * kPi * 440.0 / rate, "a new shape comes in without a jump");
    }
    {
        std::printf ("\n-- selectivity\n");
        Stereo two;
        for (int i = 0; i < n; ++i)
        {
            const float v = (float) (0.95 * std::sin (2 * kPi * 80 * i / sr) + 0.15 * std::sin (2 * kPi * 3000 * i / sr));
            two[0].push_back (v); two[1].push_back (v);
        }
        double drop[2][2];
        for (int s = 0; s < 2; ++s)
        {
            Engine e; e.prepare (sr, 4096); e.setCeiling (ceiling); e.setStyle (Engine::selective); e.setSelectivity ((float) s);
            auto r = run (e, two);
            drop[s][0] = dB (toneLevel (r.out[0], 80, sr, n / 2, (int) sr) / 0.95);
            drop[s][1] = dB (toneLevel (r.out[0], 3000, sr, n / 2, (int) sr) / 0.15);
            std::printf ("      selectivity %d: 80 Hz %.2f dB, 3 kHz %.2f dB\n", s, drop[s][0], drop[s][1]);
        }
        check (std::abs (drop[0][0] - drop[0][1]) < 0.3, "at zero, both tones move together");
        check (drop[1][0] < -1.0 && drop[1][1] > 0.4 * drop[1][0], "at full, the bass that makes the peak takes the reduction");
    }
    {
        std::printf ("\n-- bass distortion\n");
        for (float sel : { 0.0f, 0.6f, 1.0f })
        {
            Stereo low;
            for (int i = 0; i < n * 2; ++i) low[0].push_back ((float) (1.4 * ceiling * std::sin (2 * kPi * 40 * i / sr)));
            low[1] = low[0];
            Engine e; e.prepare (sr, 4096); e.setCeiling (ceiling); e.setStyle (Engine::selective); e.setSelectivity (sel);
            auto r = run (e, low);
            const double third = dB (toneLevel (r.out[0], 120, sr, n, (int) sr) / toneLevel (r.out[0], 40, sr, n, (int) sr));
            std::printf ("      selectivity %.1f: third harmonic of 40 Hz at %.0f dB\n", sel, third);
            check (third < -110.0, "3 dB of limiting on a held 40 Hz adds no audible harmonic");
        }
    }
    {
        std::printf ("\n-- stereo, blocks, bad input\n");
        auto loud = ensemble (sr, 4, 1.4f);
        for (size_t i = 0; i < loud[0].size(); ++i) loud[1][i] = 0.25f * loud[0][i];
        Engine a; a.prepare (sr, 4096); a.setCeiling (ceiling); a.setStyle (Engine::selective);
        auto r = run (a, loud, 512);
        double worst = 0;
        for (size_t i = 0; i < r.out[0].size(); ++i) worst = std::max (worst, (double) std::abs (0.25f * r.out[0][i] - r.out[1][i]));
        check (worst < 1.0e-5, "the image does not move: a panned source keeps its left/right ratio");

        Engine b; b.prepare (sr, 4096); b.setCeiling (ceiling); b.setStyle (Engine::selective);
        auto q = run (b, loud, 37);
        check (std::memcmp (q.out[0].data(), r.out[0].data(), q.out[0].size() * 4) == 0, "same result whatever the host's block size");

        auto bad = loud;
        bad[0][5000] = NAN; bad[1][6000] = INFINITY;
        Engine c; c.prepare (sr, 4096); c.setCeiling (ceiling); c.setStyle (Engine::selective);
        auto z = run (c, bad);
        bool fine = true;
        for (auto& ch : z.out) for (float v : ch) fine &= std::isfinite (v) && std::abs (v) <= ceiling;
        check (fine, "NaN and infinity do not get through");

        // back to untouched after a peak
        Stereo one = ensemble (sr, 25, 0.5f);
        for (int k = 0; k < 200; ++k) { one[0][(size_t) (48000 + k)] += 1.5f; }
        Engine d; d.prepare (sr, 4096); d.setCeiling (ceiling); d.setStyle (Engine::selective);
        auto y = run (d, one);
        bool back = true;
        const size_t from = (size_t) (sr * 20);
        for (size_t i = from; i < one[0].size(); ++i) back &= y.out[0][i] == one[0][i - (size_t) d.latency()];
        check (back, "after a peak, the output returns to the exact input");

        std::mt19937 rng (3); std::normal_distribution<float> g (0, 0.5f);
        Stereo noise; for (int i = 0; i < n; ++i) { noise[0].push_back (g (rng)); noise[1].push_back (g (rng)); }
        for (auto& ch : noise)   // audio, so nothing above 20 kHz
        {
            const auto raw = ch;
            for (int i = 0; i < n; ++i)
            {
                double s = 0;
                for (int t = -48; t <= 48; ++t)
                    if (i + t >= 0 && i + t < n)
                        s += raw[(size_t) (i + t)] * (t ? std::sin (2 * kPi * 20000 / sr * t) / (kPi * t) : 40000 / sr) * std::pow (std::cos (kPi * t / 97.0), 2);
                ch[(size_t) i] = (float) s;
            }
        }
        Engine f; f.prepare (sr, 4096); f.setCeiling (ceiling); f.setStyle (Engine::selective);
        auto w = run (f, noise);
        const double tp = dB (std::max (truePeak (w.out[0]), truePeak (w.out[1])));
        std::printf ("      noise up to 20 kHz: %.3f dBTP\n", tp);
        check (tp <= -1.0 + 0.1, "dense noise stays within 0.1 dB of the ceiling");
    }
    {
        std::printf ("\n-- clipper\n");
        const float keep3 = std::pow (10.0f, -3.0f / 20.0f);
        {
            Engine e; e.prepare (sr, 4096); e.setCeiling (ceiling); e.setStyle (Engine::selective); e.setClip (keep3);
            auto calm = ensemble (sr, 4, 0.88f * ceiling);
            auto r = run (e, calm);
            bool same = true;
            for (int c = 0; c < 2; ++c)
                for (size_t i = (size_t) e.latency(); i < calm[0].size(); ++i) same &= r.out[c][i] == calm[c][i - (size_t) e.latency()];
            check (same && e.takeClipReduction() == 0.0f, "switched on with nothing above the ceiling: output is the input, bit for bit");
        }
        // Attacks: half a millisecond of 2 kHz, twice a second, over quiet music.
        const auto attacks = [&] (double seconds, float quietLevel, float height)
        {
            auto x = ensemble (sr, seconds, quietLevel);
            for (int at = (int) (0.3 * sr); at + 48 < (int) x[0].size(); at += (int) (0.5 * sr))
                for (int i = 0; i < 24; ++i)
                {
                    const float v = height * (float) (std::sin (2 * kPi * i / 24.0) * (0.5 - 0.5 * std::cos (2 * kPi * (i + 0.5) / 24.0)));
                    x[0][(size_t) (at + i)] += v; x[1][(size_t) (at + i)] += 0.8f * v;
                }
            return x;
        };
        for (float over : { 3.0f, 9.0f })
        {
            auto loud = attacks (6, 0.1f * ceiling, 1.3f * ceiling * std::pow (10.0f, over / 20.0f));
            double limited[2];
            float depth = 0;
            for (int on = 0; on < 2; ++on)
            {
                Engine e; e.prepare (sr, 4096); e.setCeiling (ceiling); e.setStyle (Engine::selective); e.setSelectivity (0.6f); e.setClip (on ? keep3 : 1.0f);
                auto q = run (e, loud);
                depth = e.takeClipReduction();
                float most = 0; for (float b : q.band) most = std::max (most, b);
                limited[on] = dB (1 - most) + dB (1 - q.wide);
                const double tp = std::max (truePeak (q.out[0]), truePeak (q.out[1]));
                if (on)
                {
                    std::printf ("      attacks about %.0f dB over, clip up to 3 dB: true peak %.3f dBTP, clipped %.2f dB, limiter %.1f dB instead of %.1f dB\n",
                                 over, dB (tp), -dB (1 - depth), limited[1], limited[0]);
                    check (dB (tp) <= -1.0 + 0.02, "true peak under the ceiling");
                }
                readings (q, ceiling, on ? 3.0 : 0.0, true);
            }
            check (-dB (1 - depth) > 1.0 && -dB (1 - depth) < 3.005 && limited[1] > limited[0] + 1.0, "the clipper takes its depth and no more, and the limiter has less to do");
        }
        {
            // One attack 1 dB over the ceiling: within the depth, so the clipper takes it whole.
            Stereo one;
            one[0].assign ((size_t) n, 0.0f);
            double top = 0;
            for (int i = 0; i < 24; ++i)
            {
                one[0][(size_t) (n / 2 + i)] = (float) (std::sin (2 * kPi * i / 24.0) * (0.5 - 0.5 * std::cos (2 * kPi * (i + 0.5) / 24.0)));
                top = std::max (top, (double) std::abs (one[0][(size_t) (n / 2 + i)]));
            }
            for (auto& v : one[0]) v *= (float) (ceiling * std::pow (10.0, 1.0 / 20.0) / top);
            one[1] = one[0];
            Engine e; e.prepare (sr, 4096); e.setCeiling (ceiling); e.setStyle (Engine::selective); e.setClip (keep3);
            auto q = run (e, one);
            float most = 0; for (float b : q.band) most = std::max (most, b);
            const double left = dB (1 - most) + dB (1 - q.wide);
            std::printf ("      an attack 1 dB over, clip up to 3 dB: clipped %.2f dB, limiter %.2f dB\n", -dB (1 - e.takeClipReduction()), left);
            check (left > -0.5, "an attack within the depth is clipped whole, the limiter barely moves");
        }
        {
            // A held low note with a quiet high one on it, 3 dB over: clipping it would chop the high note.
            Stereo held;
            for (int i = 0; i < n; ++i)
                held[0].push_back ((float) (ceiling * std::pow (10.0, 3.0 / 20.0) * (0.8 * std::sin (2 * kPi * 80 * i / sr) + 0.2 * std::sin (2 * kPi * 3000 * i / sr))));
            held[1] = held[0];
            Engine e; e.prepare (sr, 4096); e.setCeiling (ceiling); e.setStyle (Engine::selective); e.setClip (keep3);
            auto q = run (e, held);
            const float clipped = e.takeClipReduction();
            const double tp = dB (truePeak (q.out[0]));
            std::printf ("      a held note 3 dB over, clip up to 3 dB: clipped %.2f dB, true peak %.3f dBTP\n", -dB (1 - clipped), tp);
            check (clipped == 0.0f && tp <= -1.0 + 0.02, "a held note is left to the limiter, whole");
        }
    }
    {
        std::printf ("\n-- return after a lone crest\n");
        // Half a millisecond at 2 kHz, 3 dB over, over quiet music. How long until the output is the input again, to the bit?
        auto quietMusic = ensemble (sr, 4, 0.05f * ceiling);
        const int at = (int) sr;
        for (int i = 0; i < 24; ++i)
        {
            const float v = 1.3f * ceiling * std::pow (10.0f, 3.0f / 20.0f) * (float) (std::sin (2 * kPi * i / 24.0) * (0.5 - 0.5 * std::cos (2 * kPi * (i + 0.5) / 24.0)));
            quietMusic[0][(size_t) (at + i)] += v; quietMusic[1][(size_t) (at + i)] += v;
        }
        double back[3];
        for (int style = 0; style < 3; ++style)
        {
            Engine e; e.prepare (sr, 4096); e.setCeiling (ceiling); e.setStyle (Engine::selective); e.setSelectivity (0.6f); e.setReturn (style);
            auto q = run (e, quietMusic);
            const int lat = e.latency();
            int last = at, first = at;
            for (int i = lat; i < (int) quietMusic[0].size(); ++i)
                if (q.out[0][(size_t) i] != quietMusic[0][(size_t) (i - lat)]) { last = i - lat; if (first == at && i - lat < at) first = i - lat; }
            back[style] = 1000.0 * (last - at) / sr;
            const double tp = dB (std::max (truePeak (q.out[0]), truePeak (q.out[1])));
            std::printf ("      %s: changed from %.1f ms before the crest to %.1f ms after, true peak %.3f dBTP\n",
                         style == 0 ? "steady   " : style == 1 ? "shortened" : "fitted   ", 1000.0 * (at - first) / sr, back[style], tp);
            check (tp <= -1.0 + 0.02, "true peak under the ceiling");
        }
        check (back[1] < 0.5 * back[0] && back[2] < 40.0, "shortened: back in less than half the time; fitted: within 40 ms of the crest");
    }
    {
        std::printf ("\n-- held sounds\n");
        // What is not the notes, 3 dB over the ceiling, once settled: taken out by fitting the notes themselves.
        const auto residue = [&] (std::vector<double> hz, int style)
        {
            const int len = (int) sr * 9, last = (int) sr * 4;
            std::vector<float> l ((size_t) len);
            for (int i = 0; i < len; ++i) { double v = 0; for (double f : hz) v += std::sin (2 * kPi * f * i / sr); l[(size_t) i] = (float) (ceiling * std::pow (10.0, 0.15) / (double) hz.size() * v); }
            auto r = l;
            Engine e; e.prepare (sr, 4096); e.setCeiling (ceiling); e.setStyle (Engine::selective); e.setSelectivity (0.6f); e.setReturn (style);
            for (int i = 0; i < len; i += 4096) e.process (l.data() + i, r.data() + i, std::min (4096, len - i));
            std::vector<double> x (l.end() - last, l.end());
            double all = 0, rest = 0;
            for (double v : x) all += v * v;
            for (int again = 0; again < 6; ++again)
                for (double f : hz)
                {
                    double re = 0, im = 0;
                    for (int i = 0; i < last; ++i) { re += x[(size_t) i] * std::cos (2 * kPi * f * i / sr); im += x[(size_t) i] * std::sin (2 * kPi * f * i / sr); }
                    for (int i = 0; i < last; ++i) x[(size_t) i] -= 2.0 / last * (re * std::cos (2 * kPi * f * i / sr) + im * std::sin (2 * kPi * f * i / sr));
                }
            for (double v : x) rest += v * v;
            return 10 * std::log10 (rest / all);
        };
        const double low = residue ({ 16.0 }, 1), second = residue ({ 440.0, 466.0 }, 1);
        const double chordShort = residue ({ 220.0, 277.25, 329.75, 440.0 }, 1), chordSteady = residue ({ 220.0, 277.25, 329.75, 440.0 }, 0);
        std::printf ("      16 Hz %.0f dB, minor second %.0f dB, tempered chord %.0f dB (short), %.0f dB (steady)\n", low, second, chordShort, chordSteady);
        check (low < -100.0 && second < -100.0, "a 16 Hz pedal and two close notes come out clean");
        check (chordSteady < chordShort - 8.0, "steady: the gain does not breathe with a held chord");   // the slowest drift is counted here too
    }
    {
        std::printf ("\n-- mid/side\n");
        // A loud centre and a quiet tone on the sides, in the same band.
        Stereo wide;
        for (int i = 0; i < n; ++i)
        {
            const double mid = 1.3 * std::sin (2 * kPi * 80 * i / sr), side = 0.12 * std::sin (2 * kPi * 84 * i / sr);
            wide[0].push_back ((float) (mid + side)); wide[1].push_back ((float) (mid - side));
        }
        double sideDrop[2], midDrop[2];
        for (int ms = 0; ms < 2; ++ms)
        {
            Engine e; e.prepare (sr, 4096); e.setCeiling (ceiling); e.setStyle (Engine::selective); e.setSelectivity (1.0f); e.setMidSide (ms == 1);
            auto r = run (e, wide);
            std::vector<float> m, s;
            for (size_t i = 0; i < r.out[0].size(); ++i) { m.push_back (0.5f * (r.out[0][i] + r.out[1][i])); s.push_back (0.5f * (r.out[0][i] - r.out[1][i])); }
            midDrop[ms] = dB (toneLevel (m, 80, sr, n / 2, (int) sr) / 1.3);
            sideDrop[ms] = dB (toneLevel (s, 84, sr, n / 2, (int) sr) / 0.12);
            const double tp = std::max (truePeak (r.out[0]), truePeak (r.out[1]));
            std::printf ("      %s: centre %.2f dB, sides %.2f dB, true peak %.3f dBTP\n", ms ? "mid/side" : "stereo  ", midDrop[ms], sideDrop[ms], dB (tp));
            check (dB (tp) <= -1.0 + 0.02, "true peak under the ceiling");
        }
        check (std::abs (sideDrop[0] - midDrop[0]) < 0.3, "in stereo, the sides follow the centre");
        check (midDrop[1] < -1.0 && sideDrop[1] > 0.25 * midDrop[1], "in mid/side, a peak made by the centre leaves the sides nearly alone");

        auto loud = ensemble (sr, 4, 1.6f);
        Engine a; a.prepare (sr, 4096); a.setCeiling (ceiling); a.setStyle (Engine::selective); a.setMidSide (true); a.setClip (0.8f);
        auto r = run (a, loud, 512);
        check (dB (std::max (truePeak (r.out[0]), truePeak (r.out[1]))) <= -1.0 + 0.02, "true peak under the ceiling on a wide mix, clipper on");
        Engine b; b.prepare (sr, 4096); b.setCeiling (ceiling); b.setStyle (Engine::selective); b.setMidSide (true); b.setClip (0.8f);
        auto q = run (b, loud, 37);
        check (std::memcmp (q.out[0].data(), r.out[0].data(), q.out[0].size() * 4) == 0
               && std::memcmp (q.out[1].data(), r.out[1].data(), q.out[1].size() * 4) == 0, "same result whatever the host's block size");

        for (float bias : { -1.0f, 1.0f })
        {
            Engine p; p.prepare (sr, 4096); p.setCeiling (ceiling); p.setStyle (Engine::selective); p.setMidSide (true); p.setMidSideBias (bias); p.setSelectivity (1.0f);
            float mid = 0, side = 0;
            const int len = (int) loud[0].size();
            Stereo out = loud;
            for (int i = 0; i < len; i += 512)
            {
                p.process (out[0].data() + i, out[1].data() + i, std::min (512, len - i));
                for (int b = 0; b < Engine::kBands; ++b) { mid = std::max (mid, p.takeBandReduction (b)); side = std::max (side, p.takeSideReduction (b)); }
            }
            const double tp = dB (std::max (truePeak (out[0]), truePeak (out[1])));
            std::printf ("      sparing the %s: centre %.1f dB, sides %.1f dB, true peak %.3f dBTP\n", bias < 0 ? "centre" : "sides ", dB (1 - mid), dB (1 - side), tp);
            check (tp <= -1.0 + 0.02 && (bias < 0 ? mid == 0.0f && side > 0.05f : side == 0.0f && mid > 0.05f),
                   bias < 0 ? "sparing the centre: the bands never lower it, and the ceiling holds" : "sparing the sides: the bands never lower them, and the ceiling holds");
        }

        auto left = loud;
        std::fill (left[1].begin(), left[1].end(), 0.0f);
        Engine c; c.prepare (sr, 4096); c.setCeiling (ceiling); c.setStyle (Engine::selective); c.setMidSide (true); c.setSelectivity (1.0f);
        auto z = run (c, left);
        float stray = 0, most = 0;
        for (float v : z.out[1]) stray = std::max (stray, std::abs (v));
        for (float v : z.band) most = std::max (most, v);
        check (most > 0.1f && stray < 1.0e-6f, "a source on one side stays on its side");
    }
    {
        std::printf ("\n-- loudness\n");
        Loudness l; l.prepare (sr);
        std::vector<float> s; for (int i = 0; i < (int) sr * 20; ++i) s.push_back ((float) (std::pow (10, -23 / 20.0) * std::sin (2 * kPi * 1000 * i / sr)));
        l.process (s.data(), s.data(), (int) s.size());
        std::printf ("      EBU Tech 3341 case 1: %.2f / %.2f / %.2f LUFS\n", l.momentary.load(), l.shortTerm.load(), l.integrated.load());
        check (std::abs (l.integrated + 23.0f) < 0.1f && std::abs (l.shortTerm + 23.0f) < 0.1f && std::abs (l.momentary + 23.0f) < 0.1f, "1 kHz at -23 dBFS reads -23 LUFS");

        // EBU Tech 3342, test signals 1 to 4: a tone held 20 s at each level.
        const auto rangeOf = [&] (std::initializer_list<double> levels)
        {
            Loudness m; m.prepare (sr);
            std::vector<float> tone ((size_t) sr * 20);
            for (double level : levels)
            {
                for (size_t i = 0; i < tone.size(); ++i) tone[i] = (float) (std::pow (10, level / 20.0) * std::sin (2 * kPi * 1000 * (double) i / sr));
                m.process (tone.data(), tone.data(), (int) tone.size());
            }
            return (double) m.range.load();
        };
        const double r1 = rangeOf ({ -20, -30 }), r2 = rangeOf ({ -20, -15 }), r3 = rangeOf ({ -40, -20 }), r4 = rangeOf ({ -50, -35, -20, -35, -50 });
        std::printf ("      EBU Tech 3342 cases 1 to 4: %.2f / %.2f / %.2f / %.2f LU\n", r1, r2, r3, r4);
        check (std::abs (r1 - 10) < 1 && std::abs (r2 - 5) < 1 && std::abs (r3 - 20) < 1 && std::abs (r4 - 15) < 1, "loudness range reads 10, 5, 20 and 15 LU");
        check (std::abs (LoudnessRange::of ({ 1.0, 1.0, 1.0, 0.1, 0.1, 0.1, 0.1, 0.1 }).range - 10.0) < 0.01, "and the same from a list of short-term values");
    }
    {
        // A limiter that takes 2 dB of loudness away, played by hand: the match reads it, whatever the music does.
        LoudnessMatch m; m.prepare (sr);
        auto music = ensemble (sr, 12, 0.5f);
        Stereo quieter = music;
        const float lost = std::pow (10.0f, -2.0f / 20.0f);
        for (auto& ch : quieter) for (auto& v : ch) v *= lost;
        m.process (music[0].data(), music[1].data(), quieter[0].data(), quieter[1].data(), (int) music[0].size());
        std::printf ("      master 2 dB under its source: read as %.2f dB\n", dB (m.ratio.load()));
        check (std::abs (dB (m.ratio.load()) + 2.0) < 0.05, "the loudness match reads what the limiter took");
        std::vector<float> silence ((size_t) sr * 5, 0.0f);
        m.process (silence.data(), silence.data(), silence.data(), silence.data(), (int) silence.size());
        check (std::abs (dB (m.ratio.load()) + 2.0) < 0.05, "and keeps its reading through a silence");
    }
    return end();
}
