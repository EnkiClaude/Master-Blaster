#pragma once
// The complete Master Blaster signal chain, independent of any plugin framework
// so the test suite can run it directly.
//
//  in gain -> EQ (low cut + 4 matched bands; stereo / mid / side) -> match EQ (10 bands)
//  -> stereo (width, mono bass)
//  -> 3-band compressor (stereo / mid / side) -> 2-band dynamic EQ -> glue compressor
//  -> saturator (8x oversampled) -> drive -> soft clipper (8x oversampled) -> true-peak limiter
//  -> compare (level-matched bypass / delta) -> monitor (mono / side) -> dither
//
// The eight effects (EQ ... Clipper) run in a user-defined order, and each one
// can be used twice: chain slots 0-7 are the first copies, 8-15 the second
// copies. The second copies live in a secondary MasterChain that only supplies
// modules. Match EQ is single-copy, since its Learn controls belong to the analyzer.
//
// Everything runs in double precision.
#include "Common.h"
#include "Filters.h"
#include "Oversampling.h"
#include "Dynamics.h"
#include "MultibandLimiter.h"
#include "LowEnd.h"
#include "Loudness.h"
#include "MatchEq.h"
#include <array>
#include <memory>
#include <mutex>
#include <cstring>
#include <type_traits>
#include <vector>

namespace mb
{
// The reorderable modules. The input trim comes first; the drive, limiter,
// meters, compare/monitor and dither always come last (the limiter must be
// the final stage to guarantee the true-peak ceiling).
enum ChainModule { modEq = 0, modMatch, modStereo, modMulti, modDynEq, modGlue, modSat, modClip, kNumModules };
constexpr int kMaxSlots = 2 * kNumModules;            // slot id = module + kNumModules * copy
inline int moduleOfSlot (int slot) noexcept { return slot % kNumModules; }
inline bool isSecondCopy (int slot) noexcept { return slot >= kNumModules; }
inline bool slotAllowed (int slot) noexcept { return slot >= 0 && slot < kMaxSlots && slot != modMatch + kNumModules; }

inline const char* moduleName (int m)
{
    static const char* names[] { "EQ", "Match EQ", "Stereo", "Multiband", "Dynamic EQ", "Glue Comp", "Saturate", "Clipper" };
    return (m >= 0 && m < kNumModules) ? names[m] : "?";
}

struct ChainParams
{
    // Processing order: the first orderCount entries of `order` are the modules in
    // the chain, in order. A module that isn't listed is removed (it doesn't process).
    std::array<int, kMaxSlots> order { modEq, modMatch, modStereo, modMulti, modDynEq, modGlue, modSat, modClip };
    int orderCount = kNumModules;
    int listen = -1;          // slot to solo ("hear only what this effect changes"), or -1
    bool liveMode = false;    // lowest latency: sample-peak limiter at 0.5 ms, no oversampling
    bool dcFilter = true;     // 3 Hz DC removal before the drive

    double inputGainDb = 0.0;

    bool eqOn = true;
    bool lowCutOn = true;     double lowCutHz = 25.0;
    int lowCutSlope = 0;      // 0 = 24 dB/oct (Butterworth), 1 = 12 dB/oct (less low-end phase shift)
    double lowShelfHz = 90.0,  lowShelfDb = 0.0;
    double lowMidHz = 300.0,   lowMidDb = 0.0,  lowMidQ = 0.7;
    double highMidHz = 3000.0, highMidDb = 0.0, highMidQ = 0.7;
    double highShelfHz = 12000.0, highShelfDb = 0.0;
    int eqMode = 0;           // 0 stereo, 1 mid only, 2 side only

    bool matchOn = false;
    double matchAmount = 0.5;                   // 0..1 of the fitted correction
    std::array<double, MatchEq::kBands> matchGainsDb {};

    bool stereoOn = true;
    double width = 1.0;       // 0 = mono, 1 = unchanged, 2 = double side
    bool monoBassOn = true;   double monoBassHz = 120.0;
    // Per-band side level (1 = unchanged) around fixed crossovers at kWidthXoLowHz / kWidthXoHighHz.
    std::array<double, 3> bandWidth { 1.0, 1.0, 1.0 };
    bool safeWidth = false;   // pull added width back when the output would go out of phase (correlation < 0)

    bool mbOn = false;
    double xoverLowHz = 150.0, xoverHighHz = 3500.0;
    std::array<double, 3> bandThreshDb { -20.0, -20.0, -20.0 };
    std::array<double, 3> bandRatio { 1.5, 1.5, 1.5 };
    std::array<double, 3> bandGainDb { 0.0, 0.0, 0.0 };
    double mbAttackMs = 20.0, mbReleaseMs = 160.0;
    int mbMode = 0;           // 0 stereo, 1 mid only, 2 side only

    bool dynOn = false;
    std::array<double, 2> dynHz { 250.0, 3200.0 }, dynQ { 1.5, 2.0 }, dynThreshDb { -24.0, -24.0 }, dynRangeDb { -4.0, -4.0 };
    double dynAttackMs = 5.0, dynReleaseMs = 120.0;
    std::array<int, 2> dynMode { 0, 0 };          // per band: 0 stereo, 1 mid only, 2 side only
    std::array<bool, 2> dynBelow { false, false }; // per band: false = cut above threshold, true = boost below (by |range|)
    std::array<int, 2> dynShape { 0, 0 };          // per band: DynamicBand::Shape (bell, low shelf, high shelf)
    std::array<double, 2> dynDetectOct { 0.0, 0.0 }; // per band: detector frequency offset in octaves (0 = the band itself)

    bool compOn = true;
    double compThreshDb = -18.0, compRatio = 2.0, compAttackMs = 30.0, compReleaseMs = 250.0;
    double compKneeDb = 6.0, compMakeupDb = 0.0, compMix = 1.0, compScHpfHz = 90.0;
    bool compAutoRelease = false, compAutoMakeup = false;
    int compStyle = 0;        // Compressor::Style: 0 Classic, 1 Smooth, 2 Punch

    bool satOn = false;
    double satDriveDb = 3.0, satWarmth = 0.0, satMix = 1.0;

    bool clipOn = false;
    double clipLevelDb = 0.0;  // clip threshold relative to the limiter ceiling
    double clipSoftness = 0.5; // 0 = hard clip, 1 = widest knee
    int clipCurve = 0;         // knee shape: 0 smooth (tanh), 1 firm (cubic), 2 warm (arctan)
    double clipAsym = 0.0;     // 0..1: the negative half clips earlier (up to 6 dB), adding even harmonics

    bool limOn = true;
    double limGainDb = 0.0, limCeilingDb = -1.0, limReleaseMs = 80.0, lookaheadMs = 2.0;
    bool autoRelease = true, truePeak = true;
    int limStyle = 0;           // TruePeakLimiter::Style (the plugin's default for new instances is Clean)
    double limLink = 1.0, limTransients = 0.0;
    bool limMbOn = false;       // multiband pre-limiting (adds its lookahead to the latency while on)
    double limMbAmount = 0.75;  // 0..1

    int dither = 0; // Dither::Mode
    int compare = 0; // 0 processed, 1 level-matched bypass, 2 delta (processed minus level-matched dry)
    int monitor = 0; // 0 stereo, 1 mono (L+R)/2, 2 side only (L-R)/2 on both speakers
    double previewGainDb = 0.0; // streaming preview: monitoring-only output gain (0 = off, bit-exact)
    // Band audition (monitoring only): hear just the region an EQ band works on while
    // its frequency knob is dragged. 0 Hz = off. Kind: 0 bell (band-pass from Q), 1 below
    // (low shelf), 2 above (high shelf).
    double auditionHz = 0.0, auditionQ = 0.7071;
    int auditionKind = 0;
};

// One half of the clipper's curve (input a >= 0): linear up to k0, then a knee
// that approaches the threshold t. G is its exact antiderivative, for ADAA.
struct ClipSide
{
    double t, k0, span;
    int curve;
    bool hard;

    static ClipSide make (double t, double soft, int curve) noexcept
    {
        ClipSide c;
        c.t = t; c.k0 = t * (1.0 - 0.5 * soft);
        c.span = std::max (t - c.k0, 1.0e-9);
        c.hard = t - c.k0 < 1.0e-6;
        c.curve = curve;
        return c;
    }
    // Knee shapes on u = (a - k0) / span, each with slope 1 at u = 0 and approaching 1:
    //   smooth: tanh(u);  firm: u - 4/27 u^3 up to u = 1.5, then exactly 1;  warm: 2/pi atan(pi/2 u).
    inline double f (double a) const noexcept
    {
        if (a <= k0) return a;
        if (hard) return t;
        const double u = (a - k0) / span;
        if (curve == 1) return u >= 1.5 ? t : k0 + span * (u - (4.0 / 27.0) * u * u * u);
        if (curve == 2) return k0 + span * (2.0 / kPi) * std::atan (0.5 * kPi * u);
        return k0 + span * std::tanh ((a - k0) / span);
    }
    inline double G (double a) const noexcept
    {
        if (a <= k0) return 0.5 * a * a;
        const double base = 0.5 * k0 * k0;
        if (hard) return base + t * (a - k0);
        const double u = (a - k0) / span;
        double h;
        if (curve == 1) h = u >= 1.5 ? 0.9375 + (u - 1.5) : 0.5 * u * u - u * u * u * u / 27.0;
        else if (curve == 2)
        {
            constexpr double c = 0.5 * kPi;
            h = (2.0 / kPi) * (u * std::atan (c * u) - std::log1p (c * c * u * u) / (2.0 * c));
        }
        else h = u + std::log1p (std::exp (-2.0 * u)) - 0.69314718055994531; // log cosh(u), overflow-safe
        return base + k0 * (a - k0) + span * span * h;
    }
};

struct ChainMeters
{
    double inPeakDb = -150.0, outPeakDb = -150.0, truePeakMaxDb = -150.0;
    double compGrDb = 0.0, limGrDb = 0.0, clipDb = 0.0;
    std::array<double, 3> bandGrDb {};
    std::array<double, 2> dynGrDb {};
    double autoMakeupDb = 0.0, matchGainDb = 0.0;
    double momentary = -150.0, shortTerm = -150.0, integrated = -150.0, loudnessRange = 0.0;
    double momentaryMax = -150.0, shortTermMax = -150.0, measuredSeconds = 0.0;
    double correlation = 1.0;
    // Over the last 3 s: true peak minus short-term loudness (PSR) and true peak
    // minus RMS (crest factor). psrMin is the lowest PSR since the last reset.
    double psr = 0.0, psrMin = 0.0, crest = 0.0;
    bool psrValid = false;
    // Low-end balance (dB vs the energy above 200 Hz, ~3 s): sub 20-60 Hz and upper bass 60-200 Hz.
    double lowSubDb = 0.0, lowUpperDb = 0.0;
    std::array<double, 3> limBandGrDb {}; // multiband limiting: reduction per band (0 when off)
    bool lowValid = false;
    long long loudnessBlocks = 0; // 100 ms sub-blocks measured so far (for the history graph)
};

class MasterChain
{
public:
    static constexpr double kMaxLookaheadMs = 10.0;
    // Coefficient update granularity. 16 samples keeps the stepping products of a moving
    // EQ below -78 dBc (32 gave -67 dBc) for about 2 % more CPU while parameters move.
    static constexpr int kChunk = 16;
    static constexpr double kWidthXoLowHz = 250.0, kWidthXoHighHz = 4000.0; // per-band width crossovers

