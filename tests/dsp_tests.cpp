// Numerical tests for the Master Blaster DSP core. They don't need JUCE.
#include "../Source/dsp/MasterChain.h"
#include "../Source/dsp/AutoMatch.h"
#include "../Source/dsp/Streaming.h"
#include "../Source/dsp/MultibandLimiter.h"
#include "../Source/dsp/Variations.h"
#include "../Source/dsp/ReferencePlayer.h"
#include "../Source/dsp/TonalTargets.h"
#include <cstdio>
#include <complex>
#include <ctime>
#include <algorithm>
#include <limits>
#include <random>
#include <string>

using namespace mb;

static int failures = 0;
static void check (bool ok, const std::string& what, double value)
{
    std::printf ("[%s] %-60s %.6g\n", ok ? " OK " : "FAIL", what.c_str(), value);
    if (! ok) ++failures;
}

// Amplitude and phase of a long sine through `fn`, measured by correlation.
template <typename Fn>
static double sineGainDb (double freq, double fs, Fn&& fn)
{
    const int N = (int) fs * 2;
    double sc = 0, ss = 0;
    for (int i = 0; i < N; ++i)
    {
        const double y = fn (std::sin (2 * kPi * freq / fs * i));
        if (i >= N / 2) { sc += y * std::cos (2 * kPi * freq / fs * i); ss += y * std::sin (2 * kPi * freq / fs * i); }
    }
    const double amp = 2.0 * std::sqrt (sc * sc + ss * ss) / (N / 2);
    return gainToDb (amp);
}

static void testHalfband()
{
    // Stage-1 upsampler: level of the image at (fs - f) relative to the tone at f.
    // A Blackman-Harris window keeps spectral leakage out of the measurement.
    const auto c = halfband::design (16, 0.0255);
    const double fs = 44100.0;
    for (double f : { 1000.0, 10000.0, 18000.0, 20000.0 })
    {
        halfband::Up2x up; up.init (c);
        const int N = 1 << 17, settle = 4096;
        std::vector<double> y;
        for (int i = 0; i < N / 2 + settle; ++i)
        {
            double a, b;
            up.process (std::sin (2 * kPi * f / fs * i), a, b);
            if (i >= settle) { y.push_back (a); y.push_back (b); }
        }
        auto level = [&] (double freq)
        {
            double sc = 0, ss = 0;
            const double M = (double) y.size();
            for (size_t k = 0; k < y.size(); ++k)
            {
                const double t = 2 * kPi * k / M;
                const double w = 0.35875 - 0.48829 * std::cos (t) + 0.14128 * std::cos (2 * t) - 0.01168 * std::cos (3 * t);
                const double ph = 2 * kPi * freq / (2 * fs) * (double) k;
                sc += y[k] * w * std::cos (ph); ss += y[k] * w * std::sin (ph);
            }
            return std::hypot (sc, ss);
        };
        const double rej = gainToDb (level (fs - f) / level (f), -300.0);
        check (rej < (f < 20000.0 ? -100.0 : -40.0), "halfband image rejection @" + std::to_string ((int) f) + " Hz (dB)", rej);
    }
}

static void testOversamplerPassband()
{
    for (double f : { 100.0, 1000.0, 10000.0, 18000.0, 20000.0 })
    {
        Oversampler8x o;
        const double g = sineGainDb (f, 44100.0, [&] (double x) { return o.process (x, [] (double v) { return v; }); });
        check (std::abs (g) < (f <= 18000.0 ? 0.01 : 0.1), "oversampler passband gain @" + std::to_string ((int) f) + " Hz (dB)", g);
    }
}

static void testCrossoverFlat()
{
    const double fs = 48000.0;
    for (double f : { 30.0, 150.0, 1000.0, 3500.0, 12000.0 })
    {
        LR4Crossover x1, x2; LR4Allpass ap;
        x1.setup (150.0, fs); x2.setup (3500.0, fs); ap.setup (3500.0, fs);
        const double g = sineGainDb (f, fs, [&] (double x)
        {
            double lo, rest, mid, hi;
            x1.process (x, lo, rest);
            x2.process (rest, mid, hi);
            return ap.process (lo) + mid + hi;
        });
        check (std::abs (g) < 0.001, "3-band LR4 sum flat @" + std::to_string ((int) f) + " Hz (dB)", g);
    }
}

static void testLoudness()
{
    for (double fs : { 44100.0, 48000.0, 96000.0 })
    {
        LoudnessMeter m; m.prepare (fs);
        const double a = dbToGain (-20.0);
        for (int i = 0; i < (int) (fs * 10); ++i) { const double x = a * std::sin (2 * kPi * 997.0 / fs * i); m.process (x, x); }
        check (std::abs (m.getIntegrated() - (-20.0)) < 0.05, "LUFS: -20 dBFS 997 Hz stereo sine @" + std::to_string ((int) fs), m.getIntegrated());

        LoudnessMeter m2; m2.prepare (fs);
        for (int i = 0; i < (int) (fs * 10); ++i) m2.process (std::sin (2 * kPi * 997.0 / fs * i), 0.0);
        check (std::abs (m2.getIntegrated() - (-3.01)) < 0.05, "LUFS: 0 dBFS 997 Hz single channel (expect -3.01)", m2.getIntegrated());
    }
}

static double truePeak16x (const std::vector<double>& x)
{
    // Independent check: 16x band-limited interpolation with a long sinc.
    double peak = 0.0;
    const int half = 64;
    for (size_t n = (size_t) half; n + (size_t) half < x.size(); ++n)
        for (int p = 0; p < 16; ++p)
        {
            const double t = p / 16.0;
            double acc = 0.0;
            for (int k = -half + 1; k <= half; ++k)
            {
                const double d = t - k;
                const double sinc = d == 0.0 ? 1.0 : std::sin (kPi * d) / (kPi * d);
                const double w = 0.5 + 0.5 * std::cos (kPi * d / (half + 1));
                acc += x[n + (size_t) k] * sinc * w;
            }
            peak = std::max (peak, std::abs (acc));
        }
    return peak;
}

static void testLimiter()
{
    const double fs = 44100.0;
    for (double look : { 1.0, 2.0, 5.0 })
    {
        TruePeakLimiter lim; lim.prepare (fs, 10.0); lim.setLookahead (look);
        lim.setParams (-1.0, 50.0, true, true);
        std::mt19937 rng (1234);
        std::normal_distribution<double> nd (0.0, 0.5);
        Svf bl1, bl2, br1, br2; // band-limit the noise to ~0.4 fs, roughly what real program material does
        for (auto* f : { &bl1, &bl2, &br1, &br2 }) f->setup (Svf::Type::lowpass, 16000.0, 0.7071, 0.0, fs);
        std::vector<double> outL, outR;
        double samplePeak = 0.0;
        const int N = (int) fs * 3;
        for (int i = 0; i < N; ++i)
        {
            // Loud noise, high-frequency sine bursts (they produce inter-sample peaks) and single-sample spikes
            double l = bl2.process (bl1.process (nd (rng))) + 0.8 * std::sin (2 * kPi * 11025.0 / fs * i + 0.785);
            double r = br2.process (br1.process (nd (rng)));
            if (i % 9000 == 0) { l = 8.0; r = -8.0; }
            lim.process (l, r);
            outL.push_back (l); outR.push_back (r);
            samplePeak = std::max ({ samplePeak, std::abs (l), std::abs (r) });
        }
        const double ceil = dbToGain (-1.0);
        check (samplePeak <= ceil + 1e-12, "limiter sample peak <= -1 dBFS (lookahead " + std::to_string (look) + " ms)", gainToDb (samplePeak));
        const double tp = gainToDb (std::max (truePeak16x (outL), truePeak16x (outR)));
        check (tp <= -1.0 + 0.01, "limiter true peak (independent 16x check) <= ceiling", tp);
    }

    // Latency: an impulse below the threshold must come out exactly at getLatency().
    TruePeakLimiter lim; lim.prepare (fs, 10.0); lim.setLookahead (2.0); lim.setParams (-1.0, 50.0, true, true);
    int found = -1;
    for (int i = 0; i < 1000; ++i)
    {
        double l = i == 0 ? 0.5 : 0.0, r = 0.0;
        lim.process (l, r);
        if (l > 0.25) found = i;
    }
    check (found == lim.getLatency(), "limiter impulse appears at reported latency", found);
}

static void testChain()
{
    const double fs = 48000.0;
    // Null test: with every module off, the output is the input delayed by the reported latency.
    {
        MasterChain c;
        ChainParams p;
        p.eqOn = false; p.stereoOn = false; p.mbOn = false; p.dynOn = false; p.compOn = false; p.satOn = false; p.limOn = false;
        p.dcFilter = false;
        c.setParams (p); c.prepare (fs);
        const int lat = c.getLatencySamples();
        std::vector<double> inL (8192), inR (8192);
        std::mt19937 rng (7); std::uniform_real_distribution<double> ud (-0.9, 0.9);
        for (size_t i = 0; i < inL.size(); ++i) { inL[i] = ud (rng); inR[i] = ud (rng); }
        auto L = inL, R = inR;
        c.process (L.data(), R.data(), (int) L.size());
        double err = 0.0;
        for (size_t i = (size_t) lat; i < L.size(); ++i)
            err = std::max ({ err, std::abs (L[i] - inL[i - (size_t) lat]), std::abs (R[i] - inR[i - (size_t) lat]) });
        check (err == 0.0, "chain bypassed = bit-exact delayed input (latency " + std::to_string (lat) + ")", err);
    }
    // Defaults: loud material, ceiling respected, no NaNs, CPU check.
    {
        MasterChain c;
        ChainParams p;
        p.mbOn = true; p.dynOn = true; p.satOn = true; p.satDriveDb = 6.0; p.satWarmth = 0.5; p.compAutoRelease = true; p.compAutoMakeup = true;
        p.limGainDb = 12.0;
        p.lowShelfDb = 2.0; p.highShelfDb = 1.5; p.width = 1.3;
        c.setParams (p); c.prepare (fs);
        std::mt19937 rng (3); std::normal_distribution<double> nd (0.0, 0.2);
        const int N = (int) fs * 10;
        std::vector<double> L (512), R (512);
        double peak = 0.0; bool finite = true;
        const auto t0 = std::clock();
        for (int done = 0; done < N; done += 512)
        {
            for (int i = 0; i < 512; ++i)
            {
                const int n = done + i;
                const double kick = std::sin (2 * kPi * 55.0 / fs * n) * std::exp (-(n % 24000) / 3000.0);
                L[(size_t) i] = nd (rng) + kick; R[(size_t) i] = nd (rng) + kick;
            }
            c.process (L.data(), R.data(), 512);
            for (int i = 0; i < 512; ++i)
            {
                finite &= std::isfinite (L[(size_t) i]) && std::isfinite (R[(size_t) i]);
                peak = std::max ({ peak, std::abs (L[(size_t) i]), std::abs (R[(size_t) i]) });
            }
        }
        const double secs = double (std::clock() - t0) / CLOCKS_PER_SEC;
        check (finite, "full chain output finite", 1);
        check (peak <= dbToGain (-1.0) + 1e-12, "full chain sample peak <= ceiling (dBFS)", gainToDb (peak));
        check (c.getMeters().truePeakMaxDb <= -1.0 + 0.01, "full chain true peak <= ceiling (dBTP)", c.getMeters().truePeakMaxDb);
        std::printf ("       full chain integrated loudness: %.2f LUFS\n", c.getMeters().integrated);
        check (secs < 10.0 * 0.25, "full chain CPU: realtime fraction (one core)", secs / 10.0);
    }
}


static void testMatchedEq()
{
    // Digital response must track the analog prototype right up to 20 kHz at 44.1 kHz.
    const double fs = 44100.0;
    struct Case { MatchedBiquad::Type t; double fc, q, db; const char* name; };
    const Case cases[] = { { MatchedBiquad::Type::highShelf, 12000, 0.7071, 6, "air shelf +6 dB @12k" },
                           { MatchedBiquad::Type::highShelf, 16000, 0.7071, -6, "air shelf -6 dB @16k" },
                           { MatchedBiquad::Type::bell, 10000, 4.0, -9, "bell -9 dB Q4 @10k" },
                           { MatchedBiquad::Type::lowShelf, 90, 0.7071, 4, "low shelf +4 dB @90" },
                           { MatchedBiquad::Type::bell, 300, 0.7, 3, "bell +3 dB @300" } };
    for (const auto& c : cases)
    {
        MatchedBiquad b; b.setup (c.t, c.fc, c.q, c.db, fs);
        const double A = std::pow (10.0, c.db / 40.0), sA = std::sqrt (A);
        double worst = 0.0;
        for (double f = 20.0; f < 20000.0; f *= 1.02)
        {
            const std::complex<double> s (0.0, f / c.fc);
            std::complex<double> h;
            if (c.t == MatchedBiquad::Type::bell) h = (s * s + s * (A / c.q) + 1.0) / (s * s + s / (A * c.q) + 1.0);
            else if (c.t == MatchedBiquad::Type::lowShelf) h = A * (s * s + s * (sA / c.q) + A) / (A * s * s + s * (sA / c.q) + 1.0);
            else h = A * (A * s * s + s * (sA / c.q) + 1.0) / (s * s + s * (sA / c.q) + A);
            worst = std::max (worst, std::abs (b.magnitudeDb (f, fs) - 20.0 * std::log10 (std::abs (h))));
        }
        check (worst < 0.5, std::string ("matched EQ vs analog, ") + c.name + " (worst dB)", worst);
    }
}

static void testTruePeakDetector()
{
    // Sum of 40 random sines up to 0.45 fs; compare against the exact continuous peak.
    std::mt19937 rng (5);
    std::uniform_real_distribution<double> u (0, 1);
    double worst = 0.0;
    for (int trial = 0; trial < 3; ++trial)
    {
        double f[40], ph[40];
        for (int k = 0; k < 40; ++k) { f[k] = u (rng) * 0.45; ph[k] = u (rng) * 6.28; }
        auto sig = [&] (double t) { double s = 0; for (int k = 0; k < 40; ++k) s += 0.1 * std::sin (2 * kPi * f[k] * t + ph[k]); return s; };
        TruePeakDetector d;
        std::vector<double> det;
        for (int i = 0; i < 2000; ++i) det.push_back (d.process (sig (i)));
        for (int n = 100; n < 1900; ++n)
        {
            double tp = 0;
            for (int j = 0; j <= 128; ++j) tp = std::max (tp, std::abs (sig (n + j / 128.0)));
            worst = std::max (worst, gainToDb (tp) - gainToDb (det[(size_t) (n + TruePeakDetector::kDelay)]));
        }
    }
    check (worst < 0.06, "true-peak detector worst underestimate, content to 0.45 fs (dB)", worst);
}

// Runs a chain on a stereo generator and returns the output (after `skip` samples).
template <typename Gen>
static void runChain (MasterChain& c, Gen&& gen, int n, std::vector<double>& outL, std::vector<double>& outR, int skip = 0)
{
    std::vector<double> L (256), R (256);
    for (int done = 0; done < n; done += 256)
    {
        for (int i = 0; i < 256; ++i) gen (done + i, L[(size_t) i], R[(size_t) i]);
        c.process (L.data(), R.data(), 256);
        for (int i = 0; i < 256; ++i)
            if (done + i >= skip) { outL.push_back (L[(size_t) i]); outR.push_back (R[(size_t) i]); }
    }
}

static ChainParams allOff()
{
    ChainParams p;
    p.eqOn = false; p.stereoOn = false; p.mbOn = false; p.dynOn = false; p.compOn = false; p.satOn = false; p.limOn = false;
    p.dcFilter = false;
    return p;
}

static double rmsDb (const std::vector<double>& x)
{
    double e = 0; for (double v : x) e += v * v;
    return gainToDb (std::sqrt (e / std::max<size_t> (1, x.size())));
}

static void testDynamicEq()
{
    const double fs = 48000.0;
    auto level = [&] (double freq, double ampDb)
    {
        MasterChain c; auto p = allOff();
        p.dynOn = true; p.dynHz = { 3000.0, 3000.0 }; p.dynQ = { 2.0, 2.0 };
        p.dynThreshDb = { -30.0, 0.0 }; p.dynRangeDb = { -6.0, 0.0 };
        c.setParams (p); c.prepare (fs);
        const double a = dbToGain (ampDb);
        std::vector<double> L, R;
        runChain (c, [&] (int i, double& l, double& r) { l = r = a * std::sin (2 * kPi * freq / fs * i); }, (int) fs, L, R, (int) fs / 2);
        return rmsDb (L) - gainToDb (a / std::sqrt (2.0));
    };
    const double loud = level (3000.0, -6.0), quiet = level (3000.0, -50.0), offBand = level (300.0, -6.0);
    check (loud < -5.0 && loud > -6.5, "dynamic EQ: loud in-band tone cut by ~range (dB)", loud);
    check (std::abs (quiet) < 0.05, "dynamic EQ: quiet in-band tone untouched (dB)", quiet);
    check (std::abs (offBand) < 0.3, "dynamic EQ: loud off-band tone barely touched (dB)", offBand);
}

