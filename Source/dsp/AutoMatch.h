#pragma once
// Auto Match decision logic, separate from any UI or plugin code so it can be
// tested against a simulated mix.
//
// Each step takes one measurement (integrated loudness and how hard the limiter
// worked while measuring) and returns the next action:
//   * Drive: a secant search. After the first move it learns how many LU the
//     output gains per dB of drive (less than 1 once the limiter is busy), so it
//     lands on target in 2-3 passes instead of nudging.
//   * Clipper share: if the clipper is in the chain and the limiter averages
//     more than 3 dB of gain reduction on target, the clipper level is lowered a
//     in one step (by up to 3 dB, never below -3 dB) so the clipper shaves more peaks and the limiter
//     does less. Then the drive is re-checked.
//   * Summary: once on target, a plain-English verdict on how hard the limiter
//     is working and how dense the master is.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "Targets.h"

namespace mb
{
struct AutoMatchMeasurement
{
    double integratedLufs = -150.0;
    double avgLimiterGrDb = 0.0;   // average limiter gain reduction while measuring (positive dB)
    double maxLimiterGrDb = 0.0;
    double truePeakDb = -150.0;
};

struct AutoMatchSettings
{
    double targetLufs = -14.0;
    double drive = 0.0, driveMin = 0.0, driveMax = 24.0;
    bool clipperActive = false;    // in the chain and switched on
    double clipLevelDb = 0.0, clipLevelMin = -3.0;
    double ceilingDb = -1.0;
    int genre = 0;                 // targets::Genre, for the dynamics safe-zone note (0 = not set)
};

struct AutoMatchAction
{
    enum Kind { setDrive, setClipLevel, done, gaveUp } kind = done;
    double value = 0.0;
    std::string message;
};

class AutoMatchLogic
{
public:
    static constexpr double kTolerance = 0.3;   // LU
    static constexpr int kMaxPasses = 8;
    static constexpr double kLimiterComfortDb = 3.0;

    void start() { points.clear(); passes = 0; clipMoves = 0; clipNote.clear(); }

    AutoMatchAction next (const AutoMatchMeasurement& m, const AutoMatchSettings& s)
    {
        ++passes;
        const double err = s.targetLufs - m.integratedLufs;
        points.push_back ({ s.drive, m.integratedLufs });

        if (std::abs (err) < kTolerance)
        {
            // On target. Hand some of the work to the clipper if the limiter is busy.
            if (s.clipperActive && m.avgLimiterGrDb > kLimiterComfortDb && s.clipLevelDb > s.clipLevelMin + 0.05
                && clipMoves < 1 && passes < kMaxPasses)
            {
                const double step = std::clamp (m.avgLimiterGrDb - kLimiterComfortDb + 1.0, 1.0, 3.0);
                const double level = std::max (s.clipLevelMin, s.clipLevelDb - step);
                ++clipMoves;
                points.clear(); // the chain's response has changed; relearn the slope
                char buf[160];
                std::snprintf (buf, sizeof buf, "Clipper lowered to %.1f dB to take load off the limiter", level);
                clipNote = buf;
                return { AutoMatchAction::setClipLevel, level, std::string (buf) + "; re-measuring..." };
            }
            return { AutoMatchAction::done, s.drive, summary (m, s) };
        }

        if (passes >= kMaxPasses)
            return { AutoMatchAction::gaveUp, s.drive, "Stopped after " + std::to_string (kMaxPasses) + " passes, "
                                                       + fmt (std::abs (err)) + " LU from target. " + advice (m, s) };

        // Secant step: learn LU-per-dB from the last two drive settings.
        double slope = 1.0;
        if (points.size() >= 2)
        {
            const auto& a = points[points.size() - 2];
            const auto& b = points.back();
            if (std::abs (b.drive - a.drive) > 0.05) slope = (b.lufs - a.lufs) / (b.drive - a.drive);
            slope = std::clamp (slope, 0.15, 1.0);
        }
        else if (m.avgLimiterGrDb > 1.0 && err > 0)
            slope = 0.8; // a working limiter gives back less than 1 LU per dB

        double nextDrive = std::clamp (s.drive + std::clamp (err / slope, -12.0, 12.0), s.driveMin, s.driveMax);
        if (err > 0 && s.drive >= s.driveMax - 0.01)
            return { AutoMatchAction::gaveUp, s.drive, "Drive is at maximum (" + fmt (s.driveMax) + " dB) but the master is still "
                                                       + fmt (err) + " LU quiet. " + advice (m, s) };
        if (points.size() >= 2 && err > 0 && slope <= 0.15 + 1e-9)
            return { AutoMatchAction::gaveUp, s.drive, "More drive barely makes it louder: the limiter is maxed out. " + advice (m, s) };
        return { AutoMatchAction::setDrive, nextDrive, "Drive " + fmt (s.drive) + " -> " + fmt (nextDrive) + " dB, re-measuring..." };
    }

    int passCount() const { return passes; }

private:
    struct Point { double drive, lufs; };
    std::vector<Point> points;
    int passes = 0, clipMoves = 0;
    std::string clipNote;

    static std::string fmt (double v)
    {
        char buf[32];
        std::snprintf (buf, sizeof buf, "%.1f", v);
        return buf;
    }

    static std::string advice (const AutoMatchMeasurement& m, const AutoMatchSettings& s)
    {
        if (! s.clipperActive && m.avgLimiterGrDb > kLimiterComfortDb)
            return "Try adding the Clipper or more Glue Comp, or choose a quieter target.";
        return "Try more Glue Comp, or choose a quieter target.";
    }

    std::string summary (const AutoMatchMeasurement& m, const AutoMatchSettings& s) const
    {
        std::string r = "On target: " + fmt (m.integratedLufs) + " LUFS (drive +" + fmt (s.drive) + " dB). ";
        const double gr = m.avgLimiterGrDb;
        if (gr <= 2.0) r += "Limiter working gently (" + fmt (gr) + " dB): clean.";
        else if (gr <= 4.0) r += "Limiter working moderately (" + fmt (gr) + " dB): fine for most music.";
        else r += "Limiter working hard (" + fmt (gr) + " dB avg): check Delta for distortion. " + advice (m, s);
        if (! clipNote.empty()) r += " " + clipNote + ".";
        if (m.integratedLufs > -14.0 + kTolerance && s.ceilingDb > -2.0 + 0.05)
            r += " Louder than -14 LUFS: set Ceiling to -2 dBTP for streaming (lossy encoding pushes loud masters' peaks up by about 1 dB).";
        const double plr = m.truePeakDb - m.integratedLufs;
        if (s.genre > 0 && m.truePeakDb > -100.0)
        {
            // Auto Match listens for a few seconds only, too short for LRA: check PLR.
            const auto z = targets::evaluate (s.genre, plr, -100.0);
            if (! z.text.empty()) r += " " + z.text;
        }
        else if (m.truePeakDb > -100.0 && plr < 7.0) r += " Very dense (PLR " + fmt (plr) + " dB).";
        return r;
    }
};
} // namespace mb