    explicit MasterChain (bool secondaryChain = false) : secondary (secondaryChain)
    {
        satLatency = measureOversamplerDelay();
        if (! secondary) second = std::make_unique<MasterChain> (true);
    }

    void prepare (double sr)
    {
        fs = sr;
        targetsDirty = true;
        // Oversampling factor for this rate (8x / 4x / 2x) and its measured delay.
        osStages = Oversampler8x::stagesFor (sr);
        os.setStages (osStages); clipOs.setStages (osStages);
        satLatency = measureOversamplerDelay (osStages, sr);
        if (second) second->prepare (sr);
        for (auto& s : smooth) s.prepare (sr / kChunk, 20.0);
        for (auto& set : bandComp) for (auto& c : set) c.prepare (sr);
        for (auto& set : dynComp) for (auto& c : set) c.prepare (sr);
        glue.prepare (sr);
        limiter.prepare (sr, kMaxLookaheadMs);
        currentLive = params.liveMode;
        currentLookahead = currentLive ? kLiveLookaheadMs : params.lookaheadMs;
        limiter.setLive (currentLive);
        limiter.setLookahead (currentLookahead);
        mbLimiter.prepare (sr, kMaxLookaheadMs);
        for (auto& d : outTp) d.setStride (TruePeakDetector::strideFor (sr));
        lowEnd.prepare (sr);
        mbLimiter.setLookahead (currentLookahead);
        currentMb = mbWanted();
        loud.prepare (sr);
        for (auto& d : satBypassDelay) d.prepare (satLatency + 1);
        for (auto& d : clipBypassDelay) d.prepare (satLatency + 1);
        for (auto& d : listenDelay) d.prepare (satLatency + 1);
        applyOsLatency();
        for (auto& d : dc) d.setup (2.0, sr);
        for (auto& d : dcFilter) d.setup (3.0, sr);
        for (auto& d : clipDc) d.setup (5.0, sr);
        const int maxLatency = 4 * satLatency + 2 * (TruePeakDetector::kDelay + (int) std::ceil (kMaxLookaheadMs * 0.001 * sr)) + 4;
        for (auto& d : dryDelay) { d.prepare (maxLatency); d.setDelay (getLatencySamples()); }
        setupKWeighting (sr);
        autoMakeupCoef = msToCoef (2500.0, sr);
        duckStep = 1.0 / std::max (1.0, 0.005 * sr); // 5 ms down, 5 ms up when the order changes
        adoptOrder();
        matchCoef = msToCoef (3000.0, sr);
        corrDecay = msToCoef (300.0, sr);
        psrBucketLen = std::max (1, (int) std::lround (0.1 * sr));
        previewCoef = msToCoef (100.0, sr);
        auditionStep = 1.0 / (0.02 * sr); // 20 ms linear fade
        wXo[0].setup (kWidthXoLowHz, sr); wXo[1].setup (kWidthXoHighHz, sr);
        wXoAp.setup (kWidthXoHighHz, sr);
        wMidAp[0].setup (kWidthXoLowHz, sr); wMidAp[1].setup (kWidthXoHighHz, sr);
        safeEnergyCoef = msToCoef (80.0, sr);
        safeAttCoef = msToCoef (10.0, sr);
        safeRelCoef = msToCoef (250.0, sr);
        safeOffCoef = msToCoef (10.0, sr);
        reset();
        updateCoefficients (true);
    }

    void reset()
    {
        resetPsr();
        if (second) second->reset();
        for (auto& d : listenDelay) d.reset();
        listenL = listenR = 0.0;
        auditionMix = 0.0; for (auto& x : auditionHp) x.reset(); for (auto& x : auditionLp) x.reset();
        for (auto& ch : lowCut) for (auto& f : ch) f.reset();
        for (auto& ch : eq) for (auto& f : ch) f.reset();
        for (auto& ch : matchEq) for (auto& f : ch) f.reset();
        for (auto& ch : xo) for (auto& f : ch) f.reset();
        for (auto& a : xoAp) a.reset();
        for (auto& ch : msAp) for (auto& a : ch) a.reset();
        monoBassXo.reset();
        monoBassAp.reset();
        resetBandWidth();
        resetSafeWidth();
        for (auto& set : bandComp) for (auto& c : set) c.reset();
        for (auto& b : dynBand) b.reset();
        for (auto& b : dynBandMS) b.reset();
        for (auto& b : dynSc) b.reset();
        for (auto& b : dynScMS) b.reset();
        for (auto& set : dynComp) for (auto& c : set) c.reset();
        glue.reset();
        for (auto& f : scHpf) f.reset();
        os.reset();
        for (auto& d : satBypassDelay) d.reset();
        for (auto& d : clipBypassDelay) d.reset();
        clipOs.reset();
        for (auto& d : dc) d.reset();
        for (auto& d : dryDelay) d.reset();
        for (auto& d : dcFilter) d.reset();
        adaaPrev = {}; adaaPrevF = {};
        for (auto& d : clipDc) d.reset();
        for (auto& k : kw) k.reset();
        limiter.reset();
        mbLimiter.reset();
        lowEnd.reset();
        dither.reset();
        loud.resetAll();
        outTp[0].reset(); outTp[1].reset();
        meters = {};
        corrXY = 0.0; corrXX = corrYY = 1e-12;
        autoMakeupDb = 0.0;
        eDry = eWet = 0.0; matchGain = 1.0;
        duck = 1.0; duckState = 0; duckPhase = 0.0;
        previewGain = previewTarget;
    }

    // p: everything for the main chain (and the first copy of each effect).
    // copy2: settings of the second copies (only their effect fields are used).
    void setParams (const ChainParams& p, const ChainParams* copy2 = nullptr) noexcept
    {
        // The host side calls this every block, usually with unchanged settings: only a real
        // change marks the cached targets stale. (A byte compare can only err towards
        // "changed", e.g. -0.0 vs 0.0, which just recomputes.)
        static_assert (std::is_trivially_copyable_v<ChainParams>, "ChainParams is compared bytewise");
        ChainParams next = p;
        next.orderCount = std::clamp (next.orderCount, 0, (int) kMaxSlots);
        if (std::memcmp (&next, &params, sizeof (ChainParams)) != 0) targetsDirty = true;
        params = next;
        previewTarget = p.previewGainDb == 0.0 ? 1.0 : dbToGain (std::clamp (p.previewGainDb, -40.0, 20.0));
        setupAudition();
        if (second)
        {
            ChainParams q = copy2 != nullptr ? *copy2 : ChainParams();
            q.orderCount = 0;
            for (int i = 0; i < params.orderCount; ++i)
                if (isSecondCopy (params.order[(size_t) i]) && slotAllowed (params.order[(size_t) i]))
                    q.order[(size_t) q.orderCount++] = moduleOfSlot (params.order[(size_t) i]);
            // Shared, chain-wide settings the second copies need (the clipper's threshold follows the drive and ceiling).
            q.limGainDb = p.limGainDb; q.limCeilingDb = p.limCeilingDb; q.limOn = p.limOn;
            q.liveMode = p.liveMode; q.listen = -1; q.compare = 0; q.monitor = 0; q.previewGainDb = 0.0;
            if (std::memcmp (&q, &second->params, sizeof (ChainParams)) != 0) second->targetsDirty = true;
            second->params = q; // its order is adopted together with ours (see adoptOrder)
        }
        if (! sameOrder()) orderPending = true;
    }
    const ChainParams& getParams() const noexcept { return params; }

    // Saturator and clipper each add the oversampler's (small) delay, then the limiter's lookahead.
    // The oversampled stages (saturator and clipper, two copies each) always keep their
    // delay, so the total never depends on which effects are in the chain.
    int getLatencySamples() const noexcept
    {
        return 2 * osLatency() + (second ? 2 * second->osLatency() : 0) + limiter.getLatency()
               + (currentMb ? mbLimiter.getLatency() : 0);
    }

    // Returns true when the latency changed (new lookahead), so the host must be told.
    // Also applies Live mode (shortest lookahead, sample-peak limiting, no oversampling).
    bool applyLookaheadIfChanged()
    {
        const double look = params.liveMode ? kLiveLookaheadMs : params.lookaheadMs;
        if (look == currentLookahead && params.liveMode == currentLive && mbWanted() == currentMb) return false;
        currentLookahead = look;
        currentLive = params.liveMode;
        limiter.setLive (currentLive);
        limiter.setLookahead (currentLookahead);
        mbLimiter.setLookahead (currentLookahead); // also resets it
        currentMb = mbWanted();
        applyOsLatency();
        if (second) { second->currentLive = currentLive; second->applyOsLatency(); }
        for (auto& d : dryDelay) { d.setDelay (getLatencySamples()); d.reset(); }
        return true;
    }

