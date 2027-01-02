#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "dsp/MasterChain.h"
#include "dsp/Targets.h"
#include <map>

namespace mbp
{
using APVTS = juce::AudioProcessorValueTreeState;

inline const juce::StringArray lookaheadChoices { "0.5 ms", "1 ms", "2 ms", "3 ms", "5 ms" };
inline constexpr double lookaheadMs[] { 0.5, 1.0, 2.0, 3.0, 5.0 };
inline const juce::StringArray ditherChoices { "Off", "24-bit TPDF", "16-bit TPDF", "16-bit shaped", "16-bit psychoacoustic" };
inline const juce::StringArray msChoices { "Stereo", "Mid", "Side" };
inline juce::StringArray genreChoices()
{
    juce::StringArray a;
    for (int g = 0; g < mb::targets::numGenres; ++g) a.add (mb::targets::profile (g).name);
    return a;
}
inline const juce::StringArray lowCutSlopeChoices { "24 dB", "12 dB" };
inline const juce::StringArray limMbChoices { "Off", "Light", "Medium", "Strong" };
inline const juce::StringArray clipCurveChoices { "Smooth", "Firm", "Warm" };
inline const juce::StringArray limStyleChoices { "Classic", "Clean", "Punchy", "Loud" };

// Values that sessions and presets saved before a parameter existed must get, so
// they keep sounding the same (a new instance uses the parameter's default).
inline const std::map<juce::String, float>& legacyValues()
{
    static const std::map<juce::String, float> v { { "limStyle", 0.0f } }; // pre-1.7 limiter = Classic
    return v;
}
inline const juce::StringArray glueStyleChoices { "Classic", "Smooth", "Punch" };
inline const juce::StringArray dynDirChoices { "Cut", "Boost" };
inline const juce::StringArray dynShapeChoices { "Bell", "Low shelf", "High shelf" };

inline juce::NormalisableRange<float> freqRange (float lo, float hi)
{
    juce::NormalisableRange<float> r (lo, hi);
    r.setSkewForCentre (std::sqrt (lo * hi));
    return r;
}

inline juce::NormalisableRange<float> skewed (float lo, float hi, float centre, float step = 0.0f)
{
    juce::NormalisableRange<float> r (lo, hi, step);
    r.setSkewForCentre (centre);
    return r;
}

// Display formatting for each unit (what the host and the knob text boxes show).
inline std::function<juce::String (float, int)> formatter (const juce::String& unit)
{
    using juce::String;
    if (unit == "Hz")
        return [] (float x, int) { return x < 1000.0f ? String (x, x < 100.0f ? 1 : 0) + " Hz" : String (x / 1000.0f, 2) + " kHz"; };
    if (unit == "ms")
        return [] (float x, int) { return String (x, x < 10.0f ? 2 : (x < 100.0f ? 1 : 0)) + " ms"; };
    if (unit == "%")
        return [] (float x, int) { return String (juce::roundToInt (x)) + " %"; };
    if (unit == ":1")
        return [] (float x, int) { return String (x, 1) + ":1"; };
    if (unit.isEmpty())
        return [] (float x, int) { return String (x, 2); };
    return [unit] (float x, int) { return String (x, unit == "dB" ? 1 : 1) + " " + unit; };
}

// Text typed into a knob's value box: accepts "3.5k", "3.5 kHz", "-1.5 dB", "40%".
inline float parseValue (const juce::String& text)
{
    const auto t = text.trim().toLowerCase();
    float v = t.getFloatValue();
    if (t.containsChar ('k')) v *= 1000.0f;
    return v;
}

// Parameters shared by the whole chain. Everything else belongs to one effect and
// exists twice: the second copy's id has the suffix "_2" (Match EQ is single-copy).
inline bool isGlobalParam (const juce::String& id)
{
    static const juce::StringArray globals { "inGain", "limOn", "limGain", "limCeiling", "limRelease", "lookahead",
                                             "autoRelease", "truePeak", "dither", "targetLufs", "genre", "liveMode", "dcFilter",
                                             "limStyle", "limLink", "limTransients", "limMb" };
    return globals.contains (id) || id.startsWith ("match");
}
inline juce::String paramIdForCopy (const juce::String& id, int copy)
{
    return (copy == 2 && ! isGlobalParam (id)) ? id + "_2" : id;
}

inline APVTS::ParameterLayout createLayout()
{
    using namespace juce;
    APVTS::ParameterLayout layout;
    const int v = 1; // parameter version hint
    // The effect parameters are declared once below and created twice (copy 1, then copy 2).
    int copy = 1;
    auto skip = [&copy] (const String& id) { return copy == 2 && isGlobalParam (id); };
    auto pid = [&copy] (const String& id) { return paramIdForCopy (id, copy); };
    auto pname = [&copy] (const String& name) { return copy == 2 ? "2: " + name : name; };
    auto fl = [&] (const String& id, const String& name, NormalisableRange<float> range, float def, const String& unit)
    {
        if (skip (id)) return;
        layout.add (std::make_unique<AudioParameterFloat> (ParameterID { pid (id), v }, pname (name), range, def,
                                                             AudioParameterFloatAttributes()
                                                                 .withLabel (unit)
                                                                 .withStringFromValueFunction (formatter (unit))
                                                                 .withValueFromStringFunction ([] (const String& t) { return parseValue (t); })));
    };
    auto bo = [&] (const String& id, const String& name, bool def)
    { if (! skip (id)) layout.add (std::make_unique<AudioParameterBool> (ParameterID { pid (id), v }, pname (name), def)); };
    auto ch = [&] (const String& id, const String& name, const StringArray& c, int def)
    { if (! skip (id)) layout.add (std::make_unique<AudioParameterChoice> (ParameterID { pid (id), v }, pname (name), c, def)); };

    for (copy = 1; copy <= 2; ++copy)
    {

    fl ("inGain", "Input Gain", { -24.0f, 24.0f, 0.01f }, 0.0f, "dB");

    bo ("eqOn", "EQ On", true);
    bo ("lowCutOn", "Low Cut On", true);
    fl ("lowCutHz", "Low Cut Freq", freqRange (10.0f, 120.0f), 25.0f, "Hz");
    ch ("lowCutSlope", "Low Cut Slope", lowCutSlopeChoices, 0);
    fl ("lowShelfHz", "Low Shelf Freq", freqRange (30.0f, 400.0f), 90.0f, "Hz");
    fl ("lowShelfDb", "Low Shelf Gain", { -12.0f, 12.0f, 0.01f }, 0.0f, "dB");
    fl ("lowMidHz", "Low Mid Freq", freqRange (80.0f, 2000.0f), 300.0f, "Hz");
    fl ("lowMidDb", "Low Mid Gain", { -12.0f, 12.0f, 0.01f }, 0.0f, "dB");
    fl ("lowMidQ", "Low Mid Q", skewed (0.2f, 6.0f, 1.0f), 0.7f, "");
    fl ("highMidHz", "High Mid Freq", freqRange (600.0f, 12000.0f), 3000.0f, "Hz");
    fl ("highMidDb", "High Mid Gain", { -12.0f, 12.0f, 0.01f }, 0.0f, "dB");
    fl ("highMidQ", "High Mid Q", skewed (0.2f, 6.0f, 1.0f), 0.7f, "");
    fl ("highShelfHz", "High Shelf Freq", freqRange (2000.0f, 20000.0f), 12000.0f, "Hz");
    fl ("highShelfDb", "High Shelf Gain", { -12.0f, 12.0f, 0.01f }, 0.0f, "dB");
    ch ("eqMode", "EQ Mode", msChoices, 0);

    bo ("matchOn", "Match EQ On", false);
    fl ("matchAmount", "Match Amount", { 0.0f, 100.0f, 0.1f }, 50.0f, "%");
    for (int b = 0; b < mb::MatchEq::kBands; ++b)
    {
        const auto hz = mb::MatchEq::centres[(size_t) b];
        const String label = hz >= 1000.0 ? String (hz / 1000.0, hz >= 10000.0 ? 0 : 0) + "k" : String ((int) hz);
        fl ("match" + String (b), "Match " + label + " Hz", { -6.0f, 6.0f, 0.01f }, 0.0f, "dB");
    }

    bo ("stereoOn", "Stereo On", true);
    fl ("width", "Stereo Width", { 0.0f, 200.0f, 0.1f }, 100.0f, "%");
    bo ("monoBassOn", "Mono Bass On", true);
    fl ("monoBassHz", "Mono Bass Freq", freqRange (20.0f, 300.0f), 120.0f, "Hz");
    fl ("lowWidth", "Low Width", { 0.0f, 200.0f, 0.1f }, 100.0f, "%");
    fl ("midWidth", "Mid Width", { 0.0f, 200.0f, 0.1f }, 100.0f, "%");
    fl ("highWidth", "High Width", { 0.0f, 200.0f, 0.1f }, 100.0f, "%");
    bo ("safeWidth", "Safe Width", false);

    bo ("mbOn", "Multiband On", false);
    fl ("xoverLow", "Crossover Low", freqRange (40.0f, 600.0f), 150.0f, "Hz");
    fl ("xoverHigh", "Crossover High", freqRange (1000.0f, 12000.0f), 3500.0f, "Hz");
    const char* bandNames[] { "Low", "Mid", "High" };
    for (int b = 0; b < 3; ++b)
    {
        const String n (bandNames[b]);
        const auto tId = "band" + String (b) + "Thresh", rId = "band" + String (b) + "Ratio", gId = "band" + String (b) + "Gain";
        fl (tId, n + " Threshold", { -48.0f, 0.0f, 0.01f }, -20.0f, "dB");
        fl (rId, n + " Ratio", skewed (1.0f, 10.0f, 2.5f), 1.5f, ":1");
        fl (gId, n + " Gain", { -12.0f, 12.0f, 0.01f }, 0.0f, "dB");
    }
    fl ("mbAttack", "MB Attack", skewed (0.5f, 200.0f, 20.0f), 20.0f, "ms");
    fl ("mbRelease", "MB Release", skewed (10.0f, 2000.0f, 200.0f), 160.0f, "ms");
    ch ("mbMode", "MB Mode", msChoices, 0);

    bo ("dynOn", "Dynamic EQ On", false);
    const float dynHzDef[] { 250.0f, 3200.0f }, dynQDef[] { 1.5f, 2.0f };
    for (int b = 0; b < 2; ++b)
    {
        const String n ("Dyn " + String (b + 1) + " ");
        fl ("dyn" + String (b) + "Hz", n + "Freq", freqRange (40.0f, 16000.0f), dynHzDef[b], "Hz");
        fl ("dyn" + String (b) + "Q", n + "Q", skewed (0.3f, 8.0f, 1.5f), dynQDef[b], "");
        fl ("dyn" + String (b) + "Thresh", n + "Threshold", { -60.0f, 0.0f, 0.01f }, -24.0f, "dB");
        fl ("dyn" + String (b) + "Range", n + "Range", { -18.0f, 0.0f, 0.01f }, -4.0f, "dB");
        ch ("dyn" + String (b) + "Mode", n + "Mode", msChoices, 0);
        ch ("dyn" + String (b) + "Dir", n + "Direction", dynDirChoices, 0);
        ch ("dyn" + String (b) + "Shape", n + "Shape", dynShapeChoices, 0);
        fl ("dyn" + String (b) + "Detect", n + "Detect", { -3.0f, 3.0f, 0.01f }, 0.0f, "oct");
    }
    fl ("dynAttack", "Dyn Attack", skewed (0.1f, 100.0f, 5.0f), 5.0f, "ms");
    fl ("dynRelease", "Dyn Release", skewed (10.0f, 1000.0f, 120.0f), 120.0f, "ms");

    bo ("compOn", "Glue On", true);
    fl ("compThresh", "Glue Threshold", { -48.0f, 0.0f, 0.01f }, -18.0f, "dB");
    fl ("compRatio", "Glue Ratio", skewed (1.0f, 10.0f, 2.5f), 2.0f, ":1");
    fl ("compAttack", "Glue Attack", skewed (0.1f, 100.0f, 10.0f), 30.0f, "ms");
    fl ("compRelease", "Glue Release", skewed (10.0f, 2000.0f, 250.0f), 250.0f, "ms");
    fl ("compKnee", "Glue Knee", { 0.0f, 18.0f, 0.01f }, 6.0f, "dB");
    fl ("compMakeup", "Glue Makeup", { -12.0f, 12.0f, 0.01f }, 0.0f, "dB");
    fl ("compMix", "Glue Mix", { 0.0f, 100.0f, 0.1f }, 100.0f, "%");
    fl ("compScHpf", "Glue SC HPF", freqRange (10.0f, 400.0f), 90.0f, "Hz");
    bo ("compAutoRel", "Glue Auto Release", false);
    bo ("compAutoMakeup", "Glue Auto Makeup", false);
    ch ("compStyle", "Glue Style", glueStyleChoices, 0);

    bo ("satOn", "Saturate On", false);
    fl ("satDrive", "Saturate Drive", { 0.0f, 18.0f, 0.01f }, 3.0f, "dB");
    fl ("satWarmth", "Saturate Warmth", { 0.0f, 100.0f, 0.1f }, 0.0f, "%");
    fl ("satMix", "Saturate Mix", { 0.0f, 100.0f, 0.1f }, 100.0f, "%");

    bo ("clipOn", "Clipper On", false);
    fl ("clipLevel", "Clip Level", { -6.0f, 3.0f, 0.01f }, 0.0f, "dB");
    fl ("clipSoft", "Clip Softness", { 0.0f, 100.0f, 0.1f }, 50.0f, "%");
    ch ("clipCurve", "Clip Curve", clipCurveChoices, 0);
    fl ("clipAsym", "Clip Asymmetry", { 0.0f, 100.0f, 0.1f }, 0.0f, "%");

    bo ("limOn", "Limiter On", true);
    fl ("limGain", "Limiter Drive", { 0.0f, 24.0f, 0.01f }, 0.0f, "dB");
    fl ("limCeiling", "Ceiling", { -12.0f, 0.0f, 0.01f }, -1.0f, "dBTP");
    fl ("limRelease", "Limiter Release", skewed (1.0f, 1000.0f, 80.0f), 80.0f, "ms");
    ch ("lookahead", "Lookahead", lookaheadChoices, 2);
    bo ("autoRelease", "Auto Release", true);
    bo ("truePeak", "True Peak", true);
    ch ("dither", "Dither", ditherChoices, 0);
    ch ("limStyle", "Limiter Style", limStyleChoices, 1);
    fl ("limLink", "Stereo Link", { 0.0f, 100.0f, 1.0f }, 100.0f, "%");
    fl ("limTransients", "Transients", { 0.0f, 100.0f, 1.0f }, 0.0f, "%");
    ch ("limMb", "Multiband Limiting", limMbChoices, 0);

    fl ("targetLufs", "Target Loudness", { -24.0f, -5.0f, 0.1f }, -14.0f, "LUFS");
    ch ("genre", "Genre", genreChoices(), 0);
    bo ("liveMode", "Live Mode", false);
    bo ("dcFilter", "DC Filter", true);
    }
    return layout;
}

// Copies the current parameter values into the DSP parameter struct once per
// block. Every pointer is looked up once, in the constructor, so the audio thread
// never allocates or does a string lookup.
class ParamReader
{
public:
    // copy 2 reads the second-copy parameters of every effect (shared ones are the same).
    explicit ParamReader (APVTS& s, int copy = 1)
    {
        auto r = [&s, copy] (const juce::String& baseId)
        {
            const auto id = paramIdForCopy (baseId, copy);
            auto* p = s.getRawParameterValue (id);
            jassert (p != nullptr);
            return p;
        };
        inGain = r ("inGain");
        eqOn = r ("eqOn"); lowCutOn = r ("lowCutOn"); lowCutHz = r ("lowCutHz"); lowCutSlope = r ("lowCutSlope");
        lowShelfHz = r ("lowShelfHz"); lowShelfDb = r ("lowShelfDb");
        lowMidHz = r ("lowMidHz"); lowMidDb = r ("lowMidDb"); lowMidQ = r ("lowMidQ");
        highMidHz = r ("highMidHz"); highMidDb = r ("highMidDb"); highMidQ = r ("highMidQ");
        highShelfHz = r ("highShelfHz"); highShelfDb = r ("highShelfDb"); eqMode = r ("eqMode");
        mbMode = r ("mbMode"); dynOn = r ("dynOn"); dynAttack = r ("dynAttack"); dynRelease = r ("dynRelease");
        for (int b = 0; b < 2; ++b)
        {
            dynHz[(size_t) b] = r ("dyn" + juce::String (b) + "Hz");
            dynQ[(size_t) b] = r ("dyn" + juce::String (b) + "Q");
            dynThresh[(size_t) b] = r ("dyn" + juce::String (b) + "Thresh");
            dynRange[(size_t) b] = r ("dyn" + juce::String (b) + "Range");
            dynMode[(size_t) b] = r ("dyn" + juce::String (b) + "Mode");
            dynDir[(size_t) b] = r ("dyn" + juce::String (b) + "Dir");
            dynShape[(size_t) b] = r ("dyn" + juce::String (b) + "Shape");
            dynDetect[(size_t) b] = r ("dyn" + juce::String (b) + "Detect");
        }
        matchOn = r ("matchOn"); matchAmount = r ("matchAmount");
        for (int i = 0; i < mb::MatchEq::kBands; ++i) matchGain[(size_t) i] = r ("match" + juce::String (i));
        compAutoRel = r ("compAutoRel"); compAutoMakeup = r ("compAutoMakeup"); compStyle = r ("compStyle");
        stereoOn = r ("stereoOn"); width = r ("width"); monoBassOn = r ("monoBassOn"); monoBassHz = r ("monoBassHz");
        lowWidth = r ("lowWidth"); midWidth = r ("midWidth"); highWidth = r ("highWidth"); safeWidth = r ("safeWidth");
        mbOn = r ("mbOn"); xoverLow = r ("xoverLow"); xoverHigh = r ("xoverHigh");
        for (int b = 0; b < 3; ++b)
        {
            bandThresh[(size_t) b] = r ("band" + juce::String (b) + "Thresh");
            bandRatio[(size_t) b] = r ("band" + juce::String (b) + "Ratio");
            bandGain[(size_t) b] = r ("band" + juce::String (b) + "Gain");
        }
        mbAttack = r ("mbAttack"); mbRelease = r ("mbRelease");
        compOn = r ("compOn"); compThresh = r ("compThresh"); compRatio = r ("compRatio");
        compAttack = r ("compAttack"); compRelease = r ("compRelease"); compKnee = r ("compKnee");
        compMakeup = r ("compMakeup"); compMix = r ("compMix"); compScHpf = r ("compScHpf");
        satOn = r ("satOn"); satDrive = r ("satDrive"); satWarmth = r ("satWarmth"); satMix = r ("satMix");
        clipOn = r ("clipOn"); clipLevel = r ("clipLevel"); clipSoft = r ("clipSoft"); clipCurve = r ("clipCurve"); clipAsym = r ("clipAsym");
        limOn = r ("limOn"); limGain = r ("limGain"); limCeiling = r ("limCeiling"); limRelease = r ("limRelease");
        lookahead = r ("lookahead"); autoRelease = r ("autoRelease"); truePeak = r ("truePeak"); dither = r ("dither");
        liveMode = r ("liveMode"); dcFilter = r ("dcFilter");
        limStyle = r ("limStyle"); limLink = r ("limLink"); limTransients = r ("limTransients"); limMb = r ("limMb");
    }

