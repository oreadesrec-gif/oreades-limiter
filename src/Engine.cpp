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
    look = std::max ((int) std::lround (0.014 * sampleRate), Pulses::roomNeeded (sampleRate) + TruePeak::kHalf - bankDelay);
    stageHold = std::max (8, (int) std::lround (0.003 * sampleRate));

    fft = std::make_unique<Fft> (fftSize);
    specRe.assign ((size_t) fftSize, 0.0f);
    specIm = workRe = workIm = specRe;

    truePeak.prepare (sampleRate);
    clipper.prepare (sampleRate);
    designBands();

    for (int j = 0; j < kParts; ++j)
    {
        const double hz = centres[(size_t) (j % kBands)];
        const int hold = (int) std::lround (std::clamp (2.5 / hz, 0.0025, 0.014) * sampleRate);
        smoother[(size_t) j].prepare (hold, look - (hold - 1));
        release[(size_t) j].prepare (sampleRate, std::clamp (12.0 / hz, 0.06, 0.18), std::clamp (3.0 / hz, 0.001, 0.03));
    }
    restSpan = 2 * look + 8;   // longer than any smoother keeps a value
    wideSmoother.prepare (stageHold, 0);
    wideRelease.prepare (sampleRate, 0.09, 0.003);
    soonSpan = (int) std::lround (0.035 * sampleRate);   // from one crest to the next of a 15 Hz note
    laterSpan = std::min ((int) std::lround (0.080 * sampleRate), bankDelay - TruePeak::kHalf - 1);

    const int stageDelay = TruePeak::kHalf + wideSmoother.delay();
    totalLatency = clipper.delay() + bankDelay + look + stageDelay;

    ringSize = std::max (fftSize, totalLatency) + TruePeak::kTaps + 8;
    stageSize = stageDelay + TruePeak::kTaps + 8;
    for (int c = 0; c < 2; ++c)
    {
        dry[(size_t) c].prepare (ringSize);
        pre[(size_t) c].prepare (ringSize);
        wet[(size_t) c].prepare (ringSize);
        peaks[(size_t) c].prepare (ringSize);
        stage[(size_t) c].prepare (stageSize);
        outOriginal[c].assign ((size_t) std::max (1, maxBlock), 0.0f);
        outDriven[c] = outOriginal[c];
    }
    overs.prepare (ringSize);
    theirs.prepare (ringSize);
    peakTrail.assign ((size_t) stageSize, 0.0f);
    sharedTrail = levelTrail = bandTrail = peakTrail;
    clips.prepare (ringSize);
    outWhole = outPart = outClipped = outOriginal[0];
    pulses.setTimes (attack, release_);
    pulses.prepare (sampleRate, bankDelay + look - TruePeak::kHalf);
    bandBlock.assign ((size_t) (block * 2 * kBands), 0.0f);
    nextBlock = bandBlock;
    bandRing.assign ((size_t) (look * 2 * kBands), 0.0f);
    reset();
}

