#pragma once
// Low-latency oversampling built from polyphase IIR half-band filters
// (two parallel allpass chains; elliptic design after Olli Niemitalo / Laurent de
// Soras "hiir"). The group delay is a handful of samples, against the tens to
// hundreds a linear-phase FIR needs, and the image rejection stays high.
#include "Common.h"
#include <array>
#include <cstring>
#if defined(_MSC_VER) && ! defined(__clang__) && (defined(_M_X64) || defined(_M_IX86))
 #include <xmmintrin.h>
#endif

namespace mb
{
namespace halfband
{
// Designs `n` allpass coefficients for a half-band filter with the given normalised
// transition bandwidth (0 < tbw < 0.5).
inline std::vector<double> design (int n, double tbw)
{
    double k = std::tan ((1.0 - tbw * 2.0) * kPi / 4.0);
    k *= k;
    const double kksqrt = std::pow (1.0 - k * k, 0.25);
    const double e = 0.5 * (1.0 - kksqrt) / (1.0 + kksqrt);
    const double e2 = e * e, e4 = e2 * e2;
    const double q = e * (1.0 + e4 * (2.0 + e4 * (15.0 + 150.0 * e4)));
    const int order = n * 2 + 1;

    std::vector<double> coefs ((size_t) n);
    for (int index = 0; index < n; ++index)
    {
        const double c = index + 1;
        double num = 0.0;
        {
            int i = 0, j = 1;
            double term;
            do
            {
                term = std::pow (q, (double) (i * (i + 1))) * std::sin ((i * 2 + 1) * c * kPi / order) * j;
                num += term; j = -j; ++i;
            } while (std::abs (term) > 1e-100 && i < 100);
        }
        num *= std::pow (q, 0.25);
        double den = 0.0;
        {
            int i = 1, j = -1;
            double term;
            do
            {
                term = std::pow (q, (double) (i * i)) * std::cos (i * 2 * c * kPi / order) * j;
                den += term; j = -j; ++i;
            } while (std::abs (term) > 1e-100 && i < 100);
        }
        den += 0.5;
        const double ww = num / den;
        const double wwsq = ww * ww;
        const double x = std::sqrt ((1.0 - wwsq * k) * (1.0 - wwsq / k)) / (1.0 + wwsq);
        coefs[(size_t) index] = (1.0 - x) / (1.0 + x);
    }
    return coefs;
}

class Stage
{
public:
    void init (const std::vector<double>& c)
    {
        coef = c;
        if (coef.size() % 2 != 0) coef.push_back (0.0); // a zero coefficient is a plain one-sample delay
        x.assign (coef.size(), 0.0);
        y.assign (coef.size(), 0.0);
    }
    void reset() { std::fill (x.begin(), x.end(), 0.0); std::fill (y.begin(), y.end(), 0.0); }

    // Runs the two allpass paths: s0 through the even coefficients, s1 through the odd ones.
    inline void run (double& s0, double& s1) noexcept
    {
        const size_t n = coef.size(); // always even (enforced in init)
        for (size_t i = 0; i < n; i += 2)
        {
            const double t0 = (s0 - y[i]) * coef[i] + x[i];
            const double t1 = (s1 - y[i + 1]) * coef[i + 1] + x[i + 1];
            x[i] = s0; x[i + 1] = s1;
            y[i] = undenorm (t0); y[i + 1] = undenorm (t1);
            s0 = t0; s1 = t1;
        }
    }

private:
    std::vector<double> coef, x, y;
};

class Up2x
{
public:
    void init (const std::vector<double>& c) { s.init (c); }
    void reset() { s.reset(); }
    inline void process (double in, double& out0, double& out1) noexcept
    {
        double a = in, b = in;
        s.run (a, b);
        out0 = a; out1 = b;
    }

private:
    Stage s;
};

class Down2x
{
public:
    void init (const std::vector<double>& c) { s.init (c); }
    void reset() { s.reset(); }
    inline double process (double in0, double in1) noexcept
    {
        double a = in1, b = in0;
        s.run (a, b);
        return 0.5 * (a + b);
    }

private:
    Stage s;
};
} // namespace halfband

// Oversampler for a single channel: up to three half-band stages (2x, 4x, 8x).
// The first stage is steep; each later stage only has to reject images further
// from the audio band, so it is cheaper. The audit measured 4x as too little for
// hard knees at 44.1/48 kHz: a clipper driven 6 dB over aliased at -49 dBc, and
// 18 dB of tanh drive at -46 dBc, whatever the filter quality. At 8x these are
// -62 and -89 dBc, and with ADAA on the clipper -95 dBc.
//
// What matters is the internal rate (about 350-400 kHz), so the factor drops as
// the host sample rate rises: 8x at 44.1/48 kHz, 4x at 88.2/96 kHz, 2x at
// 176.4/192 kHz. Quality stays the same and CPU stays flat. See factorFor().
class Oversampler8x
{
public:
    Oversampler8x()
    {
        const auto c1 = halfband::design (16, 0.0255); // steep: passband edge ~20.9 kHz at 44.1 kHz
        const auto c2 = halfband::design (8, 0.10);
        const auto c3 = halfband::design (4, 0.25);
        up[0].init (c1); down[0].init (c1);
        up[1].init (c2); down[1].init (c2);
        up[2].init (c3); down[2].init (c3);
    }
    void reset() { for (auto& u : up) u.reset(); for (auto& d : down) d.reset(); }

