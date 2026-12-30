#include "Offline.h"
#include "../Engine.h"
#include "../Fft.h"
#include <bit>
#include <chrono>
#include <cstdio>
#include <memory>
#include <set>
#include <thread>

namespace limiter::offline
{
namespace
{
constexpr double kPi = 3.14159265358979323846;
constexpr float kTouched = 0.0115f;   // a reduction of a tenth of a decibel: under it, it is the tail of an event and not an event

double dB (double v) { return 20.0 * std::log10 (std::max (v, 1.0e-10)); }
double fromDb (double v) { return std::pow (10.0, v / 20.0); }
float reductionDb (float r) { return (float) -dB (1.0 - (double) r); }
std::string signedNum (double v, int decimals = 1) { return (v > 0.0 && num (v, decimals) != num (0.0, decimals) ? "+" : "") + num (v, decimals); }

/** Highest true peak of a stream, read with the limiter's own reader. */
struct PeakMeter
{
    TruePeak reader;
    std::vector<float> line[2];
    float peak = 0.0f;
    void prepare (double rate) { reader.prepare (rate); for (auto& l : line) l.assign ((size_t) (kBlock + TruePeak::kTaps), 0.0f); }
    void feed (const float* left, const float* right, int n)
    {
        const float* in[2] = { left, right };
        for (int c = 0; c < 2; ++c)
        {
            auto* t = line[c].data();
            std::copy (in[c], in[c] + n, t + TruePeak::kTaps - 1);
            for (int i = 0; i < n; ++i) peak = std::max (peak, reader.between (t + i));
            std::copy (t + n, t + n + TruePeak::kTaps - 1, t);
        }
    }
};

/** The K-weighted power of every tenth of a second. */
struct BlockMeter
{
    KWeighting weighting;
    KWeighting::Channel state[2];
    int hop = 4800, filled = 0;
    double sum = 0.0;
    std::vector<double> blocks;
    void prepare (double rate) { weighting.prepare (rate); hop = std::max (1, (int) std::lround (rate * 0.1)); }
    void feed (const float* left, const float* right, int n)
    {
        for (int i = 0; i < n; ++i)
        {
            const double x = weighting.run (state[0], left[i]), y = weighting.run (state[1], right[i]);
            sum += x * x + y * y;
            if (++filled == hop) { blocks.push_back (sum / hop); sum = 0.0; filled = 0; for (auto& c : state) KWeighting::settle (c); }
        }
    }
};

/** Short-term values (three seconds, one every tenth of a second) from the power of each tenth. */
std::vector<double> shortTerm (const std::vector<double>& blocks)
{
    std::vector<double> out;
    double sum = 0.0;
    for (size_t k = 0; k < blocks.size(); ++k)
    {
        sum += blocks[k];
        if (k >= 30) sum -= blocks[k - 30];
        if (k >= 29) out.push_back (sum / 30.0);
    }
    return out;
}

/** The gentlest ride that brings the range to `target`.

    The gain of each instant depends on the loudness around it (three seconds):
    passages at the loud end of the range keep their level, those at the quiet
    end are raised by what the range has to lose, and in between in proportion
    (or the other way round, lowering the loud, according to `fromQuiet`).
    Quieter than the quiet end, the gain stays the same: silence is not dug out.
    The curve is then smoothed over `seconds`, so that it is a hand on a fader
    and not a compressor. Its strength is found by trying: the range that
    results is worked out from the loudness of the file, not guessed. */
Ride solve (const std::vector<double>& blocks, int hop, double target, double fromQuiet, double seconds)
{
    Ride ride;
    ride.hop = hop;
    const auto in = LoudnessRange::of (shortTerm (blocks));
    ride.before = ride.expected = in.range;
    if (in.range <= target || blocks.size() < 60) return ride;

    const int n = (int) blocks.size();
    std::vector<double> around ((size_t) n);   // loudness around each block, LUFS
    {
        std::vector<double> total ((size_t) n + 1, 0.0);
        for (int k = 0; k < n; ++k) total[(size_t) k + 1] = total[(size_t) k] + blocks[(size_t) k];
        for (int k = 0; k < n; ++k)
        {
            const int from = std::max (0, k - 15), to = std::min (n, k + 15);
            around[(size_t) k] = LoudnessRange::toLufs ((total[(size_t) to] - total[(size_t) from]) / (to - from));
        }
    }
    const int half = std::max (1, (int) std::lround (seconds * 5.0));   // blocks each side
    std::vector<double> weight ((size_t) (2 * half + 1));
    for (int i = -half; i <= half; ++i) weight[(size_t) (i + half)] = 0.5 + 0.5 * std::cos (kPi * i / (half + 1.0));

    const double span = in.high - in.low;
    std::vector<double> raw ((size_t) n), smooth ((size_t) n), moved ((size_t) n);
    const auto rangeWith = [&] (double strength)
    {
        for (int k = 0; k < n; ++k)
            raw[(size_t) k] = strength * (fromQuiet * std::clamp (in.high - around[(size_t) k], 0.0, span)
                                          - (1.0 - fromQuiet) * std::clamp (around[(size_t) k] - in.low, 0.0, span));
        for (int k = 0; k < n; ++k)
        {
            double sum = 0.0, weights = 0.0;
            for (int i = std::max (-half, -k); i <= std::min (half, n - 1 - k); ++i) { sum += weight[(size_t) (i + half)] * raw[(size_t) (k + i)]; weights += weight[(size_t) (i + half)]; }
            smooth[(size_t) k] = sum / weights;
            moved[(size_t) k] = blocks[(size_t) k] * std::pow (10.0, smooth[(size_t) k] / 10.0);
        }
        return LoudnessRange::of (shortTerm (moved)).range;
    };

    double low = 0.0, high = 1.0;
    if (rangeWith (1.0) > target) { ride.reached = false; low = 1.0; }
    else
        for (int i = 0; i < 24; ++i)
        {
            const double middle = 0.5 * (low + high);
            (rangeWith (middle) > target ? low : high) = middle;
        }
    ride.expected = rangeWith (ride.reached ? high : 1.0);
    ride.gain.resize ((size_t) n);
    for (int k = 0; k < n; ++k)
    {
        ride.gain[(size_t) k] = (float) std::pow (10.0, smooth[(size_t) k] / 20.0);
        ride.up = std::max (ride.up, smooth[(size_t) k]);
        ride.down = std::min (ride.down, smooth[(size_t) k]);
        if (k > 0) ride.fastest = std::max (ride.fastest, std::abs (smooth[(size_t) k] - smooth[(size_t) k - 1]) * 10.0);
    }
    return ride;
}

/** Raises the quiet passages, and nothing else.

    What each instant asks for is a part (`liftStrength`) of the distance between
    its loudness and `liftBelow`, up to `lift`. The gain then takes the least
    that is asked for within half a move on either side, and is smoothed over
    the same length: so it never goes over what any instant asks for. It is back
    down before a loud passage starts, which leaves that passage untouched, and
    a soft note in a loud passage raises nothing. The loudness is that of three
    seconds: an accent in a quiet passage weighs little there and is raised with
    the rest, a loud chord weighs all it should.

    Under `liftFloor` there is only the room, or the end of a reverberation: the
    gain goes straight from what it was before to what it will be after. */
Ride raise (const std::vector<double>& blocks, int hop, const Settings& set)
{
    Ride ride;
    ride.hop = hop;
    const int n = (int) blocks.size();
    if (set.lift <= 0.0 || n < 2) return ride;

    std::vector<double> asked ((size_t) n);
    int lastHeard = -1;
    for (int k = 0; k < n; ++k)
    {
        double power = 0.0; int count = 0;
        for (int i = std::max (0, k - 15); i <= std::min (n - 1, k + 15); ++i) { power += blocks[(size_t) i]; ++count; }
        const double loudness = LoudnessRange::toLufs (power / count);
        if (loudness < set.liftFloor) continue;
        asked[(size_t) k] = std::clamp ((set.liftBelow - loudness) * set.liftStrength * 0.01, 0.0, set.lift);
        const double from = lastHeard < 0 ? asked[(size_t) k] : asked[(size_t) lastHeard];
        for (int i = lastHeard + 1; i < k; ++i)
            asked[(size_t) i] = from + (asked[(size_t) k] - from) * (double) (i - lastHeard) / (k - lastHeard);
        lastHeard = k;
    }
    if (lastHeard < 0) return ride;
    for (int i = lastHeard + 1; i < n; ++i) asked[(size_t) i] = asked[(size_t) lastHeard];

    const int half = std::max (1, (int) std::lround (set.liftTime * 5.0));
    std::vector<double> least ((size_t) n), weight ((size_t) (2 * half + 1));
    for (int i = -half; i <= half; ++i) weight[(size_t) (i + half)] = 0.5 + 0.5 * std::cos (kPi * i / (half + 1.0));
    for (int k = 0; k < n; ++k)
        least[(size_t) k] = *std::min_element (asked.begin() + std::max (0, k - half), asked.begin() + std::min (n, k + half + 1));
    ride.gain.resize ((size_t) n);
    double before = 0.0;
    for (int k = 0; k < n; ++k)
    {
        double sum = 0.0, weights = 0.0;
        for (int i = std::max (-half, -k); i <= std::min (half, n - 1 - k); ++i) { sum += weight[(size_t) (i + half)] * least[(size_t) (k + i)]; weights += weight[(size_t) (i + half)]; }
        const double g = sum / weights;
        ride.gain[(size_t) k] = g > 0.0 ? (float) std::pow (10.0, g / 20.0) : 1.0f;
        ride.lift = std::max (ride.lift, g);
        if (g > 0.1) ride.lifted += 0.1;
        if (k > 0) ride.fastest = std::max (ride.fastest, std::abs (g - before) * 10.0);
        before = g;
    }
    if (ride.lift <= 0.0) ride.gain.clear();
    return ride;
}

/** Both rides, the one that raises the quiet passages first. `aim`: the loudness range to reach. */
Ride compose (const std::vector<double>& blocks, int hop, const Settings& set, double aim)
{
    auto ride = raise (blocks, hop, set);
    if (set.range <= 0.0) return ride;
    auto moved = blocks;
    if (! ride.gain.empty()) for (size_t k = 0; k < moved.size(); ++k) moved[k] *= (double) ride.gain[k] * ride.gain[k];
    auto second = solve (moved, hop, aim, set.rangeFromQuiet, set.rangeTime);
    if (second.gain.empty()) { ride.before = second.before; ride.expected = second.expected; return ride; }
    second.lift = ride.lift; second.lifted = ride.lifted;
    if (! ride.gain.empty()) for (size_t k = 0; k < second.gain.size(); ++k) second.gain[k] *= ride.gain[k];
    return second;
}

void setTape (Tape& tape, const Settings& set) { tape.set ((Tape::Machine) set.grain, (float) fromDb (set.grainLevel), set.flutter); }

std::string render (const fs::path& input, const fs::path& masterPath, const fs::path& deltaPath, const Settings& set, const Analysis& file,
                    const PhaseShape& shape, Result& res, const Ride* ride, Progress* progress)
{
    WavIn in;
    if (const auto error = in.open (input); ! error.empty()) return error;
    if (in.rate != file.rate || in.frames != file.frames) return "the file has changed since it was read: open it again";

    Engine engine;
    engine.setGain ((float) fromDb (set.gain));
    engine.setCeiling ((float) fromDb (set.ceiling));
    engine.setStyle (set.style);
    engine.setSmoothness ((float) (set.smoothness * 0.01));
    engine.setTimes ((float) (set.attack * 0.001), (float) (set.release * 0.001));
    engine.setSelectivity ((float) (set.selectivity * 0.01));
    engine.setClip ((float) fromDb (-set.clip));
    engine.setClipSoftness ((float) (set.softness * 0.01));
    engine.setClipTimes ((float) (set.shortCrest * 0.001), (float) (set.longCrest * 0.001));
    engine.setMidSide (set.midSide);
    engine.setMidSideBias ((float) (set.protect * 0.01));
    engine.setReturn (set.returnStyle);
    engine.prepare (in.rate, kBlock);
    Tape tape;
    const bool taped = set.grain != Tape::off;
    if (taped) { tape.prepare (in.rate); setTape (tape, set); }
    PhaseFilter phase;
    const bool filtered = ! shape.flat();
    if (filtered)
    {
        phase.prepare (in.rate);
        auto response = PhaseFilter::design (shape, in.rate);
        phase.set (response);
        phase.reset();
    }

    const bool wantDelta = ! deltaPath.empty();
    WavOut master, delta;
    if (! master.open (masterPath, in.rate, in.channels, set.bits)) return "cannot write " + shown (masterPath);
    struct Unfinished   // a file that stops half way is not left there
    {
        WavOut &master, &delta;
        const fs::path &masterPath, &deltaPath;
        bool complete = false;
        ~Unfinished()
        {
            if (complete) return;
            std::error_code ignored;
            master.file.close(); fs::remove (masterPath, ignored);
            if (delta.file.is_open()) { delta.file.close(); fs::remove (deltaPath, ignored); }
        }
    } unfinished { master, delta, masterPath, deltaPath };
    if (wantDelta && ! delta.open (deltaPath, in.rate, in.channels, 32)) return "cannot write " + shown (deltaPath);

    Loudness loudDriven, loudOut;
    PeakMeter peakOut;
    BlockMeter blocks;
    blocks.prepare (in.rate);
    loudDriven.prepare (in.rate); loudOut.prepare (in.rate);
    peakOut.prepare (in.rate);

    // The master is drawn like the file; what each stage took is kept every 5 ms,
    // at the place in the file where it was taken.
    const int latency = engine.latency() + (taped ? tape.latency() : 0) + (filtered ? phase.latency() : 0), step = std::max (32, (int) std::lround (in.rate * 0.005));
    const size_t steps = (size_t) (in.frames / (uint64_t) step) + 1, points = (size_t) (in.frames / (uint64_t) file.bucket) + 1;
    res = Result();
    res.bucket = file.bucket;
    res.step = step;
    res.low.assign (points, 0.0f); res.high.assign (points, 0.0f); res.power.assign (points, 0.0f);
    const float share = 0.5f / (float) file.bucket;
    res.clipCurve.assign (steps, 0.0f); res.bandCurve.assign (steps, 0.0f); res.wideCurve.assign (steps, 0.0f);
    std::vector<float> drivenPeak (steps, 0.0f);
    std::vector<unsigned char> bandAt (steps, 0), bandSide (steps, 0);
    const auto leads = engine.meterLeads();
    const auto place = [&] (uint64_t fed, int length, int lead) -> long long { return ((long long) fed - length / 2 - (latency - lead)) / step; };   // the middle of what was just read

    std::vector<float> left (kBlock), right (kBlock), drivenL (kBlock), drivenR (kBlock), removedL (kBlock), removedR (kBlock);
    Dither dither (set.bits);
    const bool copied = copies (file, set, ride != nullptr && ! ride->gain.empty());
    std::vector<unsigned char> untouched (kBlock);
    uint64_t toSkip = (uint64_t) latency, toWrite = in.frames, written = 0, fed = 0, changed = 0;
    double removedPower = 0.0, masterPower = 0.0;
    float bands = 0.0f, sides = 0.0f, wide = 0.0f, clip = 0.0f;
    int bandMost = 0;
    const auto begin = std::chrono::steady_clock::now();

    while (toWrite > 0)
    {
        if (progress != nullptr)
        {
            if (progress->cancel) return "cancelled";
            progress->done = in.frames ? progress->from + (1.0f - progress->from) * (float) ((double) written / (double) in.frames) : 1.0f;
        }
        int n = in.done < in.frames ? in.next (left.data(), right.data()) : 0;
        if (n == 0) { n = kBlock; std::fill (left.begin(), left.end(), 0.0f); std::fill (right.begin(), right.end(), 0.0f); }   // lets the end come out
        else if (ride != nullptr && ! ride->gain.empty())   // the loudness range first, then the limiter
            for (int i = 0; i < n; ++i)
            {
                const float g = ride->at (in.done - (uint64_t) n + (uint64_t) i);
                left[(size_t) i] *= g; right[(size_t) i] *= g;
            }

        if (taped) tape.process (left.data(), right.data(), n);
        if (filtered) phase.process (left.data(), right.data(), n);

        // in small pieces, to know where each reduction falls
        for (int at = 0; at < n; at += step)
        {
            const int len = std::min (step, n - at);
            const auto out = engine.process (left.data() + at, right.data() + at, len);
            std::copy (out.driven[0], out.driven[0] + len, drivenL.begin() + at);
            std::copy (out.driven[1], out.driven[1] + len, drivenR.begin() + at);
            fed += (uint64_t) len;

            float bandNow = 0.0f; int where = 0; bool onSide = false;
            for (int b = 0; b < Engine::kBands; ++b)
            {
                const float m = engine.takeBandReduction (b), s = engine.takeSideReduction (b);
                if (std::max (m, s) > bandNow) { bandNow = std::max (m, s); where = b; onSide = s > m; }
                if (std::max (m, s) > std::max (bands, sides)) { bandMost = b; res.sideMost = s > m; }
                bands = std::max (bands, m); sides = std::max (sides, s);
            }
            const float wideNow = engine.takeWideReduction(), clipNow = engine.takeClipReduction();
            wide = std::max (wide, wideNow); clip = std::max (clip, clipNow);
            const auto put = [&] (std::vector<float>& curve, float value, int lead)
            {
                const long long k = place (fed, len, lead);
                if (value <= 0.0f || k < 0 || k >= (long long) curve.size()) return false;
                const float d = reductionDb (value);
                if (d <= curve[(size_t) k]) return false;
                curve[(size_t) k] = d;
                return true;
            };
            put (res.clipCurve, clipNow, leads.clip);
            put (res.wideCurve, wideNow, leads.wide);
            if (put (res.bandCurve, bandNow, leads.bands))
            {
                const auto k = (size_t) place (fed, len, leads.bands);
                bandAt[k] = (unsigned char) where; bandSide[k] = onSide ? 1 : 0;
            }
        }

        const int skip = (int) std::min<uint64_t> (toSkip, (uint64_t) n);
        toSkip -= (uint64_t) skip;
        const int count = (int) std::min<uint64_t> (toWrite, (uint64_t) (n - skip));
        if (count == 0) continue;
        float *l = left.data() + skip, *r = right.data() + skip;
        const float *gl = drivenL.data() + skip, *gr = drivenR.data() + skip;
        for (int i = 0; i < count; ++i)
        {
            const uint64_t frame = written + (uint64_t) i;
            const float dl = gl[i] - l[i], dr = gr[i] - r[i];
            const bool same = l[i] == gl[i] && r[i] == gr[i];
            if (! same) ++changed;
            untouched[(size_t) i] = copied && same;
            removedPower += (double) dl * dl + (double) dr * dr;
            masterPower += (double) l[i] * l[i] + (double) r[i] * r[i];
            const auto p = (size_t) (frame / (uint64_t) file.bucket);
            res.low[p] = std::min ({ res.low[p], l[i], r[i] });
            res.high[p] = std::max ({ res.high[p], l[i], r[i] });
            res.power[p] += share * (l[i] * l[i] + r[i] * r[i]);
            auto& top = drivenPeak[(size_t) (frame / (uint64_t) step)];
            top = std::max ({ top, std::abs (gl[i]), std::abs (gr[i]) });
        }
        if (set.bits != 32)   // from here on, what is measured is what is delivered
        {
            dither.process (l, r, count, in.channels == 1, untouched.data());
            for (int i = 0; i < count && ! res.dithered; ++i) res.dithered = ! untouched[(size_t) i];
        }
        for (int i = 0; i < count; ++i) { removedL[(size_t) i] = gl[i] - l[i]; removedR[(size_t) i] = gr[i] - r[i]; }
        master.write (l, r, count);
        if (! master.file || (wantDelta && ! delta.file)) return "cannot write the master: is the disk full?";
        if (wantDelta) delta.write (removedL.data(), removedR.data(), count);
        loudDriven.process (gl, gr, count);
        loudOut.process (l, r, count);
        blocks.feed (l, r, count);
        peakOut.feed (l, r, count);
        toWrite -= (uint64_t) count;
        written += (uint64_t) count;
    }
    const bool saved = master.close(), deltaSaved = ! wantDelta || delta.close();
    if (! saved || ! deltaSaved) return "cannot write the master: is the disk full?";
    unfinished.complete = true;
    if (progress != nullptr) progress->done = 1.0f;

    res.speed = file.seconds() / std::max (1.0e-6, std::chrono::duration<double> (std::chrono::steady_clock::now() - begin).count());
    res.peakOut = dB (peakOut.peak);
    if (taped) res.onTape = dB (tape.takePeak());
    res.blocks = std::move (blocks.blocks);
    res.lufsDriven = loudDriven.integrated; res.lufsOut = loudOut.integrated; res.rangeOut = loudOut.range;
    res.changed = in.frames ? (double) changed / (double) in.frames : 0.0;
    res.removedDb = masterPower > 0.0 && removedPower > 0.0 ? 10.0 * std::log10 (removedPower / masterPower) : -200.0;
    res.bands = reductionDb (bands); res.sides = reductionDb (sides); res.wide = reductionDb (wide); res.clip = reductionDb (clip);
    res.bandHz = engine.bandCentre (bandMost);

    // The list: stretches where a stage took at least a tenth of a decibel,
    // those less than 30 ms apart taken as one.
    const float least = reductionDb (kTouched);
    const int gap = std::max (1, (int) std::lround (0.03 * in.rate / step));
    const float ceilingLinear = (float) fromDb (set.ceiling);
    for (size_t k = 0; k < steps;)
    {
        const auto touched = [&] (size_t i) { return res.clipCurve[i] > least || res.bandCurve[i] > least || res.wideCurve[i] > least; };
        if (! touched (k)) { ++k; continue; }
        size_t end = k;
        for (size_t i = k; i < steps && i - end <= (size_t) gap; ++i) if (touched (i)) end = i;
        Event e;
        e.start = (double) k * step / in.rate;
        e.length = (double) (end - k + 1) * step / in.rate;
        float top = 0.0f;
        for (size_t i = k; i <= end; ++i)
        {
            e.clip = std::max (e.clip, res.clipCurve[i]);
            e.wide = std::max (e.wide, res.wideCurve[i]);
            if (res.bandCurve[i] > e.bands) { e.bands = res.bandCurve[i]; e.bandHz = engine.bandCentre (bandAt[i]); e.side = bandSide[i] != 0; }
        }
        for (size_t i = k > 0 ? k - 1 : k; i <= std::min (end + 1, steps - 1); ++i) top = std::max (top, drivenPeak[i]);   // a very short reduction may be counted one step away from its peak
        e.over = (float) dB (top / ceilingLinear);
        res.active += e.length;
        res.events.push_back (e);
        k = end + 1;
    }
    return {};
}
}

//==============================================================================
std::string shown (const fs::path& p) { const auto s = p.u8string(); return { s.begin(), s.end() }; }

std::string num (double v, int decimals)
{
    char text[64];
    std::snprintf (text, sizeof text, "%.*f", decimals, std::abs (v) < 0.5 * std::pow (10.0, -decimals) ? 0.0 : v);
    return text;
}

std::string length (double seconds)
{
    const int whole = (int) seconds;
    if (whole < 60) return num (seconds) + " s";
    char text[64];
    std::snprintf (text, sizeof text, "%d min %02d s", whole / 60, whole % 60);
    return text;
}

std::string timecode (double seconds)
{
    const int minutes = (int) (seconds / 60.0);
    char text[64];
    std::snprintf (text, sizeof text, "%d:%06.3f", minutes, seconds - 60.0 * minutes);
    return text;
}

bool copies (const Analysis& a, const Settings& set, bool ridden)
{
    return ! ridden && set.grain == Tape::off && set.phase == PhaseShape::off && std::abs (set.gain) < 1.0e-9 && (set.bits == 32 || (! a.isFloat && a.bits <= set.bits));
}

/** Whether this second is made of notes: most of its power, from 120 Hz to 4 kHz,
    in lines that stand 9 dB or more over what surrounds them. On recordings: a
    third for a room, nine tenths and more for a held note, however soft. */
static bool tonal (WavIn& in, double from)
{
    int size = 1024;
    while (size < in.rate / 6.0) size *= 2;
    const int length = (int) in.rate;
    std::vector<float> x, l (kBlock), r (kBlock);
    in.seek ((uint64_t) (from * in.rate));
    for (int got; (int) x.size() < length && (got = in.next (l.data(), r.data())) > 0;)
        for (int i = 0; i < got; ++i) x.push_back (0.5f * (l[(size_t) i] + r[(size_t) i]));
    if ((int) x.size() < size) return true;
    Fft fft (size);
    std::vector<float> re ((size_t) size), im ((size_t) size);
    std::vector<double> power ((size_t) size / 2, 0.0);
    for (int at = 0; at + size <= (int) std::min (x.size(), (size_t) length); at += size / 2)
    {
        for (int i = 0; i < size; ++i) { re[(size_t) i] = x[(size_t) (at + i)] * (float) (0.5 - 0.5 * std::cos (2.0 * kPi * i / size)); im[(size_t) i] = 0.0f; }
        fft.forward (re.data(), im.data());
        for (size_t k = 0; k < power.size(); ++k) power[k] += (double) re[k] * re[k] + (double) im[k] * im[k];
    }
    double all = 0.0, lines = 0.0;
    std::vector<double> near;
    for (int k = (int) (120.0 * size / in.rate); k < std::min (size / 2, (int) (4000.0 * size / in.rate)); ++k)
    {
        const int a = std::max (1, (int) (k / 1.13)), b = std::min (size / 2, (int) (k * 1.13) + 1);
        near.assign (power.begin() + a, power.begin() + b);
        std::nth_element (near.begin(), near.begin() + (long) near.size() / 2, near.end());
        all += power[(size_t) k];
        if (power[(size_t) k] > 8.0 * near[near.size() / 2]) lines += power[(size_t) k];
    }
    return lines > 0.65 * all;
}

static Room findRoom (const Analysis& a, WavIn& in)
{
    constexpr int window = 10;       // a second
    const int n = (int) a.blocks.size();
    std::vector<double> dB ((size_t) n);
    for (int k = 0; k < n; ++k) dB[(size_t) k] = LoudnessRange::toLufs (a.blocks[(size_t) k]);
    const auto mean = [&] (int from, int to) { double p = 0.0; for (int k = from; k < to; ++k) p += a.blocks[(size_t) k]; return LoudnessRange::toLufs (p / (to - from)); };
    std::vector<std::pair<double, int>> steady;   // within 4 dB all along, neither rising nor falling, and far under the music
    for (int at = 0; at + window <= n; ++at)
    {
        double low = 0.0, high = -200.0, first = 0.0, second = 0.0;
        for (int i = 0; i < window; ++i)
        {
            const double v = dB[(size_t) (at + i)];
            low = std::min (low, v); high = std::max (high, v);
            (i < window / 2 ? first : second) += v / (window / 2);
        }
        if (const double v = mean (at, at + window); high - low < 4.0 && std::abs (first - second) < 1.0 && v > -78.0 && v < a.integrated - 30.0) steady.push_back ({ v, at });
    }
    std::sort (steady.begin(), steady.end());
    std::vector<int> notes;          // places already heard, that were notes
    for (const auto& [loudness, at] : steady)
    {
        if (std::any_of (notes.begin(), notes.end(), [at = at] (int k) { return std::abs (k - at) < window; })) continue;
        if (notes.size() >= 40) break;
        if (tonal (in, at * 0.1)) { notes.push_back (at); continue; }
        Room room;
        int from = at, to = at + window;   // as far as it goes on
        while (from > 0 && std::abs (dB[(size_t) from - 1] - loudness) < 3.0) --from;
        while (to < n && std::abs (dB[(size_t) to] - loudness) < 3.0) ++to;
        room.from = from * 0.1; room.length = (to - from) * 0.1; room.loudness = mean (from, to);
        return room;
    }
    return {};
}

std::string analyse (const fs::path& input, Analysis& a, Progress* progress)
{
    WavIn in;
    if (const auto error = in.open (input); ! error.empty()) return error;
    a = Analysis();
    a.rate = in.rate; a.channels = in.channels; a.bits = in.bits; a.isFloat = in.isFloat; a.frames = in.frames;
    a.bucket = std::max (1, (int) std::lround (in.rate * 0.001));
    a.hop = std::max (1, (int) std::lround (in.rate * 0.1));
    const size_t points = (size_t) (in.frames / (uint64_t) a.bucket) + 1;
    a.low.assign (points, 0.0f); a.high.assign (points, 0.0f); a.power.assign (points, 0.0f);
    const float share = 0.5f / (float) a.bucket;

    BlockMeter blocks;
    blocks.prepare (in.rate);
    Loudness loudness;
    loudness.prepare (in.rate);
    PeakMeter peak;
    peak.prepare (in.rate);

    std::vector<float> left (kBlock), right (kBlock);
    uint64_t frame = 0;
    a.fingerprint = 0xcbf29ce484222325ull;
    while (in.done < in.frames)
    {
        if (progress != nullptr)
        {
            if (progress->cancel) return "cancelled";
            progress->done = (float) ((double) in.done / (double) in.frames);
        }
        const int n = in.next (left.data(), right.data());
        if (n == 0) break;
        loudness.process (left.data(), right.data(), n);
        peak.feed (left.data(), right.data(), n);
        blocks.feed (left.data(), right.data(), n);
        for (int i = 0; i < n; ++i, ++frame)
        {
            const float l = left[(size_t) i], r = right[(size_t) i];
            const auto p = (size_t) (frame / (uint64_t) a.bucket);
            a.low[p] = std::min ({ a.low[p], l, r });
            a.high[p] = std::max ({ a.high[p], l, r });
            a.power[p] += share * (l * l + r * r);
            for (const float v : { l, r }) a.fingerprint = (a.fingerprint ^ std::bit_cast<uint32_t> (v)) * 0x100000001b3ull;
        }
    }
    a.blocks = std::move (blocks.blocks);
    a.truePeak = dB (peak.peak);
    a.integrated = loudness.integrated;
    a.range = loudness.range;
    a.room = findRoom (a, in);
    if (progress != nullptr) progress->done = 1.0f;
    return {};
}

Ride plan (const Analysis& a, const Settings& set) { return compose (a.blocks, a.hop, set, set.range - 0.1); }

std::vector<float> loudnessAround (const Analysis& a, double seconds)
{
    const int n = (int) a.blocks.size(), half = std::max (0, (int) std::lround (seconds * 5.0));
    std::vector<float> out ((size_t) n);
    std::vector<double> total ((size_t) n + 1, 0.0);
    for (int k = 0; k < n; ++k) total[(size_t) k + 1] = total[(size_t) k] + a.blocks[(size_t) k];
    for (int k = 0; k < n; ++k)
    {
        const int from = std::max (0, k - half), to = std::min (n, k + half + 1);
        out[(size_t) k] = (float) LoudnessRange::toLufs (std::max (0.0, total[(size_t) to] - total[(size_t) from]) / (to - from));
    }
    return out;
}

Quiet quietOf (const std::vector<const Analysis*>& files)
{
    std::vector<const std::vector<double>*> blocks;
    for (const auto* f : files) blocks.push_back (&f->blocks);
    const double loudness = integratedOf (blocks);
    if (loudness <= -70.0) return {};
    const double below = std::clamp (std::round (loudness - 3.0), -50.0, -12.0);
    double floor = -100.0;
    for (const auto* f : files)
        if (f->room.found()) floor = std::max (floor, std::ceil (f->room.loudness + 3.0));
    return { below, std::clamp (floor > -100.0 ? floor : below - 27.0, -80.0, below - 6.0) };
}

Estimate estimate (const Analysis& a, double gainDb, double ceilingDb, const Ride* ride)
{
    const bool rode = ride != nullptr && ! ride->gain.empty();
    Estimate e;
    const float level = (float) fromDb (ceilingDb - gainDb);   // on the file as it is
    const double point = a.rate > 0.0 ? a.bucket / a.rate : 0.001;
    float highest = 0.0f;
    int run = 0, since = 1 << 20, longest = 0, total = 0;
    for (size_t i = 0; i < a.high.size(); ++i)
    {
        const float top = std::max (a.high[i], -a.low[i]) * (rode ? ride->at ((uint64_t) i * (uint64_t) a.bucket) : 1.0f);
        highest = std::max (highest, top);
        if (top > level)
        {
            if (since > 30) { ++e.peaks; run = 0; }   // more than 30 ms after the last one: another peak
            since = 0;
            ++total;
            longest = std::max (longest, ++run);
        }
        else { ++since; run = 0; }
    }
    e.seconds = total * point;
    e.longest = longest * point;
    e.highest = dB (highest / level);
    return e;
}

/** Finds the phase filter of a file: read once, with its ride and its grain, for the pieces that
    press most on the ceiling, then once more to check that it helps the whole of it. */
static std::string choosePhase (const fs::path& input, const Settings& set, const Analysis& file, const Ride& ride, PhaseChoice& choice, Progress* progress)
{
    const double level = set.ceiling - set.gain;
    if (set.phase == PhaseShape::off) { choice = {}; return {}; }
    if (choice.strength == set.phase && std::abs (level - choice.level) <= 1.0) return {};
    choice = { {}, 1.0, level, set.phase };
    PhaseFinder finder (file.rate);
    const auto over = (float) fromDb (level);
    // The file, piece after piece, each starting where the last one still counts.
    const auto read = [&] (const std::function<void (const float*, const float*)>& take) -> std::string
    {
        WavIn in;
        if (const auto error = in.open (input); ! error.empty()) return error;
        if (in.rate != file.rate || in.frames != file.frames) return "the file has changed since it was read: open it again";
        const size_t length = (size_t) finder.pieceLength(), step = (size_t) finder.step(), lead = (length - step) / 2;
        std::vector<float> left (lead, 0.0f), right (lead, 0.0f), l (kBlock), r (kBlock);
        Tape tape;
        if (set.grain != Tape::off) { tape.prepare (file.rate); setTape (tape, set); }
        const auto give = [&]
        {
            size_t at = 0;
            for (; at + length <= left.size(); at += step) take (left.data() + at, right.data() + at);
            left.erase (left.begin(), left.begin() + (std::ptrdiff_t) at); right.erase (right.begin(), right.begin() + (std::ptrdiff_t) at);
        };
        while (in.done < in.frames)
        {
            const int n = in.next (l.data(), r.data());
            if (n <= 0) break;
            for (int i = 0; i < n; ++i)
            {
                const float g = ride.gain.empty() ? 1.0f : ride.at (in.done - (uint64_t) n + (uint64_t) i);
                l[(size_t) i] *= g; r[(size_t) i] *= g;
            }
            if (set.grain != Tape::off) tape.process (l.data(), r.data(), n);   // a few milliseconds late: of no matter here
            left.insert (left.end(), l.begin(), l.begin() + n); right.insert (right.end(), r.begin(), r.begin() + n);
            if (left.size() >= 8 * length) give();
            if (progress != nullptr && progress->cancel) return "cancelled";
        }
        left.resize (left.size() + length, 0.0f); right.resize (left.size(), 0.0f);
        give();
        return {};
    };
    if (const auto error = read ([&] (const float* l, const float* r) { finder.add (l, r, over); }); ! error.empty()) return error;
    const auto found = finder.find (set.phase, over, [progress] (float part)
    {
        if (progress == nullptr) return true;
        progress->done = part * progress->from;
        return ! progress->cancel.load();
    });
    if (progress != nullptr && progress->cancel) return "cancelled";
    if (found.shape.flat()) return {};
    double before = 0.0, after = 0.0;
    if (const auto error = read ([&] (const float* l, const float* r) { finder.weigh (l, r, over, found.shape, before, after); }); ! error.empty()) return error;
    if (before > 0.0 && after < 0.95 * before) { choice.shape = found.shape; choice.pressing = after / before; }
    return {};
}

std::string process (const fs::path& input, const fs::path& master, const fs::path& delta, const Settings& set, const Analysis& file, Result& res, Progress* progress, PhaseChoice* kept)
{
    PhaseChoice own;
    auto& phase = kept != nullptr ? *kept : own;
    if (progress != nullptr) progress->from = set.phase != PhaseShape::off && phase.strength != set.phase ? 0.25f : 0.0f;
    const auto keep = [&] { res.shape = phase.shape; res.pressing = phase.pressing; };
    if (set.range <= 0.0)
    {
        const auto ride = plan (file, set);
        if (const auto error = choosePhase (input, set, file, ride, phase, progress); ! error.empty()) return error;
        if (const auto error = render (input, master, delta, set, file, phase.shape, res, &ride, progress); ! error.empty()) return error;
        res.ride = ride;
        keep();
        return {};
    }
    Ride ride;
    double aim = set.range - 0.1;
    for (int attempt = 0; attempt < 3; ++attempt)
    {
        ride = compose (file.blocks, file.hop, set, aim);
        if (attempt == 0) if (const auto error = choosePhase (input, set, file, ride, phase, progress); ! error.empty()) return error;
        if (const auto error = render (input, master, delta, set, file, phase.shape, res, &ride, progress); ! error.empty()) return error;
        res.ride = ride;
        keep();
        if ((ride.up <= 0.0 && ride.down >= 0.0) || ! ride.reached || res.rangeOut <= set.range + 0.005) break;
        aim -= res.rangeOut - set.range + 0.1;
    }
    return {};
}

double integratedOf (const std::vector<const std::vector<double>*>& all)
{
    std::vector<double> windows;   // 400 ms, one every tenth of a second, none across two files
    for (const auto* blocks : all)
        for (size_t k = 3; k < blocks->size(); ++k)
        {
            const double p = ((*blocks)[k] + (*blocks)[k - 1] + (*blocks)[k - 2] + (*blocks)[k - 3]) / 4.0;
            if (LoudnessRange::toLufs (p) >= -70.0) windows.push_back (p);
        }
    const auto mean = [&] (double least)
    {
        double sum = 0.0; size_t n = 0;
        for (double p : windows) if (p >= least) { sum += p; ++n; }
        return n > 0 ? sum / (double) n : 0.0;
    };
    return LoudnessRange::toLufs (mean (mean (0.0) * 0.1));   // the gate: 10 LU under the mean
}

void nameOutputs (std::vector<Track>& tracks, const fs::path& folder, bool wantDelta, bool overwrite)
{
    std::vector<fs::path> starts;
    std::set<std::string> taken;
    for (size_t i = 0; i < tracks.size(); ++i)
    {
        auto start = (folder.empty() ? tracks[i].input.parent_path() : folder) / tracks[i].input.stem();
        auto key = shown (start);
        for (auto& c : key) if (c >= 'A' && c <= 'Z') c = (char) (c + 32);   // the same name on Windows
        if (! taken.insert (key).second) start += " (track " + std::to_string (i + 1) + ")";   // two discs, both with a "01.wav"
        starts.push_back (std::move (start));
    }
    for (int version = 1;; ++version)
    {
        const std::string number = version > 1 ? " " + std::to_string (version) : std::string();
        bool free = true;
        for (size_t i = 0; i < tracks.size(); ++i)
        {
            auto& t = tracks[i];
            t.master = t.delta = t.report = starts[i];
            t.master += ".master" + number + ".wav";
            t.delta += ".delta" + number + ".wav";
            t.report += ".master" + number + ".txt";
            std::error_code ignored;
            for (const auto* out : { &t.master, &t.delta, &t.report }) free &= ! fs::exists (*out, ignored);
        }
        if (free || overwrite) break;
    }
    if (! wantDelta) for (auto& t : tracks) t.delta.clear();
}

std::string processAlbum (std::vector<Track>& tracks, Settings& set, double& albumLoudness, Progress* progress)
{
    if (tracks.empty()) return {};
    for (const auto& t : tracks)   // a master is never written over a file that is being read
        for (const auto& other : tracks)
            for (const auto* out : { &t.master, &t.delta })
            {
                std::error_code ignored;
                if (! out->empty() && (*out == other.input || fs::equivalent (*out, other.input, ignored)))
                    return shown (other.input.filename()) + " is both a file to process and the result of another one: take it out of the list";
            }
    const auto measured = [&] (bool masters)
    {
        std::vector<const std::vector<double>*> all;
        for (const auto& t : tracks) all.push_back (masters ? &t.result.blocks : &t.file->blocks);
        return integratedOf (all);
    };
    constexpr double lowest = -12.0, highest = 18.0;   // gain, dB
    const auto rounded = [&] (double g) { return std::clamp (std::round (g * 10.0) / 10.0, lowest, highest); };
    const bool search = set.loudness < 0.0;
    if (search) set.gain = rounded (set.loudness - measured (false));

    const int workers = std::clamp ((int) std::thread::hardware_concurrency() - 1, 1, (int) std::min<size_t> (tracks.size(), 8));
    double lastGain = 0.0, lastLoudness = 0.0;
    const int passes = search ? 5 : 1;
    for (int pass = 0; pass < passes; ++pass)
    {
        std::vector<Progress> each (tracks.size());
        std::vector<std::string> errors (tracks.size());
        std::atomic<size_t> next { 0 };
        std::atomic<int> running { workers };
        std::vector<std::thread> threads;
        for (int w = 0; w < workers; ++w)
            threads.emplace_back ([&]
            {
                for (size_t i; (i = next++) < tracks.size();)
                    errors[i] = process (tracks[i].input, tracks[i].master, tracks[i].delta, set, *tracks[i].file, tracks[i].result, &each[i], &tracks[i].phase);
                --running;
            });
        while (running > 0)
        {
            std::this_thread::sleep_for (std::chrono::milliseconds (15));
            if (progress == nullptr) continue;
            double done = 0.0, total = 0.0;
            for (size_t i = 0; i < tracks.size(); ++i)
            {
                if (progress->cancel) each[i].cancel = true;
                done += each[i].done * (double) tracks[i].file->frames;
                total += (double) tracks[i].file->frames;
            }
            progress->done = total > 0.0 ? (float) (done / total) : 1.0f;
        }
        for (auto& t : threads) t.join();
        const bool failed = std::any_of (errors.begin(), errors.end(), [] (const auto& e) { return ! e.empty(); });
        for (size_t i = 0; failed && i < tracks.size(); ++i)   // half an album is not an album
            if (errors[i].empty())
                for (const auto* out : { &tracks[i].master, &tracks[i].delta }) { std::error_code ignored; if (! out->empty()) fs::remove (*out, ignored); }
        for (size_t i = 0; i < tracks.size(); ++i)
            if (! errors[i].empty()) return (tracks.size() > 1 ? shown (tracks[i].input.filename()) + ": " : std::string()) + errors[i];

        albumLoudness = measured (true);
        if (! search || std::abs (albumLoudness - set.loudness) <= 0.06 || pass == passes - 1) break;
        // The limiter takes a part of every decibel given: how much is read from the last two tries.
        const double slope = pass == 0 || std::abs (set.gain - lastGain) < 0.05 ? 1.0 : std::clamp ((albumLoudness - lastLoudness) / (set.gain - lastGain), 0.15, 1.2);
        lastGain = set.gain;
        lastLoudness = albumLoudness;
        set.gain = rounded (set.gain + (set.loudness - albumLoudness) / slope);
        if (std::abs (set.gain - lastGain) < 0.05) break;   // as close as a tenth of a decibel gets, or at the end of the range
    }
    return {};
}

Suggestion suggest (const std::vector<const Analysis*>& files)
{
    Suggestion s;
    std::vector<const std::vector<double>*> blocks;
    for (const auto* f : files) blocks.push_back (&f->blocks);
    const double loudness = integratedOf (blocks);
    const auto light = [&] (double gain)
    {
        for (const auto* f : files)
        {
            const auto e = estimate (*f, gain, s.ceiling);
            if (e.highest > 3.0 || e.seconds > 0.005 * f->seconds()) return false;
        }
        return true;
    };
    const auto most = [&]
    {
        double g = 0.0;
        while (g + 0.1 <= 18.0 && light (g + 0.1)) g += 0.1;
        return std::round (g * 10.0) / 10.0;
    };
    s.gain = most();
    if (loudness + s.gain > -14.0) { s.ceiling = -2.0; s.gain = most(); }   // loud masters overshoot more once coded
    s.loudness = loudness + s.gain;
    return s;
}

std::string describe (const std::string& fileName, const std::string& masterName, const std::string& deltaName, const Settings& set, const Analysis& a, const Result& r, int eventsShown)
{
    std::string out;
    char text[512];
    const auto add = [&] (const char* format, auto... values)
    {
        if constexpr (sizeof... (values) == 0) out += format;
        else { std::snprintf (text, sizeof text, format, values...); out += text; }
    };
    const auto lufs = [] (double v) { return v <= -70.0 ? std::string ("    -") : num (v); };
    const bool rode = ! r.ride.gain.empty();

    add ("\n  file       : %s, %.0f Hz, %d-bit%s, %s, %s\n", fileName.c_str(), a.rate, a.bits, a.isFloat ? " float" : "", a.channels == 1 ? "mono" : "stereo", length (a.seconds()).c_str());
    add ("  settings   : gain %s dB, ceiling %s dBTP, %s %s%%, clip %s dB", signedNum (set.gain).c_str(), num (set.ceiling).c_str(),
         set.style == Engine::selective ? "selective style, selectivity" : "transparent style, smoothness", num (set.style == Engine::selective ? set.selectivity : set.smoothness, 0).c_str(), num (set.clip).c_str());
    if (set.clip > 0.0 && set.style == Engine::selective) add (" (softness %s%%)", num (set.softness, 0).c_str());
    if (set.style != Engine::selective) add (", attack %s ms, release %s ms", num (set.attack, 0).c_str(), num (set.release, 0).c_str());
    if (set.style == Engine::selective) add (", release %s", set.returnStyle == ReleaseState::steady ? "steady" : set.returnStyle == ReleaseState::fitted ? "fitted" : "short");
    if (set.style == Engine::selective && set.midSide)
    {
        add (", mid/side");
        if (std::abs (set.protect) >= 0.5) add (" (%s protected %s%%)", set.protect > 0 ? "side" : "mid", num (std::abs (set.protect), 0).c_str());
    }
    if (set.grain != Tape::off) add (", grain of a %s tape recorded at %s dB%s", set.grain == Tape::vintage ? "vintage" : "modern", signedNum (set.grainLevel).c_str(), set.flutter ? " with its flutter" : "");
    if (set.phase != PhaseShape::off) add (", phase %s", set.phase == PhaseShape::gentle ? "gentle" : "full");
    if (set.lift > 0.0) add (", quiet passages raised by %s dB at most (%s%% of the way to %s LUFS, held under %s LUFS)", num (set.lift).c_str(), num (set.liftStrength, 0).c_str(), num (set.liftBelow).c_str(), num (set.liftFloor).c_str());
    if (set.range > 0.0) add (", loudness range %s LU at most", num (set.range).c_str());
    if (set.loudness < 0.0) add (", gain found for %s LUFS", num (set.loudness).c_str());
    add ("\n\n                        original      master\n");
    add ("  true peak            %8s    %8s   dBTP\n", num (a.truePeak, 2).c_str(), num (r.peakOut, 2).c_str());
    add ("  integrated loudness  %8s    %8s   LUFS\n", lufs (a.integrated).c_str(), lufs (r.lufsOut).c_str());
    add ("  loudness range       %8s    %8s   LU\n\n", lufs (a.range).c_str(), lufs (r.rangeOut).c_str());

    if (set.lift > 0.0)
    {
        if (r.ride.lift <= 0.05) add ("  quiet passages: none stays under %s LUFS long enough to be raised.\n\n", num (set.liftBelow).c_str());
        else add ("  quiet passages raised         : by %s dB at most, over %s; the loud ones are untouched\n\n", num (r.ride.lift).c_str(), length (r.ride.lifted).c_str());
    }
    if (set.range > 0.0)
    {
        if (r.ride.up <= 0.0 && r.ride.down >= 0.0) add ("  loudness range: already within %s LU, nothing was moved.\n\n", num (set.range).c_str());
        else
        {
            add ("  loudness range ride           : ");
            if (r.ride.up > 0.05) add ("quiet passages up by %s dB at most", num (r.ride.up).c_str());
            if (r.ride.up > 0.05 && r.ride.down < -0.05) add (", ");
            if (r.ride.down < -0.05) add ("loud passages down by %s dB at most", num (-r.ride.down).c_str());
            add (", never faster than %s dB per second\n", num (r.ride.fastest, 2).c_str());
            if (r.rangeOut > set.range + 0.005)
                add ("  THE TARGET OF %s LU IS NOT REACHED: moves over %s s cannot do it on this file. Try a shorter time.\n", num (set.range).c_str(), num (set.rangeTime).c_str());
            add ("\n");
        }
    }

    if (set.grain != Tape::off) add ("  grain                         : peaks recorded at %s dB over 320 nWb/m; the whole file goes through the tape\n\n", signedNum (r.onTape).c_str());
    if (set.phase != PhaseShape::off)
    {
        if (r.shape.flat()) add ("  phase filter                  : none that lightens the task of the limiter on this file, nothing was moved\n\n");
        else add ("  phase filter                  : the peaks press %s%% less on the ceiling, no level is changed at any frequency\n\n", num (100.0 * (1.0 - r.pressing), 0).c_str());
    }
    if (r.changed <= 0.0)
        add ("  Nothing goes over the ceiling: the master is the original%s%s%s%s.\n", set.grain == Tape::off ? "" : " with its grain", r.shape.flat() ? "" : " with its phase filter", rode ? " with its gain ride" : std::abs (set.gain) > 0.05 ? " with its gain" : "",
             r.dithered ? (", dithered to " + std::to_string (set.bits) + " bits").c_str() : r.shape.flat() && set.grain == Tape::off ? ", bit for bit" : "");
    else
    {
        if (r.lufsOut > -70.0 && r.lufsDriven > -70.0) add ("  loudness taken by the limiter : %s LU\n", num (r.lufsDriven - r.lufsOut, 2).c_str());
        add ("  samples changed               : %s%%, or %s out of %s\n", num (r.changed * 100.0, r.changed < 0.01 ? 3 : 1).c_str(), length (r.changed * a.seconds()).c_str(), length (a.seconds()).c_str());
        add ("  reduction of 0.1 dB or more   : %s in all\n", length (r.active).c_str());
        add ("  level of what is removed      : %s dB relative to the master\n", num (r.removedDb).c_str());
        add ("  deepest reduction             : ");
        const double most = std::max (r.bands, r.sides);
        const auto hz = [] (double f) { return f < 1000.0 ? num (std::round (f / 10.0) * 10.0, 0) + " Hz" : num (f / 1000.0) + " kHz"; };
        if (most > 0.005)
        {
            add ("bands %s dB around %s", num (most).c_str(), hz (r.bandHz).c_str());
            if (set.midSide) add (" (%s)", r.sideMost ? "side" : "mid");
        }
        else if (set.style == Engine::selective) add ("bands 0 dB");
        add (most > 0.005 || set.style == Engine::selective ? ", wideband %s dB, clip %s dB\n" : "level %s dB, peaks %s dB\n", num (r.wide).c_str(), num (r.clip).c_str());

        if (eventsShown > 0 && ! r.events.empty())
        {
            auto byDepth = r.events;
            std::sort (byDepth.begin(), byDepth.end(), [] (const Event& x, const Event& y) { return x.deepest() > y.deepest(); });
            const int shownCount = std::min ((int) byDepth.size(), eventsShown);
            add ("\n  %d place%s where the limiter worked%s:\n", (int) r.events.size(), r.events.size() == 1 ? "" : "s",
                 (int) r.events.size() > shownCount ? (", the " + std::to_string (shownCount) + " deepest").c_str() : "");
            add (set.style == Engine::selective ? "        at        for     over by     clip    bands             wideband\n" : "        at        for     over by    peaks                         level\n");
            for (int i = 0; i < shownCount; ++i)
            {
                const auto& e = byDepth[(size_t) i];
                const std::string where = e.bands > 0.005f ? " " + hz (e.bandHz) + (set.midSide ? (e.side ? " side" : " mid") : "") : "";
                const std::string banded = set.style == Engine::selective || e.bands > 0.005f ? num (e.bands) + " dB" + where : "";
                add ("  %10s  %7s  %6s dB  %5s dB  %-19s  %5s dB\n", timecode (e.start).c_str(),
                     (e.length < 1.0 ? num (e.length * 1000.0, 0) + " ms" : num (e.length) + " s").c_str(),
                     num (e.over).c_str(), num (e.clip).c_str(), banded.c_str(), num (e.wide).c_str());
            }
        }
    }
    add ("\n  written    : %s", masterName.c_str());
    if (! deltaName.empty()) add (", %s", deltaName.c_str());
    add ("   (%s, %s times real time)\n\n", set.bits == 32 ? "32-bit float" : (std::to_string (set.bits) + (r.dithered ? "-bit, triangular dither" : "-bit, no dither needed")).c_str(), num (r.speed, 0).c_str());
    return out;
}
}