    static constexpr double kLiveLookaheadMs = 0.5;

    void resetLoudness() { loud.resetIntegrated(); meters.truePeakMaxDb = -150.0; resetPsr(); }
    int getOversamplerLatency() const noexcept { return satLatency; }

    const ChainMeters& getMeters() const noexcept { return meters; }

    // Processes one stereo block in place. For mono, pass the same pointer twice.
    void process (double* L, double* R, int n) noexcept
    {
        double inPeak = 0.0, outPeak = 0.0;
        // The output true-peak meter is a max-hold, so it only needs to resolve peaks above the current maximum.
        const double tpHold = meters.truePeakMaxDb > -140.0 ? dbToGain (meters.truePeakMaxDb) * 0.999 : 0.0;
        outTp[0].setSkipBelow (tpHold); outTp[1].setSkipBelow (tpHold);
        tpMaxBlock = 0.0;
        for (int start = 0; start < n; start += kChunk)
        {
            const int len = std::min (kChunk, n - start);
            if (orderPending && duckState == 0) duckState = 1;
            updateCoefficients (false);
            if (second) second->updateCoefficients (false);
            for (int i = start; i < start + len; ++i)
            {
                double l = L[i], r = R[i];
                // A corrupt (NaN/Inf) sample from the host would poison every filter
                // state for good; treat it as silence instead.
                if (! std::isfinite (l)) l = 0.0;
                if (! std::isfinite (r)) r = 0.0;
                inPeak = std::max (inPeak, std::max (std::abs (l), std::abs (r)));
                processSample (l, r);
                L[i] = l; R[i] = r;
                outPeak = std::max (outPeak, std::max (std::abs (l), std::abs (r)));
            }
        }
        meters.truePeakMaxDb = std::max (meters.truePeakMaxDb, gainToDb (tpMaxBlock));
        // Safety net: if anything inside still blew up, start clean and output silence.
        bool finite = true;
        for (int i = 0; i < n; ++i) finite &= std::isfinite (L[i]) && std::isfinite (R[i]);
        if (! finite)
        {
            reset();
            updateCoefficients (true);
            for (int i = 0; i < n; ++i) L[i] = R[i] = 0.0;
        }
        meters.inPeakDb = gainToDb (inPeak);
        meters.outPeakDb = gainToDb (outPeak);
        meters.limGrDb = limiter.getReductionDb();
        for (int b = 0; b < 3; ++b) meters.limBandGrDb[(size_t) b] = currentMb ? mbLimiter.getBandReductionDb (b) : 0.0;
        meters.lowValid = lowEnd.valid();
        meters.lowSubDb = lowEnd.subDb();
        meters.lowUpperDb = lowEnd.upperDb();
        moduleMeters (meters);
        if (second)
        {
            // Gain-reduction meters show whichever copy of an effect is working harder.
            ChainMeters m2;
            second->moduleMeters (m2);
            meters.compGrDb = std::max (meters.compGrDb, m2.compGrDb);
            meters.clipDb = std::max (meters.clipDb, m2.clipDb);
            for (size_t b = 0; b < 3; ++b) meters.bandGrDb[b] = std::max (meters.bandGrDb[b], m2.bandGrDb[b]);
            for (size_t b = 0; b < 2; ++b) meters.dynGrDb[b] = std::max (meters.dynGrDb[b], m2.dynGrDb[b]);
            meters.autoMakeupDb = std::max (meters.autoMakeupDb, m2.autoMakeupDb);
        }
        meters.matchGainDb = gainToDb (matchGain);
        meters.momentary = loud.getMomentary();
        meters.shortTerm = loud.getShortTerm();
        meters.integrated = loud.getIntegrated();
        meters.loudnessRange = loud.getLoudnessRange();
        meters.loudnessBlocks = loud.getSubBlockCount();
        meters.momentaryMax = loud.getMomentaryMax();
        meters.shortTermMax = loud.getShortTermMax();
        meters.measuredSeconds = loud.getMeasuredSeconds();
        meters.correlation = corrXY / std::sqrt (corrXX * corrYY);
    }

private:
    bool secondary = false;
    std::unique_ptr<MasterChain> second;     // the second copies of the effects
    bool currentLive = false;
    // Multiband limiting runs when switched on with the limiter on, except in Live mode (it needs lookahead).
    bool currentMb = false;
    bool mbWanted() const noexcept { return params.limMbOn && params.limOn && ! params.liveMode; }
    MultibandLimiter mbLimiter;
    LowEndMeter lowEnd;
    int osLatency() const noexcept { return currentLive ? 0 : satLatency; }
    void applyOsLatency() noexcept
    {
        for (auto* set : { &satBypassDelay, &clipBypassDelay, &listenDelay })
            for (auto& d : *set) { d.setDelay (osLatency()); d.reset(); }
    }

    // Gain-reduction readings of this chain's effects.
    void moduleMeters (ChainMeters& m) noexcept
    {
        m.compGrDb = glue.getReductionDb() * v (kWetComp);
        m.clipDb = act.clip ? gainToDb (clipRedMax, -100.0) * v (kWetClip) : 0.0;
        clipRedMax = 1.0;
        for (size_t b = 0; b < 3; ++b)
            m.bandGrDb[b] = v (kWetMb) * (v (kMbSt) * bandComp[0][b].getReductionDb() + v (kMbMid) * bandComp[1][b].getReductionDb()
                                          + v (kMbSide) * bandComp[2][b].getReductionDb());
        for (size_t b = 0; b < 2; ++b)
        {
            // Cut reads positive; a Boost below band reads negative (the meter shows it as a boost).
            const auto& c = dynComp[b][(size_t) std::clamp (params.dynMode[b], 0, 2)];
            const double amt = std::min (c.getReductionDb(), -params.dynRangeDb[b]) * v (kWetDyn);
            m.dynGrDb[b] = params.dynBelow[b] ? -amt : amt;
        }
        m.autoMakeupDb = params.compAutoMakeup ? autoMakeupDb : 0.0;
    }

    // Indices of the smoothed parameters.
    enum
    {
        kInGain, kLsHz, kLsDb, kLmHz, kLmDb, kLmQ, kHmHz, kHmDb, kHmQ, kHsHz, kHsDb, kLcHz,
        kWidth, kMonoHz, kXlo, kXhi, kBg0, kBg1, kBg2, kMakeup, kCompMix, kSatDrive, kSatWarm, kSatMix,
        kLimGain, kDyn0Hz, kDyn1Hz, kDyn0Q, kDyn1Q, kClipLevel, kClipSoft, kClipAsym, kWetClip,
        kWetEq, kWetLowCut, kWetStereo, kWetMono, kWetMb, kWetDyn, kWetComp, kWetSat, kWetAutoMakeup,
        kEqSt, kEqMid, kEqSide, kMbSt, kMbMid, kMbSide, kCmpOff, kCmpByp, kCmpDelta, kMonSt, kMonMono, kMonSide,
        kWetMatch, kListen, kWetDc, kWBand0, kWBand1, kWBand2, kWetBandW,
        kDynMode0, // 6 one-hot weights: band b, mode m (stereo / mid / side) at kDynMode0 + 3 * b + m
        kMatch0 = kDynMode0 + 6, kNumSmooth = kMatch0 + MatchEq::kBands
    };

    inline double v (int i) const noexcept { return smooth[(size_t) i].value(); }

    // Moves every smoother one chunk forward and recomputes filter coefficients.
    void updateCoefficients (bool snap) noexcept
    {
        // The targets (and the dynamics settings) only change when the parameters, the sample
        // rate or the active order do, so they are recomputed only then, not every chunk.
        if (targetsDirty || snap)
        {
            targetsDirty = false;
            computeTargets();
            setDynamicsParams();
        }
        const double* targets = cachedTargets;
        bool anyChange = snap;
        for (int i = 0; i < kNumSmooth; ++i)
        {
            auto& s = smooth[(size_t) i];
            if (snap) s.reset (targets[i]);
            else
            {
                const double before = s.value();
                s.setTarget (targets[i]);
                if (s.isSmoothing()) s.advance (1);
                anyChange |= before != s.value();
            }
        }
        updateActivity (snap);
        if (! anyChange && coeffsValid) return;
        updateFilters();
    }