    // 1, 2 or 3 stages = 2x, 4x or 8x.
    void setStages (int n) noexcept { stages = std::clamp (n, 1, 3); }
    int getStages() const noexcept { return stages; }
    static int stagesFor (double sampleRate) noexcept { return sampleRate <= 50000.0 ? 3 : (sampleRate <= 100000.0 ? 2 : 1); }

    // Upsamples x, applies fn to each oversampled sample, and downsamples the result.
    template <typename Fn>
    inline double process (double x, Fn&& fn) noexcept
    {
        switch (stages)
        {
            case 1:  return run<1> (x, fn);
            case 2:  return run<2> (x, fn);
            default: return run<3> (x, fn);
        }
    }

private:
    // Fully unrolled at compile time for each factor. The filters have memory, so
    // samples go through them in time order (ping-pong buffers, never in place).
    template <int N, typename Fn>
    inline double run (double x, Fn& fn) noexcept
    {
        constexpr int total = 1 << N;
        double a[total], b[total];
        a[0] = x;
        int count = 1;
        for (int s = 0; s < N; ++s)
        {
            for (int i = 0; i < count; ++i) up[s].process (a[i], b[2 * i], b[2 * i + 1]);
            count *= 2;
            for (int i = 0; i < count; ++i) a[i] = b[i];
        }
        for (int i = 0; i < total; ++i) a[i] = fn (a[i]);
        for (int s = N - 1; s >= 0; --s)
        {
            count /= 2;
            for (int i = 0; i < count; ++i) b[i] = down[s].process (a[2 * i], a[2 * i + 1]);
            for (int i = 0; i < count; ++i) a[i] = b[i];
        }
        return a[0];
    }

    halfband::Up2x up[3];
    halfband::Down2x down[3];
    int stages = 3;
};

// The same oversampler for a stereo pair, faster: both channels run in lockstep, so the
// four allpass chains (two paths x two channels) are independent and overlap in the CPU.
// Fixed-size stages unroll fully. Every operation is the same as in Oversampler8x, in the
// same order per channel, so the output is bit-identical to two Oversampler8x.
class StereoOversampler
{
public:
    StereoOversampler()
    {
        init (s1, halfband::design (16, 0.0255));
        init (s2, halfband::design (8, 0.10));
        init (s3, halfband::design (4, 0.25));
    }
    void reset() noexcept { s1.reset(); s2.reset(); s3.reset(); }
    void setStages (int n) noexcept { stages = std::clamp (n, 1, 3); }
    int getStages() const noexcept { return stages; }

    // Upsamples l and r, calls fn (a, b) on each pair of oversampled samples (left, right;
    // each may be modified in place), and downsamples the results back into l and r.
    template <typename Fn>
    inline void process (double& l, double& r, Fn&& fn) noexcept
    {
        switch (stages)
        {
            case 1:  run<1> (l, r, fn); break;
            case 2:  run<2> (l, r, fn); break;
            default: run<3> (l, r, fn); break;
        }
    }

private:
    // One half-band stage for two channels: up- and down-sampling state kept apart.
    template <int N>
    struct Pair
    {
        static constexpr int n = N + (N % 2); // even: a zero coefficient is a plain delay
        std::array<double, (size_t) n> c {};
        struct State { std::array<double, (size_t) n> x {}, y {}; };
        State up[2], down[2];
        void reset() noexcept { for (auto* st : { &up[0], &up[1], &down[0], &down[1] }) *st = State {}; }

