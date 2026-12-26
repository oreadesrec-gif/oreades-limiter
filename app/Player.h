#pragma once
#include "../src/offline/Offline.h"
#include <juce_audio_devices/juce_audio_devices.h>

namespace app
{
/** Plays a file, its master, or what was removed, and goes from one to the other
    without losing its place. The three are read from disk together, so a switch
    is a crossfade of a few milliseconds at the same instant of the music. */
class Player : public juce::AudioIODeviceCallback, private juce::Thread
{
public:
    enum Listen { original, master, delta };

    struct Sources
    {
        limiter::offline::fs::path original, master;     // `master` may be empty
        double gainDb = 0.0;                             // what the master was made with
        limiter::offline::Ride ride;
        double originalLoudness = -100.0, masterLoudness = -100.0;
    };

    Player();
    ~Player() override;

    /** Opens the files; an empty Sources closes them. The place is kept if `keepPlace`. */
    void setSources (const Sources&, bool keepPlace);
    bool isOpen() const noexcept { return fileRate > 0.0; }
    bool hasMaster() const noexcept { return masterIn != nullptr; }
    double rate() const noexcept { return fileRate; }

    void play();
    void stop() noexcept { playing = false; }
    bool isPlaying() const noexcept { return playing; }

    void seek (double seconds);
    double position() const noexcept { return fileRate > 0.0 ? (double) place.load() / fileRate : 0.0; }
    /** Goes round between two instants; equal instants: no loop. */
    void setLoop (double from, double to);

    void setListen (int which) noexcept { listen = which; }
    int listening() const noexcept { return listen; }
    /** Original and master at the same integrated loudness: the louder is turned down. */
    void setEqualLoudness (bool on) noexcept { equal = on; }

    /** The next samples, at the rate of the device. What the callback calls, and the tests. */
    void render (float* left, float* right, int n, double deviceRate) noexcept;

    void audioDeviceIOCallbackWithContext (const float* const*, int, float* const* out, int channels, int n, const juce::AudioIODeviceCallbackContext&) override;
    void audioDeviceAboutToStart (juce::AudioIODevice* device) override { deviceRate = device->getCurrentSampleRate(); }
    void audioDeviceStopped() override {}

    /** Waits until there is something to play. For the tests. */
    bool waitUntilReady (int milliseconds);

private:
    void run() override;
    void pull (float* left, float* right, int n) noexcept;
    void close();

    static constexpr int kFifo = 1 << 16, kFade = 240;
    std::unique_ptr<limiter::offline::WavIn> originalIn, masterIn;
    limiter::offline::Ride ride;
    double fileRate = 0.0;
    float gain = 1.0f, trimOriginal = 1.0f, trimMaster = 1.0f;
    juce::int64 frames = 0, readAt = 0;

    juce::AbstractFifo fifo { kFifo };
    std::array<std::vector<float>, 6> buffer;        // original, master, delta: left and right
    std::vector<juce::int64> places;
    juce::SpinLock lock;                             // held for a moment when the place changes

    std::atomic<juce::int64> seekTo { -1 }, loopFrom { 0 }, loopTo { 0 }, place { 0 };
    std::atomic<bool> playing { false }, equal { true }, ended { false };
    std::atomic<int> listen { original };
    std::atomic<double> deviceRate { 48000.0 };

    std::array<float, 3> weight { 1.0f, 0.0f, 0.0f };
    float volume = 0.0f, leftTrim[2] { 1.0f, 1.0f };
    juce::WindowedSincInterpolator resampler[2];
    std::vector<float> pending[2];
    int pendingCount = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Player)
};

/** An ABX test: X is the original or the master, drawn at random each time, and
    the listener says which. */
class BlindTest
{
public:
    void start() { trials = right = 0; draw(); }
    bool xIsMaster() const noexcept { return hidden; }
    bool answer (bool saysMaster) { const bool ok = saysMaster == hidden; ++trials; right += ok; draw(); return ok; }
    int count() const noexcept { return trials; }
    int correct() const noexcept { return right; }
    /** How often someone who hears nothing would do at least as well. */
    double chance() const noexcept
    {
        double sum = 0.0;
        for (int k = right; k <= trials; ++k) sum += std::exp (std::lgamma (trials + 1.0) - std::lgamma (k + 1.0) - std::lgamma (trials - k + 1.0) - trials * std::log (2.0));
        return juce::jlimit (0.0, 1.0, sum);
    }
private:
    void draw() { hidden = random.nextBool(); }
    juce::Random random { juce::Random::getSystemRandom().nextInt64() };
    bool hidden = false;
    int trials = 0, right = 0;
};
}