    void computeTargets() noexcept
    {
        const auto& p = params;
        auto oneHot = [] (int sel, int idx) { return sel == idx ? 1.0 : 0.0; };
        const double targets[kNumSmooth] = {
            dbToGain (p.inputGainDb), std::log (p.lowShelfHz), p.lowShelfDb, std::log (p.lowMidHz), p.lowMidDb, p.lowMidQ,
            std::log (p.highMidHz), p.highMidDb, p.highMidQ, std::log (p.highShelfHz), p.highShelfDb, std::log (p.lowCutHz),
            p.width, std::log (p.monoBassHz), std::log (p.xoverLowHz), std::log (p.xoverHighHz),
            dbToGain (p.bandGainDb[0]), dbToGain (p.bandGainDb[1]), dbToGain (p.bandGainDb[2]),
            dbToGain (p.compMakeupDb), p.compMix, dbToGain (p.satDriveDb), p.satWarmth, p.satMix,
            dbToGain (p.limGainDb), std::log (p.dynHz[0]), std::log (p.dynHz[1]), p.dynQ[0], p.dynQ[1],
            dbToGain (p.limCeilingDb + p.clipLevelDb), p.clipSoftness, p.clipAsym, on (modClip, p.clipOn),
            on (modEq, p.eqOn), on (modEq, p.eqOn && p.lowCutOn), on (modStereo, p.stereoOn),
            on (modStereo, p.stereoOn && p.monoBassOn), on (modMulti, p.mbOn), on (modDynEq, p.dynOn), on (modGlue, p.compOn),
            on (modSat, p.satOn), on (modGlue, p.compOn && p.compAutoMakeup),
            oneHot (p.eqMode, 0), oneHot (p.eqMode, 1), oneHot (p.eqMode, 2),
            oneHot (p.mbMode, 0), oneHot (p.mbMode, 1), oneHot (p.mbMode, 2),
            oneHot (p.compare, 0), oneHot (p.compare, 1), oneHot (p.compare, 2),
            oneHot (p.monitor, 0), oneHot (p.monitor, 1), oneHot (p.monitor, 2),
            on (modMatch, p.matchOn),
            (p.listen >= 0 && slotActive (p.listen)) ? 1.0 : 0.0,
            p.dcFilter ? 1.0 : 0.0,
            p.bandWidth[0], p.bandWidth[1], p.bandWidth[2],
            on (modStereo, p.stereoOn && (p.bandWidth[0] != 1.0 || p.bandWidth[1] != 1.0 || p.bandWidth[2] != 1.0)),
            oneHot (p.dynMode[0], 0), oneHot (p.dynMode[0], 1), oneHot (p.dynMode[0], 2),
            oneHot (p.dynMode[1], 0), oneHot (p.dynMode[1], 1), oneHot (p.dynMode[1], 2),
            p.matchGainsDb[0] * p.matchAmount, p.matchGainsDb[1] * p.matchAmount, p.matchGainsDb[2] * p.matchAmount,
            p.matchGainsDb[3] * p.matchAmount, p.matchGainsDb[4] * p.matchAmount, p.matchGainsDb[5] * p.matchAmount,
            p.matchGainsDb[6] * p.matchAmount, p.matchGainsDb[7] * p.matchAmount, p.matchGainsDb[8] * p.matchAmount,
            p.matchGainsDb[9] * p.matchAmount
        };
        static_assert (MatchEq::kBands == 10, "update the match targets above");
        std::copy (targets, targets + kNumSmooth, cachedTargets);
    }

    void updateFilters() noexcept
    {
        coeffsValid = true;

        if (params.lowCutSlope != lowCutSlopeApplied)
        {
            for (auto& ch : lowCut) for (auto& f : ch) f.reset(); // the other topology's state is stale
            lowCutSlopeApplied = params.lowCutSlope;
        }
        for (auto& ch : lowCut)
        {
            if (params.lowCutSlope == 1)
                ch[0].setup (Svf::Type::highpass, std::exp (v (kLcHz)), 0.70710678118654752, 0.0, fs);
            else
            {
                ch[0].setup (Svf::Type::highpass, std::exp (v (kLcHz)), 0.54119610014619698, 0.0, fs);
                ch[1].setup (Svf::Type::highpass, std::exp (v (kLcHz)), 1.3065629648763766, 0.0, fs);
            }
        }
        using T = MatchedBiquad::Type;
        for (auto& ch : eq)
        {
            ch[0].setup (T::lowShelf, std::exp (v (kLsHz)), 0.7071, v (kLsDb), fs);
            ch[1].setup (T::bell, std::exp (v (kLmHz)), v (kLmQ), v (kLmDb), fs);
            ch[2].setup (T::bell, std::exp (v (kHmHz)), v (kHmQ), v (kHmDb), fs);
            ch[3].setup (T::highShelf, std::exp (v (kHsHz)), 0.7071, v (kHsDb), fs);
        }
        for (size_t ch = 0; ch < 2; ++ch)
            for (int b = 0; b < MatchEq::kBands; ++b)
                matchEq[ch][(size_t) b].setup (MatchedBiquad::Type::bell, MatchEq::centres[(size_t) b], MatchEq::kQ, v (kMatch0 + b), fs);
        monoBassXo.setup (std::exp (v (kMonoHz)), fs);
        monoBassAp.setup (std::exp (v (kMonoHz)), fs);

        const double xl = std::exp (v (kXlo));
        const double xh = std::max (std::exp (v (kXhi)), xl * 1.5);
        for (auto& ch : xo) { ch[0].setup (xl, fs); ch[1].setup (xh, fs); }
        for (auto& a : xoAp) a.setup (xh, fs);
        for (auto& ch : msAp) { ch[0].setup (xl, fs); ch[1].setup (xh, fs); }
        for (int b = 0; b < 2; ++b)
        {
            const int shape = std::clamp (params.dynShape[(size_t) b], 0, 2);
            dynBand[(size_t) b].setup (std::exp (v (kDyn0Hz + b)), v (kDyn0Q + b), fs, shape);
            dynBandMS[(size_t) b].setup (std::exp (v (kDyn0Hz + b)), v (kDyn0Q + b), fs, shape);
            // Separate detector: the same shape at an offset frequency (only used when the offset is not 0).
            const double scHz = std::exp (v (kDyn0Hz + b)) * std::exp2 (std::clamp (params.dynDetectOct[(size_t) b], -3.0, 3.0));
            dynSc[(size_t) b].setup (scHz, v (kDyn0Q + b), fs, shape);
            dynScMS[(size_t) b].setup (scHz, v (kDyn0Q + b), fs, shape);
        }
        for (auto& f : scHpf) f.setup (Svf::Type::highpass, std::max (10.0, params.compScHpfHz), 0.7071, 0.0, fs);
    }

    void setDynamicsParams() noexcept
    {
        const auto& p = params;
        for (auto& set : bandComp)
            for (size_t b = 0; b < 3; ++b)
                set[b].setParams (p.bandThreshDb[b], p.bandRatio[b], 6.0, p.mbAttackMs, p.mbReleaseMs);
        for (size_t b = 0; b < 2; ++b)
        {
            for (auto& c : dynComp[b])
            {
                c.setParams (p.dynThreshDb[b], 4.0, 6.0, p.dynAttackMs, p.dynReleaseMs);
                c.setUpward (p.dynBelow[b], -std::min (0.0, p.dynRangeDb[b])); // Boost below: up to |range|
            }
            dynFloor[b] = dbToGain (std::min (0.0, p.dynRangeDb[b])); // the most the band may cut
        }
        glue.setParams (p.compThreshDb, p.compRatio, p.compKneeDb, p.compAttackMs, p.compReleaseMs, 5.0, p.compAutoRelease, p.compStyle);
        limiter.setParams (p.limOn ? p.limCeilingDb : 60.0, p.limReleaseMs, p.autoRelease, p.truePeak);
        limiter.setCharacter (p.limStyle, p.limLink, p.limTransients);
        mbLimiter.setParams (p.limCeilingDb, p.limMbAmount, p.limReleaseMs, p.autoRelease, p.limLink);
        dither.setMode (p.dither, fs);
    }

    // A module (or a mode's copy of it) only runs while it is audible: on, or
    // fading in or out. When it becomes active again its state is cleared; the
    // 20 ms fade-in covers the restart. This is the main CPU saving: idle modules cost nothing.
    bool live (int idx) const noexcept { return smooth[(size_t) idx].value() > 0.0 || smooth[(size_t) idx].getTarget() > 0.0; }

    void updateActivity (bool force) noexcept
    {
        auto upd = [force] (bool& flag, bool now, auto&& onStart)
        {
            if (now && (! flag || force)) onStart();
            flag = now;
        };
        const bool eqOn = live (kWetEq);
        upd (act.lowCut, live (kWetLowCut), [this] { for (auto& ch : lowCut) for (auto& f : ch) f.reset(); });
        upd (act.eqLR, eqOn && live (kEqSt), [this] { for (size_t c = 0; c < 2; ++c) for (auto& f : eq[c]) f.reset(); });
        upd (act.eqM, eqOn && live (kEqMid), [this] { for (auto& f : eq[2]) f.reset(); });
        upd (act.eqS, eqOn && live (kEqSide), [this] { for (auto& f : eq[3]) f.reset(); });
        upd (act.match, live (kWetMatch), [this] { for (auto& ch : matchEq) for (auto& f : ch) f.reset(); });
        upd (act.mono, live (kWetMono), [this] { monoBassXo.reset(); monoBassAp.reset(); });
        upd (act.bandW, live (kWetBandW), [this] { resetBandWidth(); });
        upd (act.safe, params.safeWidth && live (kWetStereo), [this] { resetSafeWidth(); });
        if (! live (kWetStereo)) safeGain = 1.0;
        const bool mbOn = live (kWetMb);
        upd (act.mbLR, mbOn && live (kMbSt), [this] { for (size_t c = 0; c < 2; ++c) { for (auto& f : xo[c]) f.reset(); xoAp[c].reset(); }
                                                          for (auto& c : bandComp[0]) c.reset(); });
        upd (act.mbM, mbOn && live (kMbMid), [this] { for (auto& f : xo[2]) f.reset(); xoAp[2].reset(); for (auto& a : msAp[1]) a.reset();
                                                         for (auto& c : bandComp[1]) c.reset(); });
        upd (act.mbS, mbOn && live (kMbSide), [this] { for (auto& f : xo[3]) f.reset(); xoAp[3].reset(); for (auto& a : msAp[0]) a.reset();
                                                          for (auto& c : bandComp[2]) c.reset(); });
        upd (act.dyn, live (kWetDyn), [this] { for (auto& b : dynBand) b.reset(); for (auto& b : dynSc) b.reset(); for (auto& c : dynComp) c[0].reset(); });
        for (size_t b = 0; b < 2; ++b)
        {
            // Each band's Stereo / Mid / Side path runs only while its weight is non-zero.
            upd (act.dynM[b][0], act.dyn && live (kDynMode0 + 3 * (int) b), [this, b] { dynBand[b].reset(); dynSc[b].reset(); dynComp[b][0].reset(); });
            for (int ms = 1; ms < 3; ++ms)
                upd (act.dynM[b][(size_t) ms], act.dyn && live (kDynMode0 + 3 * (int) b + ms),
                     [this, b, ms] { dynBandMS[b].resetChannel (ms - 1); dynScMS[b].resetChannel (ms - 1); dynComp[b][(size_t) ms].reset(); });
        }
        upd (act.glue, live (kWetComp), [this] { glue.reset(); for (auto& f : scHpf) f.reset(); autoMakeupDb = 0.0; });
        upd (act.sat, live (kWetSat), [this] { os.reset(); for (auto& d : dc) d.reset(); });
        upd (act.clip, live (kWetClip), [this] { clipOs.reset(); adaaPrev = {}; adaaPrevF = {}; for (auto& d : clipDc) d.reset(); });
    }

