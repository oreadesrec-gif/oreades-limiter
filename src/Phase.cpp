#include "Phase.h"
#include <cmath>
#include <random>

namespace limiter
{
namespace
{
constexpr double kPi = 3.14159265358979323846;
constexpr double kHz[PhaseShape::kKnots] { 30, 60, 125, 250, 500, 1000, 2000, 4000, 8000, 16000 };
// Half of what two frequencies may move apart, milliseconds. Under 500 Hz the thresholds grow; what is known there is scarcer, so little is taken of it.
constexpr double kGentle[PhaseShape::kKnots] { 1.0, 1.0, 0.8, 0.55, 0.28, 0.28, 0.28, 0.28, 0.28, 0.28 };
constexpr double kFull[PhaseShape::kKnots]   { 3.0, 3.0, 2.5, 2.0, 1.6, 1.0, 0.5, 0.75, 1.0, 1.0 };
constexpr double kTurnFrom = 100.0;   // Hz: the constant turn is whole from there up

int baseOf (double rate) noexcept { int times = 1; while (rate / times > 50000.0) times *= 2; return times; }
}

float PhaseShape::frequency (int knot) noexcept { return (float) kHz[knot]; }
float PhaseShape::bound (int strength, int knot) noexcept { return strength == off ? 0.0f : (float) ((strength == gentle ? kGentle : kFull)[knot] * 1.0e-3); }

void PhaseShape::basis (int strength, const std::vector<double>& f, std::array<std::vector<double>, kValues>& out)
{
    for (int k = 0; k < kKnots; ++k)
    {
        // The delay goes in a straight line from knot to knot, over the logarithm of the frequency; the phase is its sum.
        const auto delay = [&] (double hz)
        {
            const double x = std::log (std::max (hz, 1.0));
            const auto edge = [&] (int i) { return std::log (kHz[i]); };
            if (k > 0 && x < edge (k)) return x <= edge (k - 1) ? 0.0 : (x - edge (k - 1)) / (edge (k) - edge (k - 1));
            if (k < kKnots - 1 && x > edge (k)) return x >= edge (k + 1) ? 0.0 : (edge (k + 1) - x) / (edge (k + 1) - edge (k));
            return 1.0;
        };
        auto& b = out[(size_t) k];
        b.assign (f.size(), 0.0);
        double sum = 0.0, before = delay (f[0]);
        for (size_t i = 1; i < f.size(); ++i)
        {
            const double now = delay (f[i]);
            sum += 0.5 * (before + now) * (f[i] - f[i - 1]);
            b[i] = -2.0 * kPi * sum * bound (strength, k);
            before = now;
        }
    }
    auto& turn = out[kKnots];
    turn.assign (f.size(), 0.0);
    if (strength == full)
        for (size_t i = 0; i < f.size(); ++i) turn[i] = kPi * (0.5 - 0.5 * std::cos (kPi * std::min (f[i] / kTurnFrom, 1.0)));
}

int PhaseFilter::length (double rate) noexcept { return 4096 * baseOf (rate); }

PhaseFilter::Response PhaseFilter::design (const PhaseShape& shape, double rate)
{
    const int taps = length (rate), part = taps / kParts, n = 4 * taps;
    std::vector<float> h ((size_t) taps, 0.0f);
    if (shape.flat()) h[(size_t) taps / 2] = 1.0f;
    else
    {
        std::vector<double> f ((size_t) (n / 2 + 1)), phase (f.size(), 0.0);
        for (size_t i = 0; i < f.size(); ++i) f[i] = (double) i * rate / n;
        std::array<std::vector<double>, PhaseShape::kValues> basis;
        PhaseShape::basis (shape.strength, f, basis);
        for (int v = 0; v < PhaseShape::kValues; ++v) for (size_t i = 0; i < f.size(); ++i) phase[i] += basis[(size_t) v][i] * shape.values[(size_t) v];
        Fft fft (n);
        std::vector<float> re ((size_t) n), im ((size_t) n);
        for (int i = 0; i <= n / 2; ++i)
        {
            // turned by half its length at once, so that it comes out centred
            const double sign = i % 2 ? -1.0 : 1.0, c = sign * std::cos (phase[(size_t) i]), s = i == n / 2 ? 0.0 : sign * std::sin (phase[(size_t) i]);
            re[(size_t) i] = (float) c; im[(size_t) i] = (float) s;
            if (i > 0 && i < n / 2) { re[(size_t) (n - i)] = (float) c; im[(size_t) (n - i)] = (float) -s; }
        }
        fft.inverse (re.data(), im.data());
        for (int i = 0; i < taps; ++i)
        {
            const double edge = std::min (1.0, (std::min (i, taps - 1 - i) + 0.5) / (0.25 * taps));
            h[(size_t) i] = re[(size_t) (n / 2 - taps / 2 + i)] / (float) n * (float) (0.5 - 0.5 * std::cos (kPi * edge));
        }
    }
    Response r;
    const int size = 2 * part;
    r.re.assign ((size_t) (kParts * size), 0.0f); r.im = r.re;
    Fft fft (size);
    for (int p = 0; p < kParts; ++p)
    {
        for (int i = 0; i < part; ++i) r.re[(size_t) (p * size + i)] = h[(size_t) (p * part + i)] / (float) size;   // the inverse is not scaled
        fft.forward (r.re.data() + p * size, r.im.data() + p * size);
    }
    return r;
}

void PhaseFilter::prepare (double rate)
{
    taps = length (rate);
    part = taps / kParts;
    fft = std::make_unique<Fft> (2 * part);
    for (auto* v : { &in[0], &in[1] }) v->assign ((size_t) (2 * part), 0.0f);
    for (auto* v : { &out[0], &out[1] }) v->assign ((size_t) part, 0.0f);
    for (auto* v : { &re, &im, &re2, &im2 }) v->assign ((size_t) (2 * part), 0.0f);
    pastRe.assign ((size_t) (kParts * 2 * part), 0.0f); pastIm = pastRe;
    current = design ({}, rate);
    next = waiting = current;
    pending = false;
    at = newest = fade = 0;
}

void PhaseFilter::reset() noexcept
{
    for (auto* v : { &in[0], &in[1], &out[0], &out[1], &pastRe, &pastIm }) std::fill (v->begin(), v->end(), 0.0f);
    at = newest = 0;
    if (fade > 0) { std::swap (current, next); fade = 0; }
    if (pending) { std::swap (current, waiting); pending = false; }
}

void PhaseFilter::process (float* left, float* right, int n) noexcept
{
    for (int i = 0; i < n; ++i)
    {
        in[0][(size_t) (part + at)] = left[i]; in[1][(size_t) (part + at)] = right[i];
        left[i] = out[0][(size_t) at]; right[i] = out[1][(size_t) at];
        if (++at == part) { runPart(); at = 0; }
    }
}

void PhaseFilter::convolve (const Response& r, std::vector<float>& a, std::vector<float>& b) noexcept
{
    const int size = 2 * part;
    std::fill (a.begin(), a.end(), 0.0f); std::fill (b.begin(), b.end(), 0.0f);
    float *__restrict sr = a.data(), *__restrict si = b.data();
    for (int p = 0; p < kParts; ++p)
    {
        const int from = ((newest - p + kParts) % kParts) * size;
        const float *__restrict xr = pastRe.data() + from, *__restrict xi = pastIm.data() + from;
        const float *__restrict hr = r.re.data() + p * size, *__restrict hi = r.im.data() + p * size;
        for (int i = 0; i < size; ++i) { sr[i] += xr[i] * hr[i] - xi[i] * hi[i]; si[i] += xr[i] * hi[i] + xi[i] * hr[i]; }
    }
    fft->inverse (a.data(), b.data());
}

void PhaseFilter::runPart() noexcept
{
    constexpr int kFade = 4;   // parts
    const int size = 2 * part;
    newest = (newest + 1) % kParts;
    float *xr = pastRe.data() + newest * size, *xi = pastIm.data() + newest * size;
    std::copy (in[0].begin(), in[0].end(), xr); std::copy (in[1].begin(), in[1].end(), xi);   // the two channels in one transform: the filter is real
    fft->forward (xr, xi);
    for (auto& v : in) std::copy (v.begin() + part, v.end(), v.begin());

    if (fade == 0 && pending) { std::swap (next, waiting); pending = false; fade = 1; }
    convolve (current, re, im);
    if (fade > 0)
    {
        convolve (next, re2, im2);
        for (int i = 0; i < part; ++i)
        {
            const float w = ((float) (fade - 1) + ((float) i + 0.5f) / (float) part) / (float) kFade;
            re[(size_t) (part + i)] += w * (re2[(size_t) (part + i)] - re[(size_t) (part + i)]);
            im[(size_t) (part + i)] += w * (im2[(size_t) (part + i)] - im[(size_t) (part + i)]);
        }
        if (++fade > kFade) { std::swap (current, next); fade = 0; }
    }
    std::copy (re.begin() + part, re.end(), out[0].begin());
    std::copy (im.begin() + part, im.end(), out[1].begin());
}

PhaseFinder::PhaseFinder (double sampleRate, double seconds)
    : rate (sampleRate), times (baseOf (sampleRate)), most ((size_t) std::max (4.0, seconds * sampleRate / (kStep * times))), big (std::make_unique<Fft> (kPiece * times)) {}

void PhaseFinder::read (const float* left, const float* right, Piece& p) const
{
    const int n = kPiece * times;
    std::vector<float> re (left, left + n), im (right, right + n);
    big->forward (re.data(), im.data());
    p.re.assign ((size_t) kPiece, 0.0f); p.im = p.re;
    const float scale = 1.0f / (float) n;   // everything after is unscaled
    for (int k = -kPiece / 2 + 1; k < kPiece / 2; ++k)   // higher rates: what lies over 24 kHz builds no crest worth the time
    {
        const auto to = (size_t) ((k + kPiece) % kPiece), from = (size_t) ((k + n) % n);
        p.re[to] = re[from] * scale; p.im[to] = im[from] * scale;
    }
}

void PhaseFinder::add (const float* left, const float* right, float level)
{
    double score = 0.0;
    const float low = 0.5f * level;
    for (int i = kEdge * times; i < (kPiece - kEdge) * times; i += times)
    {
        const float a = std::max (std::abs (left[i]), std::abs (right[i]));
        if (a > low) score += std::log (a / low);
    }
    if (score <= 0.0) return;
    if (kept.size() >= most)
    {
        const auto least = std::min_element (kept.begin(), kept.end(), [] (const auto& a, const auto& b) { return a.score < b.score; });
        if (least->score >= score) return;
        *least = std::move (kept.back());
        kept.pop_back();
    }
    kept.push_back ({ score, {}, {} });
    read (left, right, kept.back());
}

void PhaseFinder::prepareShape (int strength) const
{
    if (ready == strength) return;
    std::vector<double> f ((size_t) (kPiece / 2 + 1));
    for (size_t i = 0; i < f.size(); ++i) f[i] = (double) i * rate / (kPiece * times);
    PhaseShape::basis (strength, f, basis);
    ready = strength;
}

double PhaseFinder::slope (const std::array<double, PhaseShape::kValues>& values, const std::vector<const Piece*>& pieces, float level,
                           std::array<double, PhaseShape::kValues>* gradient, Fft& fft) const
{
    constexpr int n = kPiece, half = n / 2;
    std::vector<float> hr ((size_t) n), hi ((size_t) n), yr ((size_t) n), yi ((size_t) n), gr ((size_t) n), gi ((size_t) n), zr ((size_t) n), zi ((size_t) n);
    for (int k = 0; k <= half; ++k)
    {
        double phase = 0.0;
        for (int v = 0; v < PhaseShape::kValues; ++v) phase += values[(size_t) v] * basis[(size_t) v][(size_t) k];
        hr[(size_t) k] = (float) std::cos (phase); hi[(size_t) k] = (float) std::sin (phase);
        if (k > 0 && k < half) { hr[(size_t) (n - k)] = hr[(size_t) k]; hi[(size_t) (n - k)] = -hi[(size_t) k]; }
    }
    std::vector<double> turn ((size_t) half + 1, 0.0);
    double total = 0.0;
    const float up = 1.0f / level;
    for (const auto* p : pieces)
    {
        for (int k = 0; k < n; ++k)
        {
            const float a = p->re[(size_t) k], b = p->im[(size_t) k];
            yr[(size_t) k] = a * hr[(size_t) k] - b * hi[(size_t) k]; yi[(size_t) k] = a * hi[(size_t) k] + b * hr[(size_t) k];
        }
        std::copy (yr.begin(), yr.end(), zr.begin()); std::copy (yi.begin(), yi.end(), zi.begin());
        fft.inverse (zr.data(), zi.data());
        bool any = false;
        if (gradient != nullptr) { std::fill (gr.begin(), gr.end(), 0.0f); std::fill (gi.begin(), gi.end(), 0.0f); }
        for (int i = kEdge; i < n - kEdge; ++i)
            for (auto [y, g] : { std::pair { zr[(size_t) i], &gr[(size_t) i] }, std::pair { zi[(size_t) i], &gi[(size_t) i] } })
            {
                const float a = std::abs (y) * up;
                if (a <= 1.0f) continue;
                const float over = std::log (a);
                total += (double) over * over;
                *g = 2.0f * over / y;
                any = true;
            }
        if (gradient == nullptr || ! any) continue;
        fft.forward (gr.data(), gi.data());
        for (int k = 1; k < half; ++k)
        {
            const auto a = (size_t) k, b = (size_t) (n - k);
            turn[a] -= (double) (gr[a] * yi[a] - gi[a] * yr[a]) - (double) (gr[b] * yi[b] - gi[b] * yr[b]);
        }
    }
    if (gradient != nullptr)
        for (int v = 0; v < PhaseShape::kValues; ++v)
        {
            double sum = 0.0;
            for (int k = 1; k < half; ++k) sum += turn[(size_t) k] * basis[(size_t) v][(size_t) k];
            (*gradient)[(size_t) v] = sum;
        }
    return total;
}

PhaseFinder::Found PhaseFinder::find (int strength, float level, const std::function<bool (float)>& progress) const
{
    using Values = std::array<double, PhaseShape::kValues>;
    constexpr int kKnots = PhaseShape::kKnots, kValues = PhaseShape::kValues;
    Found found;
    if (strength == PhaseShape::off || kept.empty() || level <= 0.0f) return found;
    prepareShape (strength);
    Fft fft (kPiece);
    const bool turns = strength == PhaseShape::full;

    std::vector<const Piece*> all, some;
    for (const auto& p : kept) all.push_back (&p);
    std::sort (all.begin(), all.end(), [] (const auto* a, const auto* b) { return a->score > b->score; });
    for (size_t i = 0; i < all.size(); i += 4) some.push_back (all[i]);
    const double before = slope ({}, all, level, nullptr, fft);
    if (before <= 0.0) return found;   // nothing passes the ceiling

    // Down the slope from several places: first those of the short sweeps known to work, then a few at random, always the same.
    std::vector<Values> starts { Values {} };
    for (double ms : { 0.5, 1.0, 2.0 })
        for (double way : { 1.0, -1.0 })
        {
            Values s {};
            double sum = 0.0, weights = 0.0;
            for (int k = 0; k < kKnots; ++k) { const double w = 1.0 / std::pow (PhaseShape::bound (strength, k), 2.0); sum += w * kHz[k]; weights += w; }
            for (int k = 0; k < kKnots; ++k) s[(size_t) k] = std::clamp (way * ms * 1.0e-3 * (kHz[k] - sum / weights) / 20000.0 / PhaseShape::bound (strength, k), -1.0, 1.0);
            starts.push_back (s);
        }
    std::mt19937 rng (1);
    const auto anywhere = [&] { return 2.0 * ((double) rng() / 4294967295.0) - 1.0; };   // the same on every machine
    for (int i = 0; i < 6; ++i)
    {
        Values s;
        for (auto& v : s) v = anywhere();
        s[kKnots] *= turns ? 0.5 : 0.0;
        starts.push_back (s);
    }

    constexpr int kFirst = 12, kThen = 20, kBest = 4;
    const double work = (double) (starts.size() * kFirst) * (double) some.size() + (double) (kBest * kThen) * (double) all.size();
    double done = 0.0;
    bool stopped = false;
    const auto descend = [&] (Values p, const std::vector<const Piece*>& pieces, int steps)
    {
        Values best = p, mean {}, square {}, g {};
        double least = 1.0e300;
        for (int t = 1; t <= steps + 1 && ! stopped; ++t)
        {
            const double now = slope (p, pieces, level, t <= steps ? &g : nullptr, fft);
            if (now < least) { least = now; best = p; }
            if (t > steps) break;
            const double pace = 0.12 * (1.0 - 0.8 * t / steps);
            for (int v = 0; v < kValues; ++v)
            {
                const auto i = (size_t) v;
                mean[i] = 0.8 * mean[i] + 0.2 * g[i];
                square[i] = 0.95 * square[i] + 0.05 * g[i] * g[i];
                p[i] -= pace * (mean[i] / (1.0 - std::pow (0.8, t))) / (std::sqrt (square[i] / (1.0 - std::pow (0.95, t))) + 1.0e-12);
                p[i] = v < kKnots ? std::clamp (p[i], -1.0, 1.0) : turns ? p[i] - std::floor (p[i] + 0.5) : 0.0;   // half a turn is the same crests upside down
            }
            done += (double) pieces.size();
            if (progress && ! progress ((float) std::min (1.0, done / work))) stopped = true;
        }
        return std::pair { least, best };
    };
    std::vector<std::pair<double, Values>> tries;
    for (const auto& s : starts) tries.push_back (descend (s, some, kFirst));
    std::sort (tries.begin(), tries.end(), [] (const auto& a, const auto& b) { return a.first < b.first; });
    std::pair<double, Values> best { before, {} };
    for (int i = 0; i < kBest && ! stopped; ++i)
        if (const auto r = descend (tries[(size_t) i].second, all, kThen); r.first < best.first) best = r;
    if (stopped || best.first > 0.95 * before) return found;   // not worth touching every sample
    found.left = best.first / before;
    found.shape.strength = strength;
    for (int v = 0; v < kValues; ++v) found.shape.values[(size_t) v] = (float) (std::round (best.second[(size_t) v] * 1000.0) / 1000.0);   // as it is saved
    return found;
}

void PhaseFinder::weigh (const float* left, const float* right, float level, const PhaseShape& shape, double& before, double& after)
{
    // nothing near the ceiling: nothing to weigh
    float top = 0.0f;
    for (int i = 0; i < kPiece * times; ++i) top = std::max ({ top, std::abs (left[i]), std::abs (right[i]) });
    if (top < 0.4f * level) return;
    prepareShape (shape.strength);
    Piece p { 0.0, {}, {} };
    read (left, right, p);
    const std::vector<const Piece*> one { &p };
    std::array<double, PhaseShape::kValues> v {};
    static thread_local Fft fft (kPiece);
    before += slope (v, one, level, nullptr, fft);
    for (int i = 0; i < PhaseShape::kValues; ++i) v[(size_t) i] = shape.values[(size_t) i];
    after += slope (v, one, level, nullptr, fft);
}
}
