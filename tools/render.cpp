// Runs the limiter on a WAV file, without a host: writes the master and what was
// removed, and prints what the limiter did. No JUCE.
#include "Engine.h"
#include "Loudness.h"
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>

using namespace limiter;
namespace fs = std::filesystem;

#ifdef _WIN32
extern "C" __declspec (dllimport) int __stdcall SetConsoleOutputCP (unsigned int);
#endif

namespace
{
constexpr int kBlock = 4096;
constexpr double kPi = 3.14159265358979323846;

std::string shown (const fs::path& p) { const auto s = p.u8string(); return { s.begin(), s.end() }; }

/** A number the French way: 4,5 */
std::string num (double v, int decimals = 1)
{
    char text[64];
    std::snprintf (text, sizeof text, "%.*f", decimals, std::abs (v) < 0.5 * std::pow (10.0, -decimals) ? 0.0 : v);
    std::string s (text);
    for (auto& c : s) if (c == '.') c = ',';
    return s;
}
std::string signedNum (double v, int decimals = 1) { return (v > 0.0 && num (v, decimals) != num (0.0, decimals) ? "+" : "") + num (v, decimals); }
double dB (double v) { return 20.0 * std::log10 (std::max (v, 1.0e-10)); }
double fromDb (double v) { return std::pow (10.0, v / 20.0); }

std::string length (double seconds)
{
    const int whole = (int) seconds;
    char text[64];
    if (whole >= 60) std::snprintf (text, sizeof text, "%d min %02d s", whole / 60, whole % 60);
    else return num (seconds) + " s";
    return text;
}

//==============================================================================
struct WavIn
{
    std::ifstream file;
    int channels = 0, bits = 0, bytes = 0;
    bool isFloat = false;
    double rate = 0.0;
    uint64_t frames = 0, done = 0;
    std::vector<unsigned char> raw;

    template <typename T> T read() { T v {}; file.read ((char*) &v, sizeof v); return v; }

    std::string open (const fs::path& path)
    {
        file.open (path, std::ios::binary);
        if (! file) return "fichier introuvable";
        char id[4];
        file.read (id, 4);
        const bool rf64 = std::memcmp (id, "RF64", 4) == 0;
        if (! rf64 && std::memcmp (id, "RIFF", 4) != 0) return "ce n'est pas un fichier WAV";
        read<uint32_t>();
        file.read (id, 4);
        if (std::memcmp (id, "WAVE", 4) != 0) return "ce n'est pas un fichier WAV";

        uint64_t dataSize = 0, longDataSize = 0;
        bool format = false;
        while (file.read (id, 4))
        {
            const uint64_t size = read<uint32_t>();
            const auto start = file.tellg();
            if (std::memcmp (id, "ds64", 4) == 0) { read<uint64_t>(); longDataSize = read<uint64_t>(); }
            else if (std::memcmp (id, "fmt ", 4) == 0)
            {
                uint16_t tag = read<uint16_t>();
                channels = read<uint16_t>();
                rate = read<uint32_t>();
                read<uint32_t>(); read<uint16_t>();
                bits = read<uint16_t>();
                if (tag == 0xfffe && size >= 26) { read<uint16_t>(); read<uint16_t>(); read<uint32_t>(); tag = read<uint16_t>(); }
                if (tag != 1 && tag != 3) return "format non pris en charge (ni PCM ni flottant)";
                isFloat = tag == 3;
                format = true;
            }
            else if (std::memcmp (id, "data", 4) == 0)
            {
                dataSize = size == 0xffffffffu && rf64 ? longDataSize : size;
                break;
            }
            file.seekg (start + (std::streamoff) (size + (size & 1)));
        }
        if (! format || ! file) return "fichier WAV incomplet";
        if (channels < 1 || channels > 2) return "seuls les fichiers mono et stéréo sont pris en charge";
        bytes = bits / 8;
        if (! (isFloat ? (bits == 32 || bits == 64) : (bits == 16 || bits == 24 || bits == 32))) return "résolution non prise en charge";
        frames = dataSize / (uint64_t) (channels * bytes);
        raw.resize ((size_t) (kBlock * channels * bytes));
        return {};
    }