    struct Activity { bool match = false, lowCut = false, eqLR = false, eqM = false, eqS = false, mono = false, bandW = false, safe = false, mbLR = false, mbM = false, mbS = false,
                      dyn = false, glue = false, sat = false, clip = false;
                      std::array<std::array<bool, 3>, 2> dynM {}; } act;

    // ---- Chain order ------------------------------------------------------------
    std::array<int, kMaxSlots> activeOrder { modEq, modMatch, modStereo, modMulti, modDynEq, modGlue, modSat, modClip };
    int activeCount = kNumModules;
    bool orderPending = false;
    double duck = 1.0, duckStep = 1.0 / 240.0, duckPhase = 0.0;
    int duckState = 0; // 0 idle, 1 fading out, 3 holding silence, 2 fading in

    bool inActive (int m) const noexcept
    {
        for (int i = 0; i < activeCount; ++i) if (activeOrder[(size_t) i] == m) return true;
        return false;
    }
    bool slotActive (int slot) const noexcept { return inActive (slot); }
    double on (int m, bool enabled) const noexcept { return enabled && inActive (m) ? 1.0 : 0.0; }
    bool sameOrder() const noexcept
    {
        if (params.orderCount != activeCount) return false;
        for (int i = 0; i < activeCount; ++i) if (params.order[(size_t) i] != activeOrder[(size_t) i]) return false;
        return true;
    }

    // Switches to the requested order. Called with the output fully ducked (or before playback starts).
    void adoptOrder() noexcept
    {
        targetsDirty = true; // the "on" flags depend on the active order
        activeCount = params.orderCount;
        for (int i = 0; i < kMaxSlots; ++i) activeOrder[(size_t) i] = params.order[(size_t) i];
        orderPending = false;
        if (second) second->adoptOrder();
        // Removed modules stop at once (the duck hides it); added ones fade in normally.
        auto off = [this] (int idx) { smooth[(size_t) idx].reset (0.0); };
        if (! inActive (modEq)) { off (kWetEq); off (kWetLowCut); }
        if (! inActive (modMatch)) off (kWetMatch);
        if (! inActive (modStereo)) { off (kWetStereo); off (kWetMono); off (kWetBandW); }
        if (! inActive (modMulti)) off (kWetMb);
        if (! inActive (modDynEq)) off (kWetDyn);
        if (! inActive (modGlue)) { off (kWetComp); off (kWetAutoMakeup); }
        if (! inActive (modSat)) off (kWetSat);
        if (! inActive (modClip)) off (kWetClip);
    }

    // Order changes: fade out over 5 ms (raised cosine), switch, hold silence for 3 ms
    // while the rearranged modules settle, then fade back in over 8 ms. About 16 ms in
    // total, only when you edit the chain.
    inline void advanceDuck() noexcept
    {
        duckPhase += duckState == 1 ? duckStep : (duckState == 3 ? duckStep * 5.0 / 3.0 : duckStep * 5.0 / 8.0);
        if (duckPhase >= 1.0)
        {
            duckPhase = 0.0;
            if (duckState == 1) { adoptOrder(); updateActivity (false); duckState = 3; }
            else if (duckState == 3) duckState = 2;
            else if (duckState == 2) duckState = orderPending ? 1 : 0;
        }
        const double ramp = 0.5 - 0.5 * std::cos (kPi * duckPhase);
        duck = duckState == 1 ? 1.0 - ramp : (duckState == 3 ? 0.0 : (duckState == 2 ? ramp : 1.0));
    }

    static inline double mix (double dry, double wet, double amt) noexcept { return dry + (wet - dry) * amt; }

    // 3-band split of one channel (index ch). The low band gets the high
    // crossover's allpass so the three bands sum flat.
    inline void split (int ch, double x, double* b) noexcept
    {
        double rest;
        xo[(size_t) ch][0].process (x, b[0], rest);
        xo[(size_t) ch][1].process (rest, b[1], b[2]);
        b[0] = xoAp[(size_t) ch].process (b[0]);
    }

    // ---- Reorderable modules ------------------------------------------------
    // Each one is a self-contained stage; processSample runs them in the user's order.
    inline void mod_eq (double& l, double& r) noexcept
    {
        // EQ: the low cut works on L/R; the four matched bands run as stereo, mid-only or side-only
        if (act.lowCut)
        {
            const double lc = v (kWetLowCut);
            if (params.lowCutSlope == 1)
            {
                l = mix (l, lowCut[0][0].process (l), lc);
                r = mix (r, lowCut[1][0].process (r), lc);
            }
            else
            {
                l = mix (l, lowCut[0][1].process (lowCut[0][0].process (l)), lc);
                r = mix (r, lowCut[1][1].process (lowCut[1][0].process (r)), lc);
            }
        }
        if (act.eqLR || act.eqM || act.eqS)
        {
            const double m = 0.5 * (l + r), s = 0.5 * (l - r);
            double fl = 0.0, fr = 0.0;
            if (act.eqLR)
            {
                double cl = l, cr = r;
                for (auto& f : eq[0]) cl = f.process (cl);
                for (auto& f : eq[1]) cr = f.process (cr);
                fl += v (kEqSt) * cl; fr += v (kEqSt) * cr;
            }
            if (act.eqM)
            {
                double cm = m;
                for (auto& f : eq[2]) cm = f.process (cm);
                fl += v (kEqMid) * (cm + s); fr += v (kEqMid) * (cm - s);
            }
            if (act.eqS)
            {
                double cs = s;
                for (auto& f : eq[3]) cs = f.process (cs);
                fl += v (kEqSide) * (m + cs); fr += v (kEqSide) * (m - cs);
            }
            // While switching modes the weights cross-fade; any weight not covered by an active set passes the input.
            const double rest = 1.0 - (act.eqLR ? v (kEqSt) : 0.0) - (act.eqM ? v (kEqMid) : 0.0) - (act.eqS ? v (kEqSide) : 0.0);
            fl += rest * l; fr += rest * r;
            const double w = v (kWetEq);
            l = mix (l, fl, w);
            r = mix (r, fr, w);
        }
    }

    inline void mod_match (double& l, double& r) noexcept
    {
        // Match EQ: ten broad bells fitted to a reference track's tonal balance
        if (act.match)
        {
            double ml = l, mr = r;
            for (auto& f : matchEq[0]) ml = f.process (ml);
            for (auto& f : matchEq[1]) mr = f.process (mr);
            const double w = v (kWetMatch);
            l = mix (l, ml, w); r = mix (r, mr, w);
        }
    }

    inline void mod_stereo (double& l, double& r) noexcept
    {
        // Stereo: mid/side width plus mono bass. The side channel gets an LR4
        // high-pass; mid gets the matching allpass so M and S stay phase-aligned.
        {
            const double mono = act.mono ? v (kWetMono) : 0.0;
            const double wst = v (kWetStereo);
            if (wst > 0.0 || mono > 0.0)
            {
                double m = 0.5 * (l + r), s = 0.5 * (l - r);
                if (act.mono)
                {
                    double lo, hi;
                    monoBassXo.process (s, lo, hi);
                    const double mAp = monoBassAp.process (m);
                    s = mix (s, hi, mono);
                    m = mix (m, mAp, mono);
                }
                const double sIn = s; // side before any widening (reference for Safe Width)
                if (act.bandW)
                {
                    // Per-band width on the side only. The low band gets the high
                    // crossover's allpass so the bands sum flat; mid goes through the
                    // same two allpasses so M and S stay phase-aligned (magnitude untouched).
                    double lo, rest, md, hi;
                    wXo[0].process (s, lo, rest);
                    wXo[1].process (rest, md, hi);
                    lo = wXoAp.process (lo);
                    const double sb = lo * v (kWBand0) + md * v (kWBand1) + hi * v (kWBand2);
                    const double mb2 = wMidAp[1].process (wMidAp[0].process (m));
                    const double wb = v (kWetBandW) * wst;
                    s = mix (s, sb, wb); m = mix (m, mb2, wb);
                }
                s *= mix (1.0, v (kWidth), wst);
                if (act.safe || safeGain < 1.0) s = safeWidthGain (m, s, sIn, wst);
                l = m + s; r = m - s;
            }
        }
    }

    // Safe Width: L*R = M^2 - S^2, so the output correlation is >= 0 exactly when the
    // side energy is no larger than the mid energy. The side gain is pulled down so the
    // side's energy stays at most max(mid energy, the side energy before widening):
    // only added width is removed, an already-wide or out-of-phase input is left alone.
    // Energies are averaged over ~80 ms and the gain moves with 10 ms / 250 ms
    // attack / release, so there is no zipper noise.
    inline double safeWidthGain (double m, double s, double sIn, double wst) noexcept
    {
        double target = 1.0;
        if (act.safe)
        {
            const double k = safeEnergyCoef;
            safeEm = m * m + (safeEm - m * m) * k;
            safeEs = s * s + (safeEs - s * s) * k;
            safeEi = sIn * sIn + (safeEi - sIn * sIn) * k;
            const double allowed = std::max (safeEm, safeEi);
            if (safeWarm > 0) --safeWarm; // the averages need ~30 ms before their ratio means anything
            else if (safeEs > allowed && safeEs > 1.0e-14)
                target = std::max (kSafeMinGain, std::sqrt (allowed / safeEs));
            target = mix (1.0, target, wst);
        }
        // Switched off: back to full width within ~50 ms; on: 250 ms release.
        safeGain = target + (safeGain - target) * (target < safeGain ? safeAttCoef : (act.safe ? safeRelCoef : safeOffCoef));
        if (target == 1.0 && safeGain > 0.9999) safeGain = 1.0; // settle exactly (a -80 dB step), so a safe mix is bit-exact
        return s * safeGain;
    }
    static constexpr double kSafeMinGain = 0.05;

