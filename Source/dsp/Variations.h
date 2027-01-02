#pragma once
#include <algorithm>
#include <map>
#include <string>

// "Starting points": four variations of the current settings for the A/B/C/D snapshot slots,
// so a beginner can choose by ear. Pure data in, data out (parameter id -> real value), no JUCE,
// so it can be tested on its own.
namespace mb::variations
{
enum Kind { balanced, gentle, loud, warm, numKinds };

inline const char* name (int k)
{
    static const char* const n[] { "Balanced", "Gentle", "Loud", "Warm" };
    return n[std::clamp (k, 0, numKinds - 1)];
}

using Values = std::map<std::string, float>;

inline Values make (const Values& base, int kind)
{
    Values v = base;
    auto get = [&v] (const char* id, float def) { auto it = v.find (id); return it != v.end() ? it->second : def; };
    auto set = [&v] (const char* id, float x, float lo, float hi) { v[id] = std::clamp (x, lo, hi); };

    switch (kind)
    {
        case gentle:
            // Less drive and a slower, more open limiter; softer glue. About 2 dB quieter, more punch.
            set ("limGain", get ("limGain", 0.0f) - 2.0f, 0.0f, 24.0f);
            set ("limRelease", get ("limRelease", 80.0f) * 1.5f, 1.0f, 1000.0f);
            set ("limTransients", get ("limTransients", 0.0f) + 25.0f, 0.0f, 100.0f);
            set ("compThresh", get ("compThresh", -18.0f) + 3.0f, -48.0f, 0.0f);
            break;
        case loud:
            // More drive, with multiband limiting (Medium) so the extra loudness ducks less.
            set ("limGain", get ("limGain", 0.0f) + 2.0f, 0.0f, 24.0f);
            if (get ("limMb", 0.0f) < 2.0f) v["limMb"] = 2.0f;
            break;
        case warm:
            // Gentle saturation, a touch more low end and a touch less top.
            if (get ("satOn", 0.0f) < 0.5f)
            {
                v["satOn"] = 1.0f;
                set ("satDrive", 3.0f, 0.0f, 18.0f);
                set ("satMix", 100.0f, 0.0f, 100.0f);
            }
            set ("satWarmth", std::max (get ("satWarmth", 0.0f), 40.0f), 0.0f, 100.0f);
            v["eqOn"] = 1.0f;
            set ("lowShelfDb", get ("lowShelfDb", 0.0f) + 1.0f, -12.0f, 12.0f);
            set ("highShelfDb", get ("highShelfDb", 0.0f) - 1.0f, -12.0f, 12.0f);
            break;
        default: break; // balanced: unchanged
    }
    return v;
}
} // namespace mb::variations
