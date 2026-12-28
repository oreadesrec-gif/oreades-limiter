// Not a test: measures distortion and aliasing on steady tones.
// Harmonics under Nyquist count as distortion; those that would land above it
// and fold back count as aliasing. Levels are relative to the fundamental.
#include "Engine.h"
#include <cstdio>
#include <cstdlib>
#include <numeric>
#include <set>

using namespace limiter;
constexpr double kPi = 3.14159265358979323846;
constexpr int kSize = 1 << 17;

static std::vector<double> spectrum (const std::vector<double>& x)   // power per bin, Blackman-Harris
{
    // double-precision DFT through a plain radix-2, to measure well under -140 dB
    std::vector<double> re (kSize), im (kSize, 0.0);
    int bits = 0; while ((1 << bits) < kSize) ++bits;
    for (int i = 0; i < kSize; ++i)
    {
        const double p = 2 * kPi * i / kSize;
        const double w = 0.35875 - 0.48829 * std::cos (p) + 0.14128 * std::cos (2 * p) - 0.01168 * std::cos (3 * p);
        int r = 0; for (int b = 0; b < bits; ++b) r |= ((i >> b) & 1) << (bits - 1 - b);
        re[(size_t) r] = x[(size_t) i] * w;
    }
    for (int len = 2; len <= kSize; len *= 2)
        for (int k = 0; k < len / 2; ++k)
        {
            const double c = std::cos (2 * kPi * k / len), s = -std::sin (2 * kPi * k / len);
            for (int i = k; i < kSize; i += len)
            {
                const size_t a = (size_t) i, b = (size_t) (i + len / 2);
                const double tr = re[b] * c - im[b] * s, ti = re[b] * s + im[b] * c;
                re[b] = re[a] - tr; im[b] = im[a] - ti; re[a] += tr; im[a] += ti;
            }
        }
    std::vector<double> p (kSize / 2 + 1);
    for (int i = 0; i <= kSize / 2; ++i) p[(size_t) i] = re[(size_t) i] * re[(size_t) i] + im[(size_t) i] * im[(size_t) i];
    return p;
}

static double around (std::vector<double>& p, int bin, bool erase)
{
    double s = 0;
    for (int i = std::max (0, bin - 5); i <= std::min (kSize / 2, bin + 5); ++i) { s += p[(size_t) i]; if (erase) p[(size_t) i] = 0; }
    return s;
}
static double dB (double r) { return 10 * std::log10 (std::max (r, 1e-20)); }

struct Tone { double hz, amp; };
static int returnStyle = ReleaseState::shortened;   // first argument: 0 steady, 1 shortened, 2 fitted
static std::vector<double> render (double sr, const std::vector<Tone>& tones, float sel, float clip = 1.0f, float soft = 0.0f, bool anyLength = true)
{
    Engine e; e.prepare (sr, 1024);
    e.setCeiling (std::pow (10.0f, -0.05f)); e.setStyle (sel < 0.0f ? Engine::transparent : Engine::selective); e.setSelectivity (std::max (0.0f, sel)); e.setClip (clip); e.setClipSoftness (soft); e.setReturn (returnStyle);
    if (anyLength) e.setClipTimes (1000.0f, 2000.0f);   // to measure the clipper itself, on a held tone
    const int n = (int) (6 * sr) + kSize;
    std::vector<float> l ((size_t) n), r;
    for (int i = 0; i < n; ++i) { double v = 0; for (auto& t : tones) v += t.amp * std::sin (2 * kPi * t.hz * i / sr); l[(size_t) i] = (float) v; }
    r = l;
    for (int i = 0; i < n; i += 1024) e.process (l.data() + i, r.data() + i, std::min (1024, n - i));
    return { l.end() - kSize, l.end() };
}