    void resetBandWidth() noexcept
    {
        for (auto& f : wXo) f.reset();
        wXoAp.reset();
        for (auto& f : wMidAp) f.reset();
    }
    void resetSafeWidth() noexcept { safeEm = safeEs = safeEi = 0.0; safeGain = 1.0; safeWarm = (int) (0.03 * fs); }

    inline void mod_mb (double& l, double& r) noexcept
    {
        // Three-band compressor (stereo-linked on L/R, or on mid or side alone).
        // In mid or side mode the untouched channel goes through the same allpass
        // pair as the band sum, so M and S stay phase-coherent.
        if (act.mbLR || act.mbM || act.mbS)
        {
            const double m = 0.5 * (l + r), s = 0.5 * (l - r);
            double ol = 0.0, orr = 0.0, used = 0.0;
            if (act.mbLR)
            {
                double bl[3], br[3], sl = 0, sr = 0;
                split (0, l, bl); split (1, r, br);
                for (size_t b = 0; b < 3; ++b)
                {
                    const double g = bandComp[0][b].process (std::max (std::abs (bl[b]), std::abs (br[b]))) * v (kBg0 + (int) b);
                    sl += bl[b] * g; sr += br[b] * g;
                }
                ol += v (kMbSt) * sl; orr += v (kMbSt) * sr; used += v (kMbSt);
            }
            if (act.mbM)
            {
                double bm[3], mm = 0;
                split (2, m, bm);
                for (size_t b = 0; b < 3; ++b) mm += bm[b] * (bandComp[1][b].process (bm[b]) * v (kBg0 + (int) b));
                const double sAp = msAp[1][1].process (msAp[1][0].process (s));
                ol += v (kMbMid) * (mm + sAp); orr += v (kMbMid) * (mm - sAp); used += v (kMbMid);
            }
            if (act.mbS)
            {
                double bs[3], ss = 0;
                split (3, s, bs);
                for (size_t b = 0; b < 3; ++b) ss += bs[b] * (bandComp[2][b].process (bs[b]) * v (kBg0 + (int) b));
                const double mAp = msAp[0][1].process (msAp[0][0].process (m));
                ol += v (kMbSide) * (mAp + ss); orr += v (kMbSide) * (mAp - ss); used += v (kMbSide);
            }
            ol += (1.0 - used) * l; orr += (1.0 - used) * r;
            // Fully off is bit-exact dry. The 20 ms toggle fade is the only moment
            // the crossover's allpass phase mixes with the dry signal.
            const double amt = v (kWetMb);
            l = mix (l, ol, amt); r = mix (r, orr, amt);
        }
    }

    inline void mod_dyn (double& l, double& r) noexcept
    {
        // Dynamic EQ: two constant-Q bells that cut only while their band is loud
        if (act.dyn)
        {
            double dl = l, dr = r;
            for (size_t b = 0; b < 2; ++b)
            {
                const auto& on = act.dynM[b];
                const bool sc = params.dynDetectOct[b] != 0.0;
                if (on[0] && ! on[1] && ! on[2])
                {
                    // Stereo (the default): both channels, linked detector.
                    const double bpl = dynBand[b].part (0, dl), bpr = dynBand[b].part (1, dr);
                    const double det = sc ? std::max (std::abs (dynSc[b].part (0, dl)), std::abs (dynSc[b].part (1, dr)))
                                          : std::max (std::abs (bpl), std::abs (bpr));
                    const double g = dynGain (b, 0, det);
                    dl += (g - 1.0) * bpl;
                    dr += (g - 1.0) * bpr;
                    continue;
                }
                // Mid / Side (or a 20 ms crossfade while the mode changes): the band
                // works on M = (L+R)/2 or S = (L-R)/2 only, with its own detector.
                double ol = 0.0, orr = 0.0, used = 0.0;
                if (on[0])
                {
                    const double w = v (kDynMode0 + 3 * (int) b);
                    const double bpl = dynBand[b].part (0, dl), bpr = dynBand[b].part (1, dr);
                    const double det = sc ? std::max (std::abs (dynSc[b].part (0, dl)), std::abs (dynSc[b].part (1, dr)))
                                          : std::max (std::abs (bpl), std::abs (bpr));
                    const double g = dynGain (b, 0, det);
                    ol += w * (dl + (g - 1.0) * bpl); orr += w * (dr + (g - 1.0) * bpr); used += w;
                }
                const double m = 0.5 * (dl + dr), sd = 0.5 * (dl - dr);
                if (on[1])
                {
                    const double w = v (kDynMode0 + 3 * (int) b + 1);
                    const double bp = dynBandMS[b].part (0, m);
                    const double det = sc ? std::abs (dynScMS[b].part (0, m)) : std::abs (bp);
                    const double m2 = m + (dynGain (b, 1, det) - 1.0) * bp;
                    ol += w * (m2 + sd); orr += w * (m2 - sd); used += w;
                }
                if (on[2])
                {
                    const double w = v (kDynMode0 + 3 * (int) b + 2);
                    const double bp = dynBandMS[b].part (1, sd);
                    const double det = sc ? std::abs (dynScMS[b].part (1, sd)) : std::abs (bp);
                    const double s2 = sd + (dynGain (b, 2, det) - 1.0) * bp;
                    ol += w * (m + s2); orr += w * (m - s2); used += w;
                }
                dl = ol + (1.0 - used) * dl; dr = orr + (1.0 - used) * dr;
            }
            const double amt = v (kWetDyn);
            l = mix (l, dl, amt); r = mix (r, dr, amt);
        }
    }

    // Dynamic EQ band gain: a cut down to the range floor, or (Boost below) a boost the compressor caps at |range|.
    inline double dynGain (size_t b, size_t mode, double detector) noexcept
    {
        const double g = dynComp[b][mode].process (detector);
        return params.dynBelow[b] ? g : std::max (g, dynFloor[b]);
    }

    inline void mod_glue (double& l, double& r) noexcept
    {
        // Glue compressor: stereo-linked, high-passed sidechain, parallel mix,
        // optional auto release and auto makeup
        if (act.glue)
        {
            const double scl = scHpf[0].process (l), scr = scHpf[1].process (r);
            const double gr = glue.process (std::max (std::abs (scl), std::abs (scr)));
            // Auto makeup adds back the long-term average reduction, so loudness stays
            // about the same while the dynamics change.
            const double effGrDb = glue.getReductionDb() * v (kCompMix);
            autoMakeupDb = effGrDb + (autoMakeupDb - effGrDb) * autoMakeupCoef;
            const double autoG = 1.0 + (dbToGainFast (autoMakeupDb) - 1.0) * v (kWetAutoMakeup);
            const double g = gr * v (kMakeup) * autoG;
            const double gTot = mix (1.0, g, v (kWetComp) * v (kCompMix));
            l *= gTot; r *= gTot;
        }
    }

    inline void mod_sat (double& l, double& r) noexcept
    {
        // Saturator: 8x oversampled. A matching delay keeps the dry path aligned,
        // so latency stays constant.
        {
            const double bl = satBypassDelay[0].process (l), br = satBypassDelay[1].process (r);
            if (act.sat)
            {
                const double d = v (kSatDrive), b = v (kSatWarm) * 0.6, m = v (kSatMix);
                const double tb = std::tanh (b);
                const double norm = 1.0 / (d * (1.0 - tb * tb));
                auto shaper = [=] (double x) { return x + ((std::tanh (d * x + b) - tb) * norm - x) * m; };
                double ol = l, orr = r;
                if (currentLive) { ol = shaper (l); orr = shaper (r); }
                else os.process (ol, orr, [&shaper] (double& a, double& b) { a = shaper (a); b = shaper (b); });
                const double sl = dc[0].process (ol);
                const double sr = dc[1].process (orr);
                const double wet = v (kWetSat);
                l = mix (bl, sl, wet); r = mix (br, sr, wet);
            }
            else { l = bl; r = br; }
        }
    }