    /** Up to kBlock frames; a mono file fills both channels. */
    int next (float* left, float* right)
    {
        const int n = (int) std::min<uint64_t> (kBlock, frames - done);
        file.read ((char*) raw.data(), (std::streamsize) (n * channels * bytes));
        const int got = (int) (file.gcount() / (channels * bytes));
        for (int i = 0; i < got; ++i)
            for (int c = 0; c < channels; ++c)
            {
                const unsigned char* p = raw.data() + (size_t) ((i * channels + c) * bytes);
                float v = 0.0f;
                if (isFloat && bits == 32) std::memcpy (&v, p, 4);
                else if (isFloat) { double d; std::memcpy (&d, p, 8); v = (float) d; }
                else if (bits == 16) v = (float) (int16_t) (p[0] | p[1] << 8) / 32768.0f;
                else if (bits == 24) v = (float) ((int32_t) ((uint32_t) p[0] << 8 | (uint32_t) p[1] << 16 | (uint32_t) p[2] << 24) >> 8) / 8388608.0f;
                else { int32_t s; std::memcpy (&s, p, 4); v = (float) ((double) s / 2147483648.0); }
                (c == 0 ? left : right)[i] = v;
                if (channels == 1) right[i] = v;
            }
        done += (uint64_t) got;
        return got;
    }
};

/** 32-bit float, or 24-bit PCM without dither. Becomes RF64 past 4 GB. */
struct WavOut
{
    static constexpr int kHeader = 80;   // RIFF 12, JUNK 36, fmt 24, data 8
    std::ofstream file;
    int channels = 2;
    bool pcm24 = false;
    uint64_t frames = 0;
    std::vector<unsigned char> raw;

    template <typename T> void put (T v) { file.write ((const char*) &v, sizeof v); }

    bool open (const fs::path& path, double rate, int channelCount, bool as24)
    {
        channels = channelCount;
        pcm24 = as24;
        file.open (path, std::ios::binary);
        const int bytes = pcm24 ? 3 : 4;
        file.write ("RIFF", 4); put<uint32_t> (0); file.write ("WAVE", 4);
        file.write ("JUNK", 4); put<uint32_t> (28); for (int i = 0; i < 7; ++i) put<uint32_t> (0);   // room for ds64
        file.write ("fmt ", 4); put<uint32_t> (16);
        put<uint16_t> (pcm24 ? 1 : 3); put<uint16_t> ((uint16_t) channels); put<uint32_t> ((uint32_t) rate);
        put<uint32_t> ((uint32_t) (rate * channels * bytes)); put<uint16_t> ((uint16_t) (channels * bytes)); put<uint16_t> ((uint16_t) (bytes * 8));
        file.write ("data", 4); put<uint32_t> (0);
        raw.resize ((size_t) (kBlock * channels * 4));
        return (bool) file;
    }

    void write (const float* left, const float* right, int n)
    {
        unsigned char* p = raw.data();
        for (int i = 0; i < n; ++i)
            for (int c = 0; c < channels; ++c)
            {
                const float v = (c == 0 ? left : right)[i];
                if (pcm24)
                {
                    const auto s = (int32_t) std::lround (std::clamp ((double) v, -1.0, 8388607.0 / 8388608.0) * 8388608.0);
                    *p++ = (unsigned char) s; *p++ = (unsigned char) (s >> 8); *p++ = (unsigned char) (s >> 16);
                }
                else { std::memcpy (p, &v, 4); p += 4; }
            }
        file.write ((const char*) raw.data(), p - raw.data());
        frames += (uint64_t) n;
    }