static void testModesAndCompare()
{
    const double fs = 48000.0;
    // Mono input through mid-only and side-only EQ and multiband must stay mono (L == R).
    for (int mode : { 1, 2 })
    {
        MasterChain c; auto p = allOff();
        p.eqOn = true; p.eqMode = mode; p.highShelfDb = 6.0; p.lowShelfDb = -3.0;
        p.mbOn = true; p.mbMode = mode; p.bandThreshDb = { -30.0, -30.0, -30.0 }; p.bandRatio = { 3.0, 3.0, 3.0 };
        c.setParams (p); c.prepare (fs);
        std::mt19937 rng (2); std::normal_distribution<double> nd (0.0, 0.2);
        std::vector<double> L, R;
        runChain (c, [&] (int, double& l, double& r) { l = r = nd (rng); }, 48000, L, R);
        double diff = 0; for (size_t i = 0; i < L.size(); ++i) diff = std::max (diff, std::abs (L[i] - R[i]));
        check (diff < 1e-12, std::string ("mono input stays mono, ") + (mode == 1 ? "mid" : "side") + "-only EQ + multiband", diff);
    }
    // Side-only processing must leave a mono signal's level unchanged (it has no side).
    {
        MasterChain c; auto p = allOff();
        p.eqOn = true; p.eqMode = 2; p.highShelfDb = 9.0;
        c.setParams (p); c.prepare (fs);
        std::vector<double> L, R;
        runChain (c, [&] (int i, double& l, double& r) { l = r = 0.3 * std::sin (2 * kPi * 9000.0 / fs * i); }, 48000, L, R, 24000);
        const double d = rmsDb (L) - gainToDb (0.3 / std::sqrt (2.0));
        check (std::abs (d) < 0.01, "side-only air shelf leaves mono content untouched (dB)", d);
    }
    // Delta with every module off: once the level match settles, output ~ silence.
    {
        MasterChain c; auto p = allOff(); p.compare = 2;
        c.setParams (p); c.prepare (fs);
        std::mt19937 rng (4); std::normal_distribution<double> nd (0.0, 0.2);
        std::vector<double> L, R;
        runChain (c, [&] (int, double& l, double& r) { l = nd (rng); r = nd (rng); }, (int) fs * 12, L, R, (int) fs * 10);
        check (rmsDb (L) < -100.0, "delta of a transparent chain is silent (dBFS RMS)", rmsDb (L));
    }
    // Level-matched bypass: the bypassed signal plays at the processed loudness.
    {
        auto loudness = [&] (int compare)
        {
            MasterChain c; ChainParams p; p.limGainDb = 8.0; p.compare = compare;
            c.setParams (p); c.prepare (fs);
            std::mt19937 rng (6); std::normal_distribution<double> nd (0.0, 0.1);
            LoudnessMeter m; m.prepare (fs);
            std::vector<double> L, R;
            runChain (c, [&] (int i, double& l, double& r) { const double k = 0.5 * std::sin (2 * kPi * 60.0 / fs * i); l = nd (rng) + k; r = nd (rng) + k; },
                      (int) fs * 14, L, R, (int) fs * 8);
            for (size_t i = 0; i < L.size(); ++i) m.process (L[i], R[i]);
            return m.getIntegrated();
        };
        const double processed = loudness (0), bypass = loudness (1);
        check (std::abs (processed - bypass) < 0.5, "level-matched bypass within 0.5 LU of processed (LU diff)", processed - bypass);
    }
    // Auto makeup: glue compression with auto makeup keeps loudness close to the uncompressed level.
    {
        auto loudness = [&] (bool compOn)
        {
            MasterChain c; auto p = allOff(); p.compOn = compOn; p.compThreshDb = -30.0; p.compRatio = 3.0; p.compAutoMakeup = true;
            c.setParams (p); c.prepare (fs);
            std::mt19937 rng (8); std::normal_distribution<double> nd (0.0, 0.15);
            LoudnessMeter m; m.prepare (fs);
            std::vector<double> L, R;
            runChain (c, [&] (int, double& l, double& r) { l = nd (rng); r = nd (rng); }, (int) fs * 16, L, R, (int) fs * 10);
            for (size_t i = 0; i < L.size(); ++i) m.process (L[i], R[i]);
            return m.getIntegrated();
        };
        const double d = loudness (true) - loudness (false);
        check (std::abs (d) < 1.0, "glue auto makeup keeps loudness within 1 LU (LU diff)", d);
    }
}

static void testLoudnessRange()
{
    // EBU Tech 3342 cases: 20 s of a 1 kHz stereo tone at level A, then 20 s at level B. LRA = |A - B| (+/- 1 LU).
    const double fs = 48000.0;
    const std::pair<double, double> cases[] = { { -20.0, -30.0 }, { -20.0, -15.0 }, { -40.0, -20.0 } };
    for (auto [a, b] : cases)
    {
        LoudnessMeter m; m.prepare (fs);
        for (int seg = 0; seg < 2; ++seg)
        {
            const double amp = dbToGain (seg == 0 ? a : b);
            for (int i = 0; i < (int) fs * 20; ++i) { const double x = amp * std::sin (2 * kPi * 1000.0 / fs * i); m.process (x, x); }
        }
        const double expected = std::abs (a - b);
        check (std::abs (m.getLoudnessRange() - expected) <= 1.0,
               "LRA (EBU 3342) " + std::to_string ((int) a) + "/" + std::to_string ((int) b) + " dBFS, expect " + std::to_string ((int) expected) + " LU",
               m.getLoudnessRange());
    }
}

static void testClipperAndMonitor()
{
    const double fs = 48000.0;
    // Clipper alone (limiter off): a sine at twice the threshold comes out at about the threshold.
    {
        MasterChain c; auto p = allOff(); p.clipOn = true; p.clipLevelDb = 0.0; p.clipSoftness = 0.0; p.limCeilingDb = -6.0;
        c.setParams (p); c.prepare (fs);
        std::vector<double> L, R;
        const double amp = dbToGain (-6.0) * 2.0;
        runChain (c, [&] (int i, double& l, double& r) { l = r = amp * std::sin (2 * kPi * 200.0 / fs * i); }, (int) fs, L, R, (int) fs / 2);
        double peak = 0; for (double v : L) peak = std::max (peak, std::abs (v));
        check (std::abs (gainToDb (peak) - (-6.0)) < 0.5, "hard clipper holds a 2x sine at its threshold (dBFS)", gainToDb (peak));
    }
    // Clip then limit: the ceiling still holds, and the limiter works less hard.
    auto limiterWork = [&] (bool clip, double& peakOut, double& tpOut)
    {
        MasterChain c; ChainParams p; p.limGainDb = 12.0; p.clipOn = clip; p.clipLevelDb = 0.0; p.clipSoftness = 0.5;
        c.setParams (p); c.prepare (fs);
        std::mt19937 rng (9); std::normal_distribution<double> nd (0.0, 0.15);
        std::vector<double> L (256), R (256);
        double grSum = 0; int blocks = 0; peakOut = 0;
        for (int done = 0; done < (int) fs * 6; done += 256)
        {
            for (int i = 0; i < 256; ++i)
            {
                const double kick = 0.6 * std::sin (2 * kPi * 50.0 / fs * (done + i)) * std::exp (-((done + i) % 24000) / 3000.0);
                L[(size_t) i] = nd (rng) + kick; R[(size_t) i] = nd (rng) + kick;
            }
            c.process (L.data(), R.data(), 256);
            if (done > fs) { grSum += c.getMeters().limGrDb; ++blocks; for (int i = 0; i < 256; ++i) peakOut = std::max ({ peakOut, std::abs (L[(size_t) i]), std::abs (R[(size_t) i]) }); }
        }
        tpOut = c.getMeters().truePeakMaxDb;
        return grSum / blocks;
    };
    double pk0, tp0, pk1, tp1;
    const double grNoClip = limiterWork (false, pk0, tp0), grClip = limiterWork (true, pk1, tp1);
    check (grClip < grNoClip * 0.8, "clipper takes work off the limiter (avg limiter GR dB, clip on)", grClip);
    std::printf ("       (avg limiter GR without clipper: %.2f dB)\n", grNoClip);
    check (pk1 <= dbToGain (-1.0) + 1e-12 && tp1 <= -1.0 + 0.01, "clip + limit: true peak still <= ceiling (dBTP)", tp1);

    // Monitor modes
    {
        MasterChain c; auto p = allOff(); p.monitor = 1;
        c.setParams (p); c.prepare (fs);
        std::mt19937 rng (3); std::normal_distribution<double> nd (0.0, 0.2);
        std::vector<double> L, R;
        runChain (c, [&] (int, double& l, double& r) { l = nd (rng); r = nd (rng); }, 24000, L, R, 4800);
        double d = 0; for (size_t i = 0; i < L.size(); ++i) d = std::max (d, std::abs (L[i] - R[i]));
        check (d < 1e-15, "monitor mono: L == R", d);
    }
    {
        MasterChain c; auto p = allOff(); p.monitor = 2;
        c.setParams (p); c.prepare (fs);
        std::mt19937 rng (3); std::normal_distribution<double> nd (0.0, 0.2);
        std::vector<double> L, R;
        runChain (c, [&] (int, double& l, double& r) { l = r = nd (rng); }, 24000, L, R, 4800);
        check (rmsDb (L) < -200.0 || rmsDb (L) == -150.0, "monitor side: a mono signal is silent (dBFS RMS)", rmsDb (L));
    }
}

static void testToggleStress()
{
    // Switch modules and modes at random while audio plays: output must stay finite and under the ceiling.
    const double fs = 44100.0;
    MasterChain c; ChainParams p; p.limGainDb = 6.0;
    c.setParams (p); c.prepare (fs);
    std::mt19937 rng (21); std::normal_distribution<double> nd (0.0, 0.2); std::uniform_int_distribution<int> coin (0, 1), mode (0, 2);
    std::vector<double> L (128), R (128);
    double peak = 0; bool finite = true;
    for (int blk = 0; blk < (int) (fs * 20 / 128); ++blk)
    {
        if (blk % 40 == 0)
        {
            p.eqOn = coin (rng); p.eqMode = mode (rng); p.highShelfDb = 4.0; p.lowCutOn = coin (rng);
            p.stereoOn = coin (rng); p.monoBassOn = coin (rng);
            p.mbOn = coin (rng); p.mbMode = mode (rng); p.bandThreshDb = { -30.0, -30.0, -30.0 }; p.bandRatio = { 3.0, 3.0, 3.0 };
            p.matchOn = coin (rng); p.matchGainsDb = { 2.0, -1.0, 0.5, 0.0, 1.0, -2.0, 0.0, 1.5, -1.0, 2.0 };
            p.dynOn = coin (rng); p.compOn = coin (rng); p.compAutoMakeup = coin (rng); p.satOn = coin (rng); p.clipOn = coin (rng);
            c.setParams (p);
        }
        for (int i = 0; i < 128; ++i) { L[(size_t) i] = nd (rng); R[(size_t) i] = nd (rng); }
        c.process (L.data(), R.data(), 128);
        for (int i = 0; i < 128; ++i)
        {
            finite &= std::isfinite (L[(size_t) i]) && std::isfinite (R[(size_t) i]);
            peak = std::max ({ peak, std::abs (L[(size_t) i]), std::abs (R[(size_t) i]) });
        }
    }
    check (finite, "random module toggling: output finite", 1);
    check (peak <= dbToGain (-1.0) + 1e-12, "random module toggling: sample peak <= ceiling (dBFS)", gainToDb (peak));
}

static void testMatchEq()
{
    const double fs = 48000.0;
    std::vector<double> freqs;
    for (double f = 20.0; f < 20000.0; f *= std::pow (2.0, 1.0 / 24.0)) freqs.push_back (f);

    // 1) A curve made from known band gains is recovered.
    const std::array<double, MatchEq::kBands> truth { 3.0, -2.0, 0.0, 1.5, -1.0, 0.0, 2.0, -3.0, 1.0, 0.0 };
    std::vector<double> target;
    for (double f : freqs) target.push_back (MatchEq::responseDb (truth, f, fs));
    const auto g = MatchEq::fit (freqs, target, fs);
    double worstGain = 0.0;
    for (int i = 0; i < MatchEq::kBands; ++i) worstGain = std::max (worstGain, std::abs (g[(size_t) i] - truth[(size_t) i]));
    check (worstGain < 0.5, "match EQ fit recovers known band gains (worst dB error)", worstGain);

    // 2) A smooth tilt (-1.5 dB/octave around 1 kHz, the kind of gap a reference shows) is matched closely.
    std::vector<double> tilt;
    for (double f : freqs) tilt.push_back (std::clamp (-1.5 * std::log2 (f / 1000.0), -6.0, 6.0));
    const auto gt = MatchEq::fit (freqs, tilt, fs);
    double worst = 0.0;
    for (size_t k = 0; k < freqs.size(); ++k)
        if (freqs[k] > 40.0 && freqs[k] < 14000.0) worst = std::max (worst, std::abs (MatchEq::responseDb (gt, freqs[k], fs) - tilt[k]));
    check (worst < 0.75, "match EQ follows a 1.5 dB/oct tilt, 40 Hz-14 kHz (worst dB)", worst);

    // 3) Gains never exceed the gentle limit.
    std::vector<double> extreme (freqs.size(), 20.0);
    const auto ge = MatchEq::fit (freqs, extreme, fs);
    double mx = 0; for (double v : ge) mx = std::max (mx, std::abs (v));
    check (mx <= MatchEq::kMaxGainDb + 1e-9, "match EQ gains are limited to +/-6 dB", mx);

    // 4) In the chain, Amount scales the curve: band 1 kHz at +4 dB, amount 50 % -> about +2 dB at 1 kHz.
    MasterChain c; auto p = allOff();
    p.matchOn = true; p.matchAmount = 0.5; p.matchGainsDb = {}; p.matchGainsDb[5] = 4.0;
    c.setParams (p); c.prepare (fs);
    std::vector<double> L, R;
    runChain (c, [&] (int i, double& l, double& r) { l = r = 0.25 * std::sin (2 * kPi * 1000.0 / fs * i); }, (int) fs, L, R, (int) fs / 2);
    const double d = rmsDb (L) - gainToDb (0.25 / std::sqrt (2.0));
    check (std::abs (d - 2.0) < 0.1, "match EQ in chain: +4 dB band at 50 % amount gives +2 dB at 1 kHz", d);
}

static void setOrder (ChainParams& p, std::initializer_list<int> mods)
{
    p.orderCount = 0;
    for (int m : mods) p.order[(size_t) p.orderCount++] = m;
}

static void testChainOrder()
{
    const double fs = 48000.0;
    std::mt19937 rng0 (5); std::normal_distribution<double> nd0 (0.0, 0.25);
    std::vector<double> srcL (48000 * 2), srcR (srcL.size());
    for (size_t i = 0; i < srcL.size(); ++i) { srcL[i] = nd0 (rng0); srcR[i] = nd0 (rng0); }
    auto render = [&] (const ChainParams& p, std::vector<double>& L, std::vector<double>& R)
    {
        MasterChain c; c.setParams (p); c.prepare (fs);
        L = srcL; R = srcR;
        for (size_t at = 0; at < L.size(); at += 512) c.process (L.data() + at, R.data() + at, (int) std::min<size_t> (512, L.size() - at));
        return c.getLatencySamples();
    };

    // 1) Order matters for non-linear stages: a bright EQ before vs after heavy saturation.
    {
        auto p = allOff(); p.eqOn = true; p.lowCutOn = false; p.highShelfDb = 9.0; p.satOn = true; p.satDriveDb = 15.0;
        std::vector<double> a, b, ra, rb;
        setOrder (p, { modEq, modSat }); render (p, a, ra);
        setOrder (p, { modSat, modEq }); render (p, b, rb);
        double diff = 0; for (size_t i = 0; i < a.size(); ++i) diff = std::max (diff, std::abs (a[i] - b[i]));
        check (diff > 0.05, "EQ->Saturate differs from Saturate->EQ (max sample difference)", diff);
    }
    // 2) A module removed from the chain does nothing, even when it's switched on,
    //    and removing the saturator and clipper keeps the latency (bit-exact delayed input).
    {
        auto p = allOff(); p.eqOn = true; p.highShelfDb = 9.0; p.satOn = true; p.satDriveDb = 12.0; p.clipOn = true;
        setOrder (p, { modStereo, modMulti });
        std::vector<double> L, R;
        const int lat = render (p, L, R);
        double err = 0;
        for (size_t i = (size_t) lat; i < L.size(); ++i)
            err = std::max ({ err, std::abs (L[i] - srcL[i - (size_t) lat]), std::abs (R[i] - srcR[i - (size_t) lat]) });
        MasterChain ref; ref.setParams (allOff()); ref.prepare (fs);
        check (err == 0.0 && lat == ref.getLatencySamples(), "removed modules (EQ, Saturate, Clipper) are bypassed bit-exactly, same latency", err);
    }
    // 3) Reordering, removing and adding while audio plays: no clicks, NaNs or overs.
    {
        MasterChain c; ChainParams p; p.limGainDb = 6.0; p.mbOn = true; p.satOn = true; p.dynOn = true; p.clipOn = true;
        p.highShelfDb = 3.0;
        c.setParams (p); c.prepare (fs);
        const double f = 80.0, amp = 0.3;
        std::vector<double> L (256), R (256);
        double prev = 0.0, maxJump = 0.0, peak = 0.0; bool finite = true;
        std::mt19937 rng (17);
        int n = 0;
        for (int blk = 0; blk < (int) (fs * 8 / 256); ++blk)
        {
            if (blk % 60 == 30)
            {
                std::array<int, kNumModules> mods { modEq, modMatch, modStereo, modMulti, modDynEq, modGlue, modSat, modClip };
                std::shuffle (mods.begin(), mods.end(), rng);
                p.orderCount = 3 + (int) (rng() % 6);
                for (int i = 0; i < kNumModules; ++i) p.order[(size_t) i] = mods[(size_t) i];
                c.setParams (p);
            }
            for (int i = 0; i < 256; ++i, ++n) { L[(size_t) i] = R[(size_t) i] = amp * std::sin (2 * kPi * f / fs * n); }
            c.process (L.data(), R.data(), 256);
            for (int i = 0; i < 256; ++i)
            {
                finite &= std::isfinite (L[(size_t) i]);
                if (n > fs) maxJump = std::max (maxJump, std::abs (L[(size_t) i] - prev));
                prev = L[(size_t) i];
                peak = std::max (peak, std::abs (L[(size_t) i]));
            }
        }
        // An 80 Hz tone limited near the ceiling moves at most ~0.01 per sample; a click would be far bigger.
        check (finite && maxJump < 0.03, "random reordering while playing: no clicks (largest sample-to-sample step)", maxJump);
        check (peak <= dbToGain (-1.0) + 1e-12, "random reordering while playing: sample peak <= ceiling (dBFS)", gainToDb (peak));
    }
}

