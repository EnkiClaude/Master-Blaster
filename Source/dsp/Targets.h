#pragma once
// Genre loudness targets and "safe zones" for dynamics, used by Auto Match's
// summary and the meter panel. Framework-free so it can be unit-tested.
//
// The numbers are guidance drawn from common mastering practice and published
// loudness surveys of commercial releases, not rules:
//   * target: a typical integrated loudness for the genre's commercial masters
//     (streaming normalises everything to about -14 LUFS anyway; see the
//     streaming preview).
//   * PLR (true peak minus integrated loudness): how much punch is left.
//   * LRA (EBU loudness range): how much the loudness moves through the song.
// A master outside the window is not wrong, but worth a second listen.
#include <cstdio>
#include <string>

namespace mb::targets
{
struct GenreProfile
{
    const char* name;
    double targetLufs;
    double plrMin, plrMax;   // dB
    double lraMin, lraMax;   // LU
};

enum Genre { notSet = 0, pop, rock, edm, hipHop, acoustic, jazz, classical, speech, numGenres };

inline const GenreProfile& profile (int g) noexcept
{
    static const GenreProfile table[numGenres] = {
        { "Not set",            -14.0,  0.0, 99.0, 0.0, 99.0 },
        { "Pop",                -10.0,  8.0, 11.0, 4.0,  8.0 },
        { "Rock / Metal",       -10.0,  8.0, 11.0, 3.0,  7.0 },
        { "EDM / Club",          -8.0,  6.0,  9.0, 2.0,  6.0 },
        { "Hip-hop / R&B",       -9.0,  7.0, 10.0, 3.0,  7.0 },
        { "Acoustic / Folk",    -13.0, 10.0, 14.0, 5.0, 10.0 },
        { "Jazz",               -16.0, 12.0, 18.0, 6.0, 14.0 },
        { "Classical / Score",  -20.0, 15.0, 24.0, 8.0, 20.0 },
        { "Speech / Podcast",   -16.0, 10.0, 15.0, 3.0,  8.0 },
    };
    return table[g < 0 || g >= numGenres ? 0 : g];
}

struct SafeZone
{
    enum Status { unknown, inside, tooDense, tooOpen } plr = unknown, lra = unknown;
    std::string text; // one short sentence, empty when there is nothing to say
};

// plrDb / lraLu: pass a value below -50 when it has not been measured yet
// (LRA needs at least ~30 s of music to mean anything).
inline SafeZone evaluate (int genre, double plrDb, double lraLu)
{
    SafeZone z;
    if (genre <= notSet || genre >= numGenres) return z;
    const auto& p = profile (genre);
    char buf[200];
    if (plrDb > -50.0)
        z.plr = plrDb < p.plrMin ? SafeZone::tooDense : plrDb > p.plrMax ? SafeZone::tooOpen : SafeZone::inside;
    if (lraLu > -50.0)
        z.lra = lraLu < p.lraMin ? SafeZone::tooDense : lraLu > p.lraMax ? SafeZone::tooOpen : SafeZone::inside;

    if (z.plr == SafeZone::tooDense)
        std::snprintf (buf, sizeof buf, "Denser than typical %s (PLR %.1f dB, usual %.0f-%.0f): ease the Drive or let the Clipper take some of the work.",
                       p.name, plrDb, p.plrMin, p.plrMax);
    else if (z.lra == SafeZone::tooDense)
        std::snprintf (buf, sizeof buf, "Less loudness movement than typical %s (LRA %.1f LU, usual %.0f-%.0f): check that the Glue Comp isn't flattening the song.",
                       p.name, lraLu, p.lraMin, p.lraMax);
    else if (z.plr == SafeZone::tooOpen)
        std::snprintf (buf, sizeof buf, "More open than typical %s (PLR %.1f dB, usual %.0f-%.0f): there is room for more loudness if you want it.",
                       p.name, plrDb, p.plrMin, p.plrMax);
    else if (z.lra == SafeZone::tooOpen)
        std::snprintf (buf, sizeof buf, "More loudness movement than typical %s (LRA %.1f LU, usual %.0f-%.0f): fine if the song is meant to build.",
                       p.name, lraLu, p.lraMin, p.lraMax);
    else if (z.plr == SafeZone::inside)
        std::snprintf (buf, sizeof buf, "Dynamics in the usual range for %s.", p.name);
    else
        return z;
    z.text = buf;
    return z;
}
} // namespace mb::targets
