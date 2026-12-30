#pragma once
#include "../Loudness.h"
#include "../Phase.h"
#include "../Tape.h"
#include "WavFile.h"
#include <atomic>

/** The limiter on a whole file: what the command-line tool and the application
    share. No JUCE. */
namespace limiter::offline
{
struct Settings
{
    double gain = 0.0, ceiling = -1.0, selectivity = 60.0, clip = 0.0, softness = 0.0, protect = 0.0, shortCrest = 1.0, longCrest = 3.5;
    int style = 0;                                               // an Engine::Style: transparent, or selective, to which selectivity, returnStyle, midSide and protect belong
    double smoothness = 50.0;                                    // transparent: 0 to 100 %, how far under the masking threshold of the music what the limiter adds stays
    double attack = 12.0, release = 50.0;                        // transparent, ms: over how long the level comes down before a peak, and how fast it comes back
    int grain = 0;                                               // a Tape::Machine ahead of the limiter, for its grain
    double grainLevel = 12.0;                                    // how far over 320 nWb/m a peak at full scale is recorded, dB
    bool flutter = false;                                        // and whether the tape drifts
    int phase = 0;                                               // a PhaseShape::Strength: the filter that rebuilds the peaks ahead of the limiter, found for each file
    double range = 0.0, rangeFromQuiet = 1.0, rangeTime = 6.0;   // loudness range wanted (0: as it is), share taken by raising the quiet, seconds a move takes
    double lift = 0.0, liftBelow = -28.0, liftStrength = 50.0, liftFloor = -55.0, liftTime = 6.0;   // raising the quiet passages: dB at most (0: off), LUFS under which it starts, % of the distance, LUFS under which the gain is only held, seconds a move takes
    double loudness = 0.0;   // integrated loudness wanted, LUFS, all the files taken together (0: the gain is used as it is)
    bool midSide = false;
    int bits = 32;         // of the master: 32 (float), 24 or 16, both dithered
    int returnStyle = 1;   // a ReleaseState::Return
    bool operator== (const Settings&) const = default;
};

/** The quietest place where the sound is steady for a second or more, and is a
    noise and not a note: the room, if it is ever heard alone. The end of a
    reverberation, a fade and what is left after it are none of these. */
struct Room { double from = 0.0, length = 0.0, loudness = -100.0; bool found() const noexcept { return length > 0.0; } };   // seconds, LUFS

/** What a file holds, read once: enough to draw it, to know its loudness and to
    work out a gain ride, without reading it again. */
struct Analysis
{
    double rate = 0.0;
    int channels = 0, bits = 0;
    bool isFloat = false;
    uint64_t frames = 0;
    uint64_t fingerprint = 0;        // of the samples: to know the same file again

    int bucket = 48;                 // frames in each point of the picture: a millisecond
    std::vector<float> low, high;    // lowest and highest sample of either channel in each point
    std::vector<float> power;        // and the mean square of the two
    int hop = 4800;                  // frames in a tenth of a second
    std::vector<double> blocks;      // K-weighted power of each
    double truePeak = -100.0, integrated = -100.0, range = -100.0;   // dBTP, LUFS, LU

    Room room;

    double seconds() const noexcept { return rate > 0.0 ? (double) frames / rate : 0.0; }
};

/** A slow gain ride, like a hand on a fader: one gain every tenth of a second,
    worked out from the loudness of the whole file before a single sample is
    changed. It raises the quiet passages, brings the loudness range down to a
    target, or both. */
struct Ride
{
    std::vector<float> gain;   // linear, per tenth of a second; empty: no ride
    int hop = 4800;
    double before = 0.0, expected = 0.0, up = 0.0, down = 0.0, fastest = 0.0;   // LU, LU, dB, dB, dB per second
    bool reached = true;
    double lift = 0.0, lifted = 0.0;   // most the quiet passages were raised, dB; for how long, seconds

    float at (uint64_t frame) const noexcept
    {
        const double x = ((double) frame + 0.5) / hop - 0.5;
        const int last = (int) gain.size() - 1, k = std::clamp ((int) std::floor (x), 0, last);
        const float part = (float) std::clamp (x - k, 0.0, 1.0);
        return gain[(size_t) k] + part * (gain[(size_t) k + (k < last ? 1 : 0)] - gain[(size_t) k]);
    }
};

/** One place where the limiter did something. */
struct Event
{
    double start = 0.0, length = 0.0;                    // seconds
    float over = 0.0f;                                   // how far the highest sample stood over the ceiling, dB
    float clip = 0.0f, bands = 0.0f, wide = 0.0f;        // deepest reduction of each stage, dB
    float bandHz = 0.0f;                                 // where the bands took most
    bool side = false;                                   // ... and whether it was on the side
    float deepest() const noexcept { return std::max ({ clip, bands, wide }); }
};

struct Result
{
    double peakOut = -100.0, lufsDriven = -100.0, lufsOut = -100.0, rangeOut = -100.0;   // dBTP, LUFS, LUFS, LU
    double changed = 0.0;       // share of the samples that are not those of the file with its gain
    double active = 0.0;        // seconds during which a stage took a tenth of a decibel or more: the events
    double removedDb = -200.0;  // level of what was removed, next to the master
    double clip = 0.0, bands = 0.0, sides = 0.0, wide = 0.0, bandHz = 0.0;   // deepest reductions, dB
    bool sideMost = false;
    bool dithered = false;      // false: every sample is written as it was worked out, or as it was in the file
    double speed = 0.0;         // times real time

