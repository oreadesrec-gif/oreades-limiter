#include "Masking.h"
#include <algorithm>
#include <cmath>

namespace limiter
{
namespace
{
constexpr double kPi = 3.14159265358979323846;
constexpr float kTonal = 3.0f;                         // dB a tone hides less than a noise
double erbToHz (double e) { return (std::pow (10.0, e / 21.4) - 1.0) / 0.00437; }
}

double Masking::erb (double hz) { return 21.4 * std::log10 (1.0 + 0.00437 * hz); }

void Masking::prepare (double sampleRate, int frameSize, int hop)
{
    size = frameSize;
    fft = std::make_unique<Fft> (size);
    window.resize ((size_t) size);
    double sum = 0.0;
    for (int n = 0; n < size; ++n) sum += window[(size_t) n] = (float) (0.5 - 0.5 * std::cos (2.0 * kPi * n / size));
    eRe.assign ((size_t) size, 0.0f);
    eIm = eRe;

    edge.clear();
    const double last = std::min (20000.0, 0.45 * sampleRate);
    for (double e = erb (40.0); ; e += 1.0)
    {
        const int bin = (int) std::ceil (std::min (erbToHz (e), last) * size / sampleRate);
        if (edge.empty() || bin > edge.back()) edge.push_back (bin);
        if (erbToHz (e) >= last) break;
    }
    count = (int) edge.size() - 1;
    std::vector<double> bark ((size_t) count);
    quiet.resize ((size_t) count);
    places.resize ((size_t) count);
    for (int b = 0; b < count; ++b)
    {
        const double hz = 0.5 * (edge[(size_t) b] + edge[(size_t) b + 1]) * sampleRate / size, k = hz / 1000.0;
        places[(size_t) b] = erb (hz);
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
    spread.resize ((size_t) (count * count));
    close.resize (spread.size());
    high = count;
    for (int m = 0; m < count; ++m)
        for (int b = 0; b < count; ++b)
        {
            const double heard = hearing ((size_t) b) - hearing ((size_t) m);
            const double d = bark[(size_t) m] - bark[(size_t) b], offset = bark[(size_t) m] <= 12.0 ? 3.0 : 0.25 * bark[(size_t) m];
            spread[(size_t) (m * count + b)] = (float) std::pow (10.0, ((d < 0.0 ? 27.0 : -12.0) * d - offset + heard) / 10.0);
            const double up = std::clamp ((0.5 * (edge[(size_t) m] + edge[(size_t) m + 1]) * sampleRate / size - 8000.0) / 4000.0, 0.0, 1.0);
            if (up > 0.0) high = std::min (high, m);
            close[(size_t) (m * count + b)] = (float) std::pow (10.0, ((d < 0.0 ? 27.0 : -12.0 - 15.0 * up) * d - offset + (1.0 - up) * heard) / 10.0);
        }
    for (auto* way : { &spread, &close }) for (float& v : *way) if (v < 1.0e-25f) v = 0.0f;   // nothing to hear, and slow to reckon with
    for (size_t d = 2; d < leak.size(); ++d)
    {
        const double x = (double) d - 0.5;   // the note is up to half a bin away from its strongest bin
        leak[d] = (float) std::pow (1.0 / (kPi * x * (x * x - 1.0)), 2.0);
    }
    for (auto& t : trail) t.assign ((size_t) count, 0.0f);
    shape.assign ((size_t) count, 0.0f);
    hiding = shape;
    trailDecay = (float) std::exp (-hop / sampleRate / 0.02);
    trailing = false;
}

void Masking::prepare (Frame& f) const
{
    f.re.assign ((size_t) size, 0.0f);
    f.im = f.re;
    for (int c = 0; c < 2; ++c) f.power[(size_t) c].assign ((size_t) count, 0.0f);
    f.threshold = f.shade = f.power;
    f.known = false;
}

void Masking::transform (const float* left, const float* right, std::vector<float>& re, std::vector<float>& im) noexcept
{
    for (int n = 0; n < size; ++n) { re[(size_t) n] = window[(size_t) n] * left[n]; im[(size_t) n] = window[(size_t) n] * right[n]; }
    fft->forward (re.data(), im.data());
}

void Masking::listen (const float* left, const float* right, Frame& f) noexcept
{
    transform (left, right, f.re, f.im);
    for (size_t c = 0; c < 2; ++c)
    {
        auto& power = f.power[c];
        std::fill (power.begin(), power.end(), 0.0f);
        std::fill (shape.begin(), shape.end(), 0.0f);
        const auto bin = [&] (int k)
        {
            const size_t p = (size_t) k, q = (size_t) ((size - k) & (size - 1));
            const float re = c == 0 ? f.re[p] + f.re[q] : f.im[p] + f.im[q], im = c == 0 ? f.im[p] - f.im[q] : f.re[q] - f.re[p];
            return 0.25f * (re * re + im * im);
        };
        // A low note alone leaves some of itself in the bins of its harmonics, where there
        // may be nothing: that must not pass for something that hides them.
        std::array<float, kLowBins> low {};
        for (int k = 0; k < kLowBins; ++k) low[(size_t) k] = bin (k);
        for (int b = 0; b < count; ++b)
        {
            float there = 0.0f;
            for (int k = edge[(size_t) b]; k < edge[(size_t) b + 1]; ++k)
            {
                const float each = bin (k);
                power[(size_t) b] += each;
                shape[(size_t) b] += 10.0f * std::log10 (each + 1.0e-20f);
                float leaked = 0.0f;
                if (k < kLowBins) for (int j = 0; j < kLowBins; ++j) leaked += low[(size_t) j] * leak[(size_t) std::abs (j - k)];
                there += std::max (0.0f, each - leaked);
            }
            hiding[(size_t) b] = there;
        }

        // Bands too narrow to tell a tone from a noise are taken for tones.
        auto& t = trail[c];
        for (int b = 0; b < count; ++b)
        {
            const int bins = width (b);
            const float own = power[(size_t) b];   // these bands have no leak to speak of
            float tonal = 1.0f;
            if (bins >= 6 && own > 0.0f)
                tonal = std::clamp ((10.0f * std::log10 (own / (float) bins) - shape[(size_t) b] / (float) bins - 3.0f) / 9.0f, 0.0f, 1.0f);
            const float hides = hiding[(size_t) b] * std::pow (10.0f, -0.1f * kTonal * tonal);
            t[(size_t) b] = std::max (hides, trailing ? t[(size_t) b] * trailDecay : 0.0f);
        }
        for (int m = 0; m < count; ++m)
        {
            const auto from = [&] (const std::vector<float>& way)
            {
                const float* row = way.data() + (size_t) (m * count);
                float sum = 0.0f;
                for (int b = 0; b < count; ++b) sum += row[b] * t[(size_t) b];
                return sum;
            };
            const float sum = from (spread);
            f.threshold[c][(size_t) m] = sum + quiet[(size_t) m];
            f.shade[c][(size_t) m] = m < high ? sum : from (close);
        }
    }
    trailing = true;
    f.known = true;
}

float Masking::audible (const float* left, const float* right, const Frame& f) noexcept
{
    transform (left, right, eRe, eIm);
    float worst = 0.0f;
    for (int b = 0; b < count; ++b)
    {
        float taken[2] {}, along[2] {};
        for (int k = edge[(size_t) b]; k < edge[(size_t) b + 1]; ++k)
        {
            const size_t p = (size_t) k, q = (size_t) (size - k);
            const float xl[2] { f.re[p] + f.re[q], f.im[p] - f.im[q] }, xr[2] { f.im[p] + f.im[q], f.re[q] - f.re[p] };
            const float el[2] { eRe[p] + eRe[q], eIm[p] - eIm[q] }, er[2] { eIm[p] + eIm[q], eRe[q] - eRe[p] };
            taken[0] += el[0] * el[0] + el[1] * el[1];  along[0] += xl[0] * el[0] + xl[1] * el[1];
            taken[1] += er[0] * er[0] + er[1] * er[1];  along[1] += xr[0] * er[0] + xr[1] * er[1];
        }
        for (size_t c = 0; c < 2; ++c)
        {
            const float own = f.power[c][(size_t) b];
            const float added = 0.25f * (own > 0.0f ? taken[c] - along[c] * along[c] / (4.0f * own) : taken[c]);
            worst = std::max (worst, added / f.threshold[c][(size_t) b]);
        }
    }
    return 10.0f * std::log10 (worst + 1.0e-9f);
}
}