int main (int argc, char** argv)
{
    if (argc > 1) returnStyle = std::atoi (argv[1]);
    const double ceiling = std::pow (10.0, -0.05);
    for (double sr : { 44100.0, 96000.0 })
    {
        std::printf ("\n%.0f Hz, single tone          THD dB (<=20 kHz, >20 kHz) | aliasing dB (<=20 kHz) | rest\n", sr);
        for (double over : { 3.0, 6.0 })
            for (float sel : { -1.0f, 0.0f, 0.6f, 1.0f })   // -1: the transparent style
                for (double want : { 30.0, 50.0, 100.0, 1000.0, 3000.0, 6000.0, 14000.0 })
                {
                    int bin = (int) std::lround (want * kSize / sr) | 1;
                    auto p = spectrum (render (sr, { { bin * sr / kSize, ceiling * std::pow (10, over / 20) } }, sel));
                    const double f = around (p, bin, true); around (p, 0, true);
                    double low = 0, high = 0, alias = 0;
                    std::set<int> seen { bin };
                    const int edge = (int) (20000.0 * kSize / sr);
                    for (int k = 2; k <= 60; ++k)
                    {
                        const long long raw = (long long) k * bin;
                        int at = (int) (raw % kSize); if (at > kSize / 2) at = kSize - at;
                        if (! seen.insert (at).second) continue;
                        const double e = around (p, at, true);
                        if (raw <= kSize / 2) (at <= edge ? low : high) += e; else if (at <= edge) alias += e;
                    }
                    const double rest = std::accumulate (p.begin(), p.begin() + edge, 0.0);
                    std::printf ("+%.0f dB  sel %3.0f %%  %6.0f Hz   %7.1f %7.1f | %7.1f | %7.1f\n", over, sel * 100, want, dB (low / f), dB (high / f), dB (alias / f), dB (rest / f));
                }
    }
    // The clipper distorts on purpose: its harmonics are the price of the level.
    // What must stay out is their folding back under 20 kHz. Measured on held
    // tones, which the clipper is told to clip here: in use it leaves them alone.
    for (double sr : { 44100.0, 96000.0 })
      for (float soft : { 0.0f, 1.0f })
      {
        std::printf ("\n%.0f Hz, single tone 3 dB over, taken whole by the clipper, softness %.0f %%   THD dB (<=20 kHz), above the 9th | aliasing dB (<=20 kHz)\n", sr, soft * 100);
        for (double want : { 100.0, 1000.0, 3000.0, 6000.0, 14000.0 })
        {
            int bin = (int) std::lround (want * kSize / sr) | 1;
            auto p = spectrum (render (sr, { { bin * sr / kSize, ceiling * std::pow (10, 3.0 / 20) } }, 0.6f, 0.5f, soft));
            const double f = around (p, bin, true); around (p, 0, true);
            double low = 0, alias = 0, upper = 0;
            std::set<int> seen { bin };
            const int edge = (int) (20000.0 * kSize / sr);
            for (int k = 2; k <= 400; ++k)
            {
                const long long raw = (long long) k * bin;
                int at = (int) (raw % kSize); if (at > kSize / 2) at = kSize - at;
                if (! seen.insert (at).second) continue;
                const double e = around (p, at, true);
                if (raw <= kSize / 2) { if (at <= edge) { low += e; if (k > 9) upper += e; } } else if (at <= edge) alias += e;
            }
            std::printf ("%6.0f Hz   %7.1f %7.1f | %7.1f\n", want, dB (low / f), dB (upper / f), dB (alias / f));
        }
      }

    // Why it leaves them alone: a loud low tone with a quiet high one on it, 3 dB over.
    std::printf ("\n44100 Hz, a quiet high tone on a loud low one, 3 dB over: what is neither, around the high tone (dB re that tone) | elsewhere (dB re the low tone)\n");
    for (auto t : { std::array<double, 3> { 60, 7000, 0.25 }, { 100, 3000, 0.25 }, { 40, 10000, 0.1 } })
        for (int mode = 0; mode < 3; ++mode)
        {
            const int a = (int) std::lround (t[0] * kSize / 44100) | 1, b = (int) std::lround (t[1] * kSize / 44100) | 1;
            const double g = ceiling * std::pow (10, 0.15) / (1 + t[2]);
            auto p = spectrum (render (44100, { { a * 44100.0 / kSize, g }, { b * 44100.0 / kSize, g * t[2] } }, mode == 0 ? 1.0f : 0.6f, mode == 0 ? 1.0f : 0.5f, 0.0f, mode == 1));
            const double low = around (p, a, true), high = around (p, b, true);
            const int edge = (int) (20000.0 * kSize / 44100), span = 40 * a;
            double close = 0, rest = 0;
            for (int i = 1; i < edge; ++i) (std::abs (i - b) <= span ? close : rest) += p[(size_t) i];
            std::printf ("%5.0f + %5.0f Hz  %-34s %7.1f | %7.1f\n", t[0], t[1],
                         mode == 0 ? "limiter alone" : mode == 1 ? "clipper on every crest" : "clipper on short crests only", dB (close / high), dB (rest / low));
        }

    std::printf ("\n44100 Hz, two tones, +3 dB: everything that is not the tones\n");
    for (auto t : { std::array<double, 3> { 60, 7000, 0.25 }, { 440, 660, 1.0 }, { 13000, 14000, 1.0 }, { 100, 1000, 1.0 } })
        for (float sel : { -1.0f, 0.0f, 0.6f, 1.0f })   // -1: the transparent style
        {
            const int a = (int) std::lround (t[0] * kSize / 44100) | 1, b = (int) std::lround (t[1] * kSize / 44100) | 1;
            const double g = ceiling * std::pow (10, 0.15) / (1 + t[2]);
            auto p = spectrum (render (44100, { { a * 44100.0 / kSize, g }, { b * 44100.0 / kSize, g * t[2] } }, sel));
            const double f = around (p, a, true) + around (p, b, true);
            std::printf ("%6.0f + %5.0f Hz  sel %3.0f %%  %7.1f dB\n", t[0], t[1], sel * 100, dB (std::accumulate (p.begin(), p.end(), 0.0) / f));
        }
}
