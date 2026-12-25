#pragma once
// Multiband pre-limiter (see docs/notes/multiband-limiting.md).
//
// Splits the driven signal into three bands (LR4, phase-coherent: the bands
// sum to an allpass of the input, flat in magnitude) and limits each band on
// its own with the same lookahead limiter the output stage uses. A loud kick
// is then turned down in the low band only, instead of ducking the hi-hats and
// vocal with it. The wideband true-peak limiter after this stage still
// guarantees the ceiling; this stage only decides which band gives way.
//
// Band ceilings sit a little above the output ceiling, by an offset that the
// Amount control lowers: at 0 % the bands only catch peaks well over the
// ceiling, at 100 % they do most of the work.
#include "Dynamics.h"
#include "Filters.h"
#include <array>

namespace mb
{
class MultibandLimiter
{
public:
    static constexpr int kBands = 3;

    void prepare (double sr, double maxLookaheadMs)
    {
        sampleRate = sr;
        for (auto& l : lim) { l.prepare (sr, maxLookaheadMs); l.setCharacter (TruePeakLimiter::clean, 1.0, 0.0); }
        envRel = msToCoef (40.0, sr);
        setCrossovers (lowHz, highHz);
        reset();
    }

    void setLookahead (double ms) { for (auto& l : lim) l.setLookahead (ms); }
    int getLatency() const noexcept { return lim[0].getLatency(); }

    void setCrossovers (double lo, double hi) noexcept
    {
        lowHz = lo; highHz = std::max (hi, lo * 2.0);
        for (auto& x : xLow) x.setup (lowHz, sampleRate);
        for (auto& x : xHigh) x.setup (highHz, sampleRate);
        for (auto& a : apLow) a.setup (highHz, sampleRate);
    }

    // ceilingDb: the output ceiling. amount 0..1. link: the limiter's stereo link.
    void setParams (double ceilingDb, double amountIn, double releaseMsIn, bool autoReleaseIn, double link) noexcept
    {
        ceiling = dbToGain (ceilingDb);
        amount = std::clamp (amountIn, 0.0, 1.0);
        releaseMs = releaseMsIn; autoRelease = autoReleaseIn;
        for (auto& l : lim) l.setCharacter (TruePeakLimiter::clean, link, 0.0);
        updateCeilings();
    }

    void reset()
    {
        for (auto& x : xLow) x.reset();
        for (auto& x : xHigh) x.reset();
        for (auto& a : apLow) a.reset();
        for (auto& l : lim) l.reset();
        env.fill (0.0); counter = 0;
    }

    inline void process (double& l, double& r) noexcept
    {
        std::array<double, kBands> bl, br;
        split (0, l, bl);
        split (1, r, br);
        // Each band's recent peak level (instant attack, 40 ms release), before limiting.
        for (int b = 0; b < kBands; ++b)
        {
            const double p = std::max (std::abs (bl[(size_t) b]), std::abs (br[(size_t) b]));
            env[(size_t) b] = p > env[(size_t) b] ? p : p + (env[(size_t) b] - p) * envRel;
        }
        if (++counter >= kUpdate) { counter = 0; updateCeilings(); }
        double ol = 0.0, orr = 0.0;
        for (int b = 0; b < kBands; ++b)
        {
            lim[(size_t) b].process (bl[(size_t) b], br[(size_t) b]);
            ol += bl[(size_t) b]; orr += br[(size_t) b];
        }
        l = ol; r = orr;
    }

    double getBandReductionDb (int b) const noexcept { return lim[(size_t) b].getReductionDb(); }

private:
    inline void split (int ch, double x, std::array<double, kBands>& out) noexcept
    {
        double low, rest, mid, high;
        xLow[(size_t) ch].process (x, low, rest);
        xHigh[(size_t) ch].process (rest, mid, high);
        out[0] = apLow[(size_t) ch].process (low); // keeps the low band in phase with mid + high
        out[1] = mid; out[2] = high;
    }

    // Band ceilings. Every band has a fixed one a little above the output ceiling
    // (+3 dB at 0 %, -1 dB at 100 %). The band that is currently loudest also gets
    // a ceiling that leaves room for what the other bands are doing, so their sum
    // fits under the output ceiling and the output limiter has little left to do.
    // Amount blends that allocation in (in dB). It is never set below -12 dB of the
    // ceiling, so a band can't be squashed to nothing.
    void updateCeilings() noexcept
    {
        const double fixedDb = gainToDb (ceiling) + 3.0 - 2.0 * amount;
        int loud = 0;
        for (int b = 1; b < kBands; ++b) if (env[(size_t) b] > env[(size_t) loud]) loud = b;
        // The other bands count at the level they will have after their own limiters.
        const double fixedGain = dbToGain (fixedDb);
        double others = 0.0;
        for (int b = 0; b < kBands; ++b) if (b != loud) others += std::min (env[(size_t) b], fixedGain);
        // Only a band that is louder than all the others together is treated as the one
        // causing the peaks (otherwise the material is broadband and gets the fixed ceilings).
        const bool dominant = env[(size_t) loud] > others;
        const double roomDb = gainToDb (std::max (ceiling - others, ceiling * 0.5));
        for (int b = 0; b < kBands; ++b)
        {
            const double db = (b == loud && dominant) ? std::min (fixedDb, fixedDb + amount * (roomDb - fixedDb)) : fixedDb;
            lim[(size_t) b].setParams (db, releaseMs, autoRelease, false);
        }
    }

    static constexpr int kUpdate = 16;
    double sampleRate = 48000.0, lowHz = 120.0, highHz = 5000.0;
    double ceiling = 0.89, amount = 0.5, releaseMs = 80.0, envRel = 0.999;
    bool autoRelease = true;
    std::array<double, kBands> env {};
    int counter = 0;
    std::array<LR4Crossover, 2> xLow, xHigh;
    std::array<LR4Allpass, 2> apLow;
    std::array<TruePeakLimiter, kBands> lim;
};
} // namespace mb