    inline void mod_clip (double& l, double& r) noexcept
    {
        // Soft clipper, 8x oversampled with first-order ADAA (antiderivative
        // anti-aliasing): shaves the sharpest peaks so the limiter
        // has less to do ("clip then limit"). It is louder for the same amount of
        // audible limiting, because a few samples of clipping are less audible than
        // limiter gain-pumping. The threshold is relative to the limiter ceiling;
        // the limiter after it still guarantees the true-peak ceiling.
        {
            const double bl = clipBypassDelay[0].process (l), br = clipBypassDelay[1].process (r);
            if (act.clip)
            {
                // Drive is applied after the chain, just before the limiter, so the
                // threshold is moved down by the drive amount. Clipping x at t/drive and
                // then applying drive equals clipping x*drive at t, so the standard order
                // sounds exactly as it did when the clipper came after the drive.
                const double t = v (kClipLevel) / v (kLimGain);
                const double soft = v (kClipSoft);
                const ClipSide pos = ClipSide::make (t, soft, params.clipCurve);
                const double asym = v (kClipAsym);
                const ClipSide neg = asym > 0.0 ? ClipSide::make (t * (1.0 - 0.5 * asym), soft, params.clipCurve) : pos;
                const double k0 = std::min (pos.k0, neg.k0);
                double red = 1.0;
                // The clipping curve f and its antiderivative F(x) = integral of f from 0 to x.
                auto curve = [&pos, &neg] (double x) { return x < 0.0 ? -neg.f (-x) : pos.f (x); };
                auto antideriv = [&pos, &neg] (double x) { return x < 0.0 ? neg.G (-x) : pos.G (x); };
                auto clipperFor = [&] (double& prev, double& prevF)
                {
                    return [&] (double x)
                    {
                        const double a = std::abs (x);
                        // ADAA-1: y = (F(x) - F(prev)) / (x - prev), the curve's average over
                        // the step. F(prev) is kept from the previous sample, so each sample
                        // evaluates the antiderivative once.
                        const double fx = antideriv (x);
                        const double d = x - prev;
                        double y;
                        if (std::abs (d) < 1.0e-6 * (1.0 + a)) y = curve (0.5 * (x + prev));
                        else y = (fx - prevF) / d;
                        prev = x; prevF = fx;
                        if (a > k0) red = std::max (red, a / std::max (std::abs (y), 1.0e-12));
                        return y;
                    };
                };
                auto clipL = clipperFor (adaaPrev[0], adaaPrevF[0]);
                auto clipR = clipperFor (adaaPrev[1], adaaPrevF[1]);
                double cl = l, cr = r;
                if (currentLive) { cl = curve (l); cr = curve (r); }
                else clipOs.process (cl, cr, [&clipL, &clipR] (double& a, double& b) { a = clipL (a); b = clipR (b); });
                {
                    // An asymmetric clip leaves a DC offset (the DC filter is before the drive,
                    // so it cannot catch it). High-pass what the clipper removed, at 5 Hz, and
                    // fade this in with the asymmetry so the symmetric clipper is unchanged.
                    const double dl = cl - l, dr = cr - r;
                    const double hl = clipDc[0].process (dl), hr = clipDc[1].process (dr);
                    if (asym > 0.0)
                    {
                        const double fade = std::min (1.0, asym * 20.0);
                        cl -= fade * (dl - hl); cr -= fade * (dr - hr);
                    }
                }
                if (currentLive) { red = std::max ({ red, std::abs (l) / std::max (std::abs (cl), 1e-12), std::abs (r) / std::max (std::abs (cr), 1e-12) }); }
                clipRedMax = std::max (clipRedMax, red);
                const double wet = v (kWetClip);
                l = mix (bl, cl, wet); r = mix (br, cr, wet);
            }
            else { l = bl; r = br; }
        }
    }

    inline void runModule (int m, double& l, double& r) noexcept
    {
        switch (m)
        {
            case modEq:     mod_eq (l, r); break;
            case modMatch:  mod_match (l, r); break;
            case modStereo: mod_stereo (l, r); break;
            case modMulti:  mod_mb (l, r); break;
            case modDynEq:  mod_dyn (l, r); break;
            case modGlue:   mod_glue (l, r); break;
            case modSat:    mod_sat (l, r); break;
            case modClip:   mod_clip (l, r); break;
            default: break;
        }
    }

    inline void processSample (double& l, double& r) noexcept
    {
        // Every module is crossfaded by its "wet" amount, so on/off switches are
        // click-free. Modules that are fully off are skipped (see updateActivity).
        const double inL = l, inR = r;

        // Input
        const double ig = v (kInGain);
        l *= ig; r *= ig;

        // The effects, in the user's order (second copies run in the secondary chain).
        // "Listen" captures what one effect changes: its output minus its input,
        // with the input delayed to match the oversampled stages.
        listenL = listenR = 0.0;
        for (int i = 0; i < activeCount; ++i)
        {
            const int slot = activeOrder[(size_t) i];
            MasterChain& owner = (isSecondCopy (slot) && second) ? *second : *this;
            const int m = moduleOfSlot (slot);
            if (slot == params.listen)
            {
                double pl = l, pr = r;
                if (m == modSat || m == modClip) { pl = listenDelay[0].process (pl); pr = listenDelay[1].process (pr); }
                owner.runModule (m, l, r);
                listenL = l - pl; listenR = r - pr;
            }
            else owner.runModule (m, l, r);
        }
        // Saturator and clipper latency compensation: when one isn't in the chain
        // its delay still applies, so the total latency never changes.
        for (MasterChain* c : { this, second.get() })
        {
            if (c == nullptr) continue;
            for (int m : { (int) modSat, (int) modClip })
                if (! c->inActive (m))
                {
                    auto& d = (m == modSat) ? c->satBypassDelay : c->clipBypassDelay;
                    l = d[0].process (l); r = d[1].process (r);
                }
        }

        // DC filter: removes any DC offset (which wastes limiter headroom) before the drive.
        {
            const double w = v (kWetDc);
            if (w > 0.0)
            {
                const double dl = dcFilter[0].process (l), dr = dcFilter[1].process (r);
                l = mix (l, dl, w); r = mix (r, dr, w);
            }
        }

        // Order changes: the duck sits here, before the drive and limiter, so the
        // silent stretch travels through the limiter's lookahead delay together
        // with the switch point.
        if (duckState != 0) { advanceDuck(); l *= duck; r *= duck; }

        // Drive (into the limiter)
        const double lg = v (kLimGain);
        l *= lg; r *= lg;


        // Limiter (with the optional multiband stage in front: it decides which band gives way;
        // the true-peak limiter after it still guarantees the ceiling)
        if (currentMb) mbLimiter.process (l, r);
        limiter.process (l, r);
        if (params.limOn)
        {
            // Sample-peak safety clamp. The limiter maths already guarantees this;
            // the clamp only catches floating-point rounding.
            const double c = dbToGainCached();
            l = std::clamp (l, -c, c); r = std::clamp (r, -c, c);
        }

        // Metering of the processed signal (before compare and dither)
        loud.process (l, r);
        const double tp = std::max (outTp[0].process (l), outTp[1].process (r));
        tpMaxBlock = std::max (tpMaxBlock, tp); // converted to dB once per block (identical: the conversion is monotonic)
        updatePsr (tp, l, r);
        lowEnd.process (l, r);
        corrXY = corrXY * corrDecay + l * r;
        corrXX = corrXX * corrDecay + l * l;
        corrYY = corrYY * corrDecay + r * r;
        corrXX = std::max (corrXX, 1e-12); corrYY = std::max (corrYY, 1e-12);

        // Compare: the dry input, delayed to line up with the output and scaled to
        // the same loudness (K-weighted, ~3 s average), so A/B is about tone and
        // dynamics, not volume.
        {
            const double dl = dryDelay[0].process (inL), dr = dryDelay[1].process (inR);
            const double kd = kWeighted (0, dl) + kWeighted (1, dr);
            const double kwOut = kWeighted (2, l) + kWeighted (3, r);
            eDry = kd + (eDry - kd) * matchCoef;
            eWet = kwOut + (eWet - kwOut) * matchCoef;
            if (eDry > 1.0e-9 && eWet > 1.0e-9)
            {
                const double target = std::clamp (std::sqrt (eWet / eDry), 0.03, 32.0);
                matchGain = target + (matchGain - target) * matchSmooth;
            }
            const double mdl = dl * matchGain, mdr = dr * matchGain;
            const double wOff = v (kCmpOff), wByp = v (kCmpByp), wDel = v (kCmpDelta);
            if (wOff < 1.0)
            {
                const double ol = wOff * l + wByp * mdl + wDel * (l - mdl);
                const double orr = wOff * r + wByp * mdr + wDel * (r - mdr);
                l = ol; r = orr;
            }
        }

        // Monitoring: mono check or side-only listen (affects what you hear, not the meters)
        if (v (kMonSt) < 1.0)
        {
            const double m = 0.5 * (l + r), sd = 0.5 * (l - r);
            const double ws = v (kMonSt), wm = v (kMonMono), wd = v (kMonSide);
            const double ol = ws * l + wm * m + wd * sd;
            const double orr = ws * r + wm * m + wd * sd;
            l = ol; r = orr;
        }

        // Listen: hear only what one effect changes (monitoring only)
        if (v (kListen) > 0.0)
        {
            const double c = dbToGainCached();
            const double w = v (kListen);
            l = mix (l, std::clamp (listenL, -c, c), w);
            r = mix (r, std::clamp (listenR, -c, c), w);
        }

        // Streaming preview: the playback gain a platform would apply (monitoring only,
        // after the meters). Smoothed; skipped entirely at exactly unity so off is bit-exact.
        if (previewGain != previewTarget)
        {
            previewGain = previewTarget + (previewGain - previewTarget) * previewCoef;
            if (std::abs (previewGain - previewTarget) < 1.0e-7) previewGain = previewTarget;
        }
        if (previewGain != 1.0) { l *= previewGain; r *= previewGain; }

        // Band audition: a 20 ms linear fade that ends exactly on 0 or 1, skipped
        // entirely when off (bit-exact).
        if (auditionMix != auditionTarget)
            auditionMix = auditionTarget > auditionMix ? std::min (auditionTarget, auditionMix + auditionStep)
                                                       : std::max (auditionTarget, auditionMix - auditionStep);
        if (auditionMix > 0.0)
        {
            double al = l, ar = r;
            if (auditionUseHp) { al = auditionHp[0].process (al); ar = auditionHp[1].process (ar); }
            if (auditionUseLp) { al = auditionLp[0].process (al); ar = auditionLp[1].process (ar); }
            l = mix (l, al, auditionMix); r = mix (r, ar, auditionMix);
        }

        // Dither
        l = dither.process (l, 0); r = dither.process (r, 1);
    }

    // K-weighting filters for the four compare-loudness channels (dry L/R, wet L/R); returns the squared output.
    inline double kWeighted (int ch, double x) noexcept
    {
        const double y = kw[(size_t) ch * 2 + 1].process (kw[(size_t) ch * 2].process (x));
        return y * y;
    }

