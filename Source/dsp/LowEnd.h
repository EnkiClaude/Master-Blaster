#pragma once
#include "Filters.h"
#include "Targets.h"
#include <cmath>

// Low-end balance: how loud the sub (20-60 Hz) and the upper bass (60-200 Hz) are compared with
// everything above 200 Hz, over about the last 3 seconds. Shown as a plain-words verdict so a
// beginner can tell a boomy master from a thin one without reading a spectrum.
namespace mb
{
class LowEndMeter
{
public:
    void prepare (double sampleRate) noexcept
    {
        x200.setup (200.0, sampleRate);
        x60.setup (60.0, sampleRate);
        hp20.setup (Svf::Type::highpass, 20.0, 0.70710678118654752, 0.0, sampleRate);
        coef = std::exp (-1.0 / (3.0 * sampleRate)); // 3 s time constant
        reset();
    }

    void reset() noexcept
    {
        x200.reset(); x60.reset(); hp20.reset();
        eSub = eUpper = eRest = 0.0;
    }

    void process (double l, double r) noexcept
    {
        const double m = 0.5 * (l + r);
        double low, rest, sub, upper;
        x200.process (m, low, rest);
        x60.process (low, sub, upper);
        sub = hp20.process (sub);
        const double k = 1.0 - coef;
        eSub += k * (sub * sub - eSub);
        eUpper += k * (upper * upper - eUpper);
        eRest += k * (rest * rest - eRest);
    }

    // dB relative to the energy above 200 Hz. Valid when there's signal (above about -70 dBFS).
    bool valid() const noexcept { return eSub + eUpper + eRest > 1.0e-7; }
    double subDb() const noexcept   { return 10.0 * std::log10 ((eSub + 1.0e-20) / (eRest + 1.0e-20)); }
    double upperDb() const noexcept { return 10.0 * std::log10 ((eUpper + 1.0e-20) / (eRest + 1.0e-20)); }

private:
    LR4Crossover x200, x60;
    Svf hp20;
    double coef = 0.0, eSub = 0.0, eUpper = 0.0, eRest = 0.0;
};

namespace lowend
{
enum Verdict { balanced, heavy, light, subHeavy, littleSub, numVerdicts };

// Rough guide windows (dB, bass band energy relative to everything above 200 Hz).
// Pink noise reads about -6 / -6; typical modern pop and rock masters sit around -6..+3 for the
// whole low end (20-200 Hz). Club and hip-hop run heavier, acoustic and speech lighter.
struct Window { double lowMin, lowMax, tiltMin, tiltMax; }; // tilt = sub minus upper bass

inline Window windowFor (int genre)
{
    using namespace targets;
    switch (genre)
    {
        case edm: case hipHop:          return { -4.0, 7.0, -5.0, 5.0 };
        case acoustic: case jazz:       return { -10.0, 2.0, -12.0, 2.0 };
        case classical:                 return { -12.0, 2.0, -14.0, 2.0 };
        case speech:                    return { -14.0, 0.0, -16.0, 0.0 };
        default:                        return { -7.0, 4.0, -8.0, 3.0 };
    }
}

inline double lowDb (double subDb, double upperDb)
{
    return 10.0 * std::log10 (std::pow (10.0, subDb / 10.0) + std::pow (10.0, upperDb / 10.0));
}

inline Verdict evaluate (double subDb, double upperDb, int genre)
{
    const auto w = windowFor (genre);
    const double low = lowDb (subDb, upperDb), tilt = subDb - upperDb;
    if (low > w.lowMax) return heavy;
    if (low < w.lowMin) return light;
    if (tilt > w.tiltMax) return subHeavy;
    if (tilt < w.tiltMin) return littleSub;
    return balanced;
}

inline const char* word (Verdict v)
{
    static const char* const t[] { "balanced", "heavy", "light", "sub-heavy", "little sub" };
    return t[v];
}

inline const char* text (Verdict v)
{
    static const char* const t[] { "balanced", "heavy (boomy on big speakers)", "light (thin on big speakers)",
                                   "sub-heavy (may vanish on phones)", "little sub (lacks weight)" };
    return t[v];
}
} // namespace lowend
} // namespace mb