        // Two channels' allpass path pairs (a0, a1) and (b0, b1), interleaved.
        static inline void run (const std::array<double, (size_t) n>& c, State& A, State& B, double& a0, double& a1, double& b0, double& b1) noexcept
        {
            for (int i = 0; i < n; i += 2)
            {
                const double ta0 = (a0 - A.y[(size_t) i]) * c[(size_t) i] + A.x[(size_t) i];
                const double ta1 = (a1 - A.y[(size_t) i + 1]) * c[(size_t) i + 1] + A.x[(size_t) i + 1];
                const double tb0 = (b0 - B.y[(size_t) i]) * c[(size_t) i] + B.x[(size_t) i];
                const double tb1 = (b1 - B.y[(size_t) i + 1]) * c[(size_t) i + 1] + B.x[(size_t) i + 1];
                A.x[(size_t) i] = a0; A.x[(size_t) i + 1] = a1;
                B.x[(size_t) i] = b0; B.x[(size_t) i + 1] = b1;
                A.y[(size_t) i] = undenorm (ta0); A.y[(size_t) i + 1] = undenorm (ta1);
                B.y[(size_t) i] = undenorm (tb0); B.y[(size_t) i + 1] = undenorm (tb1);
                a0 = ta0; a1 = ta1; b0 = tb0; b1 = tb1;
            }
        }
        inline void upsample (double l, double r, double& l0, double& l1, double& r0, double& r1) noexcept
        {
            l0 = l1 = l; r0 = r1 = r;
            run (c, up[0], up[1], l0, l1, r0, r1);
        }
        inline void downsample (double l0, double l1, double r0, double r1, double& l, double& r) noexcept
        {
            double a = l1, b = l0, d = r1, e = r0;
            run (c, down[0], down[1], a, b, d, e);
            l = 0.5 * (a + b); r = 0.5 * (d + e);
        }
    };
    template <int N>
    static void init (Pair<N>& p, const std::vector<double>& coefs)
    {
        for (size_t i = 0; i < coefs.size() && i < p.c.size(); ++i) p.c[i] = coefs[i];
    }

    template <int S, typename P>
    static inline void upStage (P& p, const double* inL, const double* inR, double* outL, double* outR) noexcept
    {
        for (int i = 0; i < S; ++i) p.upsample (inL[i], inR[i], outL[2 * i], outL[2 * i + 1], outR[2 * i], outR[2 * i + 1]);
    }
    template <int S, typename P>
    static inline void downStage (P& p, const double* inL, const double* inR, double* outL, double* outR) noexcept
    {
        for (int i = 0; i < S; ++i) p.downsample (inL[2 * i], inL[2 * i + 1], inR[2 * i], inR[2 * i + 1], outL[i], outR[i]);
    }

    template <int N, typename Fn>
    inline void run (double& l, double& r, Fn& fn) noexcept
    {
        constexpr int total = 1 << N;
        double aL[total], aR[total], bL[total], bR[total];
        aL[0] = l; aR[0] = r;
        upStage<1> (s1, aL, aR, bL, bR);
        if constexpr (N >= 2) upStage<2> (s2, bL, bR, aL, aR);
        if constexpr (N >= 3) upStage<4> (s3, aL, aR, bL, bR);
        double* L = (N == 2) ? aL : bL;
        double* R = (N == 2) ? aR : bR;
        for (int i = 0; i < total; ++i) fn (L[i], R[i]);
        if constexpr (N >= 3) downStage<4> (s3, bL, bR, aL, aR);
        if constexpr (N >= 2) downStage<2> (s2, aL, aR, bL, bR);
        downStage<1> (s1, bL, bR, aL, aR);
        l = aL[0]; r = aR[0];
    }

    Pair<16> s1;
    Pair<8> s2;
    Pair<4> s3;
    int stages = 3;
};

// Eight-times windowed-sinc interpolator for estimating true (inter-sample)
// peaks. ITU-R BS.1770-4 Annex 2 asks for at least 4x; 8x with 32-tap branches
// keeps the worst-case underestimate for content up to 0.45 fs under ~0.15 dB.
// It runs on the detector path only, so it never touches the audio.
template <int Over, int Taps, int BetaX10>
class TruePeakDetectorT
{
public:
    static constexpr int kOver = Over;
    static constexpr int kTaps = Taps;            // taps per polyphase branch
    static constexpr int kDelay = kTaps / 2;      // base-rate delay of the estimate