static void testCopiesListenLive()
{
    const double fs = 48000.0;
    auto toneGainDb = [&] (MasterChain& c, double freq, double amp = 0.1)
    {
        std::vector<double> L, R;
        runChain (c, [&] (int i, double& l, double& r) { l = r = amp * std::sin (2 * kPi * freq / fs * i); }, (int) fs, L, R, (int) fs / 2);
        return rmsDb (L) - gainToDb (amp / std::sqrt (2.0));
    };

    // 1) Two EQ copies in series add up: +3 dB bell in each -> +6 dB.
    {
        auto p = allOff(); p.eqOn = true; p.lowCutOn = false; p.lowMidHz = 300.0; p.lowMidDb = 3.0; p.lowMidQ = 1.0;
        auto p2 = p;
        setOrder (p, { modEq, modEq + kNumModules });
        MasterChain c; c.setParams (p, &p2); c.prepare (fs);
        const double g = toneGainDb (c, 300.0);
        check (std::abs (g - 6.0) < 0.05, "EQ used twice: two +3 dB bells give +6 dB", g);
    }
    // 2) The second copy has its own settings: copy 1 is +6 dB but not in the chain, copy 2 is flat.
    {
        auto p = allOff(); p.eqOn = true; p.lowCutOn = false; p.lowMidHz = 300.0; p.lowMidDb = 6.0;
        auto p2 = allOff(); p2.eqOn = true; p2.lowCutOn = false;
        setOrder (p, { modEq + kNumModules });
        MasterChain c; c.setParams (p, &p2); c.prepare (fs);
        const double g = toneGainDb (c, 300.0);
        check (std::abs (g) < 0.01, "second EQ copy uses its own (flat) settings", g);
    }
    // 3) Listen: hear only what an effect changes. A +6.02 dB bell (x2) on a tone -> the difference equals the tone.
    {
        auto p = allOff(); p.eqOn = true; p.lowCutOn = false; p.highMidHz = 1000.0; p.highMidDb = 6.0206; p.highMidQ = 1.0;
        p.listen = modEq;
        MasterChain c; c.setParams (p); c.prepare (fs);
        const double g = toneGainDb (c, 1000.0);
        check (std::abs (g) < 0.1, "Listen on a +6 dB bell returns what it adds (about the tone itself, dB)", g);
    }
    // 4) Live mode: about 0.5 ms latency, bit-exact when nothing processes, ceiling still held (sample peak).
    {
        auto p = allOff(); p.liveMode = true;
        MasterChain c; c.setParams (p); c.prepare (fs);
        const int lat = c.getLatencySamples();
        std::mt19937 rng (3); std::uniform_real_distribution<double> ud (-0.9, 0.9);
        std::vector<double> in (5120), L, R; // a whole number of 256-sample blocks
        for (auto& x : in) x = ud (rng);
        runChain (c, [&] (int i, double& l, double& r) { l = r = in[(size_t) i]; }, (int) in.size(), L, R);
        double err = 0;
        for (size_t i = (size_t) lat; i < L.size(); ++i) err = std::max (err, std::abs (L[i] - in[i - (size_t) lat]));
        check (lat <= 24 && err == 0.0, "Live mode: latency <= 24 samples at 48 kHz and bit-exact bypass (samples)", lat);

        ChainParams q; q.liveMode = true; q.limGainDb = 12.0; q.satOn = true; q.clipOn = true;
        MasterChain c2; c2.setParams (q); c2.prepare (fs);
        std::normal_distribution<double> nd (0.0, 0.3);
        std::vector<double> L2, R2;
        runChain (c2, [&] (int, double& l, double& r) { l = nd (rng); r = nd (rng); }, 48000, L2, R2, 4800);
        double pk = 0; for (size_t i = 0; i < L2.size(); ++i) pk = std::max ({ pk, std::abs (L2[i]), std::abs (R2[i]) });
        check (pk <= dbToGain (-1.0) + 1e-12, "Live mode: sample peak <= ceiling with +12 dB drive (dBFS)", gainToDb (pk));
    }
    // 5) Loudness report figures: maxima and measured time.
    {
        MasterChain c; auto p = allOff(); c.setParams (p); c.prepare (fs);
        std::vector<double> L, R;
        runChain (c, [&] (int i, double& l, double& r) { l = r = dbToGain (-20.0) * std::sin (2 * kPi * 997.0 / fs * i); }, (int) fs * 5, L, R);
        const auto& m = c.getMeters();
        check (std::abs (m.momentaryMax + 20.0) < 0.1 && std::abs (m.shortTermMax + 20.0) < 0.1 && std::abs (m.measuredSeconds - 5.0) < 0.15,
               "report figures: momentary/short-term max -20 LUFS, ~5 s measured", m.measuredSeconds);
    }
}

// A simple stand-in for a mix: loudness before the limiter rises 1:1 with drive;
// the limiter's average gain reduction grows with how far the peaks exceed the
// ceiling, and the clipper shaves part of those peaks first.
struct SimMix
{
    double base = -20.0, crest = 14.0, ceiling = -1.0;
    AutoMatchMeasurement measure (const AutoMatchSettings& s) const
    {
        const double pre = base + s.drive;
        const double shave = s.clipperActive ? 1.0 + 0.8 * (0.0 - s.clipLevelDb) : 0.0;
        const double over = std::max (0.0, pre + crest - shave - ceiling);
        AutoMatchMeasurement m;
        m.avgLimiterGrDb = 0.45 * over;
        m.maxLimiterGrDb = over;
        m.integratedLufs = pre - 0.85 * m.avgLimiterGrDb - 0.15 * shave;
        m.truePeakDb = ceiling;
        return m;
    }
};

static void testAutoMatchLogic()
{
    auto run = [] (SimMix mix, AutoMatchSettings s, AutoMatchAction& last, AutoMatchMeasurement& lastM)
    {
        AutoMatchLogic logic; logic.start();
        for (int i = 0; i < 12; ++i)
        {
            lastM = mix.measure (s);
            last = logic.next (lastM, s);
            if (last.kind == AutoMatchAction::setDrive) s.drive = last.value;
            else if (last.kind == AutoMatchAction::setClipLevel) s.clipLevelDb = last.value;
            else break;
        }
        return std::make_pair (logic.passCount(), s);
    };
    // 1) Converges quickly to a streaming target from the default drive.
    {
        AutoMatchSettings s; s.targetLufs = -10.0;
        AutoMatchAction a; AutoMatchMeasurement m;
        const auto [passes, fin] = run (SimMix(), s, a, m);
        check (a.kind == AutoMatchAction::done && std::abs (m.integratedLufs + 10.0) < 0.3 && passes <= 4,
               "Auto Match reaches -10 LUFS in <= 4 passes (passes)", passes);
    }
    // 2) A loud target with the clipper available: the clipper takes some of the work.
    {
        AutoMatchSettings s; s.targetLufs = -8.0; s.clipperActive = true;
        AutoMatchAction a; AutoMatchMeasurement withClip, noClip;
        const auto [p1, f1] = run (SimMix(), s, a, withClip);
        const bool done1 = a.kind == AutoMatchAction::done;
        s.clipperActive = false;
        run (SimMix(), s, a, noClip);
        check (done1 && f1.clipLevelDb < 0.0 && withClip.avgLimiterGrDb < noClip.avgLimiterGrDb,
               "Auto Match lowers the clipper level so the limiter works less (limiter GR dB with clipper)", withClip.avgLimiterGrDb);
        std::printf ("       (limiter GR without clipper: %.2f dB; clipper level set to %.1f dB; %d passes)\n", noClip.avgLimiterGrDb, f1.clipLevelDb, p1);
    }
    // 3) An impossible target stops with advice instead of looping.
    {
        AutoMatchSettings s; s.targetLufs = -2.0;
        AutoMatchAction a; AutoMatchMeasurement m;
        run (SimMix(), s, a, m);
        check (a.kind == AutoMatchAction::gaveUp && a.message.find ("Try") != std::string::npos,
               "Auto Match gives up with advice on an unreachable target", 1);
    }
    // 3b) Loud targets with a -1 dBTP ceiling get streaming-headroom advice; at -2 dBTP they don't.
    {
        AutoMatchSettings s; s.targetLufs = -10.0; s.ceilingDb = -1.0;
        AutoMatchAction a; AutoMatchMeasurement m;
        run (SimMix(), s, a, m);
        const bool warned = a.message.find ("-2 dBTP") != std::string::npos;
        s.ceilingDb = -2.0;
        run (SimMix(), s, a, m);
        const bool quiet = a.message.find ("-2 dBTP") == std::string::npos;
        check (warned && quiet, "Auto Match advises a -2 dBTP ceiling for loud streaming masters (only when needed)", 1);
    }
    // 4) The summary warns when the limiter is working hard.
    {
        AutoMatchSettings s; s.targetLufs = -7.0;
        AutoMatchAction a; AutoMatchMeasurement m;
        run (SimMix(), s, a, m);
        check (a.kind == AutoMatchAction::done && a.message.find ("working hard") != std::string::npos,
               "Auto Match summary warns when the limiter works hard", m.avgLimiterGrDb);
    }
}

// Worst inharmonic component (dBc, 20 Hz-20 kHz) of a sine through the chain, Blackman-Harris FFT.
static double worstAliasDbc (ChainParams p, double fs, double f, double ampDb)
{
    MasterChain c; c.setParams (p); c.prepare (fs);
    const size_t N = 1 << 15, skip = 8192;
    const double a = dbToGain (ampDb);
    std::vector<double> L, R;
    runChain (c, [&] (int i, double& l, double& r) { l = r = a * std::sin (2 * kPi * f / fs * i); }, (int) (N + skip), L, R);
    // DFT magnitudes via a simple radix-2 FFT
    std::vector<std::complex<double>> x (N);
    for (size_t i = 0; i < N; ++i)
    {
        const double t = 2 * kPi * (double) i / (double) N;
        x[i] = L[skip + i] * (0.35875 - 0.48829 * std::cos (t) + 0.14128 * std::cos (2 * t) - 0.01168 * std::cos (3 * t));
    }
    for (size_t i = 1, j = 0; i < N; ++i) { size_t bit = N >> 1; for (; j & bit; bit >>= 1) j ^= bit; j ^= bit; if (i < j) std::swap (x[i], x[j]); }
    for (size_t len = 2; len <= N; len <<= 1)
    {
        const std::complex<double> wl (std::cos (-2 * kPi / (double) len), std::sin (-2 * kPi / (double) len));
        for (size_t i = 0; i < N; i += len)
        {
            std::complex<double> w (1);
            for (size_t j = 0; j < len / 2; ++j) { const auto u = x[i + j], v = x[i + j + len / 2] * w; x[i + j] = u + v; x[i + j + len / 2] = u - v; w *= wl; }
        }
    }
    const double bin = fs / (double) N;
    std::vector<bool> harm (N / 2, false);
    for (int k = 1; k * f < fs / 2; ++k)
    {
        const int c0 = (int) std::lround (k * f / bin);
        for (int b = std::max (0, c0 - 8); b <= std::min ((int) N / 2 - 1, c0 + 8); ++b) harm[(size_t) b] = true;
    }
    double ref = 0, worst = 0;
    const int cf = (int) std::lround (f / bin);
    for (int b = cf - 6; b <= cf + 6; ++b) ref = std::max (ref, std::abs (x[(size_t) b]));
    for (size_t b = 3; b < N / 2; ++b)
        if (! harm[b] && b * bin > 20 && b * bin < 20000) worst = std::max (worst, std::abs (x[b]));
    return gainToDb (worst / ref, -300.0);
}

static void testCleanDriveAndRobustness()
{
    // Aliasing targets from the audit (44.1 kHz, 10 kHz tone): at least 80 dB down.
    {
        auto p = allOff(); p.clipOn = true; p.clipSoftness = 0.0; p.limCeilingDb = -6.0;
        const double hard = worstAliasDbc (p, 44100.0, 10000.0, 0.0);
        check (hard < -80.0, "hard clipper 6 dB over, 10 kHz @44.1k: aliasing below -80 dBc (8x + ADAA)", hard);
        p.clipSoftness = 0.5;
        const double soft = worstAliasDbc (p, 44100.0, 10000.0, 0.0);
        check (soft < -80.0, "soft clipper 6 dB over, 10 kHz @44.1k: aliasing below -80 dBc", soft);
        const double hard96 = worstAliasDbc (p, 96000.0, 10000.0, 0.0); // 4x at 96 kHz: same internal rate
        check (hard96 < -80.0, "soft clipper at 96 kHz (4x): aliasing below -80 dBc", hard96);
        auto q = allOff(); q.satOn = true; q.satDriveDb = 18.0;
        const double sat = worstAliasDbc (q, 44100.0, 10000.0, -3.0);
        check (sat < -80.0, "saturator 18 dB drive, 10 kHz @44.1k: aliasing below -80 dBc (8x)", sat);
    }
    // A NaN/Inf from the host must not poison the engine.
    {
        ChainParams p; p.mbOn = p.dynOn = p.satOn = p.clipOn = true; p.limGainDb = 6.0;
        MasterChain c; c.setParams (p); c.prepare (48000.0);
        std::vector<double> L (512), R (512);
        bool ok = true;
        for (int b = 0; b < 200; ++b)
        {
            for (int i = 0; i < 512; ++i) { L[(size_t) i] = R[(size_t) i] = 0.3 * std::sin (0.05 * (b * 512 + i)); }
            if (b == 50) { L[100] = std::numeric_limits<double>::quiet_NaN(); R[200] = std::numeric_limits<double>::infinity(); }
            c.process (L.data(), R.data(), 512);
            if (b > 52) for (int i = 0; i < 512; ++i) ok &= std::isfinite (L[(size_t) i]) && std::isfinite (R[(size_t) i]);
        }
        double pk = 0; for (double v : L) pk = std::max (pk, std::abs (v));
        check (ok && pk > 0.1, "NaN/Inf input: audio continues normally afterwards", pk);
    }
    // Dither goes quiet in digital silence (auto-blank) but is present on audio.
    {
        ChainParams p; p.dither = 2;
        MasterChain c; c.setParams (p); c.prepare (48000.0);
        std::vector<double> L (512), R (512);
        double silentPeak = 0;
        for (int b = 0; b < 200; ++b)
        {
            std::fill (L.begin(), L.end(), 0.0); std::fill (R.begin(), R.end(), 0.0);
            c.process (L.data(), R.data(), 512);
            if (b > 20) for (double v : L) silentPeak = std::max (silentPeak, std::abs (v));
        }
        check (silentPeak == 0.0, "16-bit dither switches off in digital silence (output exactly 0)", silentPeak);
    }
    // DC filter removes an input offset before the limiter.
    {
        ChainParams p = allOff(); p.dcFilter = true;
        MasterChain c; c.setParams (p); c.prepare (48000.0);
        std::vector<double> L, R;
        runChain (c, [&] (int i, double& l, double& r) { l = r = 0.2 + 0.1 * std::sin (2 * kPi * 1000.0 / 48000.0 * i); }, 48000 * 3, L, R, 48000 * 2);
        double mean = 0; for (double v : L) mean += v; mean /= (double) L.size();
        check (std::abs (mean) < 1e-3, "DC filter removes a 0.2 DC offset (remaining mean)", mean);
    }
}