    void read (mb::ChainParams& p) const noexcept
    {
        auto g = [] (const std::atomic<float>* a) { return (double) a->load (std::memory_order_relaxed); };
        auto b = [] (const std::atomic<float>* a) { return a->load (std::memory_order_relaxed) > 0.5f; };
        p.inputGainDb = g (inGain);
        p.eqOn = b (eqOn); p.lowCutOn = b (lowCutOn); p.lowCutHz = g (lowCutHz); p.lowCutSlope = (int) std::lround (g (lowCutSlope));
        p.lowShelfHz = g (lowShelfHz); p.lowShelfDb = g (lowShelfDb);
        p.lowMidHz = g (lowMidHz); p.lowMidDb = g (lowMidDb); p.lowMidQ = g (lowMidQ);
        p.highMidHz = g (highMidHz); p.highMidDb = g (highMidDb); p.highMidQ = g (highMidQ);
        p.highShelfHz = g (highShelfHz); p.highShelfDb = g (highShelfDb);
        p.eqMode = juce::jlimit (0, 2, (int) std::lround (g (eqMode)));
        p.mbMode = juce::jlimit (0, 2, (int) std::lround (g (mbMode)));
        p.dynOn = b (dynOn); p.dynAttackMs = g (dynAttack); p.dynReleaseMs = g (dynRelease);
        for (size_t i = 0; i < 2; ++i)
        {
            p.dynHz[i] = g (dynHz[i]); p.dynQ[i] = g (dynQ[i]);
            p.dynThreshDb[i] = g (dynThresh[i]); p.dynRangeDb[i] = g (dynRange[i]);
            p.dynMode[i] = juce::jlimit (0, 2, (int) std::lround (g (dynMode[i])));
            p.dynBelow[i] = std::lround (g (dynDir[i])) == 1;
            p.dynShape[i] = juce::jlimit (0, 2, (int) std::lround (g (dynShape[i])));
            p.dynDetectOct[i] = std::abs (g (dynDetect[i])) < 0.005 ? 0.0 : (double) g (dynDetect[i]); // snap to "the band itself"
        }
        p.matchOn = b (matchOn); p.matchAmount = g (matchAmount) * 0.01;
        for (size_t i = 0; i < (size_t) mb::MatchEq::kBands; ++i) p.matchGainsDb[i] = g (matchGain[i]);
        p.compAutoRelease = b (compAutoRel); p.compAutoMakeup = b (compAutoMakeup);
        p.compStyle = juce::jlimit (0, 2, (int) std::lround (g (compStyle)));
        p.stereoOn = b (stereoOn); p.width = g (width) * 0.01; p.monoBassOn = b (monoBassOn); p.monoBassHz = g (monoBassHz);
        p.bandWidth = { g (lowWidth) * 0.01, g (midWidth) * 0.01, g (highWidth) * 0.01 }; p.safeWidth = b (safeWidth);
        p.mbOn = b (mbOn); p.xoverLowHz = g (xoverLow); p.xoverHighHz = g (xoverHigh);
        for (size_t i = 0; i < 3; ++i)
        {
            p.bandThreshDb[i] = g (bandThresh[i]);
            p.bandRatio[i] = g (bandRatio[i]);
            p.bandGainDb[i] = g (bandGain[i]);
        }
        p.mbAttackMs = g (mbAttack); p.mbReleaseMs = g (mbRelease);
        p.compOn = b (compOn); p.compThreshDb = g (compThresh); p.compRatio = g (compRatio);
        p.compAttackMs = g (compAttack); p.compReleaseMs = g (compRelease); p.compKneeDb = g (compKnee);
        p.compMakeupDb = g (compMakeup); p.compMix = g (compMix) * 0.01; p.compScHpfHz = g (compScHpf);
        p.satOn = b (satOn); p.satDriveDb = g (satDrive); p.satWarmth = g (satWarmth) * 0.01; p.satMix = g (satMix) * 0.01;
        p.clipOn = b (clipOn); p.clipLevelDb = g (clipLevel); p.clipSoftness = g (clipSoft) * 0.01;
        p.clipCurve = juce::jlimit (0, 2, (int) std::lround (g (clipCurve))); p.clipAsym = g (clipAsym) * 0.01;
        p.limOn = b (limOn); p.limGainDb = g (limGain); p.limCeilingDb = g (limCeiling); p.limReleaseMs = g (limRelease);
        p.lookaheadMs = lookaheadMs[juce::jlimit (0, 4, (int) std::lround (g (lookahead)))];
        p.autoRelease = b (autoRelease); p.truePeak = b (truePeak);
        p.dither = juce::jlimit (0, 3, (int) std::lround (g (dither)));
        p.liveMode = b (liveMode);
        p.dcFilter = b (dcFilter);
        p.limStyle = juce::jlimit (0, 3, (int) std::lround (g (limStyle)));
        {
            static constexpr double mbAmount[] { 0.0, 0.4, 0.75, 1.0 };
            const int m = juce::jlimit (0, 3, (int) std::lround (g (limMb)));
            p.limMbOn = m > 0; p.limMbAmount = mbAmount[m];
        }
        p.limLink = g (limLink) * 0.01; p.limTransients = g (limTransients) * 0.01;
    }

private:
    using P = std::atomic<float>*;
    P inGain, eqOn, lowCutOn, lowCutHz, lowCutSlope, lowShelfHz, lowShelfDb, lowMidHz, lowMidDb, lowMidQ, highMidHz, highMidDb, highMidQ,
      highShelfHz, highShelfDb, stereoOn, width, monoBassOn, monoBassHz, mbOn, xoverLow, xoverHigh, mbAttack, mbRelease,
      compOn, compThresh, compRatio, compAttack, compRelease, compKnee, compMakeup, compMix, compScHpf, satOn, satDrive,
      satWarmth, satMix, limOn, limGain, limCeiling, limRelease, lookahead, autoRelease, truePeak, dither;
    std::array<P, 3> bandThresh {}, bandRatio {}, bandGain {};
    P clipOn, clipLevel, clipSoft, clipCurve, clipAsym, matchOn, matchAmount, liveMode, dcFilter, limStyle, limLink, limTransients, limMb;
    P lowWidth, midWidth, highWidth, safeWidth;
    std::array<P, (size_t) mb::MatchEq::kBands> matchGain {};
    P eqMode, mbMode, dynOn, dynAttack, dynRelease, compAutoRel, compAutoMakeup;
    std::array<P, 2> dynHz {}, dynQ {}, dynThresh {}, dynRange {}, dynMode {}, dynDir {}, dynShape {}, dynDetect {};
    P compStyle;
};
// Tooltip text for every control.
inline juce::String tooltipFor (const juce::String& idIn)
{
    const auto id = idIn.endsWith ("_2") ? idIn.dropLastCharacters (2) : idIn; // second copies share the text
    static const std::map<juce::String, juce::String> tips {
        { "inGain", "Input trim before all processing." },
        { "eqOn", "EQ on/off (click-free crossfade)." },
        { "lowCutOn", "24 dB/oct low cut that removes sub-sonic rumble eating limiter headroom." },
        { "lowCutHz", "Low cut corner frequency. 20-30 Hz is typical for music." },
        { "lowCutSlope", "How steeply the Low Cut removes rumble. 24 dB/oct is the most thorough; 12 dB/oct is gentler and shifts the timing of the deep bass less (less phase shift), for a tighter-sounding low end." },
        { "lowShelfHz", "Low shelf corner frequency." }, { "lowShelfDb", "Low shelf gain. Keep moves small (+/-1-2 dB)." },
        { "lowMidHz", "Low-mid bell frequency (mud lives around 200-400 Hz)." }, { "lowMidDb", "Low-mid bell gain." },
        { "lowMidQ", "Low-mid bell width. Lower Q = broader." },
        { "highMidHz", "High-mid bell frequency (presence 2-5 kHz)." }, { "highMidDb", "High-mid bell gain." },
        { "highMidQ", "High-mid bell width." },
        { "highShelfHz", "Air shelf corner frequency." }, { "highShelfDb", "Air shelf gain. Matched-response design: accurate right up to 20 kHz." },
        { "eqMode", "Apply the four EQ bands to both channels (Stereo), the centre only (Mid) or the sides only (Side). The low cut is always stereo." },
        { "matchOn", "Match EQ on/off: ten broad bands that move your tonal balance towards the reference track. Load a reference in the analyzer, play your mix, then press Learn." },
        { "matchAmount", "How much of the learned correction to apply. 30-60 % usually sounds most natural." },
        { "stereoOn", "Stereo section on/off." }, { "width", "Side-channel level. 100 % = unchanged, 0 % = mono." },
        { "monoBassOn", "Make everything below the Mono Below frequency mono (phase-coherent LR4 split)." },
        { "monoBassHz", "Below this frequency the signal is made mono." },
        { "lowWidth", "Stereo width of the lows (below 250 Hz). 100 % = unchanged, 0 % = mono, 200 % = twice as wide. Only the sides change: the mono sound is untouched." },
        { "midWidth", "Stereo width of the mids (250 Hz - 4 kHz). 100 % = unchanged, 0 % = mono, 200 % = twice as wide." },
        { "highWidth", "Stereo width of the highs (above 4 kHz). 100 % = unchanged, 0 % = mono, 200 % = twice as wide. Widening the highs adds air without smearing the bass." },
        { "safeWidth", "Safe Width: automatically holds back the extra width whenever it would make the mix sound hollow or cancel in mono (correlation below 0). Never narrows the original." },
        { "mbOn", "Three-band compressor on/off." }, { "mbMode", "Compress both channels linked (Stereo), only the centre (Mid) or only the sides (Side)." },
        { "xoverLow", "Low/mid crossover frequency." }, { "xoverHigh", "Mid/high crossover frequency." },
        { "mbAttack", "Multiband attack time." }, { "mbRelease", "Multiband release time." },
        { "dynOn", "Dynamic EQ on/off: bells that cut only while their band gets loud." },
        { "dynAttack", "How fast the dynamic bands react." }, { "dynRelease", "How fast the dynamic bands let go." },
        { "compOn", "Glue compressor on/off." }, { "compThresh", "Level where compression starts. Aim for 1-3 dB of gain reduction." },
        { "compRatio", "Compression ratio. 1.5-2:1 is typical glue." }, { "compAttack", "Attack. Slower (30 ms+) lets transients through." },
        { "compRelease", "Release. With Auto Release on this is the base time." }, { "compKnee", "Soft-knee width." },
        { "compMakeup", "Manual makeup gain." }, { "compMix", "Parallel mix of compressed and dry signal." },
        { "compScHpf", "Sidechain high-pass: stops the kick and bass from pumping the whole mix." },
        { "compAutoRel", "Program-dependent release: fast after transients, slow on sustained material." },
        { "compStyle", "Compressor character. Classic: the original clean glue. Smooth: very transparent and program-dependent (RMS detection, wide soft knee, release that slows down on dense passages), for gentle master glue. Punch: peak detection, slower attack and faster release, so drum hits keep their snap." },
        { "compAutoMakeup", "Adds back the average gain reduction so loudness stays the same while you compress." },
        { "satOn", "Saturation on/off." }, { "satDrive", "Saturation drive (output auto-compensated)." },
        { "satWarmth", "Adds even harmonics (asymmetric curve)." }, { "satMix", "Parallel saturation mix." },
        { "clipOn", "Soft clipper before the limiter (4x oversampled). Shaves the sharpest peaks so the limiter works less: louder for the same amount of audible limiting." },
        { "clipLevel", "Clip threshold relative to the limiter ceiling. 0 dB clips right at the ceiling; lower values clip harder." },
        { "clipSoft", "Knee width. 0 % is a hard clip (brightest), 100 % is the gentlest curve." },
        { "clipCurve", "Shape of the knee. Smooth: the classic soft clip. Firm: stays clean longer and reaches the threshold exactly; more transparent, a bit edgier when pushed. Warm: starts rounding off earlier and more gently; richer, more analogue." },
        { "clipAsym", "Clips the negative half earlier than the positive half (up to 6 dB). Adds even harmonics, a warmer tube-like colour. The DC filter removes the offset this creates. 0 % = symmetric." },
        { "limOn", "Limiter on/off." }, { "limGain", "Drives the mix into the limiter. This is your loudness control." },
        { "limCeiling", "Maximum true-peak output level. -1 dBTP for masters around -14 LUFS; -2 dBTP if the master is louder than -14 LUFS, because lossy streaming encoders push loud masters' peaks up by about 1 dB." },
        { "dcFilter", "Removes DC offset (a constant shift of the waveform that wastes limiter headroom) just before the limiter. 3 Hz, leave on." },
        { "limRelease", "Limiter release (base time when Auto Release is on)." },
        { "lookahead", "Limiter lookahead. Longer is smoother on transients but adds latency." },
        { "autoRelease", "Program-dependent limiter release: adapts to the music. Off = the Release knob exactly." },
        { "limStyle", "Limiter character. Clean: the most transparent, with almost no bass distortion. Punchy: faster recovery and sharper drums. Loud: loudest and densest, with more distortion. Classic: the limiter from Master Blaster 1.6 and earlier." },
        { "limLink", "How much the left and right channels are limited together. 100 % keeps the stereo image rock steady; lower values are a little louder and wider but the image can shift on one-sided hits." },
        { "limMb", "Limits low, mid and high separately before the final limiter, so a loud kick or bass turns down mainly the low end instead of ducking the hi-hats and vocal with it. Light / Medium / Strong set how much the bands take over. Adds the lookahead to the latency while on; off in Live mode." },
        { "limTransients", "Keeps more of each drum hit's attack by turning it down later and faster. Punchier, but a little more distortion on bass-heavy material. The ceiling is still guaranteed." },
        { "truePeak", "Detect inter-sample (true) peaks with 16x interpolation." },
        { "dither", "Only when rendering to 16-bit (or 24-bit fixed point) and your DAW doesn't dither. 16-bit psychoacoustic moves the noise away from the frequencies the ear hears best (quietest-sounding; 44.1/48 kHz, other rates use 16-bit shaped)." },
        { "liveMode", "Live mode: lowest latency (about 0.5 ms) for tracking or performing through the master bus. Uses a sample-peak limiter (inter-sample peaks aren't caught) and turns off oversampling. Switch it off before exporting." },
        { "targetLufs", "Integrated loudness target for Auto Match. Streaming: -14, Apple: -16, broadcast: -23." },
        { "genre", "The music's genre. Used to check whether the master's dynamics (PLR and LRA) are in the usual range for that style. Changes no sound." },
    };
    if (auto it = tips.find (id); it != tips.end()) return it->second;
    if (id.startsWith ("band"))
    {
        if (id.endsWith ("Thresh")) return "Band threshold.";
        if (id.endsWith ("Ratio")) return "Band ratio.";
        if (id.endsWith ("Gain")) return "Band output gain (also works as a broad tone control).";
    }
    if (id.startsWith ("match") && id.length() <= 7) return "Learned Match EQ band gain (set by Learn; you can fine-tune it here or in your DAW).";
    if (id.startsWith ("dyn"))
    {
        if (id.endsWith ("Hz")) return "Dynamic band centre frequency.";
        if (id.endsWith ("Q")) return "Dynamic band width.";
        if (id.endsWith ("Thresh")) return "The band starts cutting when its level passes this threshold.";
        if (id.endsWith ("Range")) return "The most this band may cut (or boost, with Boost below).";
        if (id.endsWith ("Mode")) return "Work on both channels (Stereo), only the centre (Mid) or only the sides (Side). Side is handy for harshness or mud that lives only in the stereo edges.";
        if (id.endsWith ("Shape")) return "Bell: works on a band around Freq (width from Q). Low shelf: works on everything below Freq; High shelf: everything above it. The shelves are gentle (6 dB/oct) and ignore Q.";
        if (id.endsWith ("Detect")) return "Where the band listens, in octaves from its Freq. 0 = the band itself (normal). Example: a 200 Hz band with Detect -1.7 oct listens at about 60 Hz, so it thins the low mids only while the kick hits.";
        if (id.endsWith ("Dir")) return "Cut: turn the band down while it is louder than the threshold. Boost: lift the band (by up to the Range amount) while it is quieter than the threshold.";
    }
    return {};
}
} // namespace mbp
