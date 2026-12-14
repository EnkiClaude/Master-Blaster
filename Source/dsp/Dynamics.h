#pragma once
#include "Common.h"
#include "Oversampling.h"

namespace mb
{
// Feed-forward log-domain compressor: a soft-knee gain computer followed by a
// smooth branching peak detector on the gain-reduction signal (Giannoulis,
// Massberg & Reiss, "Digital Dynamic Range Compressor Design", JAES 2012).
// It gives clean attack and release with no release-time drift and none of the
// pumping a level detector placed before the gain computer causes.
class Compressor
{
public:
    void prepare (double sr) { sampleRate = sr; reset(); }
    void reset() { yL = yF = yS = 0.0; rmsState = 0.0; }

    void setParams (double thresholdDb, double ratio, double kneeDb, double attackMs, double releaseMs,
                    double rmsMs = 0.0, bool programDependentRelease = false) noexcept
    {
        thr = thresholdDb;
        slope = 1.0 - 1.0 / std::max (1.0, ratio);
        knee = std::max (0.0, kneeDb);
        aA = msToCoef (attackMs, sampleRate);
        aR = msToCoef (releaseMs, sampleRate);
        aRms = msToCoef (rmsMs, sampleRate);
        autoRel = programDependentRelease;
        // Program-dependent ("auto") release uses two envelopes:
        //   fast: normal attack, release at 1/3 of the setting, so transients recover quickly;
        //   slow: 15x slower attack and 4x slower release, so it tracks the sustained level.
        // The gain reduction is the larger of the two. A drum hit dips briefly and
        // comes straight back, while a dense passage settles into steady reduction
        // instead of pumping.
        aRFast = msToCoef (releaseMs / 3.0, sampleRate);
        aASlow = msToCoef (attackMs * 15.0 + 50.0, sampleRate);
        aRSlow = msToCoef (releaseMs * 4.0, sampleRate);
    }

    // Static curve: gain reduction in dB (>= 0) for an input level in dB.
    double staticReduction (double xdb) const noexcept
    {
        const double over = xdb - thr;
        if (knee > 0.0 && 2.0 * std::abs (over) <= knee)
        {
            const double t = over + knee * 0.5;
            return slope * t * t / (2.0 * knee);
        }
        return over > 0.0 ? slope * over : 0.0;
    }

    // Takes the linear detector input (the stereo-linked peak) and returns the linear gain.
    inline double process (double detector) noexcept
    {
        double level = std::abs (detector);
        if (aRms > 0.0)
        {
            rmsState = undenorm (level * level + (rmsState - level * level) * aRms);
            level = std::sqrt (rmsState * 2.0); // a sine's RMS reads as its peak, so thresholds stay comparable
        }
        const double xL = staticReduction (gainToDb (level, -200.0));
        if (! autoRel)
        {
            yL = xL > yL ? aA * yL + (1.0 - aA) * xL : aR * yL + (1.0 - aR) * xL;
            yL = undenorm (yL);
        }
        else
        {
            yF = xL > yF ? aA * yF + (1.0 - aA) * xL : aRFast * yF + (1.0 - aRFast) * xL;
            yS = xL > yS ? aASlow * yS + (1.0 - aASlow) * xL : aRSlow * yS + (1.0 - aRSlow) * xL;
            yF = undenorm (yF); yS = undenorm (yS);
            yL = std::max (yF, yS);
        }
        lastGain = std::exp (-yL * 0.11512925464970229); // dB -> linear
        return lastGain;
    }

    double getReductionDb() const noexcept { return yL; }
    double getLastGain() const noexcept { return lastGain; }

private:
    double sampleRate = 44100.0;
    double lastGain = 1.0;
    double thr = 0.0, slope = 0.0, knee = 6.0;
    double aA = 0.0, aR = 0.0, aRms = 0.0, aRFast = 0.0, aASlow = 0.0, aRSlow = 0.0;
    bool autoRel = false;
    double yL = 0.0, yF = 0.0, yS = 0.0, rmsState = 0.0;
};

// Monotonic-deque sliding-window minimum (O(1) amortised per sample).
class SlidingMin
{
public:
    void prepare (int maxLen)
    {
        cap = (size_t) maxLen + 2;
        vals.assign (cap, 1.0);
        idx.assign (cap, 0);
        setLength (maxLen);
    }
    void setLength (int len) { length = (long long) std::max (1, len); reset(); }
    void reset() { head = tail = 0; count = 0; n = 0; }

