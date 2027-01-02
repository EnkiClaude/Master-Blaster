// Objective quality audit of the Master Blaster DSP engine.
// Build:  g++ -std=c++17 -O3 -o audit tools/audit/audit.cpp
// Run:    ./audit [out_dir]   (out_dir receives WAV files for the codec test)
//
// Measures: aliasing and harmonics of the saturator and clipper, limiter THD and
// IMD at several amounts of gain reduction, default-chain frequency response and
// group delay, NaN/Inf robustness, denormal/silence behaviour, real-time
// allocations, CPU per sample rate, and writes limited noise for codec tests.
#include "../../Source/dsp/MasterChain.h"
#include <atomic>
#include <chrono>
#include <limits>
#include <complex>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <new>
#include <random>
#include <string>

using namespace mb;

// ---- allocation counter (real-time safety check) ----------------------------
static std::atomic<long> g_allocs { 0 };
static std::atomic<bool> g_counting { false };
void* operator new (std::size_t n)
{
    if (g_counting.load (std::memory_order_relaxed)) g_allocs.fetch_add (1, std::memory_order_relaxed);
    if (void* p = std::malloc (n ? n : 1)) return p;
    throw std::bad_alloc();
}
void operator delete (void* p) noexcept { std::free (p); }
void operator delete (void* p, std::size_t) noexcept { std::free (p); }

// ---- FFT helpers ---------------------------------------------------------------
static void fft (std::vector<std::complex<double>>& a)
{
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i)
    {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap (a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1)
    {
        const double ang = -2 * kPi / (double) len;
        const std::complex<double> wl (std::cos (ang), std::sin (ang));
        for (size_t i = 0; i < n; i += len)
        {
            std::complex<double> w (1);
            for (size_t j = 0; j < len / 2; ++j)
            {
                const auto u = a[i + j], v = a[i + j + len / 2] * w;
                a[i + j] = u + v; a[i + j + len / 2] = u - v;
                w *= wl;
            }
        }
    }
}

// Magnitude spectrum (Blackman-Harris 4-term) of x[start..start+N), in dB relative to the peak bin.
struct Spectrum { std::vector<double> mag; double binHz; };
static Spectrum spectrum (const std::vector<double>& x, size_t start, size_t N, double fs)
{
    std::vector<std::complex<double>> a (N);
    for (size_t i = 0; i < N; ++i)
    {
        const double t = 2 * kPi * (double) i / (double) N;
        const double w = 0.35875 - 0.48829 * std::cos (t) + 0.14128 * std::cos (2 * t) - 0.01168 * std::cos (3 * t);
        a[i] = x[start + i] * w;
    }
    fft (a);
    Spectrum s; s.binHz = fs / (double) N;
    s.mag.resize (N / 2);
    for (size_t i = 0; i < N / 2; ++i) s.mag[i] = std::abs (a[i]);
    return s;
}
static double peakNear (const Spectrum& s, double hz, int halfWidth = 6)
{
    const int c = (int) std::lround (hz / s.binHz);
    double m = 0;
    for (int k = std::max (1, c - halfWidth); k <= std::min ((int) s.mag.size() - 1, c + halfWidth); ++k) m = std::max (m, s.mag[(size_t) k]);
    return m;
}
static double db (double x) { return 20.0 * std::log10 (std::max (x, 1e-30)); }

// Runs a chain on a mono-in-both-channels generator.
template <typename Gen>
static std::vector<double> render (MasterChain& c, Gen&& gen, size_t n)
{
    std::vector<double> L (n), R (n);
    for (size_t i = 0; i < n; ++i) { L[i] = gen (i); R[i] = L[i]; }
    for (size_t at = 0; at < n; at += 512) c.process (L.data() + at, R.data() + at, (int) std::min<size_t> (512, n - at));
    return L;
}

static ChainParams allOff()
{
    ChainParams p;
    p.eqOn = p.stereoOn = p.mbOn = p.dynOn = p.compOn = p.satOn = p.clipOn = p.limOn = false;
    p.dcFilter = false;
    return p;
}

