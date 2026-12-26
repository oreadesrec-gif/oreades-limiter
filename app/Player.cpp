#include "Player.h"

namespace app
{
namespace offline = limiter::offline;

Player::Player() : juce::Thread ("Oreades reader")
{
    for (auto& b : buffer) b.resize ((size_t) kFifo);
    places.resize ((size_t) kFifo);
    for (auto& p : pending) p.resize (1 << 16);
}

Player::~Player() { close(); }

void Player::close()
{
    playing = false;
    stopThread (4000);
    const juce::SpinLock::ScopedLockType hold (lock);
    originalIn = nullptr;
    masterIn = nullptr;
    fileRate = 0.0;
    frames = readAt = 0;
    fifo.reset();
    pendingCount = 0;
    volume = 0.0f;
}

void Player::setSources (const Sources& s, bool keepPlace)
{
    const auto at = keepPlace ? place.load() : 0;
    close();
    if (! keepPlace) { loopFrom = loopTo = 0; }
    place = at;
    if (s.original.empty()) return;

    auto o = std::make_unique<offline::WavIn>();
    if (! o->open (s.original).empty()) return;
    std::unique_ptr<offline::WavIn> m;
    if (! s.master.empty())
    {
        m = std::make_unique<offline::WavIn>();
        if (! m->open (s.master).empty() || m->frames != o->frames) m = nullptr;
    }
    const double louder = m != nullptr && s.masterLoudness > -70.0 && s.originalLoudness > -70.0 ? s.masterLoudness - s.originalLoudness : 0.0;
    gain = (float) std::pow (10.0, s.gainDb / 20.0);
    trimMaster   = (float) std::pow (10.0, -juce::jmax (0.0, louder) / 20.0);
    trimOriginal = (float) std::pow (10.0,  juce::jmin (0.0, louder) / 20.0);
    ride = s.ride;
    frames = (juce::int64) o->frames;
    originalIn = std::move (o);
    masterIn = std::move (m);
    ended = false;
    seekTo = juce::jlimit ((juce::int64) 0, juce::jmax ((juce::int64) 0, frames - 1), at);
    for (auto& r : resampler) r.reset();
    fileRate = originalIn->rate;
    startThread();
}

void Player::play()
{
    if (! isOpen()) return;
    if (ended && place >= frames - 1 - kFade) seek (loopTo > loopFrom ? (double) loopFrom / fileRate : 0.0);
    playing = true;
}

void Player::seek (double seconds)
{
    if (! isOpen()) return;
    const auto to = juce::jlimit ((juce::int64) 0, juce::jmax ((juce::int64) 0, frames - 1), (juce::int64) std::llround (seconds * fileRate));
    place = to;
    seekTo = to;
    notify();
}

void Player::setLoop (double from, double to)
{
    if (! isOpen() || to - from < 0.05) { loopFrom = loopTo = 0; return; }
    loopTo = 0;   // never a loop that ends before it starts, even for an instant
    loopFrom = juce::jmax ((juce::int64) 0, (juce::int64) std::llround (from * fileRate));
    loopTo = juce::jmin (frames, (juce::int64) std::llround (to * fileRate));
}

bool Player::waitUntilReady (int milliseconds)
{
    for (int i = 0; i < milliseconds; ++i)
    {
        if (seekTo < 0 && (fifo.getNumReady() > 3 * offline::kBlock || ended)) return true;
        juce::Thread::sleep (1);
    }
    return false;
}

void Player::run()
{
    std::vector<float> ol ((size_t) offline::kBlock), orr (ol), ml (ol), mr (ol);
    while (! threadShouldExit())
    {
        if (const auto to = seekTo.exchange (-1); to >= 0)
        {
            const juce::SpinLock::ScopedLockType hold (lock);
            fifo.reset();
            pendingCount = 0;
            volume = 0.0f;       // comes back in with a short fade
            readAt = to;
            ended = false;
        }
        const auto from = loopFrom.load(), until = loopTo.load();
        const bool looping = until > from;
        if (looping && readAt >= until) readAt = from;
        if (readAt >= frames) { ended = true; wait (10); continue; }
        if (fifo.getFreeSpace() <= offline::kBlock) { wait (10); continue; }

        originalIn->seek ((uint64_t) readAt);
        int n = originalIn->next (ol.data(), orr.data());
        if (n <= 0) { ended = true; wait (10); continue; }
        if (masterIn != nullptr)
        {
            masterIn->seek ((uint64_t) readAt);
            n = juce::jmin (n, masterIn->next (ml.data(), mr.data()));
        }
        if (looping && readAt < until) n = (int) juce::jmin ((juce::int64) n, until - readAt);
        if (n <= 0) { ended = true; wait (10); continue; }

        int s1, n1, s2, n2;
        fifo.prepareToWrite (n, s1, n1, s2, n2);
        for (int i = 0; i < n1 + n2; ++i)
        {
            const auto at = (size_t) (i < n1 ? s1 + i : s2 + i - n1);
            const auto frame = readAt + i;
            float edge = 1.0f;   // a loop comes round without a click
            if (looping) edge = juce::jlimit (0.0f, 1.0f, (float) juce::jmin (frame - from, until - 1 - frame) / (float) kFade);
            const float g = ride.gain.empty() ? gain : gain * ride.at ((uint64_t) frame);
            const float a = ol[(size_t) i], b = orr[(size_t) i];
            buffer[0][at] = a * edge; buffer[1][at] = b * edge;
            if (masterIn != nullptr)
            {
                const float c = ml[(size_t) i], d = mr[(size_t) i];
                buffer[2][at] = c * edge; buffer[3][at] = d * edge;
                buffer[4][at] = (a * g - c) * edge; buffer[5][at] = (b * g - d) * edge;
            }
            else for (size_t k = 2; k < 6; ++k) buffer[k][at] = 0.0f;
            places[at] = frame;
        }
        fifo.finishedWrite (n1 + n2);
        readAt += n1 + n2;
    }
}

/** The mix of the three, at the rate of the file. */
void Player::pull (float* left, float* right, int n) noexcept
{
    std::fill (left, left + n, 0.0f);
    std::fill (right, right + n, 0.0f);
    const bool on = playing;
    if (! on && volume <= 0.0f) return;

    int s1, n1, s2, n2;
    fifo.prepareToRead (n, s1, n1, s2, n2);
    const int which = masterIn != nullptr ? listen.load() : (int) original;
    const float step = 1.0f / (float) kFade;
    const bool matched = equal && masterIn != nullptr;
    const float trims[3] { matched ? trimOriginal : 1.0f, matched ? trimMaster : 1.0f, matched ? trimMaster : 1.0f };
    const auto towards = [step] (float now, float goal) { return now < goal ? juce::jmin (goal, now + step) : juce::jmax (goal, now - step); };
    for (int i = 0; i < n1 + n2; ++i)
    {
        const auto at = (size_t) (i < n1 ? s1 + i : s2 + i - n1);
        volume = towards (volume, on ? 1.0f : 0.0f);
        leftTrim[0] = towards (leftTrim[0], trims[0]);
        leftTrim[1] = towards (leftTrim[1], trims[1]);
        float l = 0.0f, r = 0.0f;
        for (size_t k = 0; k < 3; ++k)
        {
            weight[k] = towards (weight[k], (int) k == which ? 1.0f : 0.0f);
            if (weight[k] <= 0.0f) continue;
            const float w = weight[k] * leftTrim[k == 0 ? 0 : 1];
            l += w * buffer[2 * k][at];
            r += w * buffer[2 * k + 1][at];
        }
        left[i] = l * volume;
        right[i] = r * volume;
        place = places[at];
    }
    fifo.finishedRead (n1 + n2);
    if (n1 + n2 < n && ended) { playing = false; volume = 0.0f; }
}

void Player::render (float* left, float* right, int n, double rateOut) noexcept
{
    std::fill (left, left + n, 0.0f);
    std::fill (right, right + n, 0.0f);
    const juce::SpinLock::ScopedTryLockType hold (lock);
    if (! hold.isLocked() || fileRate <= 0.0 || rateOut <= 0.0) return;
    if (std::abs (fileRate - rateOut) < 0.5) { pull (left, right, n); return; }

    // The device does not run at the rate of the file.
    const double ratio = fileRate / rateOut;
    for (int done = 0; done < n;)
    {
        const int now = juce::jmin (n - done, 512);
        const int wanted = juce::jmin ((int) pending[0].size(), (int) std::ceil (now * ratio) + 8);
        if (pendingCount < wanted)
        {
            pull (pending[0].data() + pendingCount, pending[1].data() + pendingCount, wanted - pendingCount);
            pendingCount = wanted;
        }
        int used = 0;
        for (int c = 0; c < 2; ++c) used = resampler[c].process (ratio, pending[c].data(), (c == 0 ? left : right) + done, now);
        used = juce::jmin (used, pendingCount);
        for (auto& p : pending) std::copy (p.begin() + used, p.begin() + pendingCount, p.begin());
        pendingCount -= used;
        done += now;
    }
}

void Player::audioDeviceIOCallbackWithContext (const float* const*, int, float* const* out, int channels, int n, const juce::AudioIODeviceCallbackContext&)
{
    if (channels >= 2 && out[0] != nullptr && out[1] != nullptr)
    {
        render (out[0], out[1], n, deviceRate);
        for (int c = 2; c < channels; ++c) if (out[c] != nullptr) std::fill (out[c], out[c] + n, 0.0f);
    }
    else for (int c = 0; c < channels; ++c) if (out[c] != nullptr) std::fill (out[c], out[c] + n, 0.0f);
}
}