    inline double process (double v) noexcept
    {
        // Remove entries that can no longer be the minimum.
        while (count > 0 && vals[back()] >= v) { tail = (tail + cap - 1) % cap; --count; }
        vals[tail] = v; idx[tail] = n; tail = (tail + 1) % cap; ++count;
        // Remove the entry that has left the window.
        while (idx[head] <= n - length) { head = (head + 1) % cap; --count; }
        ++n;
        return vals[head];
    }

private:
    size_t back() const noexcept { return (tail + cap - 1) % cap; }
    std::vector<double> vals;
    std::vector<long long> idx;
    size_t cap = 0, head = 0, tail = 0, count = 0;
    long long length = 1, n = 0;
};

// Moving average over a ring buffer. The running sum is rebuilt exactly every
// `length` samples, so floating-point drift cannot build up.
class BoxFilter
{
public:
    void prepare (int maxLen) { buf.assign ((size_t) maxLen + 1, 1.0); setLength (maxLen); }
    void setLength (int len) { length = std::clamp (len, 1, (int) buf.size()); reset(); }
    void reset() { std::fill (buf.begin(), buf.end(), 1.0); sum = (double) length; pos = 0; }

    inline double process (double v) noexcept
    {
        sum += v - buf[(size_t) pos];
        buf[(size_t) pos] = v;
        if (++pos >= length)
        {
            pos = 0;
            double s = 0.0;
            for (int i = 0; i < length; ++i) s += buf[(size_t) i];
            sum = s;
        }
        return sum / length;
    }

private:
    std::vector<double> buf;
    double sum = 1.0;
    int length = 1, pos = 0;
};

// Transparent lookahead true-peak brickwall limiter.
//
// For each sample and channel, the detector computes the gain needed to keep
// the interpolated true peak under the ceiling. Stereo Link blends each
// channel's own requirement with the linked (louder channel's) one. The gain
// then goes through:
//   instant attack with a release envelope (see Style below),
//   a sliding minimum over the lookahead window (hold), and
//   two cascaded moving averages whose lengths add up to the window + 1.
// The boxes give a smooth S-shaped attack ramp. Holding over the same window
// they average means the gain has reached its target by the time the delayed
// audio sample arrives, so the limiter does not overshoot (see the Signalsmith
// Audio limiter write-up for the same construction).
//
// Transients: a second, much shorter ramp (delayed so it ends on the same
// sample) is blended in. Both ramps reach the required gain at the peak, so any
// blend of them does too: the ceiling still holds, but less of the attack ahead
// of a drum hit is turned down.
//
// Styles (release behaviour):
//   Classic      the v1.0-1.6 release: one stage, program-dependent when Auto Rel is on.
//   Clean        release hold: the deepest reduction of the last 30 ms is held
//                before the release starts. That spans a whole cycle of any bass
//                note, so the gain stops rippling with the waveform (much less
//                low-frequency distortion).
//   Punchy       shorter hold, faster recovery and a shorter attack ramp: more impact.
//   Loud         very short hold, fastest recovery: loudest and densest.
class TruePeakLimiter
{
public:
    enum Style { classic = 0, clean, punchy, loud };

    void prepare (double sr, double maxLookaheadMs)
    {
        sampleRate = sr;
        maxLen = std::max (2, (int) std::ceil (maxLookaheadMs * 0.001 * sr) + 1);
        for (auto& ch : chans)
        {
            ch.main.prepare (maxLen);
            ch.fast.prepare (maxLen);
            ch.relHold.prepare ((int) std::ceil (kMaxHoldMs * 0.001 * sr) + 1);
        }
        for (auto& d : delay) d.prepare (maxLen + TruePeakDetector::kDelay + 2);
        slowCoef = msToCoef (400.0, sr);
        setLookahead (maxLookaheadMs);
        updateStyleCoefs();
    }

    void setLookahead (double ms)
    {
        lookLen = std::clamp ((int) std::round (ms * 0.001 * sampleRate), 2, maxLen - 1);
        const int shortLen = std::clamp ((int) std::round (kShortRampMs * 0.001 * sampleRate), 2, lookLen);
        for (auto& ch : chans)
        {
            ch.main.setLength (lookLen, 0);
            ch.fast.setLength (shortLen, lookLen - shortLen);
        }
        for (auto& d : delay) d.setDelay (getLatency());
        reset();
    }

