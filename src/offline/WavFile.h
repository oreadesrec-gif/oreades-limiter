#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace limiter::offline
{
namespace fs = std::filesystem;
constexpr int kBlock = 4096;   // frames read and written at a time

/** Reads a WAV file: mono or stereo, PCM or float, RF64 included. */
struct WavIn
{
    std::ifstream file;
    int channels = 0, bits = 0, bytes = 0;
    bool isFloat = false;
    double rate = 0.0;
    uint64_t frames = 0, done = 0;
    std::streamoff dataStart = 0;
    std::vector<unsigned char> raw;

    template <typename T> T read() { T v {}; file.read ((char*) &v, sizeof v); return v; }

    std::string open (const fs::path& path)
    {
        file.open (path, std::ios::binary);
        if (! file) return "file not found";
        char id[4];
        file.read (id, 4);
        const bool rf64 = std::memcmp (id, "RF64", 4) == 0;
        if (! rf64 && std::memcmp (id, "RIFF", 4) != 0) return "not a WAV file";
        read<uint32_t>();
        file.read (id, 4);
        if (std::memcmp (id, "WAVE", 4) != 0) return "not a WAV file";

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
                if (tag != 1 && tag != 3) return "unsupported format (neither PCM nor float)";
                isFloat = tag == 3;
                format = true;
            }
            else if (std::memcmp (id, "data", 4) == 0)
            {
                dataSize = size == 0xffffffffu && rf64 ? longDataSize : size;
                dataStart = (std::streamoff) start;
                break;
            }
            file.seekg (start + (std::streamoff) (size + (size & 1)));
        }
        if (! format || ! file) return "incomplete WAV file";
        if (channels < 1 || channels > 2) return "only mono and stereo files are supported";
        bytes = bits / 8;
        if (! (isFloat ? (bits == 32 || bits == 64) : (bits == 16 || bits == 24 || bits == 32))) return "unsupported bit depth";
        frames = dataSize / (uint64_t) (channels * bytes);
        raw.resize ((size_t) (kBlock * channels * bytes));
        return {};
    }

    /** The next frame read will be this one. */
    void seek (uint64_t frame)
    {
        done = std::min (frame, frames);
        file.clear();
        file.seekg (dataStart + (std::streamoff) (done * (uint64_t) (channels * bytes)));
    }

    /** Up to kBlock frames; a mono file fills both channels. */
    int next (float* left, float* right)
    {
        if (raw.empty()) return 0;   // nothing was opened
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

/** Brings samples to 16 or 24 bits, with triangular dither: the error is then a
    steady hiss, half a step strong, that does not follow the music. The samples
    marked as untouched are already whole steps and stay what they are. The noise
    is always the same one, so that a master made twice is the same file. */
struct Dither
{
    explicit Dither (int bits) : scale (bits == 16 ? 32768.0 : 8388608.0) {}

    void process (float* left, float* right, int n, bool mono, const unsigned char* untouched)
    {
        for (int i = 0; i < n; ++i)
        {
            const double a = noise(), b = noise();
            if (untouched != nullptr && untouched[i]) continue;
            left[i] = step (left[i], a);
            right[i] = mono ? left[i] : step (right[i], b);
        }
    }

private:
    float step (float v, double noise_) const { return (float) (std::clamp (std::floor ((double) v * scale + noise_ + 0.5), -scale, scale - 1.0) / scale); }
    double uniform()
    {
        state ^= state << 13; state ^= state >> 7; state ^= state << 17;
        return (double) (state >> 11) * (1.0 / 9007199254740992.0);
    }
    double noise() { const double a = uniform(); return a + uniform() - 1.0; }
    const double scale;
    uint64_t state = 0x9e3779b97f4a7c15ull;
};

/** 32-bit float, or 24- or 16-bit PCM, for samples that have been brought to it. Becomes RF64 past 4 GB. */
struct WavOut
{
    static constexpr int kHeader = 80;   // RIFF 12, JUNK 36, fmt 24, data 8
    std::ofstream file;
    int channels = 2;
    int bytes = 4;       // 4: float
    uint64_t frames = 0;
    std::vector<unsigned char> raw;

    template <typename T> void put (T v) { file.write ((const char*) &v, sizeof v); }

    /** `bits`: 16, 24, or anything else for 32-bit float. */
    bool open (const fs::path& path, double rate, int channelCount, int bits)
    {
        channels = channelCount;
        bytes = bits == 16 ? 2 : bits == 24 ? 3 : 4;
        file.open (path, std::ios::binary);
        file.write ("RIFF", 4); put<uint32_t> (0); file.write ("WAVE", 4);
        file.write ("JUNK", 4); put<uint32_t> (28); for (int i = 0; i < 7; ++i) put<uint32_t> (0);   // room for ds64
        file.write ("fmt ", 4); put<uint32_t> (16);
        put<uint16_t> (bytes < 4 ? 1 : 3); put<uint16_t> ((uint16_t) channels); put<uint32_t> ((uint32_t) rate);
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
                if (bytes < 4)
                {
                    const double scale = bytes == 2 ? 32768.0 : 8388608.0;
                    const auto s = (int32_t) std::lround (std::clamp ((double) v * scale, -scale, scale - 1.0));
                    for (int b = 0; b < bytes; ++b) *p++ = (unsigned char) (s >> (8 * b));
                }
                else { std::memcpy (p, &v, 4); p += 4; }
            }
        file.write ((const char*) raw.data(), p - raw.data());
        frames += (uint64_t) n;
    }

    /** False if anything could not be written: a full disk, mostly. */
    bool close()
    {
        const uint64_t data = frames * (uint64_t) (channels * bytes), riff = data + kHeader - 8;
        const bool big = riff > 0xffffffffull;
        file.seekp (0);
        file.write (big ? "RF64" : "RIFF", 4); put<uint32_t> (big ? 0xffffffffu : (uint32_t) riff);
        file.seekp (12);
        if (big) { file.write ("ds64", 4); put<uint32_t> (28); put<uint64_t> (riff); put<uint64_t> (data); put<uint64_t> (frames); put<uint32_t> (0); }
        file.seekp (kHeader - 4);
        put<uint32_t> (big ? 0xffffffffu : (uint32_t) data);
        file.close();
        return ! file.fail();
    }
};
}