    void setupKWeighting (double sr)
    {
        // Same coefficients as LoudnessMeter (BS.1770-4, sample-rate independent derivation)
        double f0 = 1681.974450955533, G = 3.999843853973347, Q = 0.7071752369554196;
        double K = std::tan (kPi * f0 / sr);
        const double Vh = std::pow (10.0, G / 20.0), Vb = std::pow (Vh, 0.4996667741545416);
        double a0 = 1.0 + K / Q + K * K;
        for (size_t i = 0; i < kw.size(); i += 2)
            kw[i].set ((Vh + Vb * K / Q + K * K) / a0, 2.0 * (K * K - Vh) / a0, (Vh - Vb * K / Q + K * K) / a0,
                       2.0 * (K * K - 1.0) / a0, (1.0 - K / Q + K * K) / a0);
        f0 = 38.13547087602444; Q = 0.5003270373238773;
        K = std::tan (kPi * f0 / sr);
        a0 = 1.0 + K / Q + K * K;
        for (size_t i = 1; i < kw.size(); i += 2)
            kw[i].set (1.0, -2.0, 1.0, 2.0 * (K * K - 1.0) / a0, (1.0 - K / Q + K * K) / a0);
        matchSmooth = msToCoef (50.0, sr);
    }

    double dbToGainCached() noexcept
    {
        if (params.limCeilingDb != cachedCeilDb) { cachedCeilDb = params.limCeilingDb; cachedCeil = dbToGain (cachedCeilDb); }
        return cachedCeil;
    }

    // exp-based dB to gain (identical maths to dbToGain, slightly cheaper)
    static inline double dbToGainFast (double db) noexcept { return std::exp (db * 0.11512925464970229); }

    // Measures the oversampler's phase delay at 1 kHz (48 kHz reference) and rounds it to whole samples.
    // The result depends only on (stages, sampleRate), so it is measured once per pair and
    // remembered: creating a chain or changing the rate then costs almost nothing.
    // Never called on the audio thread.
    static int measureOversamplerDelay (int stages = 3, double sampleRate = 48000.0)
    {
        static std::mutex lock;
        static std::vector<std::pair<std::pair<int, double>, int>> known;
        std::lock_guard<std::mutex> g (lock);
        for (const auto& k : known)
            if (k.first.first == stages && k.first.second == sampleRate) return k.second;
        const int d = measureOversamplerDelayUncached (stages, sampleRate);
        known.push_back ({ { stages, sampleRate }, d });
        return d;
    }
    static int measureOversamplerDelayUncached (int stages, double sampleRate)
    {
        Oversampler8x o;
        o.setStages (stages);
        const double f = 1000.0 / sampleRate;
        double sc = 0.0, ss = 0.0;
        const int N = 48000;
        for (int i = 0; i < N; ++i)
        {
            const double y = o.process (std::sin (2.0 * kPi * f * i), [] (double x) { return x; });
            if (i >= N / 2) { sc += y * std::cos (2.0 * kPi * f * i); ss += y * std::sin (2.0 * kPi * f * i); }
        }
        const double phase = std::atan2 (sc, ss); // input is sin(); output is sin(w(n - D)), so phase = -wD
        const double delay = -phase / (2.0 * kPi * f);
        return std::max (0, (int) std::lround (delay));
    }

    double fs = 44100.0;
    ChainParams params;
    std::array<Smoother, kNumSmooth> smooth;
    bool coeffsValid = false;

    std::array<std::array<Svf, 2>, 2> lowCut;
    int lowCutSlopeApplied = 0;
    std::array<std::array<MatchedBiquad, 4>, 4> eq;       // channels L, R, M, S
    std::array<std::array<MatchedBiquad, MatchEq::kBands>, 2> matchEq;
    LR4Crossover monoBassXo;
    LR4Allpass monoBassAp;
    std::array<LR4Crossover, 2> wXo;                       // per-band width split of the side
    LR4Allpass wXoAp;
    std::array<LR4Allpass, 2> wMidAp;                      // matching allpasses for the mid
    double safeEm = 0.0, safeEs = 0.0, safeEi = 0.0, safeGain = 1.0;
    double safeEnergyCoef = 0.999, safeAttCoef = 0.99, safeRelCoef = 0.999, safeOffCoef = 0.999;
    int safeWarm = 0;
    std::array<std::array<LR4Crossover, 2>, 4> xo;         // channels L, R, M, S
    std::array<LR4Allpass, 4> xoAp;
    std::array<std::array<LR4Allpass, 2>, 2> msAp;         // allpass pairs for the untouched M or S
    std::array<std::array<Compressor, 3>, 3> bandComp;     // [stereo, mid, side][band]
    std::array<DynamicBand, 2> dynBand;
    std::array<DynamicBand, 2> dynBandMS;                  // the same bands on M (channel 0) and S (channel 1)
    std::array<DynamicBand, 2> dynSc, dynScMS;             // detector filters when a band listens at another frequency
    std::array<std::array<Compressor, 3>, 2> dynComp;      // [band][stereo, mid, side]
    std::array<double, 2> dynFloor { 0.5, 0.5 };
    Compressor glue;
    std::array<Svf, 2> scHpf;
    StereoOversampler os;
    int osStages = 3;
    std::array<DelayLine, 2> satBypassDelay;
    std::array<DcBlocker, 2> dc;
    StereoOversampler clipOs;
    std::array<DelayLine, 2> clipBypassDelay;
    double clipRedMax = 1.0;
    std::array<DelayLine, 2> listenDelay;
    std::array<double, 2> adaaPrev {}, adaaPrevF {};  // previous oversampled clipper input and F(input) (ADAA state)
    std::array<DcBlocker, 2> dcFilter;   // optional DC removal before the drive
    std::array<DcBlocker, 2> clipDc;     // removes the offset an asymmetric clip creates
    double listenL = 0.0, listenR = 0.0;
    int satLatency = 0;
    TruePeakLimiter limiter;
    double currentLookahead = -1.0;
    Dither dither;
    LoudnessMeter loud;
    TruePeakDetector outTp[2];
    double tpMaxBlock = 0.0;
    double cachedTargets[kNumSmooth] {};
    bool targetsDirty = true;
    std::array<DelayLine, 2> dryDelay;
    std::array<Biquad, 8> kw;
    double eDry = 0.0, eWet = 0.0, matchGain = 1.0, matchCoef = 0.9999, matchSmooth = 0.999;
    double autoMakeupDb = 0.0, autoMakeupCoef = 0.9999;
    double corrXY = 0.0, corrXX = 1e-12, corrYY = 1e-12, corrDecay = 0.9995;

    // PSR / crest factor: 30 buckets of 100 ms (peak and energy) make the 3 s window.
    static constexpr int kPsrBuckets = 30;
    std::array<double, kPsrBuckets> psrPeak {}, psrEnergy {};
    int psrBucketLen = 4800, psrPos = 0, psrFilled = 0, psrN = 0;
    double psrCurPeak = 0.0, psrCurEnergy = 0.0;

    void resetPsr() noexcept
    {
        psrPeak.fill (0.0); psrEnergy.fill (0.0);
        psrPos = psrFilled = psrN = 0; psrCurPeak = psrCurEnergy = 0.0;
        meters.psr = meters.psrMin = meters.crest = 0.0; meters.psrValid = false;
    }

    inline void updatePsr (double tp, double l, double r) noexcept
    {
        psrCurPeak = std::max (psrCurPeak, tp);
        psrCurEnergy += 0.5 * (l * l + r * r);
        if (++psrN < psrBucketLen) return;
        psrPeak[(size_t) psrPos] = psrCurPeak; psrEnergy[(size_t) psrPos] = psrCurEnergy;
        psrPos = (psrPos + 1) % kPsrBuckets;
        psrFilled = std::min (psrFilled + 1, kPsrBuckets);
        psrN = 0; psrCurPeak = psrCurEnergy = 0.0;
        if (psrFilled < kPsrBuckets) return; // a full 3 s window, like the short-term loudness
        double pk = 0.0, e = 0.0;
        for (int i = 0; i < kPsrBuckets; ++i) { pk = std::max (pk, psrPeak[(size_t) i]); e += psrEnergy[(size_t) i]; }
        const double st = loud.getShortTerm();
        const double rms = std::sqrt (e / ((double) kPsrBuckets * psrBucketLen));
        if (st < -60.0 || pk <= 0.0 || rms <= 0.0) return; // silence: keep the last values
        const double pkDb = gainToDb (pk);
        meters.psr = pkDb - st;
        meters.crest = pkDb - gainToDb (rms);
        meters.psrMin = meters.psrValid ? std::min (meters.psrMin, meters.psr) : meters.psr;
        meters.psrValid = true;
    }
    double cachedCeilDb = 1000.0, cachedCeil = 1.0;
    double previewGain = 1.0, previewTarget = 1.0, previewCoef = 0.999;

    std::array<Svf, 2> auditionHp, auditionLp;
    bool auditionUseHp = false, auditionUseLp = false;
    double auditionMix = 0.0, auditionTarget = 0.0, auditionStep = 1.0 / 960.0;

    void setupAudition() noexcept
    {
        const double f = params.auditionHz;
        auditionTarget = f > 0.0 ? 1.0 : 0.0;
        if (f <= 0.0) return; // keep the last filters for the fade-out
        if (auditionMix == 0.0) { for (auto& x : auditionHp) x.reset(); for (auto& x : auditionLp) x.reset(); }
        const double nyq = 0.45 * fs;
        auditionUseHp = params.auditionKind != 1;
        auditionUseLp = params.auditionKind != 2;
        double lo = f, hi = f;
        if (params.auditionKind == 0)
        {
            // A bell's bandwidth in octaves from its Q, kept between half an octave and 3 octaves.
            const double q = std::max (0.1, params.auditionQ);
            const double bw = std::clamp (2.0 * std::asinh (1.0 / (2.0 * q)) / std::log (2.0), 0.5, 3.0);
            lo = f * std::pow (2.0, -0.5 * bw); hi = f * std::pow (2.0, 0.5 * bw);
        }
        for (auto& x : auditionHp) x.setup (Svf::Type::highpass, std::clamp (lo, 10.0, nyq), 0.7071, 0.0, fs);
        for (auto& x : auditionLp) x.setup (Svf::Type::lowpass, std::clamp (hi, 20.0, nyq), 0.7071, 0.0, fs);
    }
    ChainMeters meters;
};
} // namespace mb
