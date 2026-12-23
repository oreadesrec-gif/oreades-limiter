// The engine on synthetic signals, without JUCE.
#include "Engine.h"
#include "Loudness.h"
#include <chrono>
#include <cstdio>
#include <cstring>
#include <random>

using namespace limiter;
using Stereo = std::array<std::vector<float>, 2>;

static int failures = 0;
static void check (bool ok, const char* what) { std::printf ("%s  %s\n", ok ? "ok  " : "FAIL", what); if (! ok) ++failures; }
static double dB (double v) { return 20.0 * std::log10 (std::max (v, 1.0e-12)); }
constexpr double kPi = 3.14159265358979323846;

struct Result { Stereo out, driven, original; float band[Engine::kBands] {}; float wide = 0; };

static Result run (Engine& e, const Stereo& in, int block = 512)
{
    Result r;
    const int n = (int) in[0].size();
    for (int c = 0; c < 2; ++c) { r.out[c] = in[c]; r.driven[c].resize ((size_t) n); r.original[c].resize ((size_t) n); }
    for (int i = 0; i < n; i += block)
    {
        const int len = std::min (block, n - i);
        auto o = e.process (r.out[0].data() + i, r.out[1].data() + i, len);
        for (int c = 0; c < 2; ++c)
        {
            std::copy (o.driven[c], o.driven[c] + len, r.driven[c].begin() + i);
            std::copy (o.original[c], o.original[c] + len, r.original[c].begin() + i);
        }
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

int main()
{
    const float ceiling = std::pow (10.0f, -1.0f / 20.0f);

    for (double sr : { 44100.0, 48000.0, 96000.0, 192000.0 })
    {
        std::printf ("\n-- %.0f Hz\n", sr);
        Engine e;
        e.prepare (sr, 4096);
        e.setCeiling (ceiling);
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

    const double sr = 48000.0;
    const int n = (int) sr * 4;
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
            Engine e; e.prepare (sr, 4096); e.setCeiling (ceiling); e.setSelectivity ((float) s);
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
            Engine e; e.prepare (sr, 4096); e.setCeiling (ceiling); e.setSelectivity (sel);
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
        Engine a; a.prepare (sr, 4096); a.setCeiling (ceiling);
        auto r = run (a, loud, 512);
        double worst = 0;
        for (size_t i = 0; i < r.out[0].size(); ++i) worst = std::max (worst, (double) std::abs (0.25f * r.out[0][i] - r.out[1][i]));
        check (worst < 1.0e-5, "the image does not move: a panned source keeps its left/right ratio");

        Engine b; b.prepare (sr, 4096); b.setCeiling (ceiling);
        auto q = run (b, loud, 37);
        check (std::memcmp (q.out[0].data(), r.out[0].data(), q.out[0].size() * 4) == 0, "same result whatever the host's block size");

        auto bad = loud;
        bad[0][5000] = NAN; bad[1][6000] = INFINITY;
        Engine c; c.prepare (sr, 4096); c.setCeiling (ceiling);
        auto z = run (c, bad);
        bool fine = true;
        for (auto& ch : z.out) for (float v : ch) fine &= std::isfinite (v) && std::abs (v) <= ceiling;
        check (fine, "NaN and infinity do not get through");

        // back to untouched after a peak
        Stereo one = ensemble (sr, 25, 0.5f);
        for (int k = 0; k < 200; ++k) { one[0][(size_t) (48000 + k)] += 1.5f; }
        Engine d; d.prepare (sr, 4096); d.setCeiling (ceiling);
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
        Engine f; f.prepare (sr, 4096); f.setCeiling (ceiling);
        auto w = run (f, noise);
        const double tp = dB (std::max (truePeak (w.out[0]), truePeak (w.out[1])));
        std::printf ("      noise up to 20 kHz: %.3f dBTP\n", tp);
        check (tp <= -1.0 + 0.1, "dense noise stays within 0.1 dB of the ceiling");
    }
    {
        std::printf ("\n-- loudness\n");
        Loudness l; l.prepare (sr);
        std::vector<float> s; for (int i = 0; i < (int) sr * 20; ++i) s.push_back ((float) (std::pow (10, -23 / 20.0) * std::sin (2 * kPi * 1000 * i / sr)));
        l.process (s.data(), s.data(), (int) s.size());
        std::printf ("      EBU Tech 3341 case 1: %.2f / %.2f / %.2f LUFS\n", l.momentary.load(), l.shortTerm.load(), l.integrated.load());
        check (std::abs (l.integrated + 23.0f) < 0.1f && std::abs (l.shortTerm + 23.0f) < 0.1f && std::abs (l.momentary + 23.0f) < 0.1f, "1 kHz at -23 dBFS reads -23 LUFS");
    }
    std::printf ("\n%s\n", failures ? "FAILED" : "All good");
    return failures ? 1 : 0;
}