    int getLatency() const noexcept { return (live ? 0 : TruePeakDetector::kDelay) + lookLen - 1; }

    // Live mode: detect sample peaks on the current sample (no inter-sample
    // detector delay), for the lowest possible latency. Call setLookahead() after.
    void setLive (bool shouldBeLive) noexcept { live = shouldBeLive; }

    void setParams (double ceilingDb, double releaseMs, bool autoRelease, bool truePeak) noexcept
    {
        ceiling = dbToGain (ceilingDb);
        // The detectors only need to resolve peaks that could reach the ceiling (after the +0.06 dB margin).
        for (auto& t : tp) t.setSkipBelow (ceiling / 1.007 * 0.999);
        relCoefBase = releaseMs;
        autoRel = autoRelease;
        tpOn = truePeak;
    }

    // style: Style; link: 0..1 (1 = fully linked); transients: 0..1.
    void setCharacter (int newStyle, double newLink, double newTransients) noexcept
    {
        newStyle = std::clamp (newStyle, 0, 3);
        if (newStyle != style) { style = newStyle; coefsDirty = true; }
        link = std::clamp (newLink, 0.0, 1.0);
        transients = std::clamp (newTransients, 0.0, 1.0);
    }

    void reset()
    {
        for (auto& ch : chans)
        {
            ch.env = 1.0; ch.slowGr = 0.0;
            ch.main.reset(); ch.fast.reset(); ch.relHold.reset();
        }
        for (auto& d : delay) d.reset();
        for (auto& t : tp) t.reset();
        grDb = 0.0;
    }

    inline void process (double& l, double& r) noexcept
    {
        if (coefsDirty) updateStyleCoefs();

        // Peak detection (the true-peak estimate lags the input by kDelay samples).
        double pl, pr;
        if (live) { pl = std::abs (l); pr = std::abs (r); }
        else if (tpOn) { pl = tp[0].process (l) * 1.007; pr = tp[1].process (r) * 1.007; } // +0.06 dB covers the detector's residual error (< 0.05 dB to 0.45 fs)
        else
        {
            // Sample-peak mode: use the same alignment as the true-peak path.
            pl = std::abs (tpDelay[0].process (l)); pr = std::abs (tpDelay[1].process (r));
        }

        const double peak = std::max (pl, pr);
        const double linked = peak > ceiling ? ceiling / peak : 1.0;

        double gl, gr;
        if (link < 1.0 && wasLinked) chans[1] = chans[0]; // unlinking: the right channel starts from the shared state (same-size copies, no allocation)
        wasLinked = link >= 1.0;
        if (link >= 1.0)
        {
            // Fully linked: both channels get the same gain, from one gain path.
            gl = gr = gainFor (chans[0], linked);
        }
        else
        {
            // Blend each channel's own requirement with the linked one, in dB
            // (a weighted geometric mean). Both are at or below the channel's own
            // requirement, so the ceiling still holds.
            const double ol = pl > ceiling ? ceiling / pl : 1.0, orr = pr > ceiling ? ceiling / pr : 1.0;
            const double reqL = (ol == linked) ? ol : std::exp ((1.0 - link) * std::log (ol) + link * std::log (linked));
            const double reqR = (orr == linked) ? orr : std::exp ((1.0 - link) * std::log (orr) + link * std::log (linked));
            gl = gainFor (chans[0], std::min (reqL, ol));
            gr = gainFor (chans[1], std::min (reqR, orr));
        }

        const double dl = delay[0].process (l), dr = delay[1].process (r);
        l = dl * gl;
        r = dr * gr;
        grDb = -gainToDb (std::min (gl, gr), -100.0);
    }

    double getReductionDb() const noexcept { return grDb; }

private:
    static constexpr double kShortRampMs = 0.35, kMaxHoldMs = 30.0;