// v1.7 limiter: styles, stereo link and transients.
static double limiterThdPct (int style, double f, double driveDb, double fs = 48000.0)
{
    TruePeakLimiter lim; lim.prepare (fs, 10.0); lim.setLookahead (2.0);
    lim.setParams (-1.0, 80.0, true, true); lim.setCharacter (style, 1.0, 0.0);
    const int skip = (int) fs, N = (int) fs * 2;
    const double a = dbToGain (-1.0 + driveDb);
    double re[11] {}, im[11] {};
    for (int i = 0; i < skip + N; ++i)
    {
        double l = a * std::sin (2 * kPi * f / fs * i), r = l;
        lim.process (l, r);
        if (i >= skip)
            for (int k = 1; k <= 10; ++k) { const double w = 2 * kPi * k * f / fs * i; re[k] += l * std::cos (w); im[k] += l * std::sin (w); }
    }
    double h = 0; for (int k = 2; k <= 10; ++k) h += re[k] * re[k] + im[k] * im[k];
    return 100.0 * std::sqrt (h / (re[1] * re[1] + im[1] * im[1]));
}

static void testLimiterStyles()
{
    const double fs = 44100.0, ceil = dbToGain (-1.0);
    const char* names[] = { "Classic", "Clean", "Punchy", "Loud" };

    // 1) The ceiling holds for every style, link and transients setting (independent 16x check).
    double worstTp = -100.0, worstSp = -100.0;
    for (int style = 0; style < 4; ++style)
        for (double link : { 1.0, 0.5, 0.0 })
            for (double trans : { 0.0, 1.0 })
            {
                TruePeakLimiter lim; lim.prepare (fs, 10.0); lim.setLookahead (2.0);
                lim.setParams (-1.0, 50.0, true, true); lim.setCharacter (style, link, trans);
                std::mt19937 rng (99);
                std::normal_distribution<double> nd (0.0, 0.5);
                Svf bl1, bl2, br1, br2;
                for (auto* f : { &bl1, &bl2, &br1, &br2 }) f->setup (Svf::Type::lowpass, 16000.0, 0.7071, 0.0, fs);
                std::vector<double> outL, outR;
                for (int i = 0; i < (int) fs; ++i)
                {
                    double l = bl2.process (bl1.process (nd (rng))) + 0.8 * std::sin (2 * kPi * 11025.0 / fs * i + 0.785);
                    double r = 0.6 * br2.process (br1.process (nd (rng))) + 1.5 * std::sin (2 * kPi * 50.0 / fs * i);
                    if (i % 7000 == 0) { l = 8.0; r = -0.3; }
                    if (i % 7000 == 3500) { l = 0.2; r = 6.0; }
                    lim.process (l, r);
                    outL.push_back (l); outR.push_back (r);
                    worstSp = std::max ({ worstSp, gainToDb (std::abs (l)), gainToDb (std::abs (r)) });
                }
                worstTp = std::max (worstTp, gainToDb (std::max (truePeak16x (outL), truePeak16x (outR))));
            }
    check (worstSp <= -1.0 + 1e-9, "limiter styles x link x transients: sample peak <= ceiling (dBFS)", worstSp);
    check (worstTp <= -1.0 + 0.01, "limiter styles x link x transients: true peak (16x check) <= ceiling (dBTP)", worstTp);

    // 2) Changing style, link and transients while limiting: ceiling holds, output finite.
    {
        TruePeakLimiter lim; lim.prepare (fs, 10.0); lim.setLookahead (2.0); lim.setParams (-1.0, 50.0, true, true);
        std::mt19937 rng (7); std::uniform_real_distribution<double> u (0.0, 1.0); std::normal_distribution<double> nd (0.0, 0.7);
        double pk = 0.0; bool finite = true;
        for (int i = 0; i < (int) fs * 2; ++i)
        {
            if (i % 1500 == 0) lim.setCharacter ((int) (u (rng) * 4), u (rng) < 0.3 ? 1.0 : u (rng), u (rng) < 0.3 ? 0.0 : u (rng));
            double l = nd (rng) + std::sin (2 * kPi * 45.0 / fs * i), r = nd (rng);
            lim.process (l, r);
            finite = finite && std::isfinite (l) && std::isfinite (r);
            pk = std::max ({ pk, std::abs (l), std::abs (r) });
        }
        check (finite && pk <= ceil + 1e-9, "limiter: changing style/link/transients while limiting keeps the ceiling (dBFS)", gainToDb (pk));
    }

    // 3) Bass distortion: Clean and Punchy hold the gain steady through a bass note.
    double thd[4];
    for (int style = 0; style < 4; ++style) thd[style] = limiterThdPct (style, 40.0, 6.0);
    std::printf ("       40 Hz sine, 6 dB GR, Auto Rel: THD Classic %.3f %%, Clean %.4f %%, Punchy %.4f %%, Loud %.3f %%\n",
                 thd[0], thd[1], thd[2], thd[3]);
    check (thd[1] < 0.01 && thd[1] < thd[0] * 0.05, "Clean: 40 Hz THD at 6 dB GR far below Classic (%)", thd[1]);
    check (thd[2] < 0.05, "Punchy: 40 Hz THD at 6 dB GR (%)", thd[2]);

    // 4) Stereo link: a left-only hit turns the right channel down when linked, not when unlinked.
    for (double link : { 1.0, 0.0 })
    {
        TruePeakLimiter lim; lim.prepare (fs, 10.0); lim.setLookahead (2.0);
        lim.setParams (-1.0, 50.0, true, true); lim.setCharacter (1, link, 0.0);
        double minR = 1.0;
        for (int i = 0; i < 4000; ++i)
        {
            double l = (i >= 1000 && i < 1100) ? 4.0 * std::sin (2 * kPi * 1000.0 / fs * i) : 0.0, r = 0.5;
            lim.process (l, r);
            if (i > lim.getLatency()) minR = std::min (minR, r);
        }
        const double grR = -gainToDb (minR / 0.5);
        if (link == 1.0) check (grR > 10.0, "Stereo Link 100 %: right channel follows the left's reduction (dB)", grR);
        else check (grR < 0.01, "Stereo Link 0 %: right channel untouched by a left-only hit (dB)", grR);
    }

    // 5) Transients: more of each hit's attack gets through (the gain falls later).
    double attack[2];
    for (int k = 0; k < 2; ++k)
    {
        TruePeakLimiter lim; lim.prepare (fs, 10.0); lim.setLookahead (5.0);
        lim.setParams (-1.0, 50.0, true, true); lim.setCharacter (1, 1.0, k == 0 ? 0.0 : 1.0);
        // Hits that rise over ~4 ms to well over the ceiling: measure the output energy of the rise.
        double e = 0.0;
        const int lat = lim.getLatency();
        for (int i = 0; i < (int) fs; ++i)
        {
            const int ph = i % 11025;
            const double env = ph < 176 ? ph / 176.0 : std::exp (-(ph - 176) / 2000.0);
            double l = 3.0 * env * std::sin (2 * kPi * 80.0 / fs * ph), r = l;
            lim.process (l, r);
            const int src = (i - lat) % 11025;
            if (i >= lat && src < 150 && i > 11025) e += l * l;
        }
        attack[k] = e;
    }
    const double gainDb = 10.0 * std::log10 (attack[1] / attack[0]);
    check (gainDb > 1.0, "Transients 100 %: more of the attack before a hit gets through (dB)", gainDb);

    // 6) Loudness at the same drive on music-like material (information only).
    for (int style = 0; style < 4; ++style)
    {
        TruePeakLimiter lim; lim.prepare (fs, 10.0); lim.setLookahead (2.0);
        lim.setParams (-1.0, 80.0, true, true); lim.setCharacter (style, 1.0, 0.0);
        std::mt19937 rng (5); std::normal_distribution<double> nd (0.0, 1.0);
        double lp = 0.0, e = 0.0; int n = 0;
        for (int i = 0; i < (int) fs * 4; ++i)
        {
            lp = 0.9 * lp + 0.1 * nd (rng);
            const int ph = i % 22050;
            const double kick = ph < 4000 ? 2.5 * std::exp (-ph / 900.0) * std::sin (2 * kPi * 55.0 / fs * ph) : 0.0;
            double l = 0.8 * lp + kick + 0.6 * std::sin (2 * kPi * 41.0 / fs * i), r = l;
            lim.process (l, r);
            if (i > (int) fs) { e += l * l; ++n; }
        }
        std::printf ("       music-like test, same drive: %-11s output %.2f dB RMS\n", names[style], gainToDb (std::sqrt (e / n)));
    }
}

static void testStreamingPreview()
{
    namespace st = mb::streaming;
    auto near = [] (double a, double b) { return std::abs (a - b) < 1e-9; };
    // 1) Gain per platform. A loud master: -9 LUFS, -1 dBTP.
    check (near (st::normalisationGainDb (st::spotify, -9.0, -1.0), -5.0), "Spotify, -9 LUFS: turned down 5 dB", st::normalisationGainDb (st::spotify, -9.0, -1.0));
    check (near (st::normalisationGainDb (st::apple, -9.0, -1.0), -7.0), "Apple (-16), -9 LUFS: turned down 7 dB", st::normalisationGainDb (st::apple, -9.0, -1.0));
    check (near (st::normalisationGainDb (st::youtube, -9.0, -1.0), -5.0), "YouTube, -9 LUFS: -5 dB", st::normalisationGainDb (st::youtube, -9.0, -1.0));
    check (near (st::normalisationGainDb (st::amazon, -9.0, -1.0), -5.0), "Amazon, -9 LUFS: -5 dB", st::normalisationGainDb (st::amazon, -9.0, -1.0));
    check (near (st::normalisationGainDb (st::tidal, -9.0, -1.0), -5.0), "Tidal, -9 LUFS: -5 dB", st::normalisationGainDb (st::tidal, -9.0, -1.0));
    check (near (st::normalisationGainDb (st::deezer, -9.0, -1.0), -6.0), "Deezer (-15), -9 LUFS: -6 dB", st::normalisationGainDb (st::deezer, -9.0, -1.0));
    // A quiet master: -20 LUFS. Spotify raises it only as far as -1 dBTP allows.
    check (near (st::normalisationGainDb (st::spotify, -20.0, -10.0), 6.0), "Spotify, -20 LUFS / -10 dBTP: +6 dB (full)", st::normalisationGainDb (st::spotify, -20.0, -10.0));
    check (near (st::normalisationGainDb (st::spotify, -20.0, -4.0), 3.0), "Spotify, -20 LUFS / -4 dBTP: +3 dB (peak-limited)", st::normalisationGainDb (st::spotify, -20.0, -4.0));
    check (near (st::normalisationGainDb (st::spotify, -20.0, 0.5), 0.0), "Spotify, -20 LUFS / +0.5 dBTP: not raised", st::normalisationGainDb (st::spotify, -20.0, 0.5));
    check (near (st::normalisationGainDb (st::apple, -20.0, -6.0), 4.0), "Apple, -20 LUFS / -6 dBTP: +4 dB", st::normalisationGainDb (st::apple, -20.0, -6.0));
    check (near (st::normalisationGainDb (st::youtube, -20.0, -10.0), 0.0), "YouTube, -20 LUFS: never turned up", st::normalisationGainDb (st::youtube, -20.0, -10.0));
    check (near (st::normalisationGainDb (st::deezer, -20.0, -10.0), 0.0), "Deezer, -20 LUFS: never turned up", st::normalisationGainDb (st::deezer, -20.0, -10.0));
    check (near (st::normalisationGainDb (st::spotify, -14.0, -1.0), 0.0), "Spotify, exactly -14 LUFS: 0 dB", st::normalisationGainDb (st::spotify, -14.0, -1.0));
    check (near (st::normalisationGainDb (st::spotify, -150.0, -150.0), 0.0) && near (st::normalisationGainDb (st::off, -9.0, -1.0), 0.0)
               && near (st::normalisationGainDb (99, -9.0, -1.0), 0.0),
           "nothing measured / preview off / bad index: 0 dB", 0.0);

    const double fs = 48000.0;
    std::mt19937 rng (21); std::normal_distribution<double> nd (0.0, 0.2);
    std::vector<double> srcL ((size_t) fs * 3), srcR (srcL.size());
    for (size_t i = 0; i < srcL.size(); ++i) { srcL[i] = nd (rng); srcR[i] = nd (rng); }
    auto gen = [&] (int i, double& l, double& r) { l = srcL[(size_t) i]; r = srcR[(size_t) i]; };

    // 2) Preview off is bit-exact: the default chain with previewGainDb = 0, and a chain whose
    //    preview was on and then switched off (once the fade has finished, ~2 s), match one that never used it.
    {
        MasterChain a, b; ChainParams p;
        a.setParams (p); a.prepare (fs);
        auto pb = p; pb.previewGainDb = -8.0;
        b.setParams (pb); b.prepare (fs);
        std::vector<double> La, Ra, Lb, Rb, tmpL (256), tmpR (256);
        // b: half a second with the preview on, then off.
        int done = 0;
        for (; done + 256 <= (int) srcL.size(); done += 256)
        {
            for (int i = 0; i < 256; ++i) { gen (done + i, tmpL[(size_t) i], tmpR[(size_t) i]); }
            if (done == (int) fs / 2 - ((int) fs / 2) % 256) b.setParams (p);
            b.process (tmpL.data(), tmpR.data(), 256);
            for (int i = 0; i < 256; ++i) { Lb.push_back (tmpL[(size_t) i]); Rb.push_back (tmpR[(size_t) i]); }
        }
        runChain (a, gen, done, La, Ra);
        double err = 0.0;
        for (size_t i = (size_t) fs * 5 / 2; i < La.size(); ++i) err = std::max ({ err, std::abs (La[i] - Lb[i]), std::abs (Ra[i] - Rb[i]) });
        check (err == 0.0, "preview switched off: output bit-exact vs never used (max diff)", err);
        double errNull = 0.0;
        MasterChain c; auto q = allOff(); c.setParams (q); c.prepare (fs);
        std::vector<double> Lc, Rc; runChain (c, gen, 24000, Lc, Rc);
        const int lat = c.getLatencySamples();
        for (size_t i = (size_t) lat; i < Lc.size(); ++i) errNull = std::max (errNull, std::abs (Lc[i] - srcL[i - (size_t) lat]));
        check (errNull == 0.0, "preview off, all modules off: bit-exact delayed input", errNull);
    }
    // 3) Preview on: the output is the processed signal scaled by the gain; meters unaffected; smooth change.
    {
        MasterChain a, b; auto p = allOff();
        a.setParams (p); a.prepare (fs);
        auto pb = p; pb.previewGainDb = -6.0;
        b.setParams (pb); b.prepare (fs);
        std::vector<double> La, Ra, Lb, Rb;
        runChain (a, gen, (int) fs * 2, La, Ra, (int) fs);
        runChain (b, gen, (int) fs * 2, Lb, Rb, (int) fs);
        const double diff = rmsDb (Lb) - rmsDb (La);
        check (std::abs (diff + 6.0) < 1e-6, "preview -6 dB: output level change (dB)", diff);
        check (a.getMeters().integrated == b.getMeters().integrated && a.getMeters().truePeakMaxDb == b.getMeters().truePeakMaxDb,
               "preview does not change the loudness / true-peak meters (LUFS)", b.getMeters().integrated);
        // Switch -6 dB -> 0 dB on a DC-like constant: the largest per-sample step in gain is small (no click).
        MasterChain c; c.setParams (pb); c.prepare (fs);
        std::vector<double> Lc, Rc;
        runChain (c, [] (int, double& l, double& r) { l = r = 0.5; }, 9600, Lc, Rc);
        c.setParams (p);
        Lc.clear(); Rc.clear();
        runChain (c, [] (int, double& l, double& r) { l = r = 0.5; }, 24000, Lc, Rc);
        double step = 0.0; for (size_t i = 1; i < Lc.size(); ++i) step = std::max (step, std::abs (Lc[i] - Lc[i - 1]));
        const double t90 = [&] { for (size_t i = 0; i < Lc.size(); ++i) if (Lc[i] > 0.5 * dbToGain (-0.6)) return 1000.0 * i / fs; return -1.0; }();
        check (step < 0.5 * 1e-3, "preview gain change is smoothed: largest sample step (of 0.5)", step);
        check (t90 > 50.0 && t90 < 400.0, "preview fade reaches -0.6 dB of the new gain in (ms)", t90);
    }
}