// Aliasing: drive a sine hard into a nonlinearity. Harmonics land at k*f; anything
// else above the noise is aliasing (or intermodulation from the oversampling filters).
static void aliasTest (const char* name, ChainParams p, double fs, double f, double ampDb)
{
    MasterChain c; c.setParams (p); c.prepare (fs);
    const size_t N = 1 << 16, skip = 8192;
    const double a = std::pow (10.0, ampDb / 20.0);
    auto y = render (c, [&] (size_t i) { return a * std::sin (2 * kPi * f / fs * (double) i); }, N + skip);
    const auto s = spectrum (y, skip, N, fs);
    const double ref = peakNear (s, f);
    double worstAlias = 0, thdSum = 0;
    std::vector<bool> isHarm (s.mag.size(), false);
    for (int k = 1; k * f < fs * 0.5; ++k)
    {
        const int c0 = (int) std::lround (k * f / s.binHz);
        for (int b = std::max (0, c0 - 8); b <= std::min ((int) s.mag.size() - 1, c0 + 8); ++b) isHarm[(size_t) b] = true;
        if (k >= 2) thdSum += std::pow (peakNear (s, k * f), 2);
    }
    for (size_t b = 3; b < s.mag.size(); ++b)
        if (! isHarm[b] && b * s.binHz > 20.0 && b * s.binHz < 20000.0) worstAlias = std::max (worstAlias, s.mag[b]);
    std::printf ("  %-34s f=%5.0f Hz in=%+5.1f dBFS  THD=%6.1f dB  worst alias (20-20k)=%7.1f dBc\n",
                 name, f, ampDb, db (std::sqrt (thdSum) / ref), db (worstAlias / ref));
}

// Limiter THD at a given amount of gain reduction on a low-frequency sine.
static const char* const styleNames[] = { "Classic", "Clean", "Punchy", "Loud" };

static const char* const mbNames[] = { "", " + MB Light", " + MB Medium", " + MB Strong" };
static const double mbAmounts[] = { 0.0, 0.4, 0.75, 1.0 };

static void limiterThd (double f, double driveDb, double releaseMs, bool autoRel, int style = 0, double fs = 48000.0, int mb = 0)
{
    ChainParams p = allOff(); p.limOn = true; p.limGainDb = driveDb; p.limReleaseMs = releaseMs; p.autoRelease = autoRel; p.limStyle = style;
    p.limMbOn = mb > 0; p.limMbAmount = mbAmounts[mb];
    MasterChain c; c.setParams (p); c.prepare (fs);
    const size_t N = 1 << 16, skip = 24000;
    const double a = std::pow (10.0, -1.0 / 20.0); // sine peak at the ceiling before drive
    auto y = render (c, [&] (size_t i) { return a * std::sin (2 * kPi * f / fs * (double) i); }, N + skip);
    const auto s = spectrum (y, skip, N, fs);
    const double ref = peakNear (s, f);
    double h = 0;
    for (int k = 2; k <= 10; ++k) h += std::pow (peakNear (s, k * f), 2);
    std::printf ("  limiter %-11s %4.0f Hz sine, %4.1f dB GR, release %4.0f ms%s%s: THD = %6.1f dB (%.3f %%)\n",
                 styleNames[style], f, driveDb, releaseMs, autoRel ? " auto" : "     ", mbNames[mb], db (std::sqrt (h) / ref), 100.0 * std::sqrt (h) / ref);
}

// SMPTE-style IMD: 60 Hz + 7 kHz (4:1) through the limiter; sidebands at 7k +/- n*60.
static void limiterImd (double driveDb, int style = 0, double fs = 48000.0, int mb = 0)
{
    ChainParams p = allOff(); p.limOn = true; p.limGainDb = driveDb; p.limStyle = style;
    p.limMbOn = mb > 0; p.limMbAmount = mbAmounts[mb];
    MasterChain c; c.setParams (p); c.prepare (fs);
    const size_t N = 1 << 17, skip = 24000;
    const double aL = 0.8 * std::pow (10.0, -1.0 / 20.0), aH = aL / 4.0;
    auto y = render (c, [&] (size_t i)
    {
        const double t = (double) i / fs;
        return aL * std::sin (2 * kPi * 60.0 * t) + aH * std::sin (2 * kPi * 7000.0 * t);
    }, N + skip);
    const auto s = spectrum (y, skip, N, fs);
    const double ref = peakNear (s, 7000.0, 2);
    double side = 0;
    for (int n = 1; n <= 4; ++n) side += std::pow (peakNear (s, 7000.0 + 60.0 * n, 2), 2) + std::pow (peakNear (s, 7000.0 - 60.0 * n, 2), 2);
    std::printf ("  limiter %-11s SMPTE IMD (60 Hz + 7 kHz 4:1), %4.1f dB drive%s: IMD = %6.1f dB (%.3f %%)\n",
                 styleNames[style], driveDb, mbNames[mb], db (std::sqrt (side) / ref), 100.0 * std::sqrt (side) / ref);
}

