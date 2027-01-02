#pragma once

// Genre tonal-balance range, built from songs the user measures themselves.
//
// Each song's long-term average spectrum (the Analyzer's 240-point curve, already tilted
// +3 dB/octave so pink noise is flat) is reduced to kPoints third-octave-smoothed values and
// normalised to 0 dB average from 200 Hz to 2 kHz, so the range describes *balance*, not
// loudness. The range is the mean of the songs, plus or minus their spread (standard
// deviation), with a floor so a few similar songs don't make a uselessly narrow band.
//
// No target numbers are shipped: every range is the user's own measurement.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <sstream>
#include <string>
#include <vector>

namespace mb::tonal
{
inline constexpr int kPoints = 15;
inline constexpr std::array<double, kPoints> kFreqs { 31.5, 50, 80, 125, 200, 315, 500, 800, 1250, 2000, 3150, 5000, 8000, 12500, 16000 };
inline constexpr int kMinSongs = 3;      // fewer than this is refused: one song is a reference, not a range
inline constexpr double kMaxSpread = 8.0;

using Points = std::array<float, kPoints>;

// The narrowest half-width at each point: 1.5 dB in the middle, wider at the extremes where
// songs (and playback systems) differ most.
inline double spreadFloor (double f) noexcept
{
    if (f < 60.0 || f > 10000.0) return 2.5;
    if (f < 120.0 || f > 6000.0) return 2.0;
    return 1.5;
}

// Frequency of point i of the Analyzer's curve (numPoints log-spaced from 20 Hz to 20 kHz).
inline double curveFreq (int i, int numPoints) noexcept { return 20.0 * std::pow (1000.0, (double) i / (numPoints - 1)); }

// Third-octave average of the curve (in dB, as a power average) around each point, then
// normalised to 0 dB mean over 200 Hz - 2 kHz. Empty curve or silence -> false.
inline bool sample (const std::vector<float>& curve, Points& out, double* midLevelDb = nullptr) noexcept
{
    const int n = (int) curve.size();
    if (n < 2) return false;
    for (int p = 0; p < kPoints; ++p)
    {
        const double lo = kFreqs[(size_t) p] * std::pow (2.0, -1.0 / 6.0), hi = kFreqs[(size_t) p] * std::pow (2.0, 1.0 / 6.0);
        double sum = 0.0; int cnt = 0;
        for (int i = 0; i < n; ++i)
        {
            const double f = curveFreq (i, n);
            if (f >= lo && f <= hi) { sum += std::pow (10.0, curve[(size_t) i] / 10.0); ++cnt; }
        }
        if (cnt == 0 || sum <= 1e-14) return false;
        out[(size_t) p] = (float) (10.0 * std::log10 (sum / cnt));
    }
    double mid = 0.0; int cnt = 0;
    for (int p = 0; p < kPoints; ++p)
        if (kFreqs[(size_t) p] >= 200.0 && kFreqs[(size_t) p] <= 2000.0) { mid += out[(size_t) p]; ++cnt; }
    mid /= cnt;
    if (midLevelDb != nullptr) *midLevelDb = mid;
    for (auto& v : out) v = (float) (v - mid);
    return true;
}

struct Profile
{
    Points centre {}, spread {};
    int songs = 0;
    bool valid() const noexcept { return songs >= kMinSongs; }
};

inline Profile build (const std::vector<Points>& songs)
{
    Profile pr;
    if ((int) songs.size() < kMinSongs) return pr;
    const double n = (double) songs.size();
    for (int p = 0; p < kPoints; ++p)
    {
        double m = 0.0;
        for (const auto& s : songs) m += s[(size_t) p];
        m /= n;
        double var = 0.0;
        for (const auto& s : songs) var += (s[(size_t) p] - m) * (s[(size_t) p] - m);
        const double sd = std::sqrt (var / (n - 1.0));
        pr.centre[(size_t) p] = (float) m;
        pr.spread[(size_t) p] = (float) std::clamp (sd, spreadFloor (kFreqs[(size_t) p]), kMaxSpread);
    }
    pr.songs = (int) songs.size();
    return pr;
}

// Regions named in the hint line.
enum Region { lows = 0, lowMids, mids, presence, air, numRegions };
inline const char* regionName (int r) noexcept
{
    static const char* names[] { "Lows", "Low mids", "Mids", "Presence", "Air" };
    return r >= 0 && r < numRegions ? names[r] : "";
}
inline int regionOf (double f) noexcept
{
    return f < 120.0 ? lows : f < 500.0 ? lowMids : f < 2000.0 ? mids : f < 6000.0 ? presence : air;
}

struct Verdict
{
    int region = -1;     // -1: inside the range everywhere (within 0.5 dB)
    double excessDb = 0; // > 0 above the range, < 0 below it (average outside the band in that region)
};

// Compares a normalised song (see sample) with the range: the region whose points lie
// furthest outside the band, on average.
inline Verdict evaluate (const Points& song, const Profile& pr) noexcept
{
    Verdict v;
    if (! pr.valid()) return v;
    std::array<double, numRegions> sum {};
    std::array<int, numRegions> cnt {};
    for (int p = 0; p < kPoints; ++p)
    {
        const double d = song[(size_t) p] - pr.centre[(size_t) p], s = pr.spread[(size_t) p];
        const double out = d > s ? d - s : d < -s ? d + s : 0.0;
        const int r = regionOf (kFreqs[(size_t) p]);
        sum[(size_t) r] += out; ++cnt[(size_t) r];
    }
    double best = 0.5;
    for (int r = 0; r < numRegions; ++r)
    {
        const double avg = cnt[(size_t) r] > 0 ? sum[(size_t) r] / cnt[(size_t) r] : 0.0;
        if (std::abs (avg) > best) { best = std::abs (avg); v.region = r; v.excessDb = avg; }
    }
    return v;
}

inline std::string text (const Verdict& v)
{
    if (v.region < 0) return "inside the usual range";
    char buf[96];
    std::snprintf (buf, sizeof (buf), "%s %s the usual range (%+.1f dB)", regionName (v.region), v.excessDb > 0 ? "above" : "below", v.excessDb);
    return buf;
}

// The band's value at any frequency (linear in log-frequency between points, flat beyond).
inline void at (const Profile& pr, double f, double& centre, double& spread) noexcept
{
    if (f <= kFreqs.front()) { centre = pr.centre.front(); spread = pr.spread.front(); return; }
    if (f >= kFreqs.back()) { centre = pr.centre.back(); spread = pr.spread.back(); return; }
    int p = 0;
    while (kFreqs[(size_t) p + 1] < f) ++p;
    const double t = std::log (f / kFreqs[(size_t) p]) / std::log (kFreqs[(size_t) p + 1] / kFreqs[(size_t) p]);
    centre = pr.centre[(size_t) p] + t * (pr.centre[(size_t) p + 1] - pr.centre[(size_t) p]);
    spread = pr.spread[(size_t) p] + t * (pr.spread[(size_t) p + 1] - pr.spread[(size_t) p]);
}

// One-line text format for the saved file: "mbtonal 1 <songs> c0..c14 s0..s14".
inline std::string toString (const Profile& pr)
{
    std::ostringstream os;
    os.precision (4);
    os << std::fixed << "mbtonal 1 " << pr.songs;
    for (auto v : pr.centre) os << ' ' << v;
    for (auto v : pr.spread) os << ' ' << v;
    return os.str();
}

inline Profile fromString (const std::string& s)
{
    Profile pr;
    std::istringstream is (s);
    std::string tag; int version = 0, songs = 0;
    if (! (is >> tag >> version >> songs) || tag != "mbtonal" || version != 1) return {};
    for (auto& v : pr.centre) if (! (is >> v) || ! std::isfinite (v) || std::abs (v) > 60.0f) return {};
    for (auto& v : pr.spread) if (! (is >> v) || ! (v > 0.0f) || v > (float) kMaxSpread + 0.01f) return {};
    pr.songs = songs;
    return pr.valid() ? pr : Profile {};
}
} // namespace mb::tonal