// Per-band stereo width (Stereo module) and Safe Width.
static void testPerBandWidth()
{
    const double fs = 48000.0;
    auto stereoOnly = [] { auto p = allOff(); p.stereoOn = true; p.monoBassOn = false; return p; };
    // Amplitude of the output's side (or mid) at `freq` for a side-only (or mid-only) sine input.
    auto level = [&] (const ChainParams& p, double freq, bool sideIn, bool sideOut)
    {
        MasterChain c; c.setParams (p); c.prepare (fs);
        std::vector<double> L, R;
        const int n = (int) fs, skip = n / 2;
        runChain (c, [&] (int i, double& l, double& r) { const double x = 0.25 * std::sin (2 * kPi * freq / fs * i); l = x; r = sideIn ? -x : x; }, n, L, R, skip);
        double sc = 0, ss = 0;
        const size_t len = (size_t) (n - skip); // whole number of cycles for every test frequency
        for (size_t i = 0; i < len; ++i)
        {
            const double y = sideOut ? 0.5 * (L[i] - R[i]) : 0.5 * (L[i] + R[i]);
            const double ph = 2 * kPi * freq / fs * (double) (i + (size_t) skip);
            sc += y * std::cos (ph); ss += y * std::sin (ph);
        }
        return gainToDb (2.0 * std::hypot (sc, ss) / (double) len / 0.25, -300.0);
    };
    const double freqs[] { 40.0, 150.0, 250.0, 600.0, 2000.0, 4000.0, 7000.0, 15000.0 };

    // 1) Band split forced on (a width a hair off 100 %): side and mid both stay flat.
    {
        auto p = stereoOnly(); p.bandWidth = { 1.0, 1.0, 1.0 + 1e-9 };
        double worstS = 0, worstM = 0;
        for (double f : freqs)
        {
            worstS = std::max (worstS, std::abs (level (p, f, true, true)));
            worstM = std::max (worstM, std::abs (level (p, f, false, false)));
        }
        check (worstS < 0.01, "per-band width: bands at 100 % sum flat, side 40 Hz-15 kHz (worst dB)", worstS);
        check (worstM < 0.01, "per-band width: mid stays flat through the matching allpass (worst dB)", worstM);
        // All three bands at 150 % = the overall Width at 150 %.
        p.bandWidth = { 1.5, 1.5, 1.5 };
        double worst150 = 0;
        for (double f : freqs) worst150 = std::max (worst150, std::abs (level (p, f, true, true) - gainToDb (1.5)));
        check (worst150 < 0.01, "per-band width: all bands at 150 % = +3.52 dB side, flat (worst error dB)", worst150);
    }
    // 2) Low Width 0 %: the lows go mono, the highs keep their width, the mid is untouched.
    {
        auto p = stereoOnly(); p.bandWidth = { 0.0, 1.0, 1.0 };
        const double s60 = level (p, 60.0, true, true), s8k = level (p, 8000.0, true, true), m60 = level (p, 60.0, false, false);
        check (s60 < -40.0, "Low Width 0 %: 60 Hz side removed (dB)", s60);
        check (std::abs (s8k) < 0.05, "Low Width 0 %: 8 kHz side unchanged (dB)", s8k);
        check (std::abs (m60) < 0.01, "Low Width 0 %: 60 Hz mid unchanged (dB)", m60);
        p.bandWidth = { 1.0, 1.0, 2.0 };
        const double h12k = level (p, 12000.0, true, true), h100 = level (p, 100.0, true, true);
        check (std::abs (h12k - gainToDb (2.0)) < 0.05 && std::abs (h100) < 0.1, "High Width 200 %: +6 dB side at 12 kHz, 100 Hz unchanged (12k dB)", h12k);
    }
    // 3) Safe Width: decorrelated noise at 200 % width.
    auto corrRun = [&] (bool safe, double inCorr, double& worstWin, std::vector<double>* outL = nullptr)
    {
        auto p = stereoOnly(); p.width = 2.0; p.safeWidth = safe;
        MasterChain c; c.setParams (p); c.prepare (fs);
        std::mt19937 rng (5); std::normal_distribution<double> nd (0.0, 0.1);
        const double a = std::sqrt (std::max (0.0, inCorr)), b = std::sqrt (1.0 - std::max (0.0, inCorr));
        std::vector<double> L, R;
        const int n = (int) fs * 4, skip = (int) fs;
        runChain (c, [&] (int i, double& l, double& r)
        {
            // The level jumps by 10 dB every 0.5 s, so the detector has to follow.
            const double env = (i / 24000) % 2 ? 1.0 : 0.3;
            const double common = nd (rng);
            l = env * (a * common + b * nd (rng)); r = env * (a * common + b * nd (rng));
        }, n, L, R, skip);
        double xy = 0, xx = 0, yy = 0; worstWin = 1.0;
        for (size_t i = 0; i < L.size(); ++i)
        {
            xy += L[i] * R[i]; xx += L[i] * L[i]; yy += R[i] * R[i];
            if ((i + 1) % 4800 == 0) { worstWin = std::min (worstWin, xy / std::sqrt (xx * yy + 1e-30)); xy = xx = yy = 0; }
        }
        if (outL) *outL = L;
    };
    {
        double wOff, wOn;
        corrRun (false, 0.0, wOff); corrRun (true, 0.0, wOn);
        check (wOff < -0.5, "Safe Width off: 200 % width on decorrelated noise, worst 100 ms correlation", wOff);
        check (wOn > -0.05, "Safe Width on: worst 100 ms correlation stays >= ~0", wOn);
        // A mono-safe widening (input correlation 0.8, still positive at 200 %) is left untouched.
        std::vector<double> a, b; double w1, w2;
        corrRun (false, 0.8, w1, &a); corrRun (true, 0.8, w2, &b);
        double diff = 0; for (size_t i = 0; i < a.size(); ++i) diff = std::max (diff, std::abs (a[i] - b[i]));
        check (diff < 1e-12, "Safe Width leaves a mono-safe widening alone (max sample difference)", diff);
    }
    // 4) Defaults are bit-exact: band widths moved away and back (and Safe Width on then off)
    //    return to exactly the default output.
    {
        auto p = allOff(); p.stereoOn = true; // stock Stereo defaults (Width 100 %, Mono Bass on); limiter off so no other state lingers
        MasterChain ref, mod;
        ref.setParams (p); ref.prepare (fs); mod.setParams (p); mod.prepare (fs);
        std::mt19937 rng (3); std::normal_distribution<double> nd (0.0, 0.2);
        std::vector<double> L (256), R (256), L2 (256), R2 (256);
        double err = 0;
        for (int done = 0, blk = 0; done < (int) fs * 3; done += 256, ++blk)
        {
            auto q = p;
            if (done < (int) fs) { q.bandWidth = { 0.5, 1.3, 1.8 }; q.safeWidth = true; }
            mod.setParams (q);
            for (int i = 0; i < 256; ++i) { L[(size_t) i] = nd (rng); R[(size_t) i] = 0.5 * L[(size_t) i] + nd (rng); }
            L2 = L; R2 = R;
            ref.process (L.data(), R.data(), 256); mod.process (L2.data(), R2.data(), 256);
            if (done > (int) fs * 2)
                for (int i = 0; i < 256; ++i) err = std::max ({ err, std::abs (L[(size_t) i] - L2[(size_t) i]), std::abs (R[(size_t) i] - R2[(size_t) i]) });
        }
        check (err == 0.0, "per-band width back at 100 % and Safe Width off: bit-exact default output", err);
    }
}

// v1.6 Compressor, verbatim, to prove the Classic style is bit-exact with it.
namespace legacy {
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
} // namespace legacy

// Glue styles: Classic bit-exact with v1.6; every style settles at the static
// curve's reduction; Smooth distorts a 50 Hz tone less than Classic at the same GR.
static void testGlueStyles()
{
    const double fs = 48000.0;
    {
        // Classic against the verbatim v1.6 compressor, on noise with changing settings.
        std::mt19937 rng (7);
        std::normal_distribution<double> nd (0.0, 0.3);
        bool exact = true;
        for (bool autoRel : { false, true })
        {
            Compressor c; legacy::Compressor ref;
            c.prepare (fs); ref.prepare (fs);
            for (int i = 0; i < 96000; ++i)
            {
                if (i % 32 == 0)
                {
                    const double thr = -30.0 + 10.0 * std::sin (i * 1e-4), rel = 100.0 + 50.0 * std::sin (i * 3e-5);
                    c.setParams (thr, 3.0, 6.0, 10.0, rel, 5.0, autoRel, Compressor::classic);
                    ref.setParams (thr, 3.0, 6.0, 10.0, rel, 5.0, autoRel);
                }
                const double x = nd (rng) * (i % 20000 < 10000 ? 1.0 : 0.05);
                exact &= c.process (x) == ref.process (x) && c.getReductionDb() == ref.getReductionDb();
            }
        }
        check (exact, "glue Classic style bit-exact with the v1.6 compressor (1 = yes)", exact ? 1.0 : 0.0);
    }

    // Step response: 1 kHz tone 12 dB over a -24 dB threshold, ratio 4 -> 9 dB static GR.
    const char* names[] { "Classic", "Smooth", "Punch" };
    double t90[3] {}, rel90[3] {};
    for (int st = 0; st < 3; ++st)
    {
        Compressor c; c.prepare (fs);
        c.setParams (-24.0, 4.0, 6.0, 10.0, 150.0, 5.0, false, st);
        double gr = 0, peakGr = 0; int onset = -1, off = -1;
        const int n = (int) (fs * 3);
        for (int i = 0; i < n; ++i)
        {
            const double a = i < 2 * (int) fs ? dbToGain (-12.0) : 0.0;
            c.process (a * std::sin (2 * kPi * 1000.0 / fs * i));
            const double y = c.getReductionDb();
            if (i < 2 * (int) fs)
            {
                if (onset < 0 && y > 0.9 * 9.0) onset = i;
                if (i > (int) fs) { gr += y; peakGr = std::max (peakGr, y); }
            }
            else if (off < 0 && y < 0.9) off = i - 2 * (int) fs;
        }
        gr /= fs - 1.0;
        t90[st] = onset / fs * 1000.0; rel90[st] = off / fs * 1000.0;
        check (std::abs (gr - 9.0) < 0.5, std::string ("glue ") + names[st] + ": steady GR on a +12 dB step (want 9 dB)", gr);
        check (peakGr < 10.0, std::string ("glue ") + names[st] + ": no GR overshoot after settling (dB)", peakGr);
        std::printf ("       %s: 90%% of GR after %.1f ms, release to 10%% after %.0f ms\n", names[st], t90[st], rel90[st]);
    }
    {
        // Smooth's release adapts: after a short burst it lets go faster than after a sustained passage.
        auto releaseAfter = [&] (double burstMs)
        {
            Compressor c; c.prepare (fs);
            c.setParams (-24.0, 4.0, 6.0, 10.0, 150.0, 5.0, false, Compressor::smooth);
            const int on = (int) (burstMs * 0.001 * fs);
            double peak = 0;
            for (int i = 0; i < on; ++i) { c.process (0.25 * std::sin (2 * kPi * 1000.0 / fs * i)); peak = std::max (peak, c.getReductionDb()); }
            for (int i = 0; i < (int) fs * 3; ++i) { c.process (0.0); if (c.getReductionDb() < 0.5 * peak) return 1000.0 * i / fs; }
            return 3000.0;
        };
        const double shortRel = releaseAfter (40.0), longRel = releaseAfter (2000.0);
        std::printf ("       Smooth: time to half GR after a 40 ms burst %.0f ms, after 2 s %.0f ms\n", shortRel, longRel);
        check (shortRel < 0.6 * longRel, "glue Smooth release faster after a transient than after a sustained passage (ms)", shortRel);
    }
    check (t90[2] > 1.5 * t90[0], "glue Punch attacks slower than Classic (ms to 90% GR)", t90[2]);
    check (rel90[2] < 0.75 * rel90[0], "glue Punch releases faster than Classic (ms to 10% GR)", rel90[2]);

    // 50 Hz tone, fast settings (where gain ripple shows): THD at matched reduction.
    auto run50 = [&] (int st, double thr, double& grOut)
    {
        Compressor c; c.prepare (fs);
        c.setParams (thr, 4.0, 6.0, 5.0, 60.0, 5.0, false, st);
        const int n = (int) fs * 3, start = (int) fs * 2;
        std::vector<double> y;
        double gr = 0;
        for (int i = 0; i < n; ++i)
        {
            const double x = 0.5 * std::sin (2 * kPi * 50.0 / fs * i);
            const double g = c.process (x);
            if (i >= start) { y.push_back (x * g); gr += c.getReductionDb(); }
        }
        grOut = gr / (double) y.size();
        auto amp = [&] (double f)
        {
            double sc = 0, ss = 0;
            for (size_t k = 0; k < y.size(); ++k)
            {
                const double ph = 2 * kPi * f / fs * (double) (k + (size_t) start);
                sc += y[k] * std::cos (ph); ss += y[k] * std::sin (ph);
            }
            return std::sqrt (sc * sc + ss * ss);
        };
        double h = 0;
        for (int k = 2; k <= 12; ++k) { const double a = amp (50.0 * k); h += a * a; }
        return 100.0 * std::sqrt (h) / amp (50.0);
    };
    double grC = 0;
    const double thdC = run50 (Compressor::classic, -16.0, grC);
    double thd[3] { thdC, 0, 0 }, grs[3] { grC, 0, 0 };
    for (int st = 1; st < 3; ++st)
    {
        // Find the threshold that gives the same average reduction as Classic.
        double lo = -40.0, hi = 0.0, gr = 0;
        for (int it = 0; it < 30; ++it)
        {
            const double mid = 0.5 * (lo + hi);
            thd[st] = run50 (st, mid, gr);
            (gr > grC ? lo : hi) = mid;
        }
        grs[st] = gr;
    }
    for (int st = 0; st < 3; ++st)
        std::printf ("       50 Hz, ratio 4, 5/60 ms: %s THD %.3f %% at %.2f dB GR\n", names[st], thd[st], grs[st]);
    check (std::abs (grs[1] - grC) < 0.1, "glue Smooth GR matched to Classic for the THD test (dB)", grs[1]);
    check (thd[1] < 0.5 * thdC, "glue Smooth THD on 50 Hz below half of Classic's (%)", thd[1]);
    check (thd[2] < thdC, "glue Punch THD on 50 Hz below Classic's (peak hold) (%)", thd[2]);

    // Chain level: the style menu reaches the glue compressor and its meter.
    for (int st = 0; st < 3; ++st)
    {
        MasterChain c; auto p = allOff();
        p.compOn = true; p.compStyle = st; p.compThreshDb = -24.0; p.compRatio = 4.0;
        c.setParams (p); c.prepare (fs);
        std::vector<double> L, R;
        runChain (c, [&] (int i, double& l, double& r) { l = r = 0.25 * std::sin (2 * kPi * 1000.0 / fs * i); }, (int) fs * 2, L, R, (int) fs);
        check (std::abs (c.getMeters().compGrDb - 9.0) < 0.6, std::string ("chain glue ") + names[st] + ": meter reads ~9 dB GR", c.getMeters().compGrDb);
    }
}

// Dynamic EQ per-band Mid / Side mode and Boost-below direction.
static void testDynEqModes()
{
    const double fs = 48000.0;
    auto run = [&] (int mode, bool below, double ampDb, bool sideOnly, std::vector<double>& L, std::vector<double>& R, bool dynOn = true)
    {
        MasterChain c; auto p = allOff();
        p.dynOn = dynOn; p.dynHz = { 3000.0, 3000.0 }; p.dynQ = { 2.0, 2.0 };
        p.dynThreshDb = { -30.0, 0.0 }; p.dynRangeDb = { -6.0, 0.0 };
        p.dynMode = { mode, 0 }; p.dynBelow = { below, false };
        c.setParams (p); c.prepare (fs);
        const double a = dbToGain (ampDb);
        std::mt19937 rng (3); std::normal_distribution<double> nd (0.0, 0.05);
        runChain (c, [&] (int i, double& l, double& r)
                  {
                      const double x = a * std::sin (2 * kPi * 3000.0 / fs * i);
                      if (sideOnly) { l = x; r = -x; } else { const double n = nd (rng); l = x + n; r = x + n; }
                  }, (int) fs, L, R, (int) fs / 2);
        return rmsDb (L) - gainToDb (a / std::sqrt (2.0));
    };
    {
        // Side mode on a mono signal: bit-exact with the module off.
        std::vector<double> L, R, L0, R0;
        run (2, false, -6.0, false, L, R);
        run (2, false, -6.0, false, L0, R0, false);
        bool same = L == L0 && R == R0;
        check (same, "dyn EQ Side mode leaves a loud mono signal bit-exact (1 = yes)", same ? 1.0 : 0.0);
    }
    std::vector<double> L, R;
    const double sideCut = run (2, false, -6.0, true, L, R);
    check (sideCut < -5.0 && sideCut > -6.5, "dyn EQ Side mode cuts a loud side-only tone by ~range (dB)", sideCut);
    bool antiphase = true; for (size_t i = 0; i < L.size(); ++i) antiphase &= std::abs (L[i] + R[i]) < 1e-12;
    check (antiphase, "dyn EQ Side mode keeps side-only content side-only (1 = yes)", antiphase ? 1.0 : 0.0);
    L.clear(); R.clear();
    const double midOnSide = run (1, false, -6.0, true, L, R);
    check (std::abs (midOnSide) < 0.01, "dyn EQ Mid mode leaves side-only content untouched (dB)", midOnSide);
    L.clear(); R.clear();
    const double stereoSide = run (0, false, -6.0, true, L, R);
    check (stereoSide < -5.0, "dyn EQ Stereo mode still cuts side content (dB)", stereoSide);

    // Boost below: a quiet in-band tone rises by |range|, a loud one is untouched.
    auto tone = [&] (bool below, double ampDb)
    {
        MasterChain c; auto p = allOff();
        p.dynOn = true; p.dynHz = { 3000.0, 3000.0 }; p.dynQ = { 2.0, 2.0 };
        p.dynThreshDb = { -30.0, 0.0 }; p.dynRangeDb = { -6.0, 0.0 }; p.dynBelow = { below, false };
        c.setParams (p); c.prepare (fs);
        const double a = dbToGain (ampDb);
        std::vector<double> L, R;
        runChain (c, [&] (int i, double& l, double& r) { l = r = a * std::sin (2 * kPi * 3000.0 / fs * i); }, (int) fs, L, R, (int) fs / 2);
        return rmsDb (L) - gainToDb (a / std::sqrt (2.0));
    };
    const double quietUp = tone (true, -50.0), loudUp = tone (true, -6.0);
    check (quietUp > 5.5 && quietUp < 6.05, "dyn EQ Boost below: quiet in-band tone raised by ~|range| (dB)", quietUp);
    check (std::abs (loudUp) < 0.05, "dyn EQ Boost below: loud in-band tone untouched (dB)", loudUp);
}

