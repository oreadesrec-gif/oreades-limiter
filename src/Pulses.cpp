#include "Pulses.h"
#include <algorithm>
#include <cmath>

namespace limiter
{
namespace
{
constexpr double kPi = 3.14159265358979323846;
constexpr float kPart[Pulses::kWays] { 0.0f, 0.25f, 0.5f, 0.75f, 1.0f };   // of the smooth reduction, under the pulses
constexpr float kClipMargin = -3.0f;                   // dB: what the clip adds may come this close to the threshold
constexpr float kTooMuch = 2.0f;                       // dB over the margin from where the pulses are given up altogether
constexpr float kBrief = 4.0f;                         // dB: how much better it must be hidden over 5 ms than over 43, where the ear averages
constexpr float kLast = (float) (Pulses::kWays - 1);
constexpr float kFollow = 0.5f;                        // how closely the spectrum of a pulse follows the threshold (in dB): 1 would leave it too narrow for its length
constexpr int kPasses = 16;                            // over the crests, each hop; a crest is there for two hops
constexpr float kClose = 1.0e-3f;                      // how near to the ceiling is near enough

double bessel (double x)
{
    double sum = 1.0, term = 1.0;
    for (int k = 1; k < 40; ++k) { term *= (x / (2.0 * k)) * (x / (2.0 * k)); sum += term; }
    return sum;
}
void shift (std::vector<float>& v, int by) noexcept
{
    std::copy (v.begin() + by, v.end(), v.begin());
    std::fill (v.end() - by, v.end(), 0.0f);
}
}

/*  Where everything stands, in hops behind the last boundary (0):
      0 .. 4      the frame just complete, centred on 2: what it hides, and the pulses made for it
      2 .. 5      the signal on the fine grid. Crests from 2.5 to 4.5 are being brought down, with the pulses of the
                  frames centred on 3 and 4; a pulse reaches half a hop on each side, so all that is older than 4 is final
      4 .. 8      the frame centred on 6, whose ways are compared
      8 .. 9      the samples that go out until the next boundary, by which the way of that frame is known: they are
                  two hops before its centre */
void Pulses::prepare (double sampleRate, int room)
{
    rate = sampleRate;
    hop = hopAt (sampleRate);
    size = 4 * hop;
    fine = std::max (1, 4 * 512 / hop);
    reach = hop * fine / 2;
    spare = std::max (0, room - kDelay * hop);
    for (auto& e : early) e.prepare (spare + 1);

    masking.prepare (sampleRate, size, hop);
    for (auto& f : frames) masking.prepare (f);
    brief = hop / 2;
    closely.prepare (sampleRate, brief, brief / 2);
    for (auto& f : moments) closely.prepare (f);

    // the pulses: a spectrum taken from the threshold, or from the music itself in the last octave, which stops under 21.5 kHz
    const int bins = size * fine;
    shaper = std::make_unique<Fft> (bins);
    shaperRe.assign ((size_t) bins, 0.0f);
    shaperIm = shaperRe;
    taper.resize ((size_t) (2 * reach + 1));
    for (int j = -reach; j <= reach; ++j) taper[(size_t) (j + reach)] = (float) (0.5 + 0.5 * std::cos (kPi * j / (reach + 1)));
    bandBelow.resize ((size_t) (bins / 2 + 1));
    bandAlong.resize (bandBelow.size());
    top.resize (bandBelow.size());
    for (int k = 0, b = 0; k <= bins / 2; ++k)
    {
        const double hz = k * sampleRate * fine / bins, e = Masking::erb (hz);
        while (b < masking.bands() - 2 && masking.place (b + 1) <= e) ++b;
        bandBelow[(size_t) k] = b;
        bandAlong[(size_t) k] = (float) std::clamp ((e - masking.place (b)) / (masking.place (b + 1) - masking.place (b)), 0.0, 1.0);
        top[(size_t) k] = (float) (0.5 + 0.5 * std::cos (kPi * std::clamp ((hz - 19000.0) / 2500.0, 0.0, 1.0)));
    }
    for (auto& p : pulse) for (auto& c : p) c.assign ((size_t) (2 * reach + 1), 0.0f);

    up.assign ((size_t) (fine * kTaps), 0.0f);
    for (int p = 1; p < fine; ++p)
    {
        double h[kTaps], total = 0.0;
        for (int i = 0; i < kTaps; ++i)
        {
            const double x = (i - (kTaps / 2 - 1)) - (double) p / fine, u = x / (kTaps / 2);
            total += h[i] = std::sin (kPi * x) / (kPi * x) * (std::abs (u) >= 1.0 ? 0.0 : bessel (8.0 * std::sqrt (1.0 - u * u)) / bessel (8.0));
        }
        for (int i = 0; i < kTaps; ++i) up[(size_t) (p * kTaps + i)] = (float) (h[i] / total);
    }

    const size_t kept = (size_t) (kSpan * hop), three = (size_t) (3 * hop);
    for (auto& s : signal) s.assign (kept, 0.0f);
    wanted.assign (kept, 0.0f);
    under = wanted;
    for (size_t w = 0; w < (size_t) kPulsed; ++w)
        for (size_t c = 0; c < 2; ++c)
        {
            sum[w][c].assign (kept, 0.0f);
            left[w][c].assign (three * (size_t) fine, 0.0f);
            height[w][c] = left[w][c];
            crests[w][c].clear();
            crests[w][c].reserve (three * (size_t) fine);
        }
    for (auto& p : points) p.assign (three * (size_t) fine, 0.0f);
    takenL.assign ((size_t) size, 0.0f);
    takenR = takenL;

    // The smooth reduction must be known two hops after its peak, a little ahead of it for the half taps.
    attack = 2 * hop - kTaps;
    asked.assign ((size_t) (2 * attack + 8), 0.0f);
    leapDecay = (float) std::exp (-1.0 / (0.005 * sampleRate));
    slowly.prepare (3, attack - 3);   // both ends of the range, so that a change allocates nothing later
    slowly.prepare (attack, 0);
    coming = 0;
    releaseNow = 0.0f;
    reset();
}

void Pulses::reset() noexcept
{
    for (auto& e : early) e.clear();
    for (auto& s : signal) std::fill (s.begin(), s.end(), 0.0f);
    std::fill (wanted.begin(), wanted.end(), 0.0f);
    std::fill (under.begin(), under.end(), 0.0f);
    for (auto& w : sum) for (auto& c : w) std::fill (c.begin(), c.end(), 0.0f);
    for (auto& w : crests) for (auto& c : w) c.clear();
    for (auto& w : height) for (auto& c : w) std::fill (c.begin(), c.end(), 0.0f);
    for (auto& f : frames) f.known = false;
    masking.forget();
    closely.forget();
    for (auto& c : closest) c.fill (-90.0f);
    slowly.reset();
    std::fill (asked.begin(), asked.end(), 0.0f);
    steady = leap = 0.0f;
    askedPos = 0;
    newTimes();
    waiting = hopPos = turns = sparePos = 0;
    unit = allDone;
    needAge = slowAge = 1 << 29;
    working = false;
    course = unclipped = {};
    found = nearly = plain = shown = 0.0f;
    before = 0.0f;
}

/** The spectrum of the pulses of a frame, and their shape: 1 in the middle. */
void Pulses::sculptPulses() noexcept
{
    const auto& f = frame (2);
    const int bins = size * fine, bands = masking.bands();
    for (size_t c = 0; c < 2; ++c)
    {
        float log[64], highest = -1.0e9f;
        for (int b = 0; b < bands; ++b)
        {
            log[b] = std::log (f.shade[c][(size_t) b] / (float) masking.width (b) + 1.0e-20f);
            highest = std::max (highest, log[b]);
        }
        for (int b = 0; b < bands; ++b) log[b] = std::max (log[b] - highest, -20.7f);
        auto& half = c == 0 ? shaperRe : shaperIm;
        for (int k = 0; k <= bins / 2; ++k)
        {
            const int b = bandBelow[(size_t) k];
            const float v = std::exp (kFollow * (log[b] + bandAlong[(size_t) k] * (log[b + 1] - log[b]))) * top[(size_t) k];
            half[(size_t) k] = v;
            if (k > 0) half[(size_t) (bins - k)] = v;
        }
    }
    shaper->inverse (shaperRe.data(), shaperIm.data());   // both even: each stays on its side
    for (size_t c = 0; c < 2; ++c)
    {
        const auto& from_ = c == 0 ? shaperRe : shaperIm;
        auto& p = pulse[(size_t) ((turns - 2 + 8 * kFrames) % kFrames)][c];
        const float scale = 1.0f / from_[0];
        for (int j = 0; j <= reach; ++j) p[(size_t) (reach + j)] = p[(size_t) (reach - j)] = from_[(size_t) j] * scale * taper[(size_t) (reach + j)];
    }
}

/** Brings down the crests of one channel, one way: each pulse as high as its crest still
    stands over the ceiling, all of them again until none does. */
void Pulses::solve (int way, int channel) noexcept
{
    const size_t w = (size_t) way, c = (size_t) channel;
    auto& y = left[w][c];
    auto& h = height[w][c];
    auto& list = crests[w][c];
    const int fresh = 2 * hop * fine, first = hop * fine / 2, last = 5 * hop * fine / 2, between = 3 * hop * fine / 2;

    if (way == 0)   // the signal on the fine grid
    {
        const float* x = signal[c].data() + at (3);
        float* out = points[c].data();
        for (int n = 0; n < hop; ++n)
        {
            out[n * fine] = x[n];
            for (int p = 1; p < fine; ++p)
            {
                const float* taps = up.data() + (size_t) (p * kTaps);
                const float* v = x + n - (kTaps / 2 - 1);
                float s = 0.0f;
                for (int i = 0; i < kTaps; ++i) s += v[i] * taps[i];
                out[n * fine + p] = s;
            }
        }
    }
    {
        const float* u = under.data() + at (3);
        const float* in = points[c].data();
        float* out = y.data() + fresh;
        for (int n = 0; n < hop; ++n)
            for (int p = 0; p < fine; ++p)
                out[n * fine + p] = in[n * fine + p] * (1.0f - kPart[way] * (u[n] + (u[n + 1] - u[n]) * (float) p / (float) fine));
    }

    const float over = level * (1.0f + kClose);
    float* const v = y.data();
    float* const base = sum[w][c].data() + at (5);
    for (int pass = 0; pass < kPasses; ++pass)
    {
        float worst = 0.0f;
        const auto settle = [&] (int i)
        {
            const float sign = h[(size_t) i] != 0.0f ? (h[(size_t) i] > 0.0f ? 1.0f : -1.0f) : v[i] > 0.0f ? 1.0f : -1.0f;
            const float more = std::max (sign * v[i] - level, -std::abs (h[(size_t) i]));
            worst = std::max (worst, more);
            if (std::abs (more) < 1.0e-7f) return;
            const float by = sign * more;
            h[(size_t) i] += by;
            const float* shape = pulse[(size_t) ((turns - (i < between ? 4 : 3) + 8 * kFrames) % kFrames)][c].data();
            float* to_ = v + i - reach;
            for (int j = 0; j <= 2 * reach; ++j) to_[j] -= by * shape[j];
            const int start = (i - reach + fine - 1) / fine, stop = (i + reach) / fine;
            for (int n = start; n <= stop; ++n) base[n] += by * shape[n * fine - i + reach];
        };
        for (int i : list) settle (i);
        for (int block = first; block < last; block += 64)
        {
            const int end = std::min (block + 64, last);
            int any = 0;
            for (int i = block; i < end; ++i) any |= (int) (v[i] > over) | (int) (v[i] < -over);
            if (any == 0) continue;
            for (int i = block; i < end; ++i)
            {
                const float a = std::abs (v[i]);
                if (a <= over || h[(size_t) i] != 0.0f || std::abs (v[i - 1]) > a || std::abs (v[i + 1]) > a) continue;   // the top of the crest only
                list.push_back (i);
                settle (i);
            }
        }
        if (worst < level * kClose) break;
    }
}

void Pulses::setTimes (float a, float r) noexcept { attackSeconds = a; releaseSeconds = r; }

/** Takes the times asked for. A new attack is a new smoothing: it is given the last of what
    it would have had, and what is left between the two goes in a few milliseconds. */
void Pulses::newTimes() noexcept
{
    if (releaseNow != releaseSeconds)
    {
        releaseNow = releaseSeconds;
        const double seconds = std::max (0.001, (double) releaseNow);
        steadyDecay = (float) std::exp (-1.0 / (seconds * rate));
        wait = (int) std::lround (std::clamp (0.1 * seconds, 0.020, 0.050) * rate);   // from one crest to the next of a low note
        fall = (float) (kLast * hop / ((0.9 * seconds + 0.04) * rate));               // the pulses take the work back no faster than the level does
    }
    const int wanted_ = std::clamp ((int) std::lround (attackSeconds * rate), 3, attack);
    if (wanted_ == coming) return;
    coming = wanted_;
    slowly.prepare (coming, attack - coming);
    const float before_ = under[(size_t) (at (0) + hopPos - attack)];
    float last = 0.0f;
    for (size_t i = 0; i < asked.size(); ++i) last = slowly.process (asked[((size_t) askedPos + i) % asked.size()]);
    leap = before_ - last;
}

/** What a way adds, over 5 ms where the 43 above are taken as a whole: the worst of the two hops in the middle of the frame. */
float Pulses::moment (int way) noexcept
{
    const auto from_ = [this] (size_t k) { return (size_t) (at (6) + ((int) k * 2 - 1) * brief / 4); };
    if (way == 0) for (size_t k = 0; k < moments.size(); ++k) closely.listen (signal[0].data() + from_ (k), signal[1].data() + from_ (k), moments[k]);
    auto& c = closest[(size_t) way];
    c[1] = c[0];
    c[0] = -90.0f;
    for (size_t k = 0; k < moments.size(); ++k)
        c[0] = std::max (c[0], closely.audible (sum[(size_t) way][0].data() + from_ (k), sum[(size_t) way][1].data() + from_ (k), moments[k]) + kBrief);
    return std::max (c[0], c[1]);
}

/** Is this way hidden enough? Each asks more of the smooth reduction, and the first that is, is taken.
    With a clip there are two answers: the one for the margin, and the one for the clip,
    which may come closer to the threshold but leaves the pulses no more than its depth. */
void Pulses::study (int way) noexcept
{
    const float closer = moment (way);
    if (found >= 0.0f) return;
    const auto& f = frame (6);
    const size_t first = (size_t) at (8);
    const float *l = sum[(size_t) way][0].data() + first, *r = sum[(size_t) way][1].data() + first;
    if (way == 0)
    {
        bool any = false;
        for (int n = 0; n < size && ! any; ++n) any = l[n] != 0.0f || r[n] != 0.0f;
        if (! any || ! f.known) { found = plain = 0.0f; return; }
    }
    const float *xl = signal[0].data() + first, *xr = signal[1].data() + first, *u = under.data() + first;
    for (int n = 0; n < size; ++n)
    {
        takenL[(size_t) n] = xl[n] * kPart[way] * u[n] + l[n];
        takenR[(size_t) n] = xr[n] * kPart[way] * u[n] + r[n];
    }
    const float now = std::max (masking.audible (takenL.data(), takenR.data(), f), closer);
    const auto answer = [&] (float enough)   // -1: a later way will tell
    {
        if (now <= enough) return way == 0 ? 0.0f : (float) (way - 1) + std::clamp ((before - enough) / std::max (before - now, 1.0e-3f), 0.0f, 1.0f);
        return way == kPulsed - 1 ? (float) way + std::min (1.0f, (now - enough) / kTooMuch) : -1.0f;   // the smooth reduction alone adds nothing: a held note stays pure
    };
    if (nearly < 0.0f) nearly = answer (std::max (margin, kClipMargin));
    found = plain = answer (margin);
    if (found > 0.0f && clip < 1.0f)
    {
        const float need = *std::max_element (wanted.begin() + (std::ptrdiff_t) first, wanted.begin() + (std::ptrdiff_t) first + size);
        const float share = need > 0.0f ? std::max (0.0f, (1.0f - (1.0f - need) / clip) / need) : 0.0f;   // of the smooth reduction, from where the pulses take no more than the clip
        found = std::min (found, std::max (nearly, share * kLast));
    }
    before = now;
}

void Pulses::runUnit (int which) noexcept
{
    if (which == hear) { masking.listen (signal[0].data() + at (4), signal[1].data() + at (4), frame (2)); return; }
    if (which == sculpt) { sculptPulses(); return; }
    if (which < studyFirst) solve ((which - solveFirst) / 2, (which - solveFirst) % 2);
    else study (which - studyFirst);
}

void Pulses::Course::next (float wayFound, float fall) noexcept
{
    raw[2] = raw[1]; raw[1] = raw[0]; raw[0] = wayFound;
    from = to;
    to = std::max ({ raw[0], raw[1], raw[2], from - fall });   // back to the pulses alone, it goes no faster than the level
}

/** A hop is complete. */
void Pulses::turn() noexcept
{
    while (unit < allDone) runUnit (unit++);
    course.next (working ? std::max (0.0f, found) : 0.0f, fall);
    unclipped.next (working ? std::max (0.0f, plain) : 0.0f, fall);
    hopPos = 0;
    ++turns;

    for (auto& s : signal) shift (s, hop);
    shift (wanted, hop);
    shift (under, hop);
    const bool was = working;
    working = needAge < kSpan * hop;
    if (was || working)
        for (size_t w = 0; w < (size_t) kPulsed; ++w)
            for (size_t c = 0; c < 2; ++c)
            {
                shift (sum[w][c], hop);
                shift (left[w][c], hop * fine);
                shift (height[w][c], hop * fine);
                auto& list = crests[w][c];   // those that leave the first two hops are settled
                size_t kept = 0;
                for (int i : list) if (i - hop * fine >= hop * fine / 2) list[kept++] = i - hop * fine;
                list.resize (kept);
            }
    if (! working)
    {
        frame (2).known = false;
        masking.forget();
        closely.forget();
        for (auto& c : closest) c.fill (-90.0f);
        return;
    }
    found = nearly = plain = -1.0f;
    before = 0.0f;
    unit = 0;
}

Pulses::Taken Pulses::process (float l, float r, float need, float target) noexcept
{
    if (spare > 0)
    {
        if (++sparePos > spare) sparePos = 0;
        early[0].write (sparePos, l); early[1].write (sparePos, r); early[2].write (sparePos, need);
        l = *early[0].at (sparePos, spare); r = *early[1].at (sparePos, spare); need = *early[2].at (sparePos, spare);
    }
    level = target;
    if (hopPos == 0) newTimes();
    const size_t now = (size_t) (at (0) + hopPos);
    signal[0][now] = l;
    signal[1][now] = r;
    wanted[now] = need;
    needAge = need > 0.0f ? 0 : std::min (needAge, 1 << 28) + 1;

    if (need > 0.0f || slowAge < 2 * attack)
    {
        if (need >= 0.98f * steady) waiting = wait;
        if (need >= steady) steady = need;
        else if (waiting > 0) --waiting;
        else steady = std::max (need, steady * steadyDecay);
        if (steady < 1.0e-5f) steady = 0.0f;
        asked[(size_t) askedPos] = steady;
        if (++askedPos == (int) asked.size()) askedPos = 0;
        leap *= leapDecay;
        if (std::abs (leap) < 1.0e-6f) leap = 0.0f;
        const float slow = std::max (0.0f, slowly.process (steady) + leap);
        under[now - (size_t) (attack - 1)] = slow;
        slowAge = steady > 0.0f || slow > 0.0f ? 0 : slowAge + 1;
    }

    // --- the sample that goes out
    Taken taken;
    const size_t out = (size_t) (at (kDelay) + hopPos);
    const float along = (float) hopPos / (float) hop, w = course.from + (course.to - course.from) * along;
    shown = w;
    if (w > 0.0f || working)
    {
        const int j = std::min ((int) w, kWays - 2);
        const auto slowAt = [&] (float way_) { const int k = std::min ((int) way_, kWays - 2); return (kPart[k] + (way_ - (float) k) * (kPart[k + 1] - kPart[k])) * under[out]; };
        const float a = w - (float) j, slow = slowAt (w);
        const auto pulses = [&] (size_t c)
        {
            const float one = sum[(size_t) j][c][out];
            return a > 0.0f ? (1.0f - a) * one + (j + 1 < kPulsed ? a * sum[(size_t) j + 1][c][out] : 0.0f) : one;
        };
        taken.left = signal[0][out] * slow + pulses (0);
        taken.right = signal[1][out] * slow + pulses (1);
        taken.level = slow;
        taken.peak = std::max (0.0f, 1.0f - (1.0f - wanted[out]) / (1.0f - slow));
        taken.clipped = std::clamp (1.0f - (1.0f - slowAt (unclipped.from + (unclipped.to - unclipped.from) * along)) / (1.0f - slow), 0.0f, taken.peak);
    }

    ++hopPos;
    while (unit < allDone && hopPos * allDone >= (unit + 1) * hop) runUnit (unit++);
    if (hopPos >= hop) turn();
    return taken;
}
}