    void close()
    {
        const uint64_t data = frames * (uint64_t) (channels * (pcm24 ? 3 : 4)), riff = data + kHeader - 8;
        const bool big = riff > 0xffffffffull;
        file.seekp (0);
        file.write (big ? "RF64" : "RIFF", 4); put<uint32_t> (big ? 0xffffffffu : (uint32_t) riff);
        file.seekp (12);
        if (big) { file.write ("ds64", 4); put<uint32_t> (28); put<uint64_t> (riff); put<uint64_t> (data); put<uint64_t> (frames); put<uint32_t> (0); }
        file.seekp (kHeader - 4);
        put<uint32_t> (big ? 0xffffffffu : (uint32_t) data);
        file.close();
    }
};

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

struct Settings
{
    double gain = 0.0, ceiling = -1.0, selectivity = 60.0, clip = 0.0, softness = 0.0, protect = 0.0, shortCrest = 1.0, longCrest = 3.5;
    bool midSide = false, delta = true, as24 = false;
    int returnStyle = ReleaseState::shortened;
};

struct Report
{
    double rate = 0, seconds = 0, peakIn = 0, peakOut = 0, lufsIn = 0, lufsDriven = 0, lufsOut = 0;
    double changed = 0, removedDb = 0, bands = 0, sides = 0, wide = 0, clip = 0, bandHz = 0, speed = 0;
    bool sideMost = false;
    uint64_t frames = 0;
};

std::string render (const fs::path& input, const fs::path& masterPath, const fs::path& deltaPath, const Settings& set, Report& rep, WavIn& in)
{
    if (const auto error = in.open (input); ! error.empty()) return error;

    Engine engine;
    engine.setGain ((float) fromDb (set.gain));
    engine.setCeiling ((float) fromDb (set.ceiling));
    engine.setSelectivity ((float) (set.selectivity * 0.01));
    engine.setClip ((float) fromDb (-set.clip));
    engine.setClipSoftness ((float) (set.softness * 0.01));
    engine.setClipTimes ((float) (set.shortCrest * 0.001), (float) (set.longCrest * 0.001));
    engine.setMidSide (set.midSide);
    engine.setMidSideBias ((float) (set.protect * 0.01));
    engine.setReturn (set.returnStyle);
    engine.prepare (in.rate, kBlock);

    WavOut master, delta;
    if (! master.open (masterPath, in.rate, in.channels, set.as24)) return "impossible d'écrire " + shown (masterPath);
    if (set.delta && ! delta.open (deltaPath, in.rate, in.channels, set.as24)) return "impossible d'écrire " + shown (deltaPath);

    Loudness loudIn, loudDriven, loudOut;
    PeakMeter peakIn, peakOut;
    for (auto* l : { &loudIn, &loudDriven, &loudOut }) l->prepare (in.rate);
    peakIn.prepare (in.rate); peakOut.prepare (in.rate);

    std::vector<float> left (kBlock), right (kBlock), removedL (kBlock), removedR (kBlock);
    uint64_t toSkip = (uint64_t) engine.latency(), toWrite = in.frames, changed = 0;
    double removedPower = 0.0, masterPower = 0.0;
    float bands = 0.0f, sides = 0.0f, wide = 0.0f, clip = 0.0f;
    int bandAt = 0;
    const auto begin = std::chrono::steady_clock::now();

    while (toWrite > 0)
    {
        int n = in.done < in.frames ? in.next (left.data(), right.data()) : 0;
        if (n == 0) { n = kBlock; std::fill (left.begin(), left.end(), 0.0f); std::fill (right.begin(), right.end(), 0.0f); }   // lets the end come out
        const auto out = engine.process (left.data(), right.data(), n);

        for (int b = 0; b < Engine::kBands; ++b)
        {
            const float m = engine.takeBandReduction (b), s = engine.takeSideReduction (b);
            if (std::max (m, s) > std::max (bands, sides)) { bandAt = b; rep.sideMost = s > m; }
            bands = std::max (bands, m); sides = std::max (sides, s);
        }
        wide = std::max (wide, engine.takeWideReduction());
        clip = std::max (clip, engine.takeClipReduction());

        const int skip = (int) std::min<uint64_t> (toSkip, (uint64_t) n);
        toSkip -= (uint64_t) skip;
        const int count = (int) std::min<uint64_t> (toWrite, (uint64_t) (n - skip));
        if (count == 0) continue;
        const float *l = left.data() + skip, *r = right.data() + skip;
        const float *dl = out.driven[0] + skip, *dr = out.driven[1] + skip;
        for (int i = 0; i < count; ++i)
        {
            removedL[(size_t) i] = dl[i] - l[i];
            removedR[(size_t) i] = dr[i] - r[i];
            if (l[i] != dl[i] || r[i] != dr[i]) ++changed;
            removedPower += (double) removedL[(size_t) i] * removedL[(size_t) i] + (double) removedR[(size_t) i] * removedR[(size_t) i];
            masterPower += (double) l[i] * l[i] + (double) r[i] * r[i];
        }
        master.write (l, r, count);
        if (set.delta) delta.write (removedL.data(), removedR.data(), count);
        loudIn.process (out.original[0] + skip, out.original[1] + skip, count);
        loudDriven.process (dl, dr, count);
        loudOut.process (l, r, count);
        peakIn.feed (out.original[0] + skip, out.original[1] + skip, count);
        peakOut.feed (l, r, count);
        toWrite -= (uint64_t) count;
    }
    master.close();
    if (set.delta) delta.close();

    rep.rate = in.rate;
    rep.frames = in.frames;
    rep.seconds = (double) in.frames / in.rate;
    rep.speed = rep.seconds / std::max (1.0e-6, std::chrono::duration<double> (std::chrono::steady_clock::now() - begin).count());
    rep.peakIn = dB (peakIn.peak); rep.peakOut = dB (peakOut.peak);
    rep.lufsIn = loudIn.integrated; rep.lufsDriven = loudDriven.integrated; rep.lufsOut = loudOut.integrated;
    rep.changed = in.frames ? (double) changed / (double) in.frames : 0.0;
    rep.removedDb = masterPower > 0.0 && removedPower > 0.0 ? 10.0 * std::log10 (removedPower / masterPower) : -200.0;
    rep.bands = -dB (1.0 - bands); rep.sides = -dB (1.0 - sides); rep.wide = -dB (1.0 - wide); rep.clip = -dB (1.0 - clip);
    rep.bandHz = engine.bandCentre (bandAt);
    return {};
}

void print (const fs::path& input, const fs::path& masterPath, const fs::path& deltaPath, const Settings& set, const Report& rep, const WavIn& in)
{
    const auto lufs = [] (double v) { return v <= -70.0 ? std::string ("    -") : num (v); };
    std::printf ("\n  fichier    : %s, %.0f Hz, %d bits%s, %s, %s\n", shown (input.filename()).c_str(), in.rate, in.bits, in.isFloat ? " flottant" : "",
                 in.channels == 1 ? "mono" : "stéréo", length (rep.seconds).c_str());
    std::printf ("  réglages   : gain %s dB, plafond %s dBTP, sélectivité %s %%, écrêtage %s dB", signedNum (set.gain).c_str(), num (set.ceiling).c_str(),
                 num (set.selectivity, 0).c_str(), num (set.clip).c_str());
    if (set.clip > 0.0) std::printf (" (douceur %s %%)", num (set.softness, 0).c_str());
    std::printf (", retour %s", set.returnStyle == ReleaseState::asBefore ? "long" : set.returnStyle == ReleaseState::fitted ? "ajusté" : "court");
    if (set.midSide)
    {
        std::printf (", mid/side");
        if (std::abs (set.protect) >= 0.5) std::printf (" (%s épargné%s à %s %%)", set.protect > 0 ? "côtés" : "centre", set.protect > 0 ? "s" : "", num (std::abs (set.protect), 0).c_str());
    }
    std::printf ("\n\n                        original      master\n");
    std::printf ("  crête vraie          %8s    %8s   dBTP\n", num (rep.peakIn, 2).c_str(), num (rep.peakOut, 2).c_str());
    std::printf ("  sonie intégrée       %8s    %8s   LUFS\n\n", lufs (rep.lufsIn).c_str(), lufs (rep.lufsOut).c_str());

    if (rep.changed <= 0.0)
        std::printf ("  Rien ne dépasse le plafond : le master est l'original%s, au bit près.\n", std::abs (set.gain) > 0.05 ? " avec son gain" : "");
    else
    {
        if (rep.lufsOut > -70.0 && rep.lufsDriven > -70.0)
            std::printf ("  sonie prise par le limiteur   : %s LU\n", num (rep.lufsDriven - rep.lufsOut, 2).c_str());
        std::printf ("  échantillons modifiés         : %s %%, soit %s sur %s\n", num (rep.changed * 100.0, rep.changed < 0.01 ? 3 : 1).c_str(),
                     length (rep.changed * rep.seconds).c_str(), length (rep.seconds).c_str());
        std::printf ("  niveau de ce qui est retiré   : %s dB par rapport au master\n", num (rep.removedDb).c_str());
        std::printf ("  réduction la plus forte       : ");
        const double most = std::max (rep.bands, rep.sides);
        if (most > 0.005)
        {
            std::printf ("bandes %s dB vers %s", num (most).c_str(), rep.bandHz < 1000.0 ? (num (std::round (rep.bandHz / 10.0) * 10.0, 0) + " Hz").c_str() : (num (rep.bandHz / 1000.0) + " kHz").c_str());
            if (set.midSide) std::printf (" (%s)", rep.sideMost ? "côtés" : "centre");
        }
        else std::printf ("bandes 0 dB");
        std::printf (", large bande %s dB, écrêtage %s dB\n", num (rep.wide).c_str(), num (rep.clip).c_str());
    }
    std::printf ("\n  écrit      : %s", shown (masterPath.filename()).c_str());
    if (set.delta) std::printf (", %s", shown (deltaPath.filename()).c_str());
    std::printf ("   (%s, %s fois le temps réel)\n\n", set.as24 ? "24 bits sans dither" : "32 bits flottant", num (rep.speed, 0).c_str());
}

/** Renders a made-up file and checks what comes back. */
int selfTest()
{
    const auto dir = fs::temp_directory_path();
    const auto source = dir / "oreades-essai.wav", masterPath = dir / "oreades-essai.master.wav", deltaPath = dir / "oreades-essai.delta.wav";
    const double rate = 48000.0;
    const int n = (int) rate * 4;
    {
        WavOut out;
        out.open (source, rate, 2, true);
        std::mt19937 rng (3);
        std::normal_distribution<float> noise (0.0f, 1.0f);
        std::vector<float> l ((size_t) n), r ((size_t) n);
        float a = 0, b = 0;
        for (int i = 0; i < n; ++i)
        {
            a += 0.2f * (noise (rng) - a); b += 0.2f * (noise (rng) - b);
            const float tone = 0.35f * (float) std::sin (2 * kPi * 110.0 * i / rate) * (i % 24000 < 6000 ? 1.0f : 0.3f);
            l[(size_t) i] = tone + 0.25f * a; r[(size_t) i] = tone + 0.25f * b;
        }
        for (int i = 0; i < n; i += kBlock) out.write (l.data() + i, r.data() + i, std::min (kBlock, n - i));
        out.close();
    }
    Settings set;
    set.gain = 4.0; set.clip = 1.5; set.midSide = true;
    Report rep; WavIn in;
    int failures = 0;
    const auto check = [&] (bool ok, const char* what) { std::printf ("%s  %s\n", ok ? "ok  " : "FAIL", what); if (! ok) ++failures; };
    const auto error = render (source, masterPath, deltaPath, set, rep, in);
    if (! error.empty()) std::printf ("      %s\n", error.c_str());
    check (error.empty(), "a 24-bit file is read and rendered");
    if (error.empty())
    {
        print (source, masterPath, deltaPath, set, rep, in);
        WavIn m, d, s;
        check (m.open (masterPath).empty() && d.open (deltaPath).empty() && s.open (source).empty() && m.frames == (uint64_t) n && d.frames == (uint64_t) n,
               "the master and the delta are as long as the file");
        check (rep.peakOut <= -1.0 + 0.02 && rep.changed > 0.0 && rep.changed < 1.0, "the master holds the ceiling, and only part of it is changed");
        std::vector<float> ml (kBlock), mr (kBlock), dl (kBlock), dr (kBlock), sl (kBlock), sr (kBlock);
        double worst = 0.0;
        const float g = (float) fromDb (set.gain);
        for (int i = 0; i < n; i += kBlock)
        {
            const int got = m.next (ml.data(), mr.data());
            d.next (dl.data(), dr.data()); s.next (sl.data(), sr.data());
            for (int k = 0; k < got; ++k) worst = std::max (worst, (double) std::abs (ml[(size_t) k] + dl[(size_t) k] - g * sl[(size_t) k]));
        }
        check (worst < 1.0e-5, "master + delta = the file with its gain, sample for sample");
    }
    for (const auto& p : { source, masterPath, deltaPath }) { std::error_code ignored; fs::remove (p, ignored); }
    std::printf ("\n%s\n", failures ? "FAILED" : "All good");
    return failures ? 1 : 0;
}

void usage()
{
    std::printf ("\nOreades Limiter, rendu d'un fichier WAV\n\n"
                 "  oreades-render fichier.wav [réglages]\n\n"
                 "  --gain 4            gain en dB (0 par défaut)\n"
                 "  --plafond -1        crête vraie maximale en dBTP (-1 par défaut)\n"
                 "  --selectivite 60    de 0 à 100 %% (60 par défaut)\n"
                 "  --ecretage 2        profondeur d'écrêtage en dB (0 par défaut : coupé)\n"
                 "  --douceur 50        douceur de l'écrêtage, de 0 à 100 %% (0 par défaut : dur)\n"
                 "  --crete-courte 1    durée de dépassement, en ms, jusqu'à laquelle une crête est écrêtée à pleine profondeur\n"
                 "  --crete-longue 3,5  durée, en ms, à partir de laquelle elle est laissée au limiteur\n"
                 "  --retour court      retour du gain après une crête brève et isolée : long, court (par défaut) ou ajuste\n"
                 "  --mid-side          centre et côtés traités séparément\n"
                 "  --epargner 60       en mid/side : de -100 (centre épargné) à 100 (côtés épargnés)\n"
                 "  --sortie chemin     début du nom des fichiers écrits (par défaut : à côté du fichier)\n"
                 "  --24                écrit en 24 bits sans dither, au lieu de 32 bits flottant\n"
                 "  --sans-delta        n'écrit pas le fichier de ce qui est retiré\n\n"
                 "Écrit fichier.master.wav et fichier.delta.wav (master + delta = fichier avec son gain),\n"
                 "et affiche ce que le limiteur a fait. Fichiers mono ou stéréo, PCM ou flottant, RF64 compris.\n\n");
}

int run (const std::vector<fs::path>& args)
{
    Settings set;
    fs::path input, prefix;
    for (size_t i = 0; i < args.size(); ++i)
    {
        const auto a = shown (args[i]);
        const auto value = [&] (double low, double high, double& into)
        {
            if (i + 1 >= args.size()) return false;
            auto text = shown (args[++i]);
            for (auto& c : text) if (c == ',') c = '.';
            char* end = nullptr;
            const double v = std::strtod (text.c_str(), &end);
            if (end == text.c_str() || v < low || v > high) return false;
            into = v;
            return true;
        };
        bool ok = true;
        if (a == "--essai") return selfTest();
        else if (a == "--gain") ok = value (-24.0, 24.0, set.gain);
        else if (a == "--plafond" || a == "--ceiling") ok = value (-12.0, 0.0, set.ceiling);
        else if (a == "--selectivite" || a == "--selectivity") ok = value (0.0, 100.0, set.selectivity);
        else if (a == "--ecretage" || a == "--clip") ok = value (0.0, 6.0, set.clip);
        else if (a == "--douceur" || a == "--softness") ok = value (0.0, 100.0, set.softness);
        else if (a == "--crete-courte") ok = value (0.0, 1000.0, set.shortCrest);
        else if (a == "--crete-longue") ok = value (0.0, 1000.0, set.longCrest);
        else if (a == "--epargner" || a == "--protect") ok = value (-100.0, 100.0, set.protect);
        else if (a == "--mid-side") set.midSide = true;
        else if (a == "--retour")
        {
            const auto which = i + 1 < args.size() ? shown (args[++i]) : std::string();
            if (which == "long") set.returnStyle = ReleaseState::asBefore;
            else if (which == "court") set.returnStyle = ReleaseState::shortened;
            else if (which == "ajuste") set.returnStyle = ReleaseState::fitted;
            else ok = false;
        }
        else if (a == "--24") set.as24 = true;
        else if (a == "--sans-delta") set.delta = false;
        else if (a == "--sortie") { if (i + 1 < args.size()) prefix = args[++i]; else ok = false; }
        else if (a.rfind ("--", 0) == 0) ok = false;
        else input = args[i];
        if (! ok) { std::printf ("\nRéglage non compris : %s\n", a.c_str()); usage(); return 2; }
    }
    if (input.empty()) { usage(); return 2; }
    if (prefix.empty()) { prefix = input; prefix.replace_extension(); }
    auto masterPath = prefix, deltaPath = prefix;
    masterPath += ".master.wav"; deltaPath += ".delta.wav";

    Report rep; WavIn in;
    if (const auto error = render (input, masterPath, deltaPath, set, rep, in); ! error.empty())
    {
        std::printf ("\n%s : %s\n\n", shown (input).c_str(), error.c_str());
        return 1;
    }
    print (input, masterPath, deltaPath, set, rep, in);
    return 0;
}
}

#ifdef _WIN32
int wmain (int argc, wchar_t** argv)
{
    SetConsoleOutputCP (65001);
#else
int main (int argc, char** argv)
{
#endif
    std::vector<fs::path> args;
    for (int i = 1; i < argc; ++i) args.emplace_back (argv[i]);
    return run (args);
}