// PSR (peak to short-term loudness) and crest factor over 3 s.
static void testPsrCrest()
{
    const double fs = 48000.0;
    ChainParams p = allOff();
    MasterChain c; c.setParams (p); c.prepare (fs);
    std::vector<double> L, R;
    check (! c.getMeters().psrValid, "PSR: nothing shown before 3 s of audio", 0);
    const double a = dbToGain (-6.0);
    runChain (c, [&] (int i, double& l, double& r) { l = r = a * std::sin (2 * kPi * 997.0 / fs * i); }, (int) fs * 4, L, R);
    const auto& m = c.getMeters();
    // A stereo 997 Hz sine: crest factor 3.01 dB, and its loudness equals its peak level (BS.1770 calibration).
    check (m.psrValid && std::abs (m.crest - 3.0103) < 0.05, "crest factor of a sine = 3.01 dB", m.crest);
    check (std::abs (m.psr) < 0.2, "PSR of a stereo 997 Hz sine ~ 0 dB", m.psr);
    const double sinePsr = m.psr;
    // Short loud hits on a quiet bed raise the PSR; the minimum remembers the sine's value.
    runChain (c, [&] (int i, double& l, double& r) { l = r = (i % 24000 < 48 ? 0.9 : 0.02) * std::sin (2 * kPi * 997.0 / fs * i); }, (int) fs * 4, L, R);
    check (c.getMeters().psr > 15.0 && std::abs (c.getMeters().psrMin - sinePsr) < 0.05,
           "PSR rises for spiky material and the minimum is kept (dB)", c.getMeters().psr);
    c.resetLoudness();
    check (! c.getMeters().psrValid, "PSR: reset clears it", 0);
}

// Clipper curves (Smooth / Firm / Warm) and asymmetry.
static void testClipCurves()
{
    // Smooth with no asymmetry is the v1.8 clipper: the same output as before (checked by
    // the aliasing and drive tests above). Every curve stays anti-aliased.
    const char* names[] = { "Smooth", "Firm", "Warm" };
    for (int cv = 0; cv < 3; ++cv)
    {
        auto p = allOff(); p.clipOn = true; p.clipSoftness = 0.6; p.clipCurve = cv; p.limCeilingDb = -6.0;
        const double al = worstAliasDbc (p, 44100.0, 10000.0, 0.0);
        check (al < -80.0, std::string ("clip curve ") + names[cv] + ", 6 dB over, 10 kHz: aliasing below -80 dBc", al);
        p.clipAsym = 1.0;
        const double aa = worstAliasDbc (p, 44100.0, 10000.0, 0.0);
        check (aa < -80.0, std::string ("clip curve ") + names[cv] + " + full asymmetry: aliasing below -80 dBc", aa);
    }
    // Static curves: Firm never passes the threshold, all curves are continuous and monotonic,
    // and the ADAA antiderivative matches a numerical integral of the curve.
    for (int cv = 0; cv < 3; ++cv)
    {
        const auto side = ClipSide::make (0.5, 0.8, cv);
        double prev = 0.0, maxY = 0.0, worstG = 0.0, integ = 0.0;
        bool mono = true;
        const double dx = 1.0e-4;
        for (double x = dx; x < 4.0; x += dx)
        {
            const double y = side.f (x);
            integ += 0.5 * (side.f (x - dx) + y) * dx;
            mono = mono && y >= prev - 1e-12;
            maxY = std::max (maxY, y); prev = y;
            worstG = std::max (worstG, std::abs (side.G (x) - integ));
        }
        check (mono && maxY <= 0.5 + 1e-12, std::string ("clip curve ") + names[cv] + ": monotonic, never above the threshold", maxY);
        check (worstG < 1e-6, std::string ("clip curve ") + names[cv] + ": antiderivative matches the curve", worstG);
    }
    // Asymmetry clips the negative half earlier, which adds even harmonics.
    {
        auto p = allOff(); p.clipOn = true; p.clipSoftness = 0.3; p.limCeilingDb = -6.0; p.dcFilter = false;
        auto h2 = [&] (double asym)
        {
            p.clipAsym = asym;
            MasterChain c; c.setParams (p); c.prepare (48000.0);
            std::vector<double> L, R;
            const double f = 1000.0, fs = 48000.0;
            runChain (c, [&] (int i, double& l, double& r) { l = r = 0.9 * std::sin (2 * kPi * f / fs * i); }, 48000, L, R);
            double re1 = 0, im1 = 0, re2 = 0, im2 = 0, mn = 0, mx = 0;
            for (int i = 24000; i < 48000; ++i)
            {
                const double ph = 2 * kPi * f / fs * i;
                re1 += L[(size_t) i] * std::cos (ph); im1 += L[(size_t) i] * std::sin (ph);
                re2 += L[(size_t) i] * std::cos (2 * ph); im2 += L[(size_t) i] * std::sin (2 * ph);
                mn = std::min (mn, L[(size_t) i]); mx = std::max (mx, L[(size_t) i]);
            }
            return std::make_pair (gainToDb (std::hypot (re2, im2) / std::hypot (re1, im1), -300.0), mx + mn);
        };
        const auto sym = h2 (0.0), asy = h2 (1.0);
        check (sym.first < -100.0, "symmetric clipper: no 2nd harmonic (dBc)", sym.first);
        check (asy.first > -40.0 && asy.second > 0.05, "asymmetric clipper: 2nd harmonic and a lower negative peak (dBc)", asy.first);
        // No DC offset reaches the output.
        p.clipAsym = 1.0;
        MasterChain c; c.setParams (p); c.prepare (48000.0);
        std::vector<double> L, R;
        runChain (c, [&] (int i, double& l, double& r) { l = r = 0.9 * std::sin (2 * kPi * 1000.0 / 48000.0 * i); }, 96000, L, R);
        double dc = 0.0;
        for (int i = 48000; i < 96000; ++i) dc += L[(size_t) i];
        dc /= 48000.0;
        check (std::abs (dc) < 1e-4, "asymmetric clipper: no DC offset at the output", dc);
    }
}

// Genre targets and the dynamics safe zone.
static void testGenreTargets()
{
    using namespace mb::targets;
    bool sane = true;
    for (int g = 1; g < numGenres; ++g)
    {
        const auto& p = profile (g);
        sane = sane && p.targetLufs >= -24.0 && p.targetLufs <= -5.0 && p.plrMin < p.plrMax && p.lraMin < p.lraMax;
    }
    check (sane, "genre table: targets inside the Target knob's range, windows ordered", 0);
    check (evaluate (notSet, 3.0, 1.0).text.empty(), "no genre: no verdict", 0);
    const auto dense = evaluate (edm, 4.5, -100.0);
    check (dense.plr == SafeZone::tooDense && dense.lra == SafeZone::unknown && dense.text.find ("Denser") != std::string::npos,
           "EDM at PLR 4.5 dB: too dense (LRA not measured yet)", 4.5);
    const auto ok = evaluate (pop, 9.5, 6.0);
    check (ok.plr == SafeZone::inside && ok.lra == SafeZone::inside && ok.text.find ("usual range") != std::string::npos,
           "Pop at PLR 9.5 / LRA 6: in range", 9.5);
    check (evaluate (classical, 10.0, 12.0).plr == SafeZone::tooDense, "Classical at PLR 10: too dense", 10.0);
    check (evaluate (rock, 9.0, 1.5).lra == SafeZone::tooDense && evaluate (rock, 9.0, 1.5).text.find ("Glue") != std::string::npos,
           "Rock with LRA 1.5: flagged as flattened", 1.5);
    check (evaluate (pop, 14.0, 6.0).plr == SafeZone::tooOpen, "Pop at PLR 14: room for more loudness", 14.0);
    check (profile (-3).targetLufs == -14.0 && profile (99).targetLufs == -14.0, "out-of-range genre falls back to Not set", 0);

    // Auto Match's summary uses the genre's PLR window instead of the generic "very dense" note.
    AutoMatchLogic logic; logic.start();
    AutoMatchSettings st; st.targetLufs = -8.0; st.genre = edm; st.ceilingDb = -2.0;
    AutoMatchMeasurement m; m.integratedLufs = -8.0; m.avgLimiterGrDb = 2.0; m.truePeakDb = -2.0; // PLR 6
    const auto a = logic.next (m, st);
    check (a.kind == AutoMatchAction::done && a.message.find ("usual range for EDM") != std::string::npos
           && a.message.find ("Very dense") == std::string::npos, "Auto Match summary: EDM at PLR 6 is in range", 6.0);
    st.genre = acoustic; st.targetLufs = -8.0; logic.start();
    const auto b = logic.next (m, st);
    check (b.message.find ("Denser than typical Acoustic") != std::string::npos, "Auto Match summary: acoustic at PLR 6 is too dense", 6.0);
}

// Psychoacoustic (9-tap F-weighted) dither: noise moves out of 2-6 kHz.
static void testPsychoDither()
{
    auto bandNoise = [] (int mode, double fs, double lo, double hi)
    {
        Dither d; d.setMode (mode, fs);
        const size_t N = 1 << 15;
        std::vector<std::complex<double>> x (N);
        for (size_t i = 0; i < N + 4096; ++i)
        {
            const double in = 0.25 * std::sin (2 * kPi * 441.0 / fs * (double) i) + 1e-3 * std::sin (0.37 * (double) i);
            const double e = d.process (in, 0) - in;
            if (i >= 4096) x[i - 4096] = e * (0.5 - 0.5 * std::cos (2 * kPi * (double) (i - 4096) / (double) N));
        }
        for (size_t i = 1, j = 0; i < N; ++i) { size_t bit = N >> 1; for (; j & bit; bit >>= 1) j ^= bit; j ^= bit; if (i < j) std::swap (x[i], x[j]); }
        for (size_t len = 2; len <= N; len <<= 1)
        {
            const std::complex<double> wl (std::cos (-2 * kPi / (double) len), std::sin (-2 * kPi / (double) len));
            for (size_t i = 0; i < N; i += len)
            {
                std::complex<double> w (1);
                for (size_t j = 0; j < len / 2; ++j) { const auto u = x[i + j], v = x[i + j + len / 2] * w; x[i + j] = u + v; x[i + j + len / 2] = u - v; w *= wl; }
            }
        }
        double e = 0.0; int n = 0;
        for (size_t b = 1; b < N / 2; ++b) { const double f = (double) b * fs / (double) N; if (f >= lo && f < hi) { e += std::norm (x[b]); ++n; } }
        return 10.0 * std::log10 (e / std::max (1, n));
    };
    const double flat = bandNoise (Dither::tpdf16, 44100.0, 2000.0, 6000.0);
    const double first = bandNoise (Dither::shaped16, 44100.0, 2000.0, 6000.0);
    const double psy = bandNoise (Dither::psycho16, 44100.0, 2000.0, 6000.0);
    check (psy < flat - 12.0, "psychoacoustic dither: 2-6 kHz noise at least 12 dB below flat TPDF (dB)", psy - flat);
    check (psy < first - 6.0, "psychoacoustic dither: quieter at 2-6 kHz than first-order shaping (dB)", psy - first);
    const double psyTop = bandNoise (Dither::psycho16, 44100.0, 16000.0, 22050.0);
    check (std::isfinite (psyTop) && psyTop < flat + 40.0, "psychoacoustic dither: stable, noise pushed into the top octave (dB above flat)", psyTop - flat);
    const double psy48 = bandNoise (Dither::psycho16, 48000.0, 2000.0, 6000.0);
    check (psy48 < flat - 10.0, "psychoacoustic dither also works at 48 kHz (dB vs flat)", psy48 - flat);
    const double hr = bandNoise (Dither::psycho16, 96000.0, 2000.0, 6000.0);
    const double hr1 = bandNoise (Dither::shaped16, 96000.0, 2000.0, 6000.0);
    check (std::abs (hr - hr1) < 1.5, "at 96 kHz it falls back to first-order shaping (dB difference)", hr - hr1);
    // A full-scale clipped input must not make the loop run away.
    Dither d; d.setMode (Dither::psycho16, 44100.0);
    double worst = 0.0;
    for (int i = 0; i < 44100; ++i) worst = std::max (worst, std::abs (d.process (i % 2 ? 1.0 : -1.0, 0)));
    check (worst < 1.001, "psychoacoustic dither stays bounded on a full-scale square wave", worst);
}

// 12 dB/oct low cut: -3 dB at the corner, half the slope, less low-end group delay.
static void testLowCutSlope()
{
    const double fs = 48000.0;
    auto measure = [&] (int slope, double f, double& gdMs)
    {
        auto p = allOff(); p.eqOn = true; p.lowCutOn = true; p.lowCutHz = 30.0; p.lowCutSlope = slope; p.dcFilter = false;
        MasterChain c; c.setParams (p); c.prepare (fs);
        std::vector<double> L, R;
        const int n = (int) fs * 3;
        runChain (c, [&] (int i, double& l, double& r) { l = r = 0.5 * std::sin (2 * kPi * f / fs * i); }, n, L, R);
        double re = 0, im = 0, ri = 0, ii = 0;
        for (int i = n / 2; i < n; ++i)
        {
            const double ph = 2 * kPi * f / fs * i;
            re += L[(size_t) i] * std::cos (ph); im += L[(size_t) i] * std::sin (ph);
            ri += 0.5 * std::sin (ph) * std::cos (ph); ii += 0.5 * std::sin (ph) * std::sin (ph);
        }
        const std::complex<double> h = std::complex<double> (re, im) / std::complex<double> (ri, ii);
        gdMs = std::arg (h); // phase; turned into group delay below
        return gainToDb (std::abs (h));
    };
    double ph24a, ph24b, ph12a, ph12b;
    const double g24 = measure (0, 30.0, ph24a), g12 = measure (1, 30.0, ph12a);
    check (std::abs (g24 + 3.01) < 0.3 && std::abs (g12 + 3.01) < 0.3, "low cut 24 and 12 dB/oct: -3 dB at the corner", g12);
    const double a24 = measure (0, 15.0, ph24b), a12 = measure (1, 15.0, ph12b);
    check (std::abs (a24 + 24.1) < 1.0 && std::abs (a12 + 12.3) < 1.0, "an octave below: about -24 dB vs -12 dB", a12);
    // Group delay around 40-45 Hz from the phase difference (unwrapped by the small step).
    double p1, p2, q1, q2;
    measure (0, 40.0, p1); measure (0, 45.0, p2); measure (1, 40.0, q1); measure (1, 45.0, q2);
    auto unwrap = [] (double d) { while (d > kPi) d -= 2 * kPi; while (d < -kPi) d += 2 * kPi; return d; };
    // The correlation above yields the conjugate response, so the phase slope's sign is flipped.
    // The chain latency adds the same delay to both, so the difference is the filters' alone.
    const double gd24 = unwrap (p2 - p1) / (2 * kPi * 5.0) * 1000.0, gd12 = unwrap (q2 - q1) / (2 * kPi * 5.0) * 1000.0;
    check (gd12 < gd24 - 3.0, "12 dB/oct: at least 3 ms less bass group delay at 40-45 Hz (ms, 24 vs 12)", gd24 - gd12);
}