void Engine::reset() noexcept
{
    for (int c = 0; c < 2; ++c) { dry[(size_t) c].clear(); pre[(size_t) c].clear(); wet[(size_t) c].clear(); stage[(size_t) c].clear(); peaks[(size_t) c].clear(); }
    clipper.reset();
    overs.clear();
    theirs.clear();
    pulses.reset();
    for (auto* t : { &peakTrail, &sharedTrail, &levelTrail, &bandTrail }) std::fill (t->begin(), t->end(), 0.0f);
    clips.clear();
    bandSoon = bandLater = wideSoon = wideLater = wideDoubt = 0;
    std::fill (bandBlock.begin(), bandBlock.end(), 0.0f);
    std::fill (nextBlock.begin(), nextBlock.end(), 0.0f);
    std::fill (bandRing.begin(), bandRing.end(), 0.0f);
    for (auto& r : release) r.reset();
    for (auto& s : smoother) s.reset();
    wideRelease.reset();
    wideSmoother.reset();
    unitsDone = kBands + 1;   // nothing to transform before the first full block
    pos = blockPos = bandRingPos = stagePos = 0;
    blockBands = nextBands = wantedBands = 0;
    emptySlots = look;
    restAge = restSpan;
    stagePrev = {};
    loudAge = stageLoudAge = overAge = 1 << 30;
    plainAge = 0;
    gain = gainTarget;
    clip = clipTarget;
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
    if ((wantedBands >> b & 1u) == 0) return;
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

/** Which bands will be needed when the block that starts now is read?
    All of them if a peak above the ceiling is in it, close to it, or not shared
    out yet: every peak that can reach this block has come in already. Otherwise
    only the bands still being lowered, and none when the limiter is at rest. */
void Engine::startBlock() noexcept
{
    std::swap (bandBlock, nextBlock);
    std::swap (blockBands, nextBands);

    uint32_t wanted = 0;
    if (overAge <= half + 3 * block) wanted = kAllBands;
    else
        for (int b = 0; b < kBands; ++b)
            if (release[(size_t) b].now > 0.0f || release[(size_t) (kBands + b)].now > 0.0f) wanted |= 1u << b;

    // A band left out must not keep the values of an earlier block.
    if (const uint32_t stale = nextBands & ~wanted)
        for (int b = 0; b < kBands; ++b)
            if (stale >> b & 1u)
                for (int n = 0; n < 2 * block; ++n) nextBlock[(size_t) (n * kBands + b)] = 0.0f;

    nextBands = wantedBands = wanted;
    unitsDone = kBands + 1;
    if (wanted == 0) return;
    const float* l = wet[0].at (pos, fftSize - 1);
    const float* r = wet[1].at (pos, fftSize - 1);
    std::copy (l, l + fftSize, specRe.data());
    std::copy (r, r + fftSize, specIm.data());
    unitsDone = 0;
}

/** Adds to the current reductions what brings this channel's peak down. The
    selectivity setting decides how much of the excess the bands take; the
    wideband stage does the rest.

    Every band is two parts, its middle and its sides: this channel is their sum,
    the other one their difference. In stereo the two parts of a band move
    together, so the image stays where it is. In mid/side each part takes its own
    share: a peak made by the middle leaves the sides alone. */
void Engine::share (int channel, float value, const float* bands, float peak, float target) noexcept
{
    const float sample = std::abs (value);
    if (sample < 1.0e-6f) return;
    const float sign = value < 0.0f ? -1.0f : 1.0f;
    const float ratio = std::min (peak / sample, 2.0f);
    const float amount = selectivity.load (std::memory_order_relaxed);
    const float aim = (target + (1.0f - amount) * (peak - target)) / ratio;
    const bool separate = midSide.load (std::memory_order_relaxed);
    const int count = separate ? kParts : kBands;
    const float bias = separate ? std::clamp (midSideBias.load (std::memory_order_relaxed), -1.0f, 1.0f) : 0.0f;
    const float willing[2] = { 1.0f - std::max (0.0f, -bias), 1.0f - std::max (0.0f, bias) };   // middle, sides

    const float* own = bands + channel * kBands;
    const float* other = bands + (1 - channel) * kBands;
    float part[kParts], room[kParts], y = 0.0f;
    for (int b = 0; b < kBands; ++b)
    {
        const float mid = 0.5f * sign * (own[b] + other[b]), side = 0.5f * sign * (own[b] - other[b]);
        const float midNow = release[(size_t) b].now, sideNow = release[(size_t) (kBands + b)].now;
        y += (1.0f - midNow) * mid + (1.0f - sideNow) * side;
        if (separate)
        {
            part[b] = mid;           room[b] = kMaxSelective - midNow;
            part[kBands + b] = side; room[kBands + b] = kMaxSelective - sideNow;
        }
        else
        {
            part[b] = sign * own[b];
            room[b] = kMaxSelective - std::max (midNow, sideNow);
        }
    }
    float need = y - aim;
    if (need > -0.02f * aim)   // as high as the crest that set the reduction, or nearly
        for (auto& r : release) r.keep();
    const float enough = need * 1.0e-3f;

    // Least-squares share: the smallest set of reductions that removes `need`.
    // Parts that reach their limit pass the rest on.
    for (int pass = 0; pass < 3 && need > enough; ++pass)
    {
        float want[kParts], soft[kParts], power = 0.0f, given = 0.0f;
        for (int j = 0; j < count; ++j)
        {
            want[j] = part[j] > 0.0f && room[j] > 0.0f ? part[j] * willing[j < kBands ? 0 : 1] : 0.0f;
            power += want[j] * part[j];
        }
        if (power < 1.0e-12f) break;
        // Spread a little on the neighbours, to keep the curve soft.
        for (int j = 0; j < count; ++j)
        {
            const int first = j < kBands ? 0 : kBands, last = first + kBands - 1;
            soft[j] = 0.6f * want[j] + 0.2f * (want[std::max (first, j - 1)] + want[std::min (last, j + 1)]);
            given += soft[j] * part[j];
        }
        const bool useSoft = given > 0.4f * power;
        const float scale = need / (useSoft ? given : power);
        for (int j = 0; j < count; ++j)
        {
            const float d = std::min (room[j], scale * (useSoft ? soft[j] : want[j]));
            if (d <= 0.0f) continue;
            room[j] -= d;
            need -= d * part[j];
            release[(size_t) j].now += d;
            if (! separate) release[(size_t) (kBands + j)].now += d;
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
    const float clipGoal = clipTarget.load (std::memory_order_relaxed);
    const float clipStep = (clipGoal - clip) / (float) std::max (1, numSamples);
    const float softness = std::clamp (clipSoftness.load (std::memory_order_relaxed), 0.0f, 1.0f);
    clipper.setTimes (clipShort.load (std::memory_order_relaxed), clipLong.load (std::memory_order_relaxed));
    const int stageDelay = TruePeak::kHalf + wideSmoother.delay(), clipLead = totalLatency - (clipper.delay() - Clipper::kReach);
    const bool banded = style.load (std::memory_order_relaxed) == selective;
    pulses.setClip (clipGoal);
    pulses.setMargin (-3.0f - 12.0f * std::clamp (smoothness.load (std::memory_order_relaxed), 0.0f, 1.0f));
    pulses.setTimes (attack.load (std::memory_order_relaxed), release_.load (std::memory_order_relaxed));

    for (int i = 0; i < numSamples; ++i)
    {
        gain = i == numSamples - 1 ? goal : gain + gainStep;
        clip = i == numSamples - 1 ? clipGoal : clip + clipStep;
        if (++pos >= ringSize) pos = 0;
        float driven[2];
        for (int c = 0; c < 2; ++c)
        {
            float v = io[c][i];
            if (! (std::abs (v) < 1.0e6f)) v = 0.0f;   // NaN, infinity
            dry[(size_t) c].write (pos, v);
            driven[c] = v * gain;
            pre[(size_t) c].write (pos, driven[c]);
        }
        clipper.process (driven[0], driven[1], banded ? clip : 1.0f, target, softness);   // out: clipper.delay() late
        for (int c = 0; c < 2; ++c) wet[(size_t) c].write (pos, driven[c]);
        clips.write (pos, clipper.reductionNow());

        // --- true peak after each sample, read as it comes in: TruePeak::kHalf
        // samples late, and long before the bands of that instant are needed
        for (int c = 0; c < 2; ++c)
            if (std::abs (driven[c]) > quiet) loudAge = 0;
        loudAge = std::min (loudAge, 1 << 29) + 1;
        overAge = std::min (overAge, 1 << 29) + 1;
        bool over = false;
        for (int c = 0; c < 2; ++c)
        {
            float next = -1.0f;
            if (loudAge <= TruePeak::kTaps + 2)
            {
                next = truePeak.between (wet[(size_t) c].at (pos, TruePeak::kTaps - 1));
                over |= next > ceil;
            }
            peaks[(size_t) c].write (pos, next);
        }
        if (over && banded) overAge = 0;   // the bank wakes up for the bands only
        theirs.write (pos, banded ? 1.0f : 0.0f);
        overs.write (pos, over ? 1.0f : 0.0f);

        // How many peaks above the ceiling are still to come, for the instant the
        // bands are judging and for the one the wideband stage is judging.
        {
            const int bandAt = bankDelay - TruePeak::kHalf, wideAt = bankDelay + look;
            const auto flag = [this] (int age) { return (int) *overs.at (pos, age); };
            bandSoon  += flag (bandAt - soonSpan)  - flag (bandAt);
            bandLater += flag (bandAt - laterSpan) - flag (bandAt);
            wideSoon  += flag (wideAt - soonSpan)  - flag (wideAt);
            wideLater += flag (wideAt - laterSpan) - flag (wideAt);
        }
        const int returning = returnStyle.load (std::memory_order_relaxed);

        // --- transparent: the need of the sample whose surroundings are just known
        float need = 0.0f;
        if (*theirs.at (pos, TruePeak::kHalf) == 0.0f)
        {
            const float* a = peaks[0].at (pos, 1);
            const float* b = peaks[1].at (pos, 1);
            const float peak = std::max ({ a[0], a[1], b[0], b[1] });
            if (peak > ceil) need = 1.0f - target / peak;
        }
        const auto taken = pulses.process (*wet[0].at (pos, TruePeak::kHalf), *wet[1].at (pos, TruePeak::kHalf), need, target);
        const bool pulsed = taken.left != 0.0f || taken.right != 0.0f;

        // --- bands: which ones make this peak?
        const float* bands = bandBlock.data() + (size_t) (blockPos * 2 * kBands);
        const bool awake = restAge < restSpan;   // else every reduction is zero and stays there
        if (awake) for (auto& r : release) r.decay (bandSoon > 0, bandLater > 0, returning);
        for (int c = 0; c < 2; ++c)
        {
            const float* read = peaks[(size_t) c].at (pos, bankDelay - TruePeak::kHalf + 1);   // before and after the sample
            if (read[1] < 0.0f) continue;
            const float peak = std::max (read[0], read[1]);
            if (peak > ceil && blockBands == kAllBands && *theirs.at (pos, bankDelay) > 0.0f)
            {
                share (c, *wet[(size_t) c].at (pos, bankDelay), bands, peak, target);
                restAge = 0;
            }
        }

        bool busy = false;
        float most = 0.0f;
        if (awake || restAge == 0)
        {
            bool lowered = false;
            for (int j = 0; j < kParts; ++j)
            {
                const auto& r = release[(size_t) j];
                lowered |= r.now > 0.0f;
                const float d = smoother[(size_t) j].process (r.now);
                reduction[(size_t) j] = d;
                if (d > 0.0f) { busy = true; most = std::max (most, d); raise (bandMeter[(size_t) j], d); }
            }
            restAge = lowered || busy ? 0 : restAge + 1;
        }

        float* slot = bandRing.data() + (size_t) (bandRingPos * 2 * kBands);
        const float ages[2] = { *wet[0].at (pos, bankDelay + look), *wet[1].at (pos, bankDelay + look) };
        if (++stagePos >= stageSize) stagePos = 0;
        float removedMid = 0.0f, removedSide = 0.0f;
        if (busy)
            for (int b = 0; b < kBands; ++b)
            {
                const float l = slot[b], r = slot[kBands + b];
                removedMid  += reduction[(size_t) b] * (0.5f * (l + r));
                removedSide += reduction[(size_t) (kBands + b)] * (0.5f * (l - r));
            }
        for (int c = 0; c < 2; ++c)
        {
            float v = busy ? ages[c] - (c == 0 ? removedMid + removedSide : removedMid - removedSide) : ages[c];
            if (pulsed) v -= c == 0 ? taken.left : taken.right;
            stage[(size_t) c].write (stagePos, v);
            if (std::abs (v) > quiet) stageLoudAge = 0;
        }
        peakTrail[(size_t) stagePos] = taken.peak;
        sharedTrail[(size_t) stagePos] = taken.clipped;
        levelTrail[(size_t) stagePos] = taken.level;
        bandTrail[(size_t) stagePos] = most;
        plainAge = busy || pulsed ? 0 : std::min (plainAge, 1 << 29) + 1;
        if (blockBands != 0 || emptySlots < look)   // else the ring holds nothing, and nothing comes in
        {
            std::memcpy (slot, bands, sizeof (float) * 2 * kBands);
            emptySlots = blockBands != 0 ? 0 : emptySlots + 1;
        }
        if (++bandRingPos >= look) bandRingPos = 0;

        // --- wideband true-peak stage
        // The count is of peaks on the way in. Where the bands are at work the
        // signal of this stage is no longer that one: a peak here that was not
        // one there means the count cannot be trusted for a while.
        if (wideDoubt > 0) --wideDoubt;
        const bool alone = *theirs.at (pos, bankDelay + look) == 0.0f;   // after the pulses: what little is left goes with its peak
        wideRelease.decay (! alone && (wideSoon > 0 || wideDoubt > 0), ! alone && (wideLater > 0 || wideDoubt > 0), alone ? (int) ReleaseState::fitted : returning);
        // Where the bands took nothing, this stage sees the signal the peaks were
        // read from on the way in: the same readings serve again.
        stageLoudAge = std::min (stageLoudAge, 1 << 29) + 1;
        const bool plain = plainAge >= TruePeak::kTaps;
        if (plain ? *peaks[0].at (pos, bankDelay + look) >= 0.0f : stageLoudAge <= TruePeak::kTaps + 2)
        {
            float peak = 0.0f;
            for (int c = 0; c < 2; ++c)
            {
                const float next = plain ? *peaks[(size_t) c].at (pos, bankDelay + look)
                                         : truePeak.between (stage[(size_t) c].at (stagePos, TruePeak::kTaps - 1));
                peak = std::max ({ peak, next, stagePrev[(size_t) c] });
                stagePrev[(size_t) c] = next;
            }
            if (peak > ceil)
            {
                if (*overs.at (pos, bankDelay + look) == 0.0f && *overs.at (pos, bankDelay + look + 1) == 0.0f)
                    wideDoubt = (int) (0.1 * rate);
                const float excess = 1.0f - target / peak;
                if (! alone && excess > wideRelease.now - 0.02f) wideRelease.keep();
                wideRelease.now = std::max (wideRelease.now, excess);
            }
        }
        else stagePrev = {};
        const float wide = wideSmoother.process (wideRelease.now);
        {
            int from = stagePos - stageDelay;
            if (from < 0) from += stageSize;
            const float all = 1.0f - (1.0f - wide) * (1.0f - levelTrail[(size_t) from]);
            if (all > 0.0f) raise (wideMeter, all);
            const float peak = peakTrail[(size_t) from], shared = sharedTrail[(size_t) from];
            if (peak > 0.0f) raise (peakMeter, peak);
            outWhole[(size_t) i] = all;
            outPart[(size_t) i] = 1.0f - (1.0f - bandTrail[(size_t) from]) * (1.0f - peak) / (1.0f - shared);
            outClipped[(size_t) i] = 1.0f - (1.0f - shared) * (1.0f - *clips.at (pos, clipLead));
        }

        for (int c = 0; c < 2; ++c)
        {
            float v = *stage[(size_t) c].at (stagePos, stageDelay);
            if (wide > 0.0f) v *= 1.0f - wide;
            io[c][i] = std::clamp (v, -ceil, ceil);
            outOriginal[c][(size_t) i] = *dry[(size_t) c].at (pos, totalLatency);
            outDriven[c][(size_t) i]   = *pre[(size_t) c].at (pos, totalLatency);
        }

        ++blockPos;
        while (unitsDone <= kBands && blockPos * (kBands + 1) >= (unitsDone + 1) * block) runUnit (unitsDone++);
        if (blockPos >= block)
        {
            blockPos = 0;
            startBlock();
        }
    }
    return { { outOriginal[0].data(), outOriginal[1].data() }, { outDriven[0].data(), outDriven[1].data() }, outWhole.data(), outPart.data(), outClipped.data() };
}
}