    double onTape = -100.0;     // highest peak recorded, dB over 320 nWb/m, with a machine
    PhaseShape shape;           // the phase filter found for this file, flat if there is nothing to gain
    double pressing = 1.0;      // what is left over the ceiling once it is through, as a part of what there was

    Ride ride;
    std::vector<double> blocks;                      // K-weighted power of each tenth of a second of the master
    std::vector<Event> events;

    int bucket = 48;
    std::vector<float> low, high, power;             // the master, drawn like the file
    int step = 240;                                  // frames in each point of the reduction curves: 5 ms
    std::vector<float> clipCurve, bandCurve, wideCurve;   // dB
};

/** The phase filter of a file, and what it was found for. */
struct PhaseChoice { PhaseShape shape; double pressing = 1.0, level = 0.0; int strength = -1; };   // level: the ceiling over the gain, dB

/** Shared with the thread that does the work. */
struct Progress
{
    std::atomic<float> done { 0.0f };    // 0..1
    float from = 0.0f;                   // where the rendering starts, after what comes before it
    std::atomic<bool> cancel { false };
};

/** How many peaks would pass the ceiling at this gain: from the picture of the
    file, without processing anything. */
struct Estimate
{
    int peaks = 0;
    double seconds = 0.0, longest = 0.0;   // over the ceiling in all, and the longest stretch
    double highest = -100.0;               // highest sample, dB over the ceiling
};

/** Whether this file is written as it is, bit for bit, where nothing touches it. */
bool copies (const Analysis&, const Settings&, bool ridden);

std::string analyse (const fs::path& input, Analysis&, Progress* = nullptr);
Estimate estimate (const Analysis&, double gainDb, double ceilingDb, const Ride* = nullptr);

/** The ride these settings ask for: known at once, without rendering. */
Ride plan (const Analysis&, const Settings&);

/** The loudness of the file over time, LUFS, one value per tenth of a second,
    each over the seconds around it. Three seconds is what the ride goes by. */
std::vector<float> loudnessAround (const Analysis&, double seconds = 3.0);

/** Where the quiet passages of these files start, and where there is only the
    room: just over it where it is heard, else far under the music. */
struct Quiet { double below = -28.0, floor = -55.0; };
Quiet quietOf (const std::vector<const Analysis*>&);

/** Renders the file. `delta` may be empty. With a loudness range to reach, the
    ride is worked out first, and again if the master, once measured, is still over.
    A phase filter already found for this file, at nearly this gain, is used again. */
std::string process (const fs::path& input, const fs::path& master, const fs::path& delta, const Settings&, const Analysis&, Result&, Progress* = nullptr, PhaseChoice* = nullptr);

/** One file of an album. */
struct Track
{
    fs::path input, master, delta, report;   // `delta` may be empty
    const Analysis* file = nullptr;
    Result result;
    PhaseChoice phase;                       // kept from one try to the next while a loudness is looked for
};

/** Names what will be written for each file: next to it, or in `folder`. Nothing
    is ever written over: if one of the files is already there, all the tracks
    take the next number ("name.master 2.wav"), so that an album keeps together. */
void nameOutputs (std::vector<Track>&, const fs::path& folder, bool wantDelta, bool overwrite = false);

/** Renders the files of an album with the same settings and the same gain, so
    that the levels between them stay those of the mixes. With a loudness to
    reach, that one gain is looked for, by rendering and measuring, and left in
    `set.gain`. Several files at a time. If it fails or is cancelled, no half
    of a master stays on the disk. */
std::string processAlbum (std::vector<Track>&, Settings& set, double& albumLoudness, Progress* = nullptr);

/** Integrated loudness of several files as if they were one programme. */
double integratedOf (const std::vector<const std::vector<double>*>& blocks);

/** A place to start from: the most gain that leaves the limiter a light task,
    on the file with the highest peaks. */
struct Suggestion { double gain = 0.0, ceiling = -1.0, loudness = -100.0; };
Suggestion suggest (const std::vector<const Analysis*>&);

/** What was done, as text: for the terminal and for the report saved next to a master. */
std::string describe (const std::string& file, const std::string& master, const std::string& delta, const Settings&, const Analysis&, const Result&, int eventsShown = 10);

std::string shown (const fs::path&);                 // UTF-8
std::string num (double value, int decimals = 1);    // without a "-0.0"
std::string length (double seconds);                 // "1 min 12 s"
std::string timecode (double seconds);               // "12:03.250"
}