// Band audition (Alt-drag a frequency knob): monitoring-only band-pass.
static void testBandAudition()
{
    const double fs = 48000.0;
    auto level = [&] (double f, double hz, int kind, double* meterLufs = nullptr)
    {
        auto p = allOff(); p.auditionHz = hz; p.auditionQ = 1.0; p.auditionKind = kind;
        MasterChain c; c.setParams (p); c.prepare (fs);
        std::vector<double> L, R;
        const int n = (int) fs * 2;
        runChain (c, [&] (int i, double& l, double& r) { l = r = 0.25 * std::sin (2 * kPi * f / fs * i); }, n, L, R);
        double e = 0;
        for (int i = n / 2; i < n; ++i) e += L[(size_t) i] * L[(size_t) i];
        if (meterLufs) *meterLufs = c.getMeters().shortTerm;
        return gainToDb (std::sqrt (e / (n / 2)) / (0.25 / std::sqrt (2.0)));
    };
    double mOn, mOff;
    const double inBand = level (1000.0, 1000.0, 0, &mOn);
    const double far = level (8000.0, 1000.0, 0);
    level (1000.0, 0.0, 0, &mOff);
    check (inBand > -2.0 && far < -24.0, "audition bell at 1 kHz: passes 1 kHz, 8 kHz at least 24 dB down (dB)", far);
    check (std::abs (mOn - mOff) < 1e-9, "audition is monitoring only: meters unchanged", mOn - mOff);
    check (level (60.0, 200.0, 1) > -1.0 && level (2000.0, 200.0, 1) < -18.0, "audition low shelf: hears below the corner", 0);
    check (level (9000.0, 3000.0, 2) > -1.0 && level (300.0, 3000.0, 2) < -18.0, "audition high shelf: hears above the corner", 0);
    // Off is bit-exact: no audition vs a run whose audition was switched on and off again long ago.
    auto p = allOff(); p.limOn = true; p.limGainDb = 4.0;
    MasterChain a, b; a.setParams (p); a.prepare (fs); b.setParams (p); b.prepare (fs);
    std::vector<double> La, Ra, Lb, Rb;
    runChain (a, [&] (int i, double& l, double& r) { l = 0.5 * std::sin (0.01 * i); r = 0.4 * std::sin (0.013 * i); }, 5120, La, Ra);
    p.auditionHz = 500.0; b.setParams (p);
    runChain (b, [&] (int i, double& l, double& r) { l = 0.5 * std::sin (0.01 * i); r = 0.4 * std::sin (0.013 * i); }, 2560, Lb, Rb);
    p.auditionHz = 0.0; b.setParams (p);
    std::vector<double> Lb2, Rb2;
    runChain (b, [&] (int i, double& l, double& r) { l = 0.5 * std::sin (0.01 * (i + 2560)); r = 0.4 * std::sin (0.013 * (i + 2560)); }, 2560, Lb2, Rb2);
    // After the 20 ms fade-out (well within 2560 samples) the output equals the never-auditioned run.
    double diff = 0.0;
    for (int i = 2000; i < 2560; ++i) diff = std::max (diff, std::abs (Lb2[(size_t) i] - La[(size_t) (i + 2560)]));
    check (diff == 0.0, "audition off again: output bit-exact after the fade", diff);
}

// Moving EQ: coefficient stepping products (every kChunk samples) stay low.
static void testEqAutomationProducts()
{
    const double fs = 48000.0;
    auto p = allOff(); p.eqOn = true; p.lowCutOn = false; p.highMidHz = 1500.0; p.highMidQ = 1.0;
    MasterChain c; c.setParams (p); c.prepare (fs);
    const size_t N = 1 << 16;
    std::vector<double> out, L (256), R (256);
    long t = 0;
    for (size_t done = 0; done < N + 16384; done += 256)
    {
        p.highMidDb = ((t / 4800) % 2) ? 6.0 : 0.0; // toggles every 100 ms; the 20 ms smoother ramps it
        c.setParams (p);
        for (int i = 0; i < 256; ++i) L[(size_t) i] = R[(size_t) i] = 0.3 * std::sin (2 * kPi * 1000.0 / fs * (double) (t + i));
        c.process (L.data(), R.data(), 256); t += 256;
        if (done >= 16384) out.insert (out.end(), L.begin(), L.end());
    }
    std::vector<std::complex<double>> x (N);
    for (size_t i = 0; i < N; ++i) x[i] = out[i] * (0.5 - 0.5 * std::cos (2 * kPi * (double) i / (double) N));
    for (size_t i = 1, j = 0; i < N; ++i) { size_t bit = N >> 1; for (; j & bit; bit >>= 1) j ^= bit; j ^= bit; if (i < j) std::swap (x[i], x[j]); }
    for (size_t len = 2; len <= N; len <<= 1)
    {
        const std::complex<double> wl (std::cos (-2 * kPi / (double) len), std::sin (-2 * kPi / (double) len));
        for (size_t i = 0; i < N; i += len)
        {
            std::complex<double> w (1);
            for (size_t j = 0; j < len / 2; ++j) { const auto u = x[i + j], v = x[i + j + len / 2] * w; x[i + j] = u + v; x[i + j + len / 2] = u - v; w *= wl; }
        }
    }
    // Ignore the intended gain movement (sidebands within 300 Hz of the tone and its harmonics).
    double ref = 0.0, worst = 0.0;
    const double bin = fs / (double) N;
    for (size_t b = 1; b < N / 2; ++b)
    {
        const double f = (double) b * bin, m = std::abs (x[b]);
        if (std::abs (f - 1000.0) < 60.0) ref = std::max (ref, m);
        else if (f > 20.0 && f < 20000.0 && std::abs (f - 1000.0) > 300.0 && std::abs (f - 2000.0) > 300.0 && std::abs (f - 3000.0) > 300.0)
            worst = std::max (worst, m);
    }
    const double dbc = gainToDb (worst / ref, -300.0);
    check (dbc < -75.0, "EQ gain automation: stepping products below -75 dBc", dbc);
}

// Dynamic EQ shelves and a detector at another frequency.
static void testDynShelvesAndDetect()
{
    const double fs = 48000.0;
    // 1. The shelf shape with a fixed gain of 0.5 (-6 dB): monotonic from unity to -6 dB, no bump.
    for (int shape : { (int) DynamicBand::lowShelf, (int) DynamicBand::highShelf })
    {
        double prev = shape == DynamicBand::lowShelf ? -100.0 : 100.0, lo = 1e9, hi = -1e9;
        bool mono = true;
        // Exact response from the impulse response: y = x + (0.5 - 1) * part(x) is linear.
        std::vector<double> h (16384);
        {
            DynamicBand d; d.setup (500.0, 1.0, fs, shape);
            for (size_t i = 0; i < h.size(); ++i) { const double x = i == 0 ? 1.0 : 0.0; h[i] = x - 0.5 * d.part (0, x); }
        }
        for (double f = 20.0; f < 20000.0; f *= 1.12)
        {
            std::complex<double> H = 0.0;
            for (size_t i = 0; i < h.size(); ++i) H += h[i] * std::polar (1.0, -2 * kPi * f / fs * (double) i);
            const double db = gainToDb (std::abs (H));
            mono = mono && (shape == DynamicBand::lowShelf ? db >= prev - 1e-3 : db <= prev + 1e-3);
            prev = db; lo = std::min (lo, db); hi = std::max (hi, db);
        }
        check (mono && hi < 0.01 && lo > -6.03, shape == DynamicBand::lowShelf ? "dynamic low shelf: monotonic 0 to -6 dB, no bump" : "dynamic high shelf: monotonic 0 to -6 dB, no bump", lo);
    }
    // 2. In the chain: a dynamic low shelf cuts a loud 50 Hz tone by the range, leaves a loud 5 kHz tone alone.
    auto toneGain = [&] (ChainParams p, double fLoud, double aLoud, double fMeas, double aMeas)
    {
        MasterChain c; c.setParams (p); c.prepare (fs);
        std::vector<double> L, R;
        const int n = (int) fs * 2;
        runChain (c, [&] (int i, double& l, double& r) { l = r = aLoud * std::sin (2 * kPi * fLoud / fs * i) + aMeas * std::sin (2 * kPi * fMeas / fs * i); }, n, L, R);
        const int lat = c.getLatencySamples();
        double re = 0, im = 0;
        for (int i = n / 2; i < n; ++i)
        {
            const double ph = 2 * kPi * fMeas / fs * (i - lat);
            re += L[(size_t) i] * std::sin (ph); im += L[(size_t) i] * std::cos (ph);
        }
        return gainToDb (2.0 * std::hypot (re, im) / (n / 2) / aMeas);
    };
    auto p = allOff(); p.dynOn = true; p.dynShape = { DynamicBand::lowShelf, DynamicBand::bell };
    p.dynHz = { 400.0, 3000.0 }; p.dynThreshDb = { -30.0, 0.0 }; p.dynRangeDb = { -6.0, 0.0 };
    // A first-order shelf is gentle: a decade below its 400 Hz corner it reaches -5.9 of the -6 dB.
    const double bass = toneGain (p, 40.0, 0.0, 40.0, 0.5);
    const double treble = toneGain (p, 5000.0, 0.0, 5000.0, 0.5);
    check (bass < -5.7 && bass > -6.05 && std::abs (treble) < 0.3, "dynamic low shelf: loud 40 Hz cut by the range, 5 kHz untouched (dB)", bass);
    // 3. Detect -3 oct: a 1 kHz bell listens at 125 Hz, so a quiet 1 kHz tone is cut only while 125 Hz is loud.
    auto q = allOff(); q.dynOn = true; q.dynHz = { 1000.0, 3000.0 }; q.dynQ = { 1.5, 2.0 };
    q.dynThreshDb = { -20.0, 0.0 }; q.dynRangeDb = { -6.0, 0.0 }; // 125 Hz leaks into the 1 kHz band at about -27 dB
    const double plain = toneGain (q, 125.0, 0.5, 1000.0, 0.01);
    q.dynDetectOct = { -3.0, 0.0 };
    const double keyed = toneGain (q, 125.0, 0.5, 1000.0, 0.01);
    const double keyedQuiet = toneGain (q, 125.0, 0.0, 1000.0, 0.01);
    check (std::abs (plain) < 0.5 && keyed < -5.0 && std::abs (keyedQuiet) < 0.5,
           "Detect -3 oct: 1 kHz cut only while 125 Hz is loud (dB)", keyed);
}

// Multiband pre-limiter prototype (not in the chain yet).
static void testMultibandLimiter()
{
    const double fs = 48000.0;
    // 1. Below its ceilings it is an allpass: flat magnitude at every frequency.
    double worst = 0.0;
    for (double f : { 40.0, 120.0, 400.0, 2000.0, 5000.0, 12000.0 })
    {
        MultibandLimiter m; m.prepare (fs, 2.0); m.setParams (-1.0, 0.75, 80.0, true, 1.0);
        double eIn = 0, eOut = 0;
        const int n = (int) fs;
        for (int i = 0; i < n; ++i)
        {
            const double x = 0.1 * std::sin (2 * kPi * f / fs * i);
            double l = x, r = x;
            m.process (l, r);
            if (i > n / 2) { eIn += x * x; eOut += l * l; }
        }
        worst = std::max (worst, std::abs (10.0 * std::log10 (eOut / eIn)));
    }
    check (worst < 0.02, "multiband limiter below its ceilings: flat (worst dB)", worst);

    // 2. A loud kick with hi-hat and 1 kHz tones: the hi-hat is ducked much less than by the wideband limiter alone,
    //    the loudness is about the same, and the output ceiling still holds.
    auto run = [&] (bool useMb, double& hatGrMax, double& rmsDb, double& tpDb)
    {
        TruePeakLimiter out; out.prepare (fs, 2.0); out.setParams (-1.0, 80.0, true, true); out.setCharacter (1, 1.0, 0.0);
        MultibandLimiter m; m.prepare (fs, 2.0); m.setParams (-1.0, 0.75, 80.0, true, 1.0);
        TruePeakDetector det;
        const double drive = dbToGain (8.0);
        const int n = (int) fs * 4;
        hatGrMax = 0.0; double e = 0.0, tp = 0.0;
        for (int i = 0; i < n; ++i)
        {
            const double t = (i % 24000) / fs;
            const double kick = 0.9 * std::exp (-t / 0.08) * std::sin (2 * kPi * (50 + 80 * std::exp (-t / 0.01)) * t);
            const double x = drive * (kick + 0.08 * std::sin (2 * kPi * 1000.0 / fs * i) + 0.06 * std::sin (2 * kPi * 8000.0 / fs * i));
            double l = x, r = x;
            if (useMb) m.process (l, r);
            out.process (l, r);
            tp = std::max (tp, det.process (l));
            if (i > n / 2)
            {
                hatGrMax = std::max (hatGrMax, out.getReductionDb() + (useMb ? m.getBandReductionDb (2) : 0.0));
                e += l * l;
            }
        }
        rmsDb = 10.0 * std::log10 (e / (n / 2)); tpDb = gainToDb (tp);
    };
    double hatW, rmsW, tpW, hatM, rmsM, tpM;
    run (false, hatW, rmsW, tpW);
    run (true, hatM, rmsM, tpM);
    std::printf ("       (hi-hat reduction: wideband %.2f dB, multiband 75 %% %.2f dB; rms %.2f vs %.2f dBFS)\n", hatW, hatM, rmsW, rmsM);
    check (hatM < 0.5 * hatW, "multiband 75 %: hi-hat ducked less than half as much as wideband only (dB)", hatM);
    check (std::abs (rmsM - rmsW) < 0.5, "multiband 75 %: loudness within 0.5 dB of wideband only (dB)", rmsM - rmsW);
    check (tpM <= -1.0 + 0.07, "multiband + output limiter: true peak at or below the ceiling (dBTP)", tpM);
}

// Multiband limiting in the chain: latency only while on, skipped in Live mode, ceiling holds.
static void testMultibandInChain()
{
    const double fs = 48000.0;
    ChainParams p; p.limGainDb = 10.0;
    MasterChain c; c.setParams (p); c.prepare (fs);
    const int base = c.getLatencySamples();
    p.limMbOn = true; p.limMbAmount = 0.75; c.setParams (p);
    const bool changed = c.applyLookaheadIfChanged();
    const int withMb = c.getLatencySamples();
    check (changed && withMb > base, "multiband on: latency reported and increased (samples)", withMb - base);
    p.liveMode = true; c.setParams (p); c.applyLookaheadIfChanged();
    const int live = c.getLatencySamples();
    p.liveMode = false; c.setParams (p); c.applyLookaheadIfChanged();
    check (live < base, "multiband is skipped in Live mode (latency below the normal base)", live);
    check (c.getLatencySamples() == withMb, "multiband back on after Live: same latency", c.getLatencySamples());
    // Kick + tones driven 10 dB: true peak at or below the ceiling with multiband on.
    TruePeakDetector det;
    std::vector<double> L, R;
    runChain (c, [&] (int i, double& l, double& r)
    {
        const double t = (i % 24000) / fs;
        const double kick = 0.9 * std::exp (-t / 0.08) * std::sin (2 * kPi * (50 + 80 * std::exp (-t / 0.01)) * t);
        l = kick + 0.08 * std::sin (2 * kPi * 1000.0 / fs * i) + 0.06 * std::sin (2 * kPi * 8000.0 / fs * i);
        r = kick + 0.07 * std::sin (2 * kPi * 1500.0 / fs * i);
    }, (int) fs * 3, L, R);
    double tp = 0.0;
    for (size_t i = (size_t) fs; i < L.size(); ++i) tp = std::max ({ tp, det.process (L[i]) });
    check (gainToDb (tp) <= -1.0 + 0.07, "chain with multiband limiting: true peak at or below the ceiling (dBTP)", gainToDb (tp));
    p.limMbOn = false; c.setParams (p); c.applyLookaheadIfChanged();
    check (c.getLatencySamples() == base, "multiband off: latency back to normal", c.getLatencySamples());
}

