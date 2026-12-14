#pragma once
// Master Blaster — streaming platform loudness normalisation (no framework dependencies).
//
// Estimates the playback gain each service applies to a track from its integrated
// loudness (and, for services that turn quiet tracks up, its true peak). Reference
// values are the publicly documented / widely reported defaults (see
// docs/notes/streaming-preview.md for sources and the uncertain ones). Services change
// these; treat the figures as a guide, not a guarantee.
#include <algorithm>

namespace mb::streaming
{
enum Platform { off = 0, spotify, apple, youtube, amazon, tidal, deezer, numPlatforms };

struct Rule
{
    const char* name;
    double targetLufs;   // reference loudness (integrated)
    bool turnsUp;        // also raises quiet tracks (otherwise turn-down only)
    double upCeilingDbtp; // when raising: only as far as the true peak stays at or below this
};

inline const Rule& rule (int platform) noexcept
{
    static const Rule rules[numPlatforms] = {
        { "Off", 0.0, false, 0.0 },
        { "Spotify", -14.0, true, -1.0 },   // "Normal" setting; positive gain only up to -1 dBTP (no limiter)
        { "Apple", -16.0, true, -1.0 },     // Sound Check; raise limited by peak headroom (ceiling assumed)
        { "YouTube", -14.0, false, 0.0 },   // turn-down only
        { "Amazon", -14.0, false, 0.0 },    // approx.; turn-down only (reported)
        { "Tidal", -14.0, false, 0.0 },     // turn-down only (reported)
        { "Deezer", -15.0, false, 0.0 },    // turn-down only (reported)
    };
    return rules[(platform > off && platform < numPlatforms) ? platform : off];
}

// Gain in dB the platform would apply (negative = turned down). 0 when the platform is
// Off or nothing has been measured yet (integrated below -69 LUFS / not valid).
// truePeakDbtp below -100 means "unknown" and puts no limit on raising.
inline double normalisationGainDb (int platform, double integratedLufs, double truePeakDbtp) noexcept
{
    if (platform <= off || platform >= numPlatforms || ! (integratedLufs > -69.0)) return 0.0;
    const Rule& r = rule (platform);
    double g = r.targetLufs - integratedLufs;
    if (g <= 0.0) return g;
    if (! r.turnsUp) return 0.0;
    if (truePeakDbtp > -100.0) g = std::min (g, std::max (0.0, r.upCeilingDbtp - truePeakDbtp));
    return g;
}
} // namespace mb::streaming
