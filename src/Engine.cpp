#include "Engine.h"
#include <cmath>
#include <cstring>

namespace limiter
{
namespace
{
constexpr double kPi = 3.14159265358979323846;
double erb (double hz)        { return 21.4 * std::log10 (1.0 + 0.00437 * hz); }
double erbToHz (double value) { return (std::pow (10.0, value / 21.4) - 1.0) / 0.00437; }

void raise (std::atomic<float>& meter, float v) noexcept
{
    if (v > meter.load (std::memory_order_relaxed)) meter.store (v, std::memory_order_relaxed);
}

// Lowest sample level, relative to the ceiling, that could hide a true peak above it.
constexpr float kQuietRatio = 0.3f;
}

void Engine::prepare (double sampleRate, int maxBlock)
{
    rate = sampleRate;
    int factor = 1;
    while (sampleRate > 50000.0 * factor) factor *= 2;
    block = 1024 * factor;
    half = 2048 * factor;
    fftSize = 8192 * factor;
    bankDelay = 2 * block + half;
    look = (int) std::lround (0.014 * sampleRate);
    stageHold = std::max (8, (int) std::lround (0.003 * sampleRate));

    fft = std::make_unique<Fft> (fftSize);
    specRe.assign ((size_t) fftSize, 0.0f);
    specIm = workRe = workIm = specRe;

    truePeak.prepare (sampleRate);
    designBands();

    for (int b = 0; b < kBands; ++b)
    {
        const double hz = centres[(size_t) b];
        const int hold = (int) std::lround (std::clamp (2.5 / hz, 0.0025, 0.014) * sampleRate);
        smoother[(size_t) b].prepare (hold, look - (hold - 1));
        release[(size_t) b].prepare (sampleRate, std::clamp (12.0 / hz, 0.06, 0.18));
    }
    wideSmoother.prepare (stageHold, 0);
    wideRelease.prepare (sampleRate, 0.09);

    const int stageDelay = TruePeak::kHalf + wideSmoother.delay();
    totalLatency = bankDelay + look + stageDelay;

    ringSize = std::max (fftSize, totalLatency) + TruePeak::kTaps + 8;
    stageSize = stageDelay + TruePeak::kTaps + 8;
    for (int c = 0; c < 2; ++c)
    {
        dry[(size_t) c].prepare (ringSize);
        wet[(size_t) c].prepare (ringSize);
        stage[(size_t) c].prepare (stageSize);
        outOriginal[c].assign ((size_t) std::max (1, maxBlock), 0.0f);
        outDriven[c] = outOriginal[c];
    }
    bandBlock.assign ((size_t) (block * 2 * kBands), 0.0f);
    nextBlock = bandBlock;
    bandRing.assign ((size_t) (look * 2 * kBands), 0.0f);
    reset();
}

void Engine::reset() noexcept
{
    for (int c = 0; c < 2; ++c) { dry[(size_t) c].clear(); wet[(size_t) c].clear(); stage[(size_t) c].clear(); }
    std::fill (bandBlock.begin(), bandBlock.end(), 0.0f);
    std::fill (nextBlock.begin(), nextBlock.end(), 0.0f);
    std::fill (bandRing.begin(), bandRing.end(), 0.0f);
    for (auto& r : release) r.reset();
    for (auto& s : smoother) s.reset();
    wideRelease.reset();
    wideSmoother.reset();
    unitsDone = kBands + 1;   // nothing to transform before the first full block
    pos = blockPos = bandRingPos = stagePos = 0;
    stagePrev = bankPrev = {};
    loudAge = stageLoudAge = 1 << 30;
    gain = gainTarget;
}

/** Bands two ERB wide, crossfaded, adding up to one. The responses are real and
    even: linear phase, and a stereo pair fits in one complex transform. */
void Engine::designBands()
{
    const double first = erb (50.0), last = erb (std::min (17000.0, rate * 0.4));
    const double step = (last - first) / (kBands - 1);
    for (int b = 0; b < kBands; ++b) centres[(size_t) b] = erbToHz (first + step * b);

    response.assign ((size_t) kBands, std::vector<float> ((size_t) fftSize, 0.0f));
    std::vector<float> im ((size_t) fftSize);
    for (int b = 0; b < kBands; ++b)
    {
        auto& h = response[(size_t) b];
        for (int k = 0; k < fftSize; ++k)
        {
            const double hz = std::min (k, fftSize - k) * rate / fftSize;
            const double x = std::clamp ((erb (hz) - first) / step, 0.0, (double) (kBands - 1)) - b;
            h[(size_t) k] = std::abs (x) >= 1.0 ? 0.0f : (float) (0.5 + 0.5 * std::cos (kPi * x));
        }
        std::fill (im.begin(), im.end(), 0.0f);
        fft->inverse (h.data(), im.data());
        for (int n = 0; n < fftSize; ++n)
        {
            const int d = std::min (n, fftSize - n);
            const double w = d >= half ? 0.0 : 0.5 + 0.5 * std::cos (kPi * d / half);
            h[(size_t) n] = (float) (h[(size_t) n] * w / fftSize);
        }
        std::fill (im.begin(), im.end(), 0.0f);
        fft->forward (h.data(), im.data());
        for (auto& v : h) v /= (float) fftSize;   // scaling of the inverse done per block
    }
}

/** The filter bank for one block is kBands + 1 transforms. They are spread over
    the following block, so that small host buffers see an even load. */
void Engine::runUnit (int unit) noexcept
{
    if (unit == 0)
    {
        fft->forward (specRe.data(), specIm.data());
        return;
    }
    const int b = unit - 1;
    const int firstValid = fftSize - half - block;
    const float* h = response[(size_t) b].data();
    for (int k = 0; k < fftSize; ++k)
    {
        workRe[(size_t) k] = specRe[(size_t) k] * h[k];
        workIm[(size_t) k] = specIm[(size_t) k] * h[k];
    }
    fft->inverse (workRe.data(), workIm.data());
    for (int n = 0; n < block; ++n)
    {
        nextBlock[(size_t) ((n * 2)     * kBands + b)] = workRe[(size_t) (firstValid + n)];
        nextBlock[(size_t) ((n * 2 + 1) * kBands + b)] = workIm[(size_t) (firstValid + n)];
    }
}

void Engine::startBlock() noexcept
{
    std::swap (bandBlock, nextBlock);
    const float* l = wet[0].at (pos, fftSize - 1);
    const float* r = wet[1].at (pos, fftSize - 1);
    std::copy (l, l + fftSize, specRe.data());
    std::copy (r, r + fftSize, specIm.data());
    unitsDone = 0;
}

/** Adds to the current reductions what brings this channel's peak down. The
    selectivity setting decides how much of the excess the bands take; the
    wideband stage does the rest. */
void Engine::share (const float* x, const float* bands, float peak, float target) noexcept
{
    const float sample = std::abs (x[0]);
    if (sample < 1.0e-6f) return;
    const float sign = x[0] < 0.0f ? -1.0f : 1.0f;
    const float ratio = std::min (peak / sample, 2.0f);
    const float amount = selectivity.load (std::memory_order_relaxed);
    const float aim = (target + (1.0f - amount) * (peak - target)) / ratio;

    float part[kBands], y = 0.0f;
    for (int b = 0; b < kBands; ++b)
    {
        part[b] = sign * bands[b];
        y += (1.0f - release[(size_t) b].now) * part[b];
    }
    float need = y - aim;
    if (need > -0.02f * aim)   // as high as the crest that set the reduction, or nearly
        for (auto& r : release) r.keep();
    const float enough = need * 1.0e-3f;

    // Least-squares share: the smallest set of reductions that removes `need`.
    // Bands that reach their limit pass the rest on.
    for (int pass = 0; pass < 3 && need > enough; ++pass)
    {
        float want[kBands], soft[kBands], power = 0.0f, given = 0.0f;
        for (int b = 0; b < kBands; ++b)
        {
            want[b] = part[b] > 0.0f && release[(size_t) b].now < kMaxSelective ? part[b] : 0.0f;
            power += want[b] * part[b];
        }
        if (power < 1.0e-12f) break;
        // Spread a little on the neighbours, to keep the curve soft.
        for (int b = 0; b < kBands; ++b)
        {
            soft[b] = 0.6f * want[b] + 0.2f * (want[std::max (0, b - 1)] + want[std::min (kBands - 1, b + 1)]);
            given += soft[b] * part[b];
        }
        const bool useSoft = given > 0.4f * power;
        const float scale = need / (useSoft ? given : power);
        for (int b = 0; b < kBands; ++b)
        {
            auto& now = release[(size_t) b].now;
            const float d = std::min (kMaxSelective - now, scale * (useSoft ? soft[b] : want[b]));
            if (d <= 0.0f) continue;
            now += d;
            need -= d * part[b];
        }
    }
}

Engine::Output Engine::process (float* left, float* right, int numSamples) noexcept
{
    float* io[2] = { left, right };
    const float ceil = ceiling.load (std::memory_order_relaxed);
    const float target = ceil * 0.995f;
    const float quiet = ceil * kQuietRatio;
    const float goal = gainTarget.load (std::memory_order_relaxed);
    const float gainStep = (goal - gain) / (float) std::max (1, numSamples);
    const int stageDelay = TruePeak::kHalf + wideSmoother.delay();

    for (int i = 0; i < numSamples; ++i)
    {
        gain = i == numSamples - 1 ? goal : gain + gainStep;
        if (++pos >= ringSize) pos = 0;
        for (int c = 0; c < 2; ++c)
        {
            float v = io[c][i];
            if (! (std::abs (v) < 1.0e6f)) v = 0.0f;   // NaN, infinity
            dry[(size_t) c].write (pos, v);
            wet[(size_t) c].write (pos, v * gain);
        }

        // --- bands: which ones make this peak?
        const float* bands = bandBlock.data() + (size_t) (blockPos * 2 * kBands);
        for (auto& r : release) r.decay();

        for (int c = 0; c < 2; ++c)   // TruePeak::kHalf samples ahead of the instant being judged
            if (std::abs (*wet[(size_t) c].at (pos, bankDelay - TruePeak::kHalf)) > quiet) loudAge = 0;
        if (++loudAge <= TruePeak::kTaps + 2)
        {
            for (int c = 0; c < 2; ++c)
            {
                const float* x = wet[(size_t) c].at (pos, bankDelay);
                const float next = truePeak.between (wet[(size_t) c].at (pos, bankDelay + TruePeak::kHalf - 1));
                const float peak = std::max (next, bankPrev[(size_t) c]);
                bankPrev[(size_t) c] = next;
                if (peak > ceil) share (x, bands + c * kBands, peak, target);
            }
        }
        else bankPrev = {};

        bool busy = false;
        for (int b = 0; b < kBands; ++b)
        {
            const float d = smoother[(size_t) b].process (release[(size_t) b].now);
            reduction[(size_t) b] = d;
            if (d > 0.0f) { busy = true; raise (bandMeter[(size_t) b], d); }
        }

        float* slot = bandRing.data() + (size_t) (bandRingPos * 2 * kBands);
        const float ages[2] = { *wet[0].at (pos, bankDelay + look), *wet[1].at (pos, bankDelay + look) };
        if (++stagePos >= stageSize) stagePos = 0;
        for (int c = 0; c < 2; ++c)
        {
            float v = ages[c];
            if (busy)
            {
                const float* delayed = slot + c * kBands;
                float removed = 0.0f;
                for (int b = 0; b < kBands; ++b) removed += reduction[(size_t) b] * delayed[b];
                v -= removed;
            }
            stage[(size_t) c].write (stagePos, v);
            if (std::abs (v) > quiet) stageLoudAge = 0;
        }
        std::memcpy (slot, bands, sizeof (float) * 2 * kBands);
        if (++bandRingPos >= look) bandRingPos = 0;

        // --- wideband true-peak stage
        wideRelease.decay();
        if (++stageLoudAge <= TruePeak::kTaps + 2)
        {
            float peak = 0.0f;
            for (int c = 0; c < 2; ++c)
            {
                const float next = truePeak.between (stage[(size_t) c].at (stagePos, TruePeak::kTaps - 1));
                peak = std::max ({ peak, next, stagePrev[(size_t) c] });
                stagePrev[(size_t) c] = next;
            }
            if (peak > ceil)
            {
                const float need = 1.0f - target / peak;
                if (need > wideRelease.now - 0.02f) wideRelease.keep();
                wideRelease.now = std::max (wideRelease.now, need);
            }
        }
        else stagePrev = {};
        const float wide = wideSmoother.process (wideRelease.now);
        if (wide > 0.0f) raise (wideMeter, wide);

        for (int c = 0; c < 2; ++c)
        {
            float v = *stage[(size_t) c].at (stagePos, stageDelay);
            if (wide > 0.0f) v *= 1.0f - wide;
            io[c][i] = std::clamp (v, -ceil, ceil);
            outOriginal[c][(size_t) i] = *dry[(size_t) c].at (pos, totalLatency);
            outDriven[c][(size_t) i]   = *wet[(size_t) c].at (pos, totalLatency);
        }

        ++blockPos;
        while (unitsDone <= kBands && blockPos * (kBands + 1) >= (unitsDone + 1) * block) runUnit (unitsDone++);
        if (blockPos >= block)
        {
            blockPos = 0;
            startBlock();
        }
    }
    return { { outOriginal[0].data(), outOriginal[1].data() }, { outDriven[0].data(), outDriven[1].data() } };
}
}