// Starting points for A/B/C/D: each variation changes only what it says, inside the parameter ranges.
static void testVariations()
{
    using namespace mb::variations;
    Values base { { "limGain", 1.0f }, { "limRelease", 800.0f }, { "limTransients", 90.0f }, { "compThresh", -18.0f },
                  { "limMb", 0.0f }, { "satOn", 0.0f }, { "satDrive", 9.0f }, { "satWarmth", 10.0f }, { "satMix", 50.0f },
                  { "eqOn", 0.0f }, { "lowShelfDb", 11.5f }, { "highShelfDb", -11.5f }, { "targetLufs", -14.0f } };
    auto changed = [&] (const Values& v)
    {
        int n = 0;
        for (const auto& [k, x] : v) if (base.count (k) == 0 || base.at (k) != x) ++n;
        return n;
    };
    check (make (base, balanced) == base, "variation Balanced = the current settings", 0);
    const auto g = make (base, gentle);
    check (g.at ("limGain") == 0.0f && g.at ("limRelease") == 1000.0f && g.at ("limTransients") == 100.0f && g.at ("compThresh") == -15.0f
           && changed (g) == 4, "variation Gentle: drive -2 (floor 0), release x1.5 (cap), transients +25 (cap), glue +3 dB", changed (g));
    const auto l = make (base, loud);
    check (l.at ("limGain") == 3.0f && l.at ("limMb") == 2.0f && changed (l) == 2, "variation Loud: drive +2 dB, multiband Medium", changed (l));
    Values strongMb = base; strongMb["limMb"] = 3.0f;
    check (make (strongMb, loud).at ("limMb") == 3.0f, "variation Loud keeps a stronger multiband setting", 0);
    const auto w = make (base, warm);
    check (w.at ("satOn") == 1.0f && w.at ("satDrive") == 3.0f && w.at ("satMix") == 100.0f && w.at ("satWarmth") == 40.0f
           && w.at ("eqOn") == 1.0f && w.at ("lowShelfDb") == 12.0f && w.at ("highShelfDb") == -12.0f && w.at ("limGain") == 1.0f,
           "variation Warm: saturation on (3 dB, warmth 40 %), shelves +1 / -1 dB within range, loudness untouched", changed (w));
    Values satAlready = base; satAlready["satOn"] = 1.0f;
    check (make (satAlready, warm).at ("satDrive") == 9.0f, "variation Warm keeps an existing saturation drive", 0);
}

// Low-end balance meter: pink noise reads balanced; boosting or cutting the lows changes the verdict.
static void testLowEndMeter()
{
    const double fs = 48000.0;
    auto measure = [&] (double shelfDb, double& sub, double& upper)
    {
        LowEndMeter m; m.prepare (fs);
        Svf sh; sh.setup (Svf::Type::lowShelf, 100.0, 0.7071, shelfDb, fs);
        std::mt19937 rng (7); std::normal_distribution<double> nd;
        double b[7] {};
        for (int i = 0; i < (int) fs * 10; ++i)
        {
            const double w = nd (rng); // Paul Kellet's pink noise filter
            b[0] = 0.99886 * b[0] + w * 0.0555179; b[1] = 0.99332 * b[1] + w * 0.0750759; b[2] = 0.96900 * b[2] + w * 0.1538520;
            b[3] = 0.86650 * b[3] + w * 0.3104856; b[4] = 0.55000 * b[4] + w * 0.5329522; b[5] = -0.7616 * b[5] - w * 0.0168980;
            const double pink = (b[0] + b[1] + b[2] + b[3] + b[4] + b[5] + b[6] + w * 0.5362) * 0.05;
            b[6] = w * 0.115926;
            const double x = sh.process (pink);
            m.process (x, x);
        }
        sub = m.subDb(); upper = m.upperDb();
        return lowend::evaluate (sub, upper, targets::notSet);
    };
    double s0, u0, s1, u1, s2, u2;
    const auto v0 = measure (0.0, s0, u0), v1 = measure (8.0, s1, u1), v2 = measure (-8.0, s2, u2);
    std::printf ("       (pink: sub %.1f / upper %.1f dB; +8 dB shelf: %.1f / %.1f; -8 dB shelf: %.1f / %.1f)\n", s0, u0, s1, u1, s2, u2);
    // Pink noise has equal energy per octave: 1.58 oct of sub and 1.74 oct of upper bass vs 6.6 oct above 200 Hz = about -6 dB each.
    // The LR4 bands sum to flat amplitude, not flat power (-3 dB power at each crossover), so the narrow 60-200 Hz band reads
    // about 2 dB low; the verdict windows allow for it.
    check (std::abs (s0 + 6.2) < 1.5 && std::abs (u0 + 5.8) < 3.0, "low-end meter: pink noise sub / upper bass near -6 dB (sub dB)", s0);
    check (v0 == lowend::balanced, "low-end meter: pink noise reads balanced", (double) v0);
    check (v1 == lowend::heavy || v1 == lowend::subHeavy, "low-end meter: +8 dB low shelf reads heavy / sub-heavy", (double) v1);
    check (v2 == lowend::light || v2 == lowend::littleSub, "low-end meter: -8 dB low shelf reads light / little sub", (double) v2);
    check (lowend::evaluate (2.0, 2.0, targets::edm) == lowend::balanced && lowend::evaluate (2.0, 2.0, targets::acoustic) == lowend::heavy,
           "low-end meter: genre windows (heavy low end fine for club, too much for acoustic)", 0);
}

// Reference playback: bit-exact when off, loudness-matched and click-free when on, follows the song position,
// resamples, and frees replaced tracks only after the audio thread is done with them.
static void testReferencePlayer()
{
    const double fs = 48000.0;
    auto makeSine = [] (double sr, double f, double amp, double secs)
    {
        auto t = std::make_unique<ReferenceTrack>();
        t->sampleRate = sr;
        const size_t n = (size_t) (sr * secs);
        t->l.resize (n); t->r.resize (n);
        for (size_t i = 0; i < n; ++i) t->l[i] = t->r[i] = (float) (amp * std::sin (2 * kPi * f / sr * (double) i));
        t->measureLoudness();
        return t;
    };
    auto ref = makeSine (fs, 1000.0, 0.25, 4.0);
    // 1. Off: untouched.
    {
        ReferencePlayer p; p.prepare (fs);
        std::vector<double> L (512, 0.3), R (512, -0.2);
        p.process (L.data(), R.data(), 512, ref.get(), 0.0, -1, false);
        bool same = true;
        for (int i = 0; i < 512; ++i) same = same && L[(size_t) i] == 0.3 && R[(size_t) i] == -0.2;
        check (same, "reference player off: output untouched (bit-exact)", 0);
    }
    // 2. On: after the fade, only the reference is heard, scaled by the loudness-match gain; the switch has no click.
    {
        ReferencePlayer p; p.prepare (fs); p.setActive (true);
        const double gainDb = -6.0;
        const int n = 256 * 188; // whole 256-sample blocks (~1 s)
        std::vector<double> L ((size_t) n), R ((size_t) n);
        for (int i = 0; i < n; ++i) L[(size_t) i] = R[(size_t) i] = 0.5 * std::sin (2 * kPi * 300.0 / fs * i);
        double maxStep = 0.0;
        for (int b = 0; b < n; b += 256) p.process (L.data() + b, R.data() + b, 256, ref.get(), gainDb, -1, false);
        for (int i = 1; i < (int) (0.03 * fs); ++i) maxStep = std::max (maxStep, std::abs (L[(size_t) i] - L[(size_t) i - 1]));
        double err = 0.0;
        const double g = dbToGain (gainDb);
        for (int i = n / 2; i < n; ++i) err = std::max (err, std::abs (L[(size_t) i] - g * ref->l[(size_t) i % ref->length()]));
        check (err < 1.0e-6, "reference player on: reference x loudness gain after the fade (max error)", err);
        // The largest step of a 300 Hz 0.5 sine is 0.0196 and of the 1 kHz reference 0.016; a click would be far bigger.
        check (maxStep < 0.03, "reference player switch: 20 ms crossfade, no click (largest sample step)", maxStep);
        p.setActive (false);
        for (int b = 0; b < (int) (0.05 * fs); b += 256) p.process (L.data(), R.data(), 256, ref.get(), gainDb, -1, false);
        check (! p.isAudible(), "reference player off again: fully faded out after 20 ms", 0);
    }
    // 3. Follows the host position (looping), and plays a 44.1 kHz file at the right pitch in a 48 kHz session.
    {
        ReferencePlayer p; p.prepare (fs); p.setActive (true);
        std::vector<double> L (256), R (256);
        p.process (L.data(), R.data(), 256, ref.get(), 0.0, (int64_t) (fs * 5.5), true); // 5.5 s into the song, 4 s loop
        check (std::abs (p.getPositionSeconds (*ref) - (1.5 + 256 / fs)) < 1.0e-9, "reference player follows the song position, looping (s)",
               p.getPositionSeconds (*ref));
        auto r44 = makeSine (44100.0, 1000.0, 0.5, 2.0);
        ReferencePlayer q; q.prepare (fs); q.setActive (true);
        const int n = 256 * 188; // whole 256-sample blocks (~1 s)
        std::vector<double> a ((size_t) n, 0.0), b ((size_t) n, 0.0);
        for (int i = 0; i < n; i += 256) q.process (a.data() + i, b.data() + i, 256, r44.get(), 0.0, -1, false);
        int crossings = 0;
        for (int i = n / 2 + 1; i < n; ++i) if (a[(size_t) i - 1] < 0.0 && a[(size_t) i] >= 0.0) ++crossings;
        check (std::abs (crossings - 500) <= 1, "reference player resamples: a 44.1 kHz 1 kHz tone plays at 1 kHz at 48 kHz (crossings in 0.5 s)", crossings);
        // A full-scale 1 kHz sine in one channel reads -3.01 LUFS; the same in both channels adds 3 dB.
        check (std::abs (ref->integratedLufs - gainToDb (0.25)) < 0.3, "reference loudness measured (1 kHz sine on both channels, LUFS)", ref->integratedLufs);
    }
    // 4. Hand-off: a replaced track is freed only after the audio thread has finished two blocks.
    {
        ReferenceSlot slot;
        slot.publish (makeSine (fs, 100.0, 0.1, 0.1));
        slot.publish (makeSine (fs, 200.0, 0.1, 0.1));
        slot.collectGarbage();
        const bool keptWhileAudioMayUseIt = slot.pendingFrees() == 1;
        slot.acquire(); slot.blockDone();
        slot.acquire(); slot.blockDone();
        slot.collectGarbage();
        check (keptWhileAudioMayUseIt && slot.pendingFrees() == 0 && slot.hasTrack(), "reference hand-off: old track freed on the message thread after 2 blocks", 0);
    }
}

// High sample rates: the true-peak detector evaluates a coarser grid (8x at 96 kHz, 4x at 192 kHz),
// which is just as fine in absolute time; its worst-case underestimate must stay small.
static void testTruePeakHighRates()
{
    for (double fs : { 96000.0, 192000.0 })
    {
        double worstCoarse = 0.0, worstFull = 0.0;
        for (double f = 997.0; f < 0.2 * fs; f *= 1.37) // up to 19 / 38 kHz: well above the audio band
            for (double ph : { 0.1, 0.77, 1.9, 2.6 })
            {
                TruePeakDetector coarse, full;
                coarse.setStride (TruePeakDetector::strideFor (fs));
                double pc = 0.0, pf = 0.0;
                for (int i = 0; i < 4000; ++i)
                {
                    const double x = std::sin (2 * kPi * f / fs * i + ph);
                    pc = std::max (pc, coarse.process (x));
                    pf = std::max (pf, full.process (x));
                }
                worstCoarse = std::max (worstCoarse, -gainToDb (pc));
                worstFull = std::max (worstFull, -gainToDb (pf));
            }
        std::printf ("       (%.0f kHz: worst true-peak underestimate %.4f dB coarse grid, %.4f dB full 16x)\n", fs / 1000.0, worstCoarse, worstFull);
        check (worstCoarse < 0.05, fs > 100000.0 ? "true peak at 192 kHz, 4x grid: worst underestimate (dB)"
                                                 : "true peak at 96 kHz, 8x grid: worst underestimate (dB)", worstCoarse);
    }
    TruePeakDetector d;
    check (TruePeakDetector::strideFor (44100.0) == 1 && TruePeakDetector::strideFor (48000.0) == 1 && TruePeakDetector::strideFor (88200.0) == 2
           && TruePeakDetector::strideFor (192000.0) == 4, "true-peak grid: full 16x at 44.1 / 48 kHz, 8x at 88.2 / 96, 4x at 176.4 / 192", 0);
}

// Genre tonal range built from measured songs (no shipped numbers).
static void testTonalTargets()
{
    using namespace mb::tonal;
    const int n = 240;
    auto curve = [&] (double tiltDbPerOct, double level, double airDb, double lowDb)
    {
        std::vector<float> c ((size_t) n);
        for (int i = 0; i < n; ++i)
        {
            const double f = curveFreq (i, n);
            c[(size_t) i] = (float) (level + tiltDbPerOct * std::log2 (f / 1000.0) + (f > 6000.0 ? airDb : 0.0) + (f < 120.0 ? lowDb : 0.0));
        }
        return c;
    };
    std::vector<Points> songs;
    for (double tilt : { -1.0, -0.6, -0.8, -1.2 })
    {
        Points pts {};
        sample (curve (tilt, -30.0 + 4.0 * tilt, 0.0, 0.0), pts); // levels differ: the range must ignore loudness
        songs.push_back (pts);
    }
    Points few {};
    check (! build ({ songs[0], songs[1] }).valid(), "tonal range: refuses fewer than 3 songs", 2);
    const auto pr = build (songs);
    check (pr.valid() && pr.songs == 4, "tonal range: built from 4 songs", pr.songs);
    double minSpread = 99.0;
    for (auto v : pr.spread) minSpread = std::min (minSpread, (double) v);
    check (minSpread >= 1.5 - 1e-6, "tonal range: spread never below the 1.5 dB floor", minSpread);

    Points typical {};
    sample (curve (-0.9, -12.0, 0.0, 0.0), typical);
    const auto vIn = evaluate (typical, pr);
    check (vIn.region < 0, "tonal range: a typical song (any loudness) reads inside", vIn.excessDb);

    Points bright {};
    sample (curve (-0.9, -20.0, 7.0, 0.0), bright);
    const auto vAir = evaluate (bright, pr);
    std::printf ("       (+7 dB above 6 kHz: \"%s\")\n", text (vAir).c_str());
    check (vAir.region == air && vAir.excessDb > 1.5, "tonal range: +7 dB air reads 'Air above'", vAir.excessDb);

    Points thin {};
    sample (curve (-0.9, -20.0, 0.0, -9.0), thin);
    const auto vLow = evaluate (thin, pr);
    check (vLow.region == lows && vLow.excessDb < -2.0, "tonal range: -9 dB lows reads 'Lows below'", vLow.excessDb);

    const auto back = fromString (toString (pr));
    double maxErr = 0.0;
    for (int p = 0; p < kPoints; ++p)
        maxErr = std::max ({ maxErr, (double) std::abs (back.centre[(size_t) p] - pr.centre[(size_t) p]), (double) std::abs (back.spread[(size_t) p] - pr.spread[(size_t) p]) });
    check (back.valid() && back.songs == 4 && maxErr < 1e-3, "tonal range: save / load round trip (max error dB)", maxErr);
    check (! fromString ("mbtonal 1 4 nonsense").valid() && ! fromString ("").valid(), "tonal range: a damaged file is ignored", 0);
    (void) few;
}

// The stereo oversampler must be bit-identical to two mono Oversampler8x, at 2x, 4x and 8x.
static void testStereoOversamplerExact()
{
    for (int stages = 1; stages <= 3; ++stages)
    {
        Oversampler8x ml, mr;
        StereoOversampler st;
        ml.setStages (stages); mr.setStages (stages); st.setStages (stages);
        std::mt19937 rng (7 + stages);
        std::normal_distribution<double> nd (0.0, 0.5);
        auto fn = [] (double x) { return std::tanh (3.0 * x + 0.2); };
        int mismatches = 0;
        for (int i = 0; i < 20000; ++i)
        {
            const double xl = nd (rng), xr = nd (rng);
            const double el = ml.process (xl, fn), er = mr.process (xr, fn);
            double l = xl, r = xr;
            st.process (l, r, [&fn] (double& a, double& b) { a = fn (a); b = fn (b); });
            if (l != el || r != er) ++mismatches;
        }
        check (mismatches == 0, stages == 1 ? "stereo oversampler = two mono ones, bit for bit (2x)"
                              : stages == 2 ? "stereo oversampler = two mono ones, bit for bit (4x)"
                                            : "stereo oversampler = two mono ones, bit for bit (8x)", mismatches);
    }
}

int main()
{
    testHalfband();
    testOversamplerPassband();
    testCrossoverFlat();
    testLoudness();
    testLimiter();
    testChain();
    testMatchedEq();
    testTruePeakDetector();
    testDynamicEq();
    testModesAndCompare();
    testLoudnessRange();
    testClipperAndMonitor();
    testToggleStress();
    testMatchEq();
    testChainOrder();
    testCopiesListenLive();
    testAutoMatchLogic();
    testCleanDriveAndRobustness();
    testLimiterStyles();
    testStreamingPreview();
    testPerBandWidth();
    testGlueStyles();
    testDynEqModes();
    testPsrCrest();
    testClipCurves();
    testGenreTargets();
    testPsychoDither();
    testLowCutSlope();
    testBandAudition();
    testEqAutomationProducts();
    testDynShelvesAndDetect();
    testMultibandLimiter();
    testMultibandInChain();
    testVariations();
    testLowEndMeter();
    testReferencePlayer();
    testTruePeakHighRates();
    testTonalTargets();
    testStereoOversamplerExact();
    std::printf (failures ? "\n%d FAILURE(S)\n" : "\nALL TESTS PASSED\n", failures);
    return failures ? 1 : 0;
}