static void writeWav (const std::string& path, const std::vector<double>& L, const std::vector<double>& R, int fs)
{
    std::ofstream f (path, std::ios::binary);
    auto u32 = [&f] (uint32_t v) { f.write ((const char*) &v, 4); };
    auto u16 = [&f] (uint16_t v) { f.write ((const char*) &v, 2); };
    const uint32_t n = (uint32_t) L.size();
    f.write ("RIFF", 4); u32 (36 + n * 8); f.write ("WAVEfmt ", 8); u32 (16); u16 (3); u16 (2); u32 ((uint32_t) fs);
    u32 ((uint32_t) fs * 8); u16 (8); u16 (32); f.write ("data", 4); u32 (n * 8);
    for (uint32_t i = 0; i < n; ++i) { float a = (float) L[i], b = (float) R[i]; f.write ((const char*) &a, 4); f.write ((const char*) &b, 4); }
}

int main (int argc, char** argv)
{
    const std::string outDir = argc > 1 ? argv[1] : ".";
    std::printf ("== 1. Aliasing and harmonics (44.1 kHz, the hardest case) ==\n");
    {
        ChainParams p = allOff(); p.satOn = true; p.satDriveDb = 12.0;
        aliasTest ("saturator drive 12 dB (8x OS)", p, 44100, 5000, -6);
        aliasTest ("saturator drive 12 dB (8x OS)", p, 44100, 10000, -6);
        p.satDriveDb = 18.0;
        aliasTest ("saturator drive 18 dB (8x OS)", p, 44100, 10000, -3);
        p.liveMode = true;
        aliasTest ("saturator drive 18 dB, Live (1x)", p, 44100, 10000, -3);
        ChainParams q = allOff(); q.clipOn = true; q.clipSoftness = 0.0; q.limCeilingDb = -6.0;
        aliasTest ("hard clipper (8x+ADAA), 6 dB over", q, 44100, 5000, 0);
        aliasTest ("hard clipper (8x+ADAA), 6 dB over", q, 44100, 10000, 0);
        q.clipSoftness = 0.5;
        aliasTest ("soft clipper 50% (8x+ADAA), 6 dB over", q, 44100, 10000, 0);
        q.liveMode = true; q.clipSoftness = 0.0;
        aliasTest ("hard clipper, Live (1x), 6 dB over", q, 44100, 10000, 0);
    }

    std::printf ("\n== 2. Limiter distortion vs gain reduction (48 kHz) ==\n");
    for (double f : { 40.0, 100.0, 1000.0 })
        for (int st = 0; st < 4; ++st)
            for (double gr : { 3.0, 6.0, 10.0 }) limiterThd (f, gr, 80.0, true, st);
    limiterThd (40.0, 6.0, 80.0, false);
    limiterThd (40.0, 6.0, 300.0, false);
    for (int st = 0; st < 4; ++st)
        for (double gr : { 3.0, 6.0, 10.0 }) limiterImd (gr, st);
    std::printf ("  -- Multiband limiting (Clean style) --\n");
    for (int mb = 0; mb < 4; ++mb)
    {
        limiterThd (40.0, 6.0, 80.0, true, 1, 48000.0, mb);
        limiterImd (6.0, 1, 48000.0, mb);
        limiterImd (10.0, 1, 48000.0, mb);
    }

    std::printf ("\n== 3. Default chain: frequency response and group delay (48 kHz, nothing driven) ==\n");
    {
        ChainParams p; // defaults: EQ on (flat, low cut 25 Hz), stereo on (mono bass 120 Hz), glue on (idle at low level), limiter on
        MasterChain c; c.setParams (p); c.prepare (48000);
        const size_t N = 1 << 16;
        std::vector<double> L (N, 0.0), R (N, 0.0);
        L[0] = R[0] = 0.01; // small impulse: compressors stay idle
        for (size_t at = 0; at < N; at += 512) c.process (L.data() + at, R.data() + at, 512);
        std::vector<std::complex<double>> a (N);
        for (size_t i = 0; i < N; ++i) a[i] = L[i] / 0.01;
        fft (a);
        const double binHz = 48000.0 / N;
        const int lat = c.getLatencySamples();
        for (double f : { 20.0, 30.0, 50.0, 100.0, 1000.0, 10000.0, 20000.0 })
        {
            const size_t k = (size_t) std::lround (f / binHz);
            const double mag = db (std::abs (a[k]));
            // group delay by phase difference between adjacent bins, minus the pure latency
            const double ph1 = std::arg (a[k]), ph2 = std::arg (a[k + 1]);
            double dph = ph2 - ph1; while (dph > kPi) dph -= 2 * kPi; while (dph < -kPi) dph += 2 * kPi;
            const double gd = -dph / (2 * kPi * binHz) * 1000.0 - lat / 48.0;
            std::printf ("  %6.0f Hz: %+6.2f dB, group delay beyond latency %6.2f ms\n", f, mag, gd);
        }
        std::printf ("  (latency %d samples = %.2f ms)\n", lat, lat / 48.0);
    }

    std::printf ("\n== 4. Robustness ==\n");
    {
        ChainParams p; p.mbOn = true; p.dynOn = true; p.satOn = true; p.clipOn = true; p.limGainDb = 6.0;
        MasterChain c; c.setParams (p); c.prepare (48000);
        std::vector<double> L (512), R (512);
        auto block = [&] (double v, bool nan)
        {
            for (int i = 0; i < 512; ++i) { L[(size_t) i] = v * std::sin (0.05 * i); R[(size_t) i] = L[(size_t) i]; }
            if (nan) { L[100] = std::numeric_limits<double>::quiet_NaN(); R[200] = std::numeric_limits<double>::infinity(); }
            c.process (L.data(), R.data(), 512);
        };
        for (int b = 0; b < 50; ++b) block (0.3, false);
        block (0.3, true);
        bool recovered = false;
        for (int b = 0; b < 400; ++b)
        {
            block (0.3, false);
            bool ok = true;
            for (int i = 0; i < 512; ++i) ok &= std::isfinite (L[(size_t) i]) && std::isfinite (R[(size_t) i]);
            if (ok && b > 2) { recovered = true; std::printf ("  NaN/Inf input: output finite again after %d blocks\n", b); break; }
        }
        if (! recovered) std::printf ("  NaN/Inf input: OUTPUT STAYS NaN (state poisoned)  <-- problem\n");

        // Extreme level
        MasterChain c2; c2.setParams (p); c2.prepare (48000);
        double pk = 0;
        for (int b = 0; b < 200; ++b)
        {
            for (int i = 0; i < 512; ++i) { L[(size_t) i] = 30.0 * std::sin (0.01 * (b * 512 + i)); R[(size_t) i] = -L[(size_t) i]; }
            c2.process (L.data(), R.data(), 512);
            if (b > 20) for (int i = 0; i < 512; ++i) pk = std::max ({ pk, std::abs (L[(size_t) i]), std::abs (R[(size_t) i]) });
        }
        std::printf ("  +30 dBFS input: output peak %.2f dBFS (ceiling -1)\n", db (pk));

        // Silence after signal: exact zeros? and CPU (denormals)
        MasterChain c3; ChainParams d; c3.setParams (d); c3.prepare (48000);
        for (int b = 0; b < 100; ++b) { for (int i = 0; i < 512; ++i) { L[(size_t) i] = R[(size_t) i] = 0.5 * std::sin (0.03 * i); } c3.process (L.data(), R.data(), 512); }
        auto t0 = std::chrono::steady_clock::now();
        double tail = 0;
        for (int b = 0; b < 2000; ++b) { std::fill (L.begin(), L.end(), 0.0); std::fill (R.begin(), R.end(), 0.0); c3.process (L.data(), R.data(), 512); if (b > 1900) for (double v : L) tail = std::max (tail, std::abs (v)); }
        const double secs = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
        std::printf ("  silence after audio: residual output %s, CPU %.2f %% of a core (no denormal slowdown if similar to normal)\n",
                     tail == 0.0 ? "exactly 0" : (std::to_string (db (tail)) + " dBFS").c_str(), 100.0 * secs / (2000.0 * 512 / 48000.0));

        // Real-time allocations
        MasterChain c4; ChainParams e; e.mbOn = e.dynOn = e.satOn = e.clipOn = true; e.limStyle = 1; c4.setParams (e); c4.prepare (48000);
        g_allocs = 0; g_counting = true;
        for (int b = 0; b < 200; ++b)
        {
            for (int i = 0; i < 512; ++i) { L[(size_t) i] = R[(size_t) i] = 0.4 * std::sin (0.02 * (b * 512 + i)); }
            if (b == 50) { e.limMbOn = true; c4.setParams (e); c4.applyLookaheadIfChanged(); }
            if (b == 100) { e.order = { modSat, modEq, modGlue }; e.orderCount = 3; e.liveMode = true; e.limLink = 0.5; e.limTransients = 0.5; e.limStyle = 2; c4.setParams (e); c4.applyLookaheadIfChanged(); }
            c4.process (L.data(), R.data(), 512);
        }
        g_counting = false;
        std::printf ("  heap allocations during processing (incl. Multiband on, reorder + Live switch): %ld\n", g_allocs.load());
    }

    std::printf ("\n== 5. CPU by sample rate (everything on) ==\n");
    for (double fs : { 44100.0, 48000.0, 96000.0, 192000.0 })
    {
        ChainParams e; e.mbOn = e.dynOn = e.satOn = e.clipOn = e.matchOn = true; e.limGainDb = 6.0;
        e.limStyle = 1; e.limLink = 0.8; e.limTransients = 0.3; // v1.7 limiter, both channel paths and both ramps
        MasterChain c; c.setParams (e); c.prepare (fs);
        std::vector<double> L (512), R (512);
        std::mt19937 rng (1); std::normal_distribution<double> nd (0.0, 0.2);
        const int blocks = (int) (fs * 5 / 512);
        auto t0 = std::chrono::steady_clock::now();
        for (int b = 0; b < blocks; ++b) { for (int i = 0; i < 512; ++i) { L[(size_t) i] = nd (rng); R[(size_t) i] = nd (rng); } c.process (L.data(), R.data(), 512); }
        const double secs = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
        std::printf ("  %6.0f Hz: %.2f %% of one core, latency %d samples (%.2f ms)\n", fs, 100.0 * secs / 5.0, c.getLatencySamples(), 1000.0 * c.getLatencySamples() / fs);
    }

    std::printf ("\n== 6. Limited noise for codec overshoot test (written to %s) ==\n", outDir.c_str());
    {
        // Band-limited noise + kick at 44.1 kHz, driven 10 dB into a -1 dBTP ceiling.
        ChainParams p; p.limGainDb = 10.0;
        MasterChain c; c.setParams (p); c.prepare (44100);
        const size_t n = 44100 * 20;
        std::vector<double> L (n), R (n);
        std::mt19937 rng (5); std::normal_distribution<double> nd (0.0, 0.15);
        double s1 = 0, s2 = 0;
        for (size_t i = 0; i < n; ++i)
        {
            s1 = 0.9 * s1 + 0.1 * nd (rng); s2 = 0.9 * s2 + 0.1 * nd (rng);
            const double kick = 0.6 * std::sin (2 * kPi * 50.0 / 44100.0 * (double) i) * std::exp (-(double) (i % 22050) / 3000.0);
            L[i] = 2.5 * s1 + kick + 0.1 * nd (rng); R[i] = 2.5 * s2 + kick + 0.1 * nd (rng);
        }
        for (size_t at = 0; at < n; at += 512) c.process (L.data() + at, R.data() + at, (int) std::min<size_t> (512, n - at));
        writeWav (outDir + "/limited.wav", L, R, 44100);
        std::printf ("  wrote limited.wav (true peak per plugin meter: %.2f dBTP)\n", c.getMeters().truePeakMaxDb);
    }
    {
        // The same material with the recommended -2 dBTP ceiling for loud streaming masters.
        ChainParams p; p.limGainDb = 10.0; p.limCeilingDb = -2.0;
        MasterChain c; c.setParams (p); c.prepare (44100);
        const size_t n = 44100 * 20;
        std::vector<double> L (n), R (n);
        std::mt19937 rng (5); std::normal_distribution<double> nd (0.0, 0.15);
        double s1 = 0, s2 = 0;
        for (size_t i = 0; i < n; ++i)
        {
            s1 = 0.9 * s1 + 0.1 * nd (rng); s2 = 0.9 * s2 + 0.1 * nd (rng);
            const double kick = 0.6 * std::sin (2 * kPi * 50.0 / 44100.0 * (double) i) * std::exp (-(double) (i % 22050) / 3000.0);
            L[i] = 2.5 * s1 + kick + 0.1 * nd (rng); R[i] = 2.5 * s2 + kick + 0.1 * nd (rng);
        }
        for (size_t at = 0; at < n; at += 512) c.process (L.data() + at, R.data() + at, (int) std::min<size_t> (512, n - at));
        writeWav (outDir + "/limited_m2.wav", L, R, 44100);
        std::printf ("  wrote limited_m2.wav (-2 dBTP ceiling; plugin meter: %.2f dBTP)\n", c.getMeters().truePeakMaxDb);
    }
    return 0;
}
