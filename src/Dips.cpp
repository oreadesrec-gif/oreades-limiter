#include "Dips.h"
#include <cmath>

namespace limiter
{
namespace
{
constexpr double kPi = 3.14159265358979323846;
constexpr double kAlone[3] { 0.0005, 0.001, 0.002 };   // seconds: the hold of a dip, which lasts twice that in all
constexpr float kPart[3] { 0.25f, 0.5f, 0.75f };       // of the slow reduction, under dips of the longest of these
constexpr float kFall = 0.1f;                          // ways per hop: about 0.6 s from the slow reduction back to the short dips
constexpr float kLast = (float) (Dips::kWays - 1);
constexpr float kTonal = 3.0f;                         // dB a tone hides less than a noise
double erb (double hz) { return 21.4 * std::log10 (1.0 + 0.00437 * hz); }
double erbToHz (double e) { return (std::pow (10.0, e / 21.4) - 1.0) / 0.00437; }
}

void Dips::prepare (double sampleRate, int room)
{
    int factor = 1;
    while (sampleRate > 50000.0 * factor) factor *= 2;
    size = 2048 * factor;   // 43 ms at 48 kHz
    hop = size / 4;

    // The gain of a sample depends on the frames up to two hops after it; the last
    // of them is read half a window later and studied over one more hop.
    const int study = 3 * hop + size / 2;
    shortest = std::max (3, (int) std::lround (kAlone[2] * sampleRate));
    attack = std::max (3, room - study - shortest + 2);   // all the time left: about 22 ms
    apply = room - delay();
    ringSize = std::max (size, apply) + 1;
    cuts.assign ((size_t) (ringSize * kWays), 0.0f);

    for (size_t i = 0; i < 3; ++i)
    {
        const int hold = std::max (3, (int) std::lround (kAlone[i] * sampleRate));
        alone[i].prepare (hold, delay() - (hold - 1));
        over[i].prepare (shortest, 0);
    }
    slowly.prepare (attack, 0);
    needs.prepare (attack);
    slow.prepare (shortest);
    steadyDecay = (float) std::exp (-1.0 / (0.5 * sampleRate));
    wait = (int) std::lround (0.050 * sampleRate);

    fft = std::make_unique<Fft> (size);
    window.resize ((size_t) size);
    double sum = 0.0;
    for (int n = 0; n < size; ++n) sum += window[(size_t) n] = (float) (0.5 - 0.5 * std::cos (2.0 * kPi * n / size));
    frameL.assign ((size_t) size, 0.0f);
    frameR = frameL;
    frameCut.assign ((size_t) (size * kWays), 0.0f);
    xRe = xIm = eRe = eIm = frameL;

    // Ear bands one ERB wide; masking spreads 27 dB per bark downwards and 12 upwards,
    // under an offset of 3 dB in the low bands and up to 6 in the high ones, from levels
    // weighted by the sensitivity of the ear (all three as PEAQ does): a low note does not
    // hide its own harmonics, which are heard much better than it is.
    edge.clear();
    const double last = std::min (17000.0, 0.45 * sampleRate);
    for (double e = erb (40.0); ; e += 1.0)
    {
        const int bin = (int) std::ceil (std::min (erbToHz (e), last) * size / sampleRate);
        if (edge.empty() || bin > edge.back()) edge.push_back (bin);
        if (erbToHz (e) >= last) break;
    }
    bands = (int) edge.size() - 1;
    std::vector<double> bark ((size_t) bands);
    quiet.resize ((size_t) bands);
    for (int b = 0; b < bands; ++b)
    {
        const double hz = 0.5 * (edge[(size_t) b] + edge[(size_t) b + 1]) * sampleRate / size, k = hz / 1000.0;
        bark[(size_t) b] = 13.0 * std::atan (0.00076 * hz) + 3.5 * std::atan ((hz / 7500.0) * (hz / 7500.0));
        // threshold in quiet, for a listener who hears full scale at 100 dB
        const double level = 3.64 * std::pow (k, -0.8) - 6.5 * std::exp (-0.6 * (k - 3.3) * (k - 3.3)) + 1.0e-3 * k * k * k * k;
        quiet[(size_t) b] = (float) (std::pow (10.0, (std::min (level, 80.0) - 100.0) / 10.0) * (sum / 2.0) * (sum / 2.0));
    }
    const auto hearing = [&] (size_t b)
    {
        const double k = 0.5 * (edge[b] + edge[b + 1]) * sampleRate / size / 1000.0;
        return -0.6 * 3.64 * std::pow (k, -0.8) + 6.5 * std::exp (-0.6 * (k - 3.3) * (k - 3.3)) - 1.0e-3 * std::pow (k, 3.6);
    };
    spread.resize ((size_t) (bands * bands));
    for (int m = 0; m < bands; ++m)
        for (int b = 0; b < bands; ++b)
        {
            const double heard = hearing ((size_t) b) - hearing ((size_t) m);
            const double d = bark[(size_t) m] - bark[(size_t) b], offset = bark[(size_t) m] <= 12.0 ? 3.0 : 0.25 * bark[(size_t) m];
            spread[(size_t) (m * bands + b)] = (float) std::pow (10.0, ((d < 0.0 ? 27.0 : -12.0) * d - offset + heard) / 10.0);
        }
    for (int c = 0; c < 2; ++c)
    {
        power[(size_t) c].assign ((size_t) bands, 0.0f);
        shape[(size_t) c] = trail[(size_t) c] = threshold[(size_t) c] = power[(size_t) c];
    }
    trailDecay = (float) std::exp (-hop / sampleRate / 0.02);
    reset();
}

void Dips::reset() noexcept
{
    std::fill (cuts.begin(), cuts.end(), 0.0f);
    for (auto& s : alone) s.reset();
    for (auto& s : over) s.reset();
    slowly.reset();
    needs.clear();
    slow.clear();
    steady = 0.0f;
    waiting = needPos = 0;
    raw.fill (0.0f);
    pos = hopPos = 0;
    unit = kWays + 2;
    restAge = dipAge = 1 << 29;
    found = before = from = to = shown = 0.0f;
    trailing = false;
}

/** The signal lowered by `reduction` is the signal less this: both channels in one transform. */
void Dips::transform (const float* reduction, std::vector<float>& re, std::vector<float>& im) noexcept
{
    if (reduction == nullptr)
        for (int n = 0; n < size; ++n) { re[(size_t) n] = window[(size_t) n] * frameL[(size_t) n]; im[(size_t) n] = window[(size_t) n] * frameR[(size_t) n]; }
    else
        for (int n = 0; n < size; ++n)
        {
            const float w = window[(size_t) n] * reduction[n];
            re[(size_t) n] = w * frameL[(size_t) n]; im[(size_t) n] = w * frameR[(size_t) n];
        }
    fft->forward (re.data(), im.data());
}

/** What this way adds, in dB over the masking threshold in the band where it is most
    exposed. A band that merely loses some level has nothing added to it: only the part of
    the change that is not the band itself, lowered, counts. */
float Dips::audible (int which) noexcept
{
    transform (frameCut.data() + (size_t) which * (size_t) size, eRe, eIm);
    float worst = 0.0f;
    for (int b = 0; b < bands; ++b)
    {
        float taken[2] {}, along[2] {};
        for (int k = edge[(size_t) b]; k < edge[(size_t) b + 1]; ++k)
        {
            const size_t p = (size_t) k, q = (size_t) (size - k);
            const float xl[2] { xRe[p] + xRe[q], xIm[p] - xIm[q] }, xr[2] { xIm[p] + xIm[q], xRe[q] - xRe[p] };
            const float el[2] { eRe[p] + eRe[q], eIm[p] - eIm[q] }, er[2] { eIm[p] + eIm[q], eRe[q] - eRe[p] };
            taken[0] += el[0] * el[0] + el[1] * el[1];  along[0] += xl[0] * el[0] + xl[1] * el[1];
            taken[1] += er[0] * er[0] + er[1] * er[1];  along[1] += xr[0] * er[0] + xr[1] * er[1];
        }
        for (int c = 0; c < 2; ++c)
        {
            const float own = power[(size_t) c][(size_t) b];
            const float added = 0.25f * (own > 0.0f ? taken[c] - along[c] * along[c] / (4.0f * own) : taken[c]);
            worst = std::max (worst, added / threshold[(size_t) c][(size_t) b]);
        }
    }
    return 10.0f * std::log10 (worst + 1.0e-9f);
}

/** One frame is at most kWays transforms and a decision, spread over a hop. */
void Dips::runUnit (int which) noexcept
{
    if (which == 0)
    {
        transform (nullptr, xRe, xIm);
        for (auto& p : power) std::fill (p.begin(), p.end(), 0.0f);
        for (auto& p : shape) std::fill (p.begin(), p.end(), 0.0f);
        for (int b = 0; b < bands; ++b)
            for (int k = edge[(size_t) b]; k < edge[(size_t) b + 1]; ++k)
            {
                const size_t p = (size_t) k, q = (size_t) (size - k);
                const float lr = xRe[p] + xRe[q], li = xIm[p] - xIm[q], rr = xIm[p] + xIm[q], ri = xRe[q] - xRe[p];
                const float each[2] { 0.25f * (lr * lr + li * li), 0.25f * (rr * rr + ri * ri) };
                for (size_t c = 0; c < 2; ++c)
                {
                    power[c][(size_t) b] += each[c];
                    shape[c][(size_t) b] += 10.0f * std::log10 (each[c] + 1.0e-20f);
                }
            }
        for (int c = 0; c < 2; ++c)
        {
            // A pure tone hides much less than a noise of the same level: kTonal dB less.
            // Bands too narrow to tell are taken for tones.
            auto& t = trail[(size_t) c];
            for (int b = 0; b < bands; ++b)
            {
                const int count = edge[(size_t) b + 1] - edge[(size_t) b];
                const float own = power[(size_t) c][(size_t) b];
                float tonal = 1.0f;
                if (count >= 6 && own > 0.0f)
                    tonal = std::clamp ((10.0f * std::log10 (own / (float) count) - shape[(size_t) c][(size_t) b] / (float) count - 3.0f) / 9.0f, 0.0f, 1.0f);
                const float hides = own * std::pow (10.0f, -0.1f * kTonal * tonal);
                t[(size_t) b] = std::max (hides, trailing ? t[(size_t) b] * trailDecay : 0.0f);
            }
            for (int m = 0; m < bands; ++m)
            {
                float sum = quiet[(size_t) m];
                const float* row = spread.data() + (size_t) (m * bands);
                for (int b = 0; b < bands; ++b) sum += row[b] * t[(size_t) b];
                threshold[(size_t) c][(size_t) m] = sum;
            }
        }
        trailing = true;
        return;
    }

    const int i = which - 1;
    if (found >= 0.0f) return;   // an earlier way will do
    const float now = i < kWays - 1 ? audible (i) : -1000.0f;   // the slow reduction alone is the last resort
    if (now <= margin)
        found = i == 0 ? 0.0f : i == kWays - 1 ? kLast : (float) (i - 1) + std::clamp ((before - margin) / std::max (before - now, 1.0e-3f), 0.0f, 1.0f);
    before = now;
}

float Dips::process (float need, const float* left, const float* right) noexcept
{
    if (++pos >= ringSize) pos = 0;
    float* slot = cuts.data() + (size_t) (pos * kWays);

    if (need > 0.0f || restAge < 2 * (attack + shortest))
    {
        if (need >= 0.98f * steady) waiting = wait;
        if (need >= steady) steady = need;
        else if (waiting > 0) --waiting;
        else steady = std::max (need, steady * steadyDecay);
        if (steady < 1.0e-5f) steady = 0.0f;

        if (++needPos >= attack * shortest) needPos = 0;   // turns with both rings
        const int a = needPos % attack, b = needPos % shortest;
        needs.write (a, need);
        const float now = *needs.at (a, attack - 1), under = slowly.process (steady);   // the same instant
        slow.write (b, under);
        const float below = *slow.at (b, shortest - 1);
        for (size_t i = 0; i < 3; ++i)
        {
            slot[i] = alone[i].process (need);
            const float rest = std::max (0.0f, 1.0f - (1.0f - now) / (1.0f - kPart[i] * under));
            slot[3 + i] = 1.0f - (1.0f - kPart[i] * below) * (1.0f - over[i].process (rest));
        }
        slot[kWays - 1] = below;
        restAge = steady > 0.0f || below > 0.0f ? 0 : restAge + 1;
        dipAge = slot[2] > 0.0f ? 0 : std::min (dipAge, 1 << 28) + 1;
    }
    else
    {
        std::fill (slot, slot + kWays, 0.0f);
        restAge = std::min (restAge, 1 << 28) + 1;
        dipAge = std::min (dipAge, 1 << 28) + 1;
    }

    // --- one frame every hop, studied over the next one
    ++hopPos;
    while (unit <= kWays && hopPos * (kWays + 1) >= (unit + 1) * hop) runUnit (unit++);
    if (hopPos >= hop)
    {
        hopPos = 0;
        for (size_t k = raw.size() - 1; k > 0; --k) raw[k] = raw[k - 1];
        raw[0] = std::max (0.0f, found);
        // The sample being lowered is now two hops before the centre of the frame just
        // studied. From here to the next frame the gain passes to the way that suits it,
        // and its neighbours; back to shorter dips, it goes slowly.
        from = to;
        to = std::max ({ raw[0], raw[1], raw[2], from - kFall });
        begin();
        if (unit == 0)
        {
            std::copy (left - size + 1, left + 1, frameL.data());
            std::copy (right - size + 1, right + 1, frameR.data());
        }
    }

    // --- the gain of the sample `apply` before the newest reduction
    int at = pos - apply;
    if (at < 0) at += ringSize;
    const float* cut = cuts.data() + (size_t) (at * kWays);
    if (cut[kWays - 1] <= 0.0f && cut[2] <= 0.0f) return 0.0f;
    const float w = from + (to - from) * (float) hopPos / (float) hop;
    const int j = std::min ((int) w, kWays - 2);
    const float a = w - (float) j;
    shown = w;
    return cut[j] + a * (cut[j + 1] - cut[j]);
}

/** Takes the frame that ends at the newest sample, if there is a peak in it. */
void Dips::begin() noexcept
{
    before = 0.0f;
    if (dipAge >= size)
    {
        found = 0.0f;
        unit = kWays + 2;
        trailing = false;
        return;
    }
    for (int n = 0; n < size; ++n)
    {
        int p = pos - size + 1 + n;
        if (p < 0) p += ringSize;
        const float* s = cuts.data() + (size_t) (p * kWays);
        for (int i = 0; i < kWays; ++i) frameCut[(size_t) (i * size + n)] = s[i];
    }
    found = -1.0f;
    unit = 0;
}
}
