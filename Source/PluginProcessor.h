#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "Parameters.h"
#include "Presets.h"
#include "dsp/AutoMatch.h"
#include "dsp/ReferencePlayer.h"
#include "dsp/Streaming.h"
#include "dsp/TonalTargets.h"

class MasterBlasterProcessor;

// Runs Auto Match on the message thread (a timer owned by the plugin), so it
// keeps going even when the plugin window is closed. Each pass: reset the
// loudness meter, listen for 6 s of audio while averaging the limiter's gain
// reduction, then ask mb::AutoMatchLogic for the next move.
class AutoMatchRunner : private juce::Timer
{
public:
    explicit AutoMatchRunner (MasterBlasterProcessor& p) : proc (p) {}
    ~AutoMatchRunner() override { stopTimer(); }
    void start();
    void cancel();
    bool isRunning() const { return running; }
    juce::String getStatus() const { return status; }
    int getStatusSerial() const { return statusSerial; } // changes whenever the status text does

private:
    void timerCallback() override;
    void beginListening (bool allowExisting);
    mb::AutoMatchSettings currentSettings (juce::String& clipParamId) const;
    void setParam (const juce::String& id, float plainValue);
    void setStatus (const juce::String& s) { status = s; ++statusSerial; }

    MasterBlasterProcessor& proc;
    mb::AutoMatchLogic logic;
    bool running = false, verified = false;
    double listenStartMs = 0.0, grSum = 0.0, grMax = 0.0;
    int grCount = 0;
    juce::String status;
    int statusSerial = 0;
    static constexpr double listenSeconds = 6.0;
};

class MasterBlasterProcessor : public juce::AudioProcessor, private juce::ValueTree::Listener
{
public:
    MasterBlasterProcessor();
    ~MasterBlasterProcessor() override = default;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;

    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlock (juce::AudioBuffer<double>&, juce::MidiBuffer&) override;
    bool supportsDoublePrecisionProcessing() const override { return true; }

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    // Factory presets are exposed to the host as programs.
    int getNumPrograms() override { return (int) mbp::factoryPresets().size(); }
    int getCurrentProgram() override { return currentProgram; }
    void setCurrentProgram (int index) override { loadFactoryPreset (index); }
    const juce::String getProgramName (int index) override
    {
        return juce::isPositiveAndBelow (index, getNumPrograms()) ? juce::String (mbp::factoryPresets()[(size_t) index].name) : juce::String();
    }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    juce::UndoManager undoManager { 30000, 30 };
    mbp::APVTS state;

    // ---- Chain order ------------------------------------------------------
    // Module ids are mb::ChainModule. The order lives in the plugin state (so it is
    // saved with the session and is undoable) and is mirrored lock-free to the audio thread.
    std::vector<int> getChainOrder() const;
    void setChainOrder (const std::vector<int>& order);   // message thread; undoable
    static std::vector<int> defaultChainOrder();

    // ---- Presets ---------------------------------------------------------
    void loadFactoryPreset (int index);
    static juce::File userPresetFolder();
    juce::Array<juce::File> getUserPresets() const;
    bool saveUserPreset (const juce::String& name);
    bool loadUserPreset (const juce::File& file);
    juce::String currentPresetName { "Default" };

    // ---- Genre tonal ranges (measured by the user from their own songs) ----
    // One small text file per genre in the user data folder, shared by every session.
    static juce::File tonalRangeFile (int genre);
    static mb::tonal::Profile loadTonalRange (int genre);
    static bool saveTonalRange (int genre, const mb::tonal::Profile&, const juce::StringArray& songNames);
    static juce::StringArray tonalRangeSongs (int genre);

    // ---- A/B/C/D snapshots ---------------------------------------------
    // Selecting a slot stores the current settings in the active slot and
    // recalls the selected one. An empty slot starts as a copy of the current settings.
    void selectSnapshot (int slot);
    int getActiveSnapshot() const { return activeSnapshot; }
    bool snapshotUsed (int slot) const { return snapshots[(size_t) slot].isValid(); }
    // Fills A/B/C/D with Balanced (the current settings) / Gentle / Loud / Warm and makes A active.
    // The live settings don't change; B, C and D are overwritten (the editor asks first if they're in use).
    void fillStartingPoints();
    juce::String snapshotLabel (int slot) const { return snapshotLabels[(size_t) slot]; }

    // ---- Listen: hear only what one effect (chain slot) changes; -1 = off ----
    std::atomic<int> listenSlot { -1 };
    // Band audition while Alt-dragging an EQ frequency knob (monitoring only; 0 Hz = off).
    std::atomic<float> auditionHz { 0.0f }, auditionQ { 0.7071f };
    std::atomic<int> auditionKind { 0 };

    // ---- Loudness report ----------------------------------------------------
    juce::String loudnessReport() const;

    // ---- Compare (monitoring only; not saved, not automatable) ----------
    enum Compare { compareOff = 0, compareBypass, compareDelta };
    std::atomic<int> compare { compareOff };
    enum Monitor { monitorStereo = 0, monitorMono, monitorSide };
    std::atomic<int> monitor { monitorStereo };
    // Streaming preview: mb::streaming::Platform (0 = off). Applies that service's playback
    // gain to the output so you hear the master as its listeners will. Monitoring only,
    // like the buttons above: never saved in the session or presets, not automatable.
    std::atomic<int> preview { mb::streaming::off };
    std::atomic<float> previewGainDb { 0.0f }; // the gain currently aimed at (for the display)