    // Hold + two moving averages, optionally fed through a delay so a short
    // ramp ends on the same sample as the full-length one.
    struct Ramp
    {
        void prepare (int maxL) { hold.prepare (maxL); box1.prepare (maxL); box2.prepare (maxL); pre.prepare (maxL + 1); }
        void setLength (int len, int preDelay)
        {
            hold.setLength (len);
            // B1 + B2 = L + 1
            const int b1 = (len + 1) / 2;
            box1.setLength (b1);
            box2.setLength (len + 1 - b1);
            pre.setDelay (preDelay);
        }
        void reset() { hold.reset(); box1.reset(); box2.reset(); pre.reset(); }
        inline double process (double env) noexcept { return box2.process (box1.process (hold.process (pre.process (env)))); }

        SlidingMin hold;
        BoxFilter box1, box2;
        DelayLine pre;
    };

    struct Channel
    {
        double env = 1.0, slowGr = 0.0;
        Ramp main, fast;
        SlidingMin relHold;
    };

    inline double gainFor (Channel& ch, double required) noexcept
    {
        double envNow;
        if (style == classic || ! autoRel)
        {
            // Release: attack is instant here, because the hold and boxes shape it.
            if (required < ch.env) ch.env = required;
            else
            {
                double relMs = relCoefBase * (style == classic ? 1.0 : fastMul);
                if (autoRel)
                {
                    // Program-dependent: isolated transients recover fast, while sustained
                    // reduction (dense material) recovers slower so the limiter neither pumps nor distorts.
                    relMs *= 1.0 + std::min (ch.slowGr, 6.0) * 1.5;
                }
                const double c = msToCoef (relMs, sampleRate);
                ch.env = required + (ch.env - required) * c;
            }
            envNow = ch.env;
        }
        else
        {
            // Release hold: start releasing only once no deeper reduction has
            // been needed for the hold time, then release program-dependently.
            const double held = ch.relHold.process (required);
            if (held < ch.env) ch.env = held;
            else
            {
                const double relMs = relCoefBase * fastMul * (1.0 + std::min (ch.slowGr, 6.0) * autoScale);
                ch.env = held + (ch.env - held) * msToCoef (relMs, sampleRate);
            }
            envNow = ch.env;
        }
        const double envDb = -gainToDb (envNow, -100.0);
        ch.slowGr = envDb + (ch.slowGr - envDb) * slowCoef;

        const double g = ch.main.process (envNow);
        // The short ramp always runs, so it is ready the moment Transients is turned up.
        const double gf = ch.fast.process (envNow);
        const double t = std::min (1.0, transients + styleTransients);
        if (t <= 0.0) return g;
        // Geometric blend: both ramps are at or below the required gain at every peak, so the blend is too.
        return std::exp ((1.0 - t) * std::log (std::max (g, 1.0e-9)) + t * std::log (std::max (gf, 1.0e-9)));
    }

    void updateStyleCoefs() noexcept
    {
        coefsDirty = false;
        // release-hold time, release multiplier, program-dependence, extra transients
        struct S { double holdMs, fast, autoS, trans; };
        static constexpr S table[4] = {
            {  0.0, 1.0,  1.5, 0.0 },  // classic (its own path)
            { 30.0, 1.0,  1.5, 0.0 },  // clean
            { 10.0, 0.6,  1.0, 0.3 },  // punchy
            {  3.0, 0.35, 0.6, 0.0 },  // loud
        };
        const auto& st = table[style];
        fastMul = st.fast; autoScale = st.autoS; styleTransients = st.trans;
        const int holdLen = std::max (1, (int) std::round (st.holdMs * 0.001 * sampleRate));
        for (auto& ch : chans) ch.relHold.setLength (holdLen);
    }

    double sampleRate = 44100.0;
    int maxLen = 2, lookLen = 2;
    Channel chans[2];
    DelayLine delay[2];
    struct TpDelay
    {
        DelayLine d;
        TpDelay() { d.prepare (TruePeakDetector::kDelay + 1); d.setDelay (TruePeakDetector::kDelay); }
        double process (double x) noexcept { return d.process (x); }
    } tpDelay[2];
    TruePeakDetector tp[2];
    double ceiling = 1.0, relCoefBase = 100.0;
    bool autoRel = true, tpOn = true, live = false, coefsDirty = true, wasLinked = true;
    int style = classic;
    double link = 1.0, transients = 0.0;
    double fastMul = 1.0, autoScale = 1.5, styleTransients = 0.0;
    double slowCoef = 0.999, grDb = 0.0;
};
} // namespace mb
