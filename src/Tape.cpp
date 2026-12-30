#include "Tape.h"
#include <algorithm>
#include <cmath>
#if defined (__SSE2__) || defined (_M_X64)
 #include <emmintrin.h>
#endif

namespace limiter
{
namespace
{
constexpr double kPi = 3.14159265358979323846;

struct Filter { enum Kind { highPass, bell, lowPass } kind; double hz, q, dB; };
struct Character
{
    float share, softly, hardly;  // the curve: this share of one that levels off softly, the rest of a sharper one; each at one over this
    double highsFrom;             // Hz: where the raising of the highs starts
    float even;                   // second harmonic of the tubes at 320 nWb/m
    double riding;                // noise that rides on the music, dB under it
    double flutter;               // %, peak
    int filters;
    Filter response[4];
};
const Character& characterOf (Tape::Machine m) noexcept
{
    static const Character vintage { 1.0f, 1.0f / 2.267f, 1.0f, 5000.0, 0.0011f, -50.0, 0.075, 3,
                                     { { Filter::highPass, 18.08, 0.619, 0.0 }, { Filter::bell, 48.59, 1.044, 1.468 }, { Filter::lowPass, 19597.0, 0.636, 0.0 }, {} } };
    static const Character modern { 0.1087f, 1.0f / 2.2957f, 1.0f / 5.6799f, 9000.0, 0.0f, -56.0, 0.03, 4,
                                    { { Filter::highPass, 25.23, 0.78, 0.0 }, { Filter::bell, 54.55, 2.069, -0.753 }, { Filter::bell, 86.82, 2.748, 0.421 }, { Filter::bell, 261.4, 1.719, -0.401 } } };
    return m == Tape::modern ? modern : vintage;
}

inline float bend (const Character& c, float x) noexcept
{
    const float s = x * c.softly, first = x / std::sqrt (1.0f + s * s);
    if (c.share >= 1.0f) return first;
    const float h = x * c.hardly, h2 = h * h;
    return c.share * first + (1.0f - c.share) * x / std::sqrt (std::sqrt (1.0f + h2 * h2));
}

double bessel (double x)
{
    double sum = 1.0, term = 1.0;
    for (int k = 1; k < 40; ++k) { term *= (x / (2.0 * k)) * (x / (2.0 * k)); sum += term; }
    return sum;
}
double window (double u, double beta) { return std::abs (u) >= 1.0 ? 0.0 : bessel (beta * std::sqrt (1.0 - u * u)) / bessel (beta); }
double sinc (double x) { return std::abs (x) < 1.0e-9 ? 1.0 : std::sin (kPi * x) / (kPi * x); }

/** The sum of the products. Said in so many words where the processor is known: the compilers do not all find it. */
inline float dot (const float* a, const float* b, int n) noexcept
{
    int i = 0;
    float sum = 0.0f;
   #if defined (__SSE2__) || defined (_M_X64)
    __m128 first = _mm_setzero_ps(), second = first;
    for (; i + 8 <= n; i += 8)
    {
        first = _mm_add_ps (first, _mm_mul_ps (_mm_loadu_ps (a + i), _mm_loadu_ps (b + i)));
        second = _mm_add_ps (second, _mm_mul_ps (_mm_loadu_ps (a + i + 4), _mm_loadu_ps (b + i + 4)));
    }
    alignas (16) float four[4];
    _mm_store_ps (four, _mm_add_ps (first, second));
    sum = (four[0] + four[1]) + (four[2] + four[3]);
   #endif
    for (; i < n; ++i) sum += a[i] * b[i];
    return sum;
}
}

float Tape::curve (Machine m, float x) noexcept { return bend (characterOf (m), x); }

float Tape::Biquad::process (float v) noexcept
{
    const double out = b0 * v + b1 * x[0] + b2 * x[1] - a1 * y[0] - a2 * y[1];
    x[1] = x[0]; x[0] = v;
    y[1] = y[0]; y[0] = out;
    return (float) out;
}

void Tape::Pink::prepare (double low, double high, double rate)
{
    // Poles two octaves apart, each 6 dB under the one below it.
    const double apart = std::pow (high / low, 1.0 / kPoles);
    for (int k = 0; k < kPoles; ++k)
    {
        const double hz = low * std::pow (apart, k);
        pole[k] = std::exp (-2.0 * kPi * std::min (hz, 0.45 * rate) / rate);
        gain[k] = (1.0 - pole[k]) * std::pow (apart, -0.5 * k);
    }
    lastPole = std::exp (-2.0 * kPi * std::min (high, 0.45 * rate) / rate);
    std::fill (state, state + kPoles, 0.0);
    last = 0.0;
    double power = 0.0;
    const int length = (int) (3.0 * rate / low);
    for (int i = 0; i < length; ++i) { const double v = shape (i == 0 ? 1.0 : 0.0); power += v * v; }
    for (double& g : gain) g /= std::sqrt (power);
}

void Tape::Pink::reset (uint64_t s) noexcept
{
    std::fill (state, state + kPoles, 0.0);
    last = 0.0;
    seed = s;
}

double Tape::Pink::shape (double white) noexcept
{
    double sum = 0.0;
    for (int k = 0; k < kPoles; ++k) { state[k] = pole[k] * state[k] + gain[k] * white; sum += state[k]; }
    return last = lastPole * last + (1.0 - lastPole) * sum;
}

double Tape::Pink::next() noexcept
{
    // Two even draws make a triangle of variance 1: near enough to a bell once filtered.
    const auto draw = [this] { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return (double) (seed >> 11) * 0x1.0p-53 - 0.5; };
    const double a = draw(), b = draw();
    return shape ((a + b) * 2.449489742783178);
}

void Tape::Deck::clear() noexcept
{
    for (int c = 0; c < 2; ++c)
    {
        in[c].clear(); bent[c].clear(); played[c].clear();
        bx[c] = by[c] = dx[c] = dy[c] = 0.0;
        for (auto& f : response[c]) f.clear();
        ride[c].reset (c == 0 ? 0x9e3779b97f4a7c15ull : 0xd1b54a32d192ed03ull);
    }
    drift.reset (0x94d049bb133111ebull);
    moved = 0.0;
    inAt = bentAt = playedAt = 0;
}

void Tape::load (Deck& d, Machine m)
{
    const auto& c = characterOf (m);
    d.machine = m;
    d.even = 2.0f * c.even;
    d.riding = (float) std::pow (10.0, c.riding / 20.0);
    d.speed = (float) (c.flutter / 100.0 / 1.96);   // the figure is passed one twentieth of the time
    const double fast = rate * times, z = 2.0 * fast, zero = z / (2.0 * kPi * c.highsFrom), pole = z / (2.0 * kPi * 60000.0);
    d.b0 = (1.0 + zero) / (1.0 + pole); d.b1 = (1.0 - zero) / (1.0 + pole); d.a1 = (1.0 - pole) / (1.0 + pole); d.undo = 1.0 / d.b0;

    d.filters = 0;
    for (int k = 0; k < c.filters; ++k)
    {
        const auto& f = c.response[k];
        if (f.hz > 0.46 * rate) continue;   // over what this rate holds
        const double w = 2.0 * kPi * f.hz / rate;
        Biquad b;
        if (f.kind == Filter::lowPass)   // follows the analogue one up to the end of the band (Vicanek, "Matched second order digital filters")
        {
            const double q = 0.5 / f.q, e = std::exp (-q * w);
            b.a1 = -2.0 * e * (q <= 1.0 ? std::cos (std::sqrt (1.0 - q * q) * w) : std::cosh (std::sqrt (q * q - 1.0) * w));
            b.a2 = e * e;
            // Its power is a sum of three known shapes: enough to meet the analogue one at 0, at half its corner and at the corner.
            const double A0 = (1.0 + b.a1 + b.a2) * (1.0 + b.a1 + b.a2), A1 = (1.0 - b.a1 + b.a2) * (1.0 - b.a1 + b.a2), A2 = -4.0 * b.a2;
            double p[2][3], r[2];
            for (int i = 0; i < 2; ++i)
            {
                const double part = i == 0 ? 0.5 : 1.0, half = std::sin (0.5 * w * part);
                p[i][1] = half * half; p[i][0] = 1.0 - p[i][1]; p[i][2] = 4.0 * p[i][0] * p[i][1];
                const double off = 1.0 - part * part, wanted = 1.0 / (off * off + part * part / (f.q * f.q));
                r[i] = (A0 * p[i][0] + A1 * p[i][1] + A2 * p[i][2]) * wanted - A0 * p[i][0];
            }
            const double over = p[0][1] * p[1][2] - p[1][1] * p[0][2];
            const double B1 = std::max (0.0, (r[0] * p[1][2] - r[1] * p[0][2]) / over), B2 = (p[0][1] * r[1] - p[1][1] * r[0]) / over;
            const double W = 0.5 * (std::sqrt (A0) + std::sqrt (B1));
            b.b0 = 0.5 * (W + std::sqrt (std::max (0.0, W * W + B2)));
            b.b1 = 0.5 * (std::sqrt (A0) - std::sqrt (B1));
            b.b2 = -B2 / (4.0 * b.b0);
        }
        else
        {
            const double cosine = std::cos (w), alpha = std::sin (w) / (2.0 * f.q), A = std::pow (10.0, f.dB / 40.0);
            const bool bell = f.kind == Filter::bell;
            const double a0 = 1.0 + (bell ? alpha / A : alpha);
            b.b0 = (bell ? 1.0 + alpha * A : 0.5 * (1.0 + cosine)) / a0;
            b.b1 = (bell ? -2.0 * cosine : -(1.0 + cosine)) / a0;
            b.b2 = (bell ? 1.0 - alpha * A : 0.5 * (1.0 + cosine)) / a0;
            b.a1 = -2.0 * cosine / a0;
            b.a2 = (1.0 - (bell ? alpha / A : alpha)) / a0;
        }
        for (int ch = 0; ch < 2; ++ch) d.response[ch][d.filters] = b;
        ++d.filters;
    }
    for (int ch = 0; ch < 2; ++ch)
    {
        d.in[ch].prepare (kReach + 1);
        d.bent[ch].prepare (kReach * times + times);
        d.played[ch].prepare (2 * centre + kWide);
        d.ride[ch].prepare (30.0, 4000.0, rate);
    }
    d.drift.prepare (1.0, 200.0, rate);
    d.clear();
}

void Tape::prepare (double sampleRate)
{
    rate = sampleRate;
    times = rate < 50000.0 ? 4 : rate < 100000.0 ? 2 : 1;
    centre = (int) std::ceil (0.002 * rate) + kWide / 2;

    // One low-pass filter, for the way up and the way down: together they delay by kReach samples exactly.
    const int taps = kReach * times + 1;
    down.assign ((size_t) taps, 0.0f);
    std::vector<double> h ((size_t) taps);
    double sum = 0.0;
    for (int i = 0; i < taps; ++i)
    {
        const double x = i - 0.5 * (taps - 1);
        sum += h[(size_t) i] = sinc (0.97 * x / times) * window (x / (0.5 * (taps + 1)), 8.0);
    }
    up.assign ((size_t) ((kReach + 1) * kMost), 0.0f);
    for (int i = 0; i < taps; ++i)
    {
        down[(size_t) i] = (float) (h[(size_t) i] / sum);
        up[(size_t) ((i % times) * (kReach + 1) + kReach - i / times)] = (float) (times * h[(size_t) i] / sum);
    }
    between.assign ((size_t) ((kSteps + 1) * kWide), 0.0f);
    for (int s = 0; s <= kSteps; ++s)
    {
        double total = 0.0;
        for (int pass = 0; pass < 2; ++pass)
            for (int t = 0; t < kWide; ++t)
            {
                const double x = t - (kWide / 2 - 1) - (double) s / kSteps, v = sinc (x) * window (x / (0.5 * kWide), 9.0);
                if (pass == 0) total += v; else between[(size_t) (s * kWide + t)] = (float) (v / total);
            }
    }
    leak = std::exp (-2.0 * kPi * 0.25 / rate);
    glide = (float) (1.0 - std::exp (-1.0 / (0.02 * rate)));
    fadeStep = (float) (1.0 / (0.05 * rate));
    load (decks[vintage], vintage);
    load (decks[modern], modern);
    reset();
}

void Tape::reset() noexcept
{
    for (auto m : { vintage, modern }) decks[m].clear();
    level = levelTo;
    flutter = flutterTo;
    fade = 1.0f;
    fresh = true;
}

void Tape::set (Machine m, float l, bool f) noexcept
{
    if (m != off && m != now)
    {
        if (! fresh && fade >= 1.0f) { before = now; fade = -2.0f; decks[m].clear(); now = m; }   // it runs unheard for a tenth of a second first
        else if (fresh) now = m;      // else: once the fade under way is over, at the next call
    }
    levelTo = l;
    flutterTo = f ? 1.0f : 0.0f;
    if (fresh) { level = levelTo; flutter = flutterTo; }
}

void Tape::run (Deck& d, const float* const* in, float* const* out, const float* levels, const float* flutters, int n) noexcept
{
    const auto& c = characterOf (d.machine);
    const int taps = kReach * times + 1;
    for (int i = 0; i < n; ++i)
    {
        if (++d.inAt >= d.in[0].size) d.inAt = 0;
        if (++d.playedAt >= d.played[0].size) d.playedAt = 0;
        const float k = levels[i], undo = 1.0f / k;
        const int bentFrom = d.bentAt;
        for (int ch = 0; ch < 2; ++ch)
        {
            d.in[ch].write (d.inAt, in[ch][i]);
            // Up: the points between the samples.
            float points[kMost] {};
            if (times > 1)
            {
                const float* x = d.in[ch].at (d.inAt, kReach);
                for (int p = 0; p < times; ++p) points[p] = dot (x, up.data() + p * (kReach + 1), kReach + 1);
            }
            else points[0] = in[ch][i];

            // What the tape adds, or takes: only that goes back down.
            float added = 0.0f;
            int at = bentFrom;
            for (int p = 0; p < times; ++p)
            {
                const double raised = d.b0 * points[p] + d.b1 * d.bx[ch] - d.a1 * d.by[ch];
                d.bx[ch] = points[p]; d.by[ch] = raised;
                const float r = (float) raised * k, b = bend (c, r);
                const double more = (double) ((b + d.even * b * b - r) * undo);
                const double lowered = (more + d.a1 * d.dx[ch] - d.b1 * d.dy[ch]) * d.undo;
                d.dx[ch] = more; d.dy[ch] = lowered;
                if (times == 1) { added = (float) lowered; continue; }
                if (++at >= d.bent[ch].size) at = 0;
                d.bent[ch].write (at, (float) lowered);
                if (p == 0) added = dot (d.bent[ch].at (at, 0) + d.bent[ch].size - (taps - 1), down.data(), taps);
            }
            if (ch == 1) d.bentAt = at;

            float v = (times > 1 ? *d.in[ch].at (d.inAt, kReach) : in[ch][i]) + added;
            v *= 1.0f + d.riding * (float) d.ride[ch].next();
            for (int f = 0; f < d.filters; ++f) v = d.response[ch][f].process (v);
            d.played[ch].write (d.playedAt, v);
        }

        // The tape runs a little faster or slower. The drift goes on when it is not heard, so that it can be faded in.
        d.moved = leak * d.moved + d.speed * d.drift.next();
        const float move = flutters[i] * (float) d.moved;
        if (move == 0.0f) { for (int ch = 0; ch < 2; ++ch) out[ch][i] = *d.played[ch].at (d.playedAt, centre); continue; }
        const double at = centre + std::clamp ((double) move, (double) (kWide / 2 + 1 - centre), (double) (centre - kWide / 2 - 1));
        const int whole = (int) std::ceil (at);                       // read between `whole` and `whole - 1` samples ago
        const float step = (float) ((whole - at) * kSteps);
        const int s = std::min ((int) step, kSteps - 1);
        const float part = step - (float) s;
        const float *lower = between.data() + s * kWide, *upper = lower + kWide;
        for (int ch = 0; ch < 2; ++ch)
        {
            const float* x = d.played[ch].at (d.playedAt, whole + kWide / 2 - 1);
            out[ch][i] = (1.0f - part) * dot (x, lower, kWide) + part * dot (x, upper, kWide);
        }
    }
}

void Tape::process (float* left, float* right, int n) noexcept
{
    fresh = false;
    float a[2][kChunk], b[2][kChunk], levels[kChunk], flutters[kChunk];
    float* const first[] { a[0], a[1] };
    float* const second[] { b[0], b[1] };
    float top = 0.0f;
    for (int start = 0; start < n; start += kChunk)
    {
        const int len = std::min (kChunk, n - start);
        const float* const in[] { left + start, right + start };
        for (int i = 0; i < len; ++i)
        {
            level += glide * (levelTo - level);
            flutter += glide * (flutterTo - flutter);
            if (std::abs (flutterTo - flutter) < 1.0e-4f) flutter = flutterTo;
            levels[i] = level;
            flutters[i] = flutter;
            top = std::max (top, level * std::max (std::abs (in[0][i]), std::abs (in[1][i])));
        }
        run (decks[now], in, first, levels, flutters, len);
        if (fade < 1.0f)
        {
            run (decks[before], in, second, levels, flutters, len);
            for (int i = 0; i < len; ++i)
            {
                fade = std::min (1.0f, fade + fadeStep);
                for (int ch = 0; ch < 2; ++ch) a[ch][i] = b[ch][i] + std::max (0.0f, fade) * (a[ch][i] - b[ch][i]);
            }
        }
        std::copy (a[0], a[0] + len, left + start);
        std::copy (a[1], a[1] + len, right + start);
    }
    if (top > peak.load()) peak = top;
}
}
