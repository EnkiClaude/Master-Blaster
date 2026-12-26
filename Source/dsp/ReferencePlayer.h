#pragma once
#include "Loudness.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// Reference playback: hear the reference track at the same loudness as the master, with one switch.
// Monitoring only (like the streaming preview): it replaces what you hear, never what is measured.
namespace mb
{
struct ReferenceTrack
{
    std::vector<float> l, r;      // the decoded audio at its own sample rate (r == l for mono files)
    double sampleRate = 44100.0;
    double integratedLufs = -150.0;
    std::string name;

    size_t length() const noexcept { return l.size(); }

    // BS.1770 integrated loudness of the whole track (call after filling l / r, off the audio thread).
    void measureLoudness()
    {
        LoudnessMeter m;
        m.prepare (sampleRate);
        for (size_t i = 0; i < l.size(); ++i) m.process (l[i], r[i]);
        integratedLufs = m.getIntegrated();
    }
};

// Hands a track from the message thread to the audio thread without locks, and frees replaced
// tracks on the message thread only, once the audio thread can no longer be using them.
class ReferenceSlot
{
public:
    ~ReferenceSlot() { delete current.load(); }

    // Message thread.
    void publish (std::unique_ptr<ReferenceTrack> t)
    {
        auto* old = current.exchange (t.release(), std::memory_order_acq_rel);
        if (old != nullptr) retired.push_back ({ std::unique_ptr<ReferenceTrack> (old), blocks.load (std::memory_order_acquire) });
    }
    void clear() { publish (nullptr); }

    // Message thread, from a timer: frees tracks the audio thread has finished with
    // (two block boundaries since they were replaced).
    void collectGarbage()
    {
        const auto now = blocks.load (std::memory_order_acquire);
        retired.erase (std::remove_if (retired.begin(), retired.end(), [now] (const Retired& r) { return now >= r.stamp + 2; }),
                       retired.end());
    }
    size_t pendingFrees() const noexcept { return retired.size(); }
    bool hasTrack() const noexcept { return current.load (std::memory_order_acquire) != nullptr; }
    const ReferenceTrack* peek() const noexcept { return current.load (std::memory_order_acquire); } // message thread: for display

    // Audio thread: take the track at the start of a block, call blockDone() at the end.
    const ReferenceTrack* acquire() const noexcept { return current.load (std::memory_order_acquire); }
    void blockDone() noexcept { blocks.fetch_add (1, std::memory_order_acq_rel); }

private:
    struct Retired { std::unique_ptr<ReferenceTrack> track; uint64_t stamp; };
    std::atomic<ReferenceTrack*> current { nullptr };
    std::atomic<uint64_t> blocks { 0 };
    std::vector<Retired> retired;
};

class ReferencePlayer
{
public:
    static constexpr double kFadeMs = 20.0;

    void prepare (double sr) noexcept
    {
        sampleRate = sr;
        fadeStep = 1.0 / std::max (1.0, kFadeMs * 0.001 * sr);
        gainCoef = std::exp (-1.0 / (0.05 * sr)); // 50 ms gain glide
        reset();
    }
    void reset() noexcept { mix = 0.0; pos = 0.0; gain = gainTarget; }

    void setActive (bool a) noexcept { active = a; }
    bool isAudible() const noexcept { return mix > 0.0; }
    double getPositionSeconds (const ReferenceTrack& t) const noexcept { return pos / t.sampleRate; }

    // gainDb: loudness match (master loudness - reference loudness), already including any streaming preview gain.
    // hostSample >= 0 with hostPlaying: the reference follows the song position (looping); otherwise it free-runs.
    template <typename T>
    void process (T* L, T* R, int n, const ReferenceTrack* t, double gainDb, int64_t hostSample, bool hostPlaying) noexcept
    {
        const double target = active && t != nullptr && t->length() > 4 ? 1.0 : 0.0;
        if (mix == 0.0 && target == 0.0) return; // bit-exact when off
        if (t == nullptr || t->length() <= 4) { mixToZero (L, R, n); return; }

        gainTarget = std::pow (10.0, std::clamp (gainDb, -30.0, 30.0) / 20.0);
        if (mix == 0.0) gain = gainTarget; // starting from silence: no glide needed
        const double len = (double) t->length();
        const double ratio = t->sampleRate / sampleRate;
        if (hostSample >= 0 && hostPlaying) pos = std::fmod ((double) hostSample * ratio, len);
        for (int i = 0; i < n; ++i)
        {
            if (mix != target) mix = target > mix ? std::min (target, mix + fadeStep) : std::max (target, mix - fadeStep);
            gain = gainTarget + (gain - gainTarget) * gainCoef;
            const double g = gain * mix;
            const double rl = sample (t->l, pos), rr = sample (t->r, pos);
            L[i] = (T) ((double) L[i] * (1.0 - mix) + rl * g);
            if (R != L) R[i] = (T) ((double) R[i] * (1.0 - mix) + rr * g);
            pos += ratio;
            if (pos >= len) pos -= len;
        }
    }

private:
    template <typename T>
    void mixToZero (T* L, T* R, int n) noexcept
    {
        // The track vanished while audible: fade the master back in (the reference part is silent).
        for (int i = 0; i < n; ++i)
        {
            mix = std::max (0.0, mix - fadeStep);
            L[i] = (T) ((double) L[i] * (1.0 - mix));
            if (R != L) R[i] = (T) ((double) R[i] * (1.0 - mix));
        }
    }

    // 4-point, 3rd-order Hermite interpolation, wrapping around the loop.
    static double sample (const std::vector<float>& x, double p) noexcept
    {
        const size_t n = x.size();
        const size_t i1 = (size_t) p;
        const double f = p - (double) i1;
        const size_t i0 = (i1 + n - 1) % n, i2 = (i1 + 1) % n, i3 = (i1 + 2) % n;
        const double y0 = x[i0], y1 = x[i1 % n], y2 = x[i2], y3 = x[i3];
        const double c1 = 0.5 * (y2 - y0);
        const double c2 = y0 - 2.5 * y1 + 2.0 * y2 - 0.5 * y3;
        const double c3 = 0.5 * (y3 - y0) + 1.5 * (y1 - y2);
        return ((c3 * f + c2) * f + c1) * f + y1;
    }

    double sampleRate = 48000.0, fadeStep = 0.001, gainCoef = 0.999;
    double mix = 0.0, pos = 0.0, gain = 1.0, gainTarget = 1.0;
    bool active = false;
};
} // namespace mb