    TruePeakDetectorT()
    {
        const int len = kTaps * kOver + 1;
        const double centre = kTaps * kOver * 0.5;
        const double beta = BetaX10 * 0.1;
        auto bessel0 = [] (double v)
        {
            double sum = 1.0, term = 1.0;
            for (int k = 1; k < 50; ++k) { term *= (v / (2.0 * k)) * (v / (2.0 * k)); sum += term; }
            return sum;
        };
        std::vector<double> h ((size_t) len);
        for (int i = 0; i < len; ++i)
        {
            const double t = (i - centre) / kOver;
            const double sinc = t == 0.0 ? 1.0 : std::sin (kPi * t) / (kPi * t);
            const double r = (i - centre) / centre;
            const double w = bessel0 (beta * std::sqrt (std::max (0.0, 1.0 - r * r))) / bessel0 (beta);
            h[(size_t) i] = sinc * w;
        }
        // Coefficients are stored tap-major ([tap][phase], oldest tap first), so
        // every input sample updates all the phase sums at once. That is a plain
        // vertical multiply-add the compiler vectorises without reordering any
        // floating-point maths. Single precision is ample for peak detection
        // (error ~1e-7 relative).
        // Two coefficient tables. coef: phases in natural order (the full-rate path, unchanged).
        // coefCoarse: the phases of coarser grids first (kOver/2 steps, then kOver/4, ...), so a
        // high sample rate can evaluate only the first lanes (setStride).
        {
            int lane = 0;
            for (int step = kOver / 2; step >= 1; step /= 2)
                for (int p = step; p < kOver; p += step)
                    if (std::find (lanePhase.begin(), lanePhase.begin() + lane, p) == lanePhase.begin() + lane)
                        lanePhase[(size_t) lane++] = p;
        }
        l1Max = 0.0;
        for (int p = 1; p < kOver; ++p)
        {
            double l1 = 0.0;
            for (int k = 0; k < kTaps; ++k)
            {
                const int idx = kOver * k + p;
                const double c = idx < len ? h[(size_t) idx] : 0.0;
                coef[(size_t) (kTaps - 1 - k)][(size_t) p - 1] = (float) c;
                l1 += std::abs (c);
            }
            l1Max = std::max (l1Max, l1);
        }
        // Per-tap bound: |sum_k c[k][p] h[k]| <= sum_k wMax[k] |h[k]| for every phase p.
        for (int k = 0; k < kTaps; ++k)
        {
            float w = 0.0f;
            for (int p = 0; p < kOver - 1; ++p) w = std::max (w, std::abs (coef[(size_t) k][(size_t) p]));
            wMax[(size_t) k] = w;
        }
        for (int lane = 0; lane < kOver - 1; ++lane)
            for (int k = 0; k < kTaps; ++k)
                coefCoarse[(size_t) k][(size_t) lane] = coef[(size_t) k][(size_t) lanePhase[(size_t) lane] - 1];
        reset();
    }

    void reset() { hist.fill (0.0f); pos = 0; }

    // Evaluate only every stride-th interpolated point (1, 2, 4 ... up to kOver / 2). At high
    // sample rates a coarser grid is just as fine in absolute time: 16x at 48 kHz, 8x at 96 kHz
    // and 4x at 192 kHz all resolve peaks to 1/768000 s.
    void setStride (int s) noexcept
    {
        stride = 1;
        while (stride * 2 <= s && stride * 2 <= kOver / 2) stride *= 2;
        const size_t lanes = (size_t) (kOver / stride - 1);
        nvUsed = std::min (kPhasesPadded / 4, (lanes + 3) / 4);
    }
    static int strideFor (double sampleRate) noexcept
    {
        return sampleRate >= 176000.0 ? 4 : sampleRate >= 88000.0 ? 2 : 1;
    }

    // Callers that only care about peaks above some level (the limiter: its
    // ceiling; a max-hold meter: the current maximum) can set it here. When the
    // window is provably below it, the interpolation is skipped.
    void setSkipBelow (double level) noexcept { skipBelow = level; }