    // Reference playback: hear the loaded reference track at the master's loudness (monitoring
    // only, after the meters and the analyzer; never saved). Message thread: setReference /
    // clearReference, and collectReferenceGarbage() from a timer.
    std::atomic<bool> referenceOn { false };
    void setReference (std::unique_ptr<mb::ReferenceTrack> t) { referenceSlot.publish (std::move (t)); referenceSlot.collectGarbage(); }
    void clearReference() { referenceOn = false; referenceSlot.clear(); referenceSlot.collectGarbage(); referenceCurve.clear(); referenceName.clear(); }
    // The Analyzer's curve for the loaded reference, kept here (message thread only) so a reopened editor shows it again.
    std::vector<float> referenceCurve;
    juce::String referenceName;
    bool hasReference() const noexcept { return referenceSlot.hasTrack(); }
    void collectReferenceGarbage() { referenceSlot.collectGarbage(); }
    bool referenceAudible() const noexcept { return referenceAudibleFlag.load (std::memory_order_relaxed); }

    // Loudness history for the graph: one short-term and one momentary value per 100 ms, last 60 s.
    static constexpr int historySize = 600;
    void readHistory (float* shortTerm, float* momentary, int num) const; // oldest first

    // Stereo output feed for the vectorscope (most recent `num` frames).
    static constexpr int scopeSize = 1 << 13;
    void readScope (float* left, float* right, int num) const;

    // Match EQ: fit the ten bands to a target difference curve (dB, on any frequency grid) and switch Match EQ on.
    void applyMatchCurve (const std::vector<double>& freqs, const std::vector<double>& diffDb);

    // ---- Analyzer feed: mono output samples, lock-free single producer ---
    static constexpr int analyzerSize = 1 << 15;
    void readAnalyzer (float* dest, int num) const; // the most recent `num` samples
    double getCurrentSampleRate() const { return currentSampleRate; }

    // Meter values for the editor (written on the audio thread, read on the message thread).
    struct Meters
    {
        std::atomic<float> inPeak { -150.0f }, outPeak { -150.0f }, truePeakMax { -150.0f };
        std::atomic<float> compGr { 0.0f }, limGr { 0.0f }, bandGr[3] { { 0.0f }, { 0.0f }, { 0.0f } };
        std::atomic<float> dynGr[2] { { 0.0f }, { 0.0f } }, autoMakeup { 0.0f }, matchGain { 0.0f };
        std::atomic<float> clip { 0.0f }, loudnessRange { 0.0f }, momentaryMax { -150.0f }, shortTermMax { -150.0f }, measuredSeconds { 0.0f },
                          psr { 0.0f }, psrMin { 0.0f }, crest { 0.0f };
        std::atomic<bool> psrValid { false };
        std::atomic<float> lowSubDb { 0.0f }, lowUpperDb { 0.0f };
        std::atomic<bool> lowValid { false };
        std::array<std::atomic<float>, 3> limBandGr {};
        std::atomic<float> momentary { -150.0f }, shortTerm { -150.0f }, integrated { -150.0f }, correlation { 1.0f };
    } meters;

    void requestLoudnessReset() { resetLoudnessFlag.store (true); }
    AutoMatchRunner autoMatch { *this };
    double getLatencyMs() const { return currentSampleRate > 0 ? 1000.0 * getLatencySamples() / currentSampleRate : 0.0; }

private:
    template <typename T> void process (juce::AudioBuffer<T>& buffer);
    // resetOthers: parameters missing from `values` go to their defaults, except the learned
    // Match EQ (a factory preset shouldn't throw away a match you just learned).
    void applyValues (const std::map<juce::String, float>& values, bool resetOthers, bool keepMatch = false);
    std::map<juce::String, float> currentValues() const;
    juce::ValueTree snapshotsToTree() const;
    juce::ValueTree currentSnapshot() const;
    void snapshotsFromTree (const juce::ValueTree&);

    void valueTreePropertyChanged (juce::ValueTree&, const juce::Identifier&) override;
    void valueTreeRedirected (juce::ValueTree&) override { syncOrderFromState(); }
    void syncOrderFromState();
    static juce::String orderToString (const std::vector<int>&);
    static std::vector<int> orderFromString (const juce::String&);
    std::atomic<uint64_t> packedOrder { 0 }; // 4 bits per slot (up to 15 slots) + count in the top 4 bits
    void unpackOrder (mb::ChainParams&) const noexcept;

    int currentProgram = 0;
    std::array<juce::ValueTree, 4> snapshots;
    std::array<juce::String, 4> snapshotLabels;
    int activeSnapshot = 0;
    std::vector<float> analyzerRing = std::vector<float> ((size_t) analyzerSize, 0.0f);
    std::atomic<uint32_t> analyzerWrite { 0 };
    std::array<float, historySize> histShort {}, histMomentary {};
    std::atomic<uint32_t> histWrite { 0 };
    std::vector<float> scopeL = std::vector<float> ((size_t) scopeSize, 0.0f), scopeR = std::vector<float> ((size_t) scopeSize, 0.0f);
    std::atomic<uint32_t> scopeWrite { 0 };
    long long lastLoudnessBlock = 0;
    mb::ReferenceSlot referenceSlot;
    mb::ReferencePlayer refPlayer;
    std::atomic<bool> referenceAudibleFlag { false };
    double previewHeldDb = 0.0; // last preview gain from a valid measurement (kept across a meter Reset)
    int previewHeldPlatform = 0;

    mbp::ParamReader reader, reader2;
    mb::ChainParams params2;
    mb::MasterChain chain;
    mb::ChainParams params;
    juce::AudioBuffer<double> scratch;
    std::atomic<bool> resetLoudnessFlag { false };
    double currentSampleRate = 0.0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MasterBlasterProcessor)
};