    // Pushes a sample and returns the peak magnitude of the window around
    // x[n - kDelay]: both neighbouring samples plus the interpolated points
    // between them.
    inline double process (double x) noexcept
    {
        hist[pos] = (float) x;
        hist[pos + kTaps] = (float) x; // mirrored so each read is one contiguous span
        const float* h = &hist[pos + 1]; // h[0] oldest ... h[kTaps-1] newest
        if (++pos == (size_t) kTaps) pos = 0;

        const double s0 = std::abs ((double) h[kTaps - 1 - kDelay]);
        const double s1 = std::abs ((double) h[kTaps - kDelay]);
        double peak = std::max (s0, s1);
        if (skipBelow > 0.0 && peak < skipBelow)
        {
            // No grid value can reach skipBelow: skip the full evaluation. The 1 % margin covers
            // the parabolic refinement, which can add a little between grid points.
            float bound = 0.0f;
            for (int k = 0; k < kTaps; ++k) bound += wMax[(size_t) k] * std::abs (h[k]);
            if ((double) bound * 1.01 < skipBelow) return peak;
        }

        alignas (32) std::array<float, kPhasesPadded> acc {};
        // Fixed lane counts so each case compiles to fully unrolled code (the full-rate case is
        // exactly the code it always was).
        if (stride == 1) accumulate<kPhasesPadded / 4> (coef, h, acc.data());
        else if (nvUsed == 1) accumulate<1> (coefCoarse, h, acc.data());
        else accumulate<2> (coefCoarse, h, acc.data());
        std::array<double, (size_t) kOver + 1> v {};
        v[0] = s0;
        v[(size_t) kOver] = s1;
        if (stride == 1)
            for (int p = 0; p < kOver - 1; ++p) v[(size_t) p + 1] = std::abs ((double) acc[(size_t) p]);
        else
            for (int lane = 0; lane < kOver / stride - 1; ++lane) v[(size_t) lanePhase[(size_t) lane]] = std::abs ((double) acc[(size_t) lane]);
        int best = 0;
        peak = 0.0;
        for (int i = 0; i <= kOver; i += stride)
            if (v[(size_t) i] > peak) { peak = v[(size_t) i]; best = i; }
        // Parabolic refinement: the true maximum usually falls between grid points.
        if (best > 0 && best < kOver)
        {
            const double a = v[(size_t) (best - stride)], b = peak, c = v[(size_t) (best + stride)];
            const double den = a - 2.0 * b + c;
            if (den < 0.0)
            {
                const double d = 0.5 * (a - c) / den;
                peak = std::max (peak, b - 0.25 * (a - c) * d);
            }
        }
        return peak;
    }

private:
    using CoefTable = std::array<std::array<float, ((size_t) Over - 1 + 7) / 8 * 8>, (size_t) Taps>;

    template <size_t nv>
    static inline void accumulate (const CoefTable& coef, const float* h, float* acc) noexcept
    {
        static_assert (nv >= 1 && nv <= kPhasesPadded / 4, "lane count");
#if defined(__GNUC__) || defined(__clang__)
        // Keep the phase sums in vector registers across the taps (GCC/Clang vector
        // extensions; they compile to SSE/AVX on x86 and NEON on ARM).
        typedef float v4 __attribute__ ((vector_size (16)));
        v4 sums[nv];
        for (size_t j = 0; j < nv; ++j) sums[j] = v4 { 0.0f, 0.0f, 0.0f, 0.0f };
        for (int k = 0; k < kTaps; ++k)
        {
            const float hk = h[k];
            const v4 hv = { hk, hk, hk, hk };
            const float* c = coef[(size_t) k].data();
            for (size_t j = 0; j < nv; ++j)
            {
                v4 cv;
                std::memcpy (&cv, c + 4 * j, sizeof (cv));
                sums[j] += cv * hv;
            }
        }
        std::memcpy (acc, sums, sizeof (sums));
#elif defined(_M_X64) || defined(_M_IX86)
        // MSVC on x86: the same register-resident sums with SSE intrinsics.
        __m128 sums[nv];
        for (size_t j = 0; j < nv; ++j) sums[j] = _mm_setzero_ps();
        for (int k = 0; k < kTaps; ++k)
        {
            const __m128 hv = _mm_set1_ps (h[k]);
            const float* c = coef[(size_t) k].data();
            for (size_t j = 0; j < nv; ++j) sums[j] = _mm_add_ps (sums[j], _mm_mul_ps (_mm_load_ps (c + 4 * j), hv));
        }
        for (size_t j = 0; j < nv; ++j) _mm_store_ps (acc + 4 * j, sums[j]);
#else
        for (int k = 0; k < kTaps; ++k)
        {
            const float hk = h[k];
            const float* c = coef[(size_t) k].data();
            for (size_t p = 0; p < 4 * nv; ++p) acc[p] += c[p] * hk;
        }
#endif
    }

    static constexpr size_t kPhasesPadded = ((size_t) kOver - 1 + 7) / 8 * 8;
    alignas (32) CoefTable coef {}, coefCoarse {};
    alignas (32) std::array<float, (size_t) kTaps * 2 + 1> hist {};
    size_t pos = 0;
    double l1Max = 1.0, skipBelow = 0.0;
    alignas (32) std::array<float, (size_t) Taps> wMax {};
    std::array<int, (size_t) kOver> lanePhase {};
    int stride = 1;
    size_t nvUsed = kPhasesPadded / 4;
};

using TruePeakDetector = TruePeakDetectorT<16, 48, 80>;
} // namespace mb
