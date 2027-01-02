#include "PluginProcessor.h"
#include "dsp/Variations.h"
#include "PluginEditor.h"

MasterBlasterProcessor::MasterBlasterProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      state (*this, &undoManager, "MasterBlaster", mbp::createLayout()),
      reader (state), reader2 (state, 2)
{
    state.state.addListener (this);
    syncOrderFromState();
    reader.read (params);
    reader2.read (params2);
    unpackOrder (params);
    chain.setParams (params, &params2);
}

bool MasterBlasterProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto in = layouts.getMainInputChannelSet(), out = layouts.getMainOutputChannelSet();
    if (in != out) return false;
    return out == juce::AudioChannelSet::stereo() || out == juce::AudioChannelSet::mono();
}

void MasterBlasterProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate = sampleRate;
    reader.read (params);
    unpackOrder (params);
    reader2.read (params2);
    chain.setParams (params, &params2);
    chain.prepare (sampleRate);
    scratch.setSize (2, juce::jmax (512, samplesPerBlock), false, true, false);
    refPlayer.prepare (sampleRate);
    setLatencySamples (chain.getLatencySamples());
}

template <typename T>
void MasterBlasterProcessor::process (juce::AudioBuffer<T>& buffer)
{
    juce::ScopedNoDenormals noDenormals;
    const int numCh = juce::jmin (2, getTotalNumInputChannels());
    for (int ch = numCh; ch < getTotalNumOutputChannels(); ++ch) buffer.clear (ch, 0, buffer.getNumSamples());
    if (numCh == 0) return;

    if (resetLoudnessFlag.exchange (false)) chain.resetLoudness();

    reader.read (params);
    params.compare = compare.load (std::memory_order_relaxed);
    unpackOrder (params);
    reader2.read (params2);
    params.monitor = monitor.load (std::memory_order_relaxed);
    {
        // Streaming preview gain from the latest measurement of the processed output
        // (the meters sit before the preview, so the preview never feeds back into them).
        const int pf = preview.load (std::memory_order_relaxed);
        if (pf != previewHeldPlatform) { previewHeldPlatform = pf; previewHeldDb = 0.0; }
        const auto& cm = chain.getMeters();
        if (pf != mb::streaming::off && cm.integrated > -69.0)
            previewHeldDb = mb::streaming::normalisationGainDb (pf, cm.integrated, cm.truePeakMaxDb);
        params.previewGainDb = pf != mb::streaming::off ? previewHeldDb : 0.0;
        previewGainDb.store ((float) params.previewGainDb, std::memory_order_relaxed);
    }
    params.listen = listenSlot.load (std::memory_order_relaxed);
    params.auditionHz = auditionHz.load (std::memory_order_relaxed);
    params.auditionQ = auditionQ.load (std::memory_order_relaxed);
    params.auditionKind = auditionKind.load (std::memory_order_relaxed);
    chain.setParams (params, &params2);
    if (chain.applyLookaheadIfChanged()) setLatencySamples (chain.getLatencySamples());

    const int n = buffer.getNumSamples();
    if constexpr (std::is_same_v<T, double>)
    {
        double* L = buffer.getWritePointer (0);
        double* R = numCh > 1 ? buffer.getWritePointer (1) : L;
        chain.process (L, R, n);
    }
    else
    {
        // Single-precision host: convert to double and process in scratch-sized chunks
        // (no allocation, even if the host sends a block bigger than promised).
        const int cap = scratch.getNumSamples();
        for (int start = 0; start < n; start += cap)
        {
            const int len = juce::jmin (cap, n - start);
            double* L = scratch.getWritePointer (0);
            double* R = scratch.getWritePointer (1);
            const float* inL = buffer.getReadPointer (0, start);
            const float* inR = buffer.getReadPointer (numCh > 1 ? 1 : 0, start);
            for (int i = 0; i < len; ++i) { L[i] = inL[i]; R[i] = inR[i]; }
            chain.process (L, numCh > 1 ? R : L, len);
            float* outL = buffer.getWritePointer (0, start);
            for (int i = 0; i < len; ++i) outL[i] = (float) L[i];
            if (numCh > 1)
            {
                float* outR = buffer.getWritePointer (1, start);
                for (int i = 0; i < len; ++i) outR[i] = (float) R[i];
            }
        }
    }

    // Analyzer: mono sum of the output
    {
        uint32_t w = analyzerWrite.load (std::memory_order_relaxed);
        const auto* oL = buffer.getReadPointer (0);
        const auto* oR = buffer.getReadPointer (numCh > 1 ? 1 : 0);
        for (int i = 0; i < n; ++i)
        {
            analyzerRing[(size_t) (w & (analyzerSize - 1))] = (float) (0.5 * ((double) oL[i] + (double) oR[i]));
            ++w;
        }
        analyzerWrite.store (w, std::memory_order_release);
        uint32_t sw = scopeWrite.load (std::memory_order_relaxed);
        for (int i = 0; i < n; ++i, ++sw)
        {
            scopeL[(size_t) (sw & (scopeSize - 1))] = (float) oL[i];
            scopeR[(size_t) (sw & (scopeSize - 1))] = (float) oR[i];
        }
        scopeWrite.store (sw, std::memory_order_release);
    }

    // Reference playback (monitoring only): after the meters, the analyzer and the streaming preview.
    {
        const auto* ref = referenceSlot.acquire();
        refPlayer.setActive (referenceOn.load (std::memory_order_relaxed));
        double gainDb = 0.0;
        if (ref != nullptr && ref->integratedLufs > -69.0)
        {
            const auto& cm = chain.getMeters();
            const double master = cm.integrated > -69.0 ? cm.integrated : cm.shortTerm > -69.0 ? cm.shortTerm : ref->integratedLufs;
            gainDb = master - ref->integratedLufs + params.previewGainDb;
        }
        int64_t hostPos = -1;
        bool playing = false;
        if (auto* ph = getPlayHead())
            if (auto info = ph->getPosition())
            {
                playing = info->getIsPlaying();
                if (auto t = info->getTimeInSamples()) hostPos = *t;
            }
        auto* L = buffer.getWritePointer (0);
        auto* R = numCh > 1 ? buffer.getWritePointer (1) : L;
        refPlayer.process (L, R, n, ref, gainDb, hostPos, playing);
        referenceAudibleFlag.store (refPlayer.isAudible(), std::memory_order_relaxed);
        referenceSlot.blockDone();
    }

    const auto& m = chain.getMeters();
    meters.inPeak.store ((float) m.inPeakDb);
    meters.outPeak.store ((float) m.outPeakDb);
    meters.truePeakMax.store ((float) m.truePeakMaxDb);
    meters.compGr.store ((float) m.compGrDb);
    meters.limGr.store ((float) m.limGrDb);
    for (int b = 0; b < 3; ++b) meters.bandGr[b].store ((float) m.bandGrDb[(size_t) b]);
    for (int b = 0; b < 2; ++b) meters.dynGr[b].store ((float) m.dynGrDb[(size_t) b]);
    meters.autoMakeup.store ((float) m.autoMakeupDb);
    meters.clip.store ((float) m.clipDb);
    meters.loudnessRange.store ((float) m.loudnessRange);
    meters.momentaryMax.store ((float) m.momentaryMax);
    meters.shortTermMax.store ((float) m.shortTermMax);
    meters.psr.store ((float) m.psr); meters.psrMin.store ((float) m.psrMin); meters.crest.store ((float) m.crest);
    meters.psrValid.store (m.psrValid);
    for (int b = 0; b < 3; ++b) meters.limBandGr[(size_t) b].store ((float) m.limBandGrDb[(size_t) b]);
    meters.lowSubDb.store ((float) m.lowSubDb); meters.lowUpperDb.store ((float) m.lowUpperDb); meters.lowValid.store (m.lowValid);
    meters.measuredSeconds.store ((float) m.measuredSeconds);
    // Loudness history: one entry per new 100 ms block
    if (m.loudnessBlocks < lastLoudnessBlock) lastLoudnessBlock = m.loudnessBlocks; // meter was reset
    if (m.loudnessBlocks > lastLoudnessBlock)
    {
        uint32_t w = histWrite.load (std::memory_order_relaxed);
        for (long long i = lastLoudnessBlock; i < m.loudnessBlocks; ++i)
        {
            histShort[(size_t) (w % historySize)] = (float) m.shortTerm;
            histMomentary[(size_t) (w % historySize)] = (float) m.momentary;
            ++w;
        }
        histWrite.store (w, std::memory_order_release);
        lastLoudnessBlock = m.loudnessBlocks;
    }
    meters.matchGain.store ((float) m.matchGainDb);
    meters.momentary.store ((float) m.momentary);
    meters.shortTerm.store ((float) m.shortTerm);
    meters.integrated.store ((float) m.integrated);
    meters.correlation.store ((float) m.correlation);
}

void MasterBlasterProcessor::processBlock (juce::AudioBuffer<float>& b, juce::MidiBuffer&) { process (b); }
void MasterBlasterProcessor::processBlock (juce::AudioBuffer<double>& b, juce::MidiBuffer&) { process (b); }

juce::AudioProcessorEditor* MasterBlasterProcessor::createEditor() { return new MasterBlasterEditor (*this); }

void MasterBlasterProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto tree = state.copyState();
    tree.removeChild (tree.getChildWithName ("Snapshots"), nullptr);
    tree.appendChild (snapshotsToTree(), nullptr);
    tree.setProperty ("presetName", currentPresetName, nullptr);
    if (auto xml = tree.createXml()) copyXmlToBinary (*xml, destData);
}

void MasterBlasterProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
        if (xml->hasTagName (state.state.getType()))
        {
            auto tree = juce::ValueTree::fromXml (*xml);
            snapshotsFromTree (tree.getChildWithName ("Snapshots"));
            currentPresetName = tree.getProperty ("presetName", "Default").toString();
            tree.removeChild (tree.getChildWithName ("Snapshots"), nullptr);
            state.replaceState (tree);
            syncOrderFromState();
            // replaceState only notifies parameters whose stored value changed. A bool or
            // choice parameter set to an in-between normalised value (0.58, say) has the same
            // stored value as the saved one, so it would keep the stray value. Push every
            // saved value explicitly.
            for (auto* p : getParameters())
                if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (p))
                {
                    const auto child = tree.getChildWithProperty ("id", rp->getParameterID());
                    float plain;
                    if (child.isValid() && child.hasProperty ("value")) plain = (float) child.getProperty ("value");
                    else if (auto it = mbp::legacyValues().find (rp->getParameterID()); it != mbp::legacyValues().end()) plain = it->second; // saved before this parameter existed
                    else continue;
                    const float norm = rp->convertTo0to1 (plain);
                    if (std::abs (norm - rp->getValue()) > 1.0e-6f) rp->setValueNotifyingHost (norm);
                }
            undoManager.clearUndoHistory();
        }
}

//==============================================================================
std::vector<int> MasterBlasterProcessor::defaultChainOrder()
{
    std::vector<int> v;
    for (int m = 0; m < mb::kNumModules; ++m) v.push_back (m);
    return v;
}

juce::String MasterBlasterProcessor::orderToString (const std::vector<int>& order)
{
    juce::StringArray parts;
    for (int m : order) parts.add (juce::String (m));
    return parts.joinIntoString (",");
}

void MasterBlasterProcessor::unpackOrder (mb::ChainParams& p) const noexcept
{
    const uint64_t packed = packedOrder.load (std::memory_order_acquire);
    p.orderCount = (int) (packed >> 60);
    for (int i = 0; i < 15; ++i) p.order[(size_t) i] = (int) ((packed >> (4 * i)) & 0xF);
}

std::vector<int> MasterBlasterProcessor::orderFromString (const juce::String& text)
{
    std::vector<int> order;
    bool seen[mb::kMaxSlots] {};
    for (auto& t : juce::StringArray::fromTokens (text, ",", ""))
    {
        const int m = t.trim().getIntValue();
        if (t.trim().containsOnly ("0123456789") && t.trim().isNotEmpty() && mb::slotAllowed (m) && ! seen[m])
        {
            seen[m] = true;
            order.push_back (m);
        }
    }
    return order;
}

std::vector<int> MasterBlasterProcessor::getChainOrder() const
{
    const auto prop = state.state.getProperty ("chainOrder");
    return prop.isVoid() ? defaultChainOrder() : orderFromString (prop.toString());
}

void MasterBlasterProcessor::setChainOrder (const std::vector<int>& order)
{
    std::vector<int> clean;
    for (int m : order)
        if (mb::slotAllowed (m) && std::find (clean.begin(), clean.end(), m) == clean.end()) clean.push_back (m);
    state.state.setProperty ("chainOrder", orderToString (clean), &undoManager); // listener updates the audio thread
    syncOrderFromState();
}

void MasterBlasterProcessor::syncOrderFromState()
{
    const auto order = getChainOrder();
    const size_t n = std::min<size_t> (order.size(), 15);
    uint64_t packed = (uint64_t) n << 60;
    for (size_t i = 0; i < n; ++i) packed |= (uint64_t) order[i] << (4 * i);
    packedOrder.store (packed, std::memory_order_release);
}

void MasterBlasterProcessor::valueTreePropertyChanged (juce::ValueTree& tree, const juce::Identifier& id)
{
    if (tree == state.state && id == juce::Identifier ("chainOrder")) syncOrderFromState();
}

//==============================================================================
std::map<juce::String, float> MasterBlasterProcessor::currentValues() const
{
    std::map<juce::String, float> values;
    for (auto* p : getParameters())
        if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (p))
            values[rp->getParameterID()] = rp->convertFrom0to1 (rp->getValue());
    return values;
}

void MasterBlasterProcessor::applyValues (const std::map<juce::String, float>& values, bool resetOthers, bool keepMatch)
{
    undoManager.beginNewTransaction();
    for (auto* p : getParameters())
        if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (p))
        {
            float norm;
            if (auto it = values.find (rp->getParameterID()); it != values.end()) norm = rp->convertTo0to1 (it->second);
            else if (keepMatch && rp->getParameterID().startsWith ("match")) continue;
            else if (resetOthers) norm = rp->getDefaultValue();
            else continue;
            if (std::abs (norm - rp->getValue()) > 1.0e-7f)
            {
                rp->beginChangeGesture();
                rp->setValueNotifyingHost (norm);
                rp->endChangeGesture();
            }
        }
}

void MasterBlasterProcessor::loadFactoryPreset (int index)
{
    const auto& list = mbp::factoryPresets();
    if (! juce::isPositiveAndBelow (index, (int) list.size())) return;
    std::map<juce::String, float> values;
    for (const auto& [id, v] : list[(size_t) index].values) values[id] = v;
    applyValues (values, true, true);
    setChainOrder (defaultChainOrder());
    currentProgram = index;
    currentPresetName = list[(size_t) index].name;
}

juce::File MasterBlasterProcessor::userPresetFolder()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
        .getChildFile ("Master Blaster").getChildFile ("Presets");
}

juce::File MasterBlasterProcessor::tonalRangeFile (int genre)
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
        .getChildFile ("Master Blaster").getChildFile ("Genre ranges")
        .getChildFile (juce::File::createLegalFileName (mb::targets::profile (genre).name) + ".txt");
}

// First line: the range; the rest: the names of the songs it was measured from.
mb::tonal::Profile MasterBlasterProcessor::loadTonalRange (int genre)
{
    if (genre <= mb::targets::notSet || genre >= mb::targets::numGenres) return {};
    juce::StringArray lines;
    lines.addLines (tonalRangeFile (genre).loadFileAsString());
    return lines.isEmpty() ? mb::tonal::Profile {} : mb::tonal::fromString (lines[0].toStdString());
}

juce::StringArray MasterBlasterProcessor::tonalRangeSongs (int genre)
{
    juce::StringArray lines;
    lines.addLines (tonalRangeFile (genre).loadFileAsString());
    lines.remove (0);
    lines.removeEmptyStrings();
    return lines;
}

bool MasterBlasterProcessor::saveTonalRange (int genre, const mb::tonal::Profile& pr, const juce::StringArray& songNames)
{
    if (genre <= mb::targets::notSet || genre >= mb::targets::numGenres) return false;
    const auto f = tonalRangeFile (genre);
    if (! pr.valid()) return f.deleteFile();
    if (! f.getParentDirectory().createDirectory()) return false;
    return f.replaceWithText (juce::String (mb::tonal::toString (pr)) + "\n" + songNames.joinIntoString ("\n") + "\n");
}

juce::Array<juce::File> MasterBlasterProcessor::getUserPresets() const
{
    auto files = userPresetFolder().findChildFiles (juce::File::findFiles, false, "*.mbpreset");
    files.sort();
    return files;
}

bool MasterBlasterProcessor::saveUserPreset (const juce::String& name)
{
    const auto clean = juce::File::createLegalFileName (name.trim());
    if (clean.isEmpty()) return false;
    auto folder = userPresetFolder();
    if (! folder.createDirectory()) return false;
    juce::XmlElement xml ("MasterBlasterPreset");
    xml.setAttribute ("name", name.trim());
    xml.setAttribute ("chainOrder", orderToString (getChainOrder()));
    for (const auto& [id, v] : currentValues())
    {
        auto* e = xml.createNewChildElement ("Param");
        e->setAttribute ("id", id);
        e->setAttribute ("value", (double) v);
    }
    if (! xml.writeTo (folder.getChildFile (clean + ".mbpreset"))) return false;
    currentPresetName = name.trim();
    return true;
}

bool MasterBlasterProcessor::loadUserPreset (const juce::File& file)
{
    auto xml = juce::XmlDocument::parse (file);
    if (xml == nullptr || ! xml->hasTagName ("MasterBlasterPreset")) return false;
    std::map<juce::String, float> values;
    for (auto* e : xml->getChildWithTagNameIterator ("Param"))
        values[e->getStringAttribute ("id")] = (float) e->getDoubleAttribute ("value");
    for (const auto& [id, v] : mbp::legacyValues()) values.emplace (id, v); // presets saved before a parameter existed
    applyValues (values, true);
    setChainOrder (xml->hasAttribute ("chainOrder") ? orderFromString (xml->getStringAttribute ("chainOrder")) : defaultChainOrder());
    currentPresetName = xml->getStringAttribute ("name", file.getFileNameWithoutExtension());
    return true;
}

//==============================================================================
static juce::ValueTree valuesToTree (const std::map<juce::String, float>& values)
{
    juce::ValueTree t ("Snapshot");
    for (const auto& [id, v] : values) t.setProperty (id, v, nullptr);
    return t;
}

static std::map<juce::String, float> treeToValues (const juce::ValueTree& t)
{
    std::map<juce::String, float> values;
    for (int i = 0; i < t.getNumProperties(); ++i)
    {
        const auto name = t.getPropertyName (i);
        if (name.toString().startsWith ("__")) continue; // non-parameter data (the chain order)
        values[name.toString()] = (float) t.getProperty (name);
    }
    return values;
}

juce::ValueTree MasterBlasterProcessor::currentSnapshot() const
{
    auto t = valuesToTree (currentValues());
    t.setProperty ("__chainOrder", orderToString (getChainOrder()), nullptr);
    return t;
}

void MasterBlasterProcessor::selectSnapshot (int slot)
{
    if (! juce::isPositiveAndBelow (slot, 4) || slot == activeSnapshot) return;
    snapshots[(size_t) activeSnapshot] = currentSnapshot();
    if (snapshots[(size_t) slot].isValid())
    {
        const auto& snap = snapshots[(size_t) slot];
        applyValues (treeToValues (snap), false);
        setChainOrder (snap.hasProperty ("__chainOrder") ? orderFromString (snap.getProperty ("__chainOrder").toString()) : defaultChainOrder());
    }
    else snapshots[(size_t) slot] = currentSnapshot();
    activeSnapshot = slot;
}

void MasterBlasterProcessor::fillStartingPoints()
{
    mb::variations::Values base;
    for (const auto& [id, v] : currentValues()) base[id.toStdString()] = v;
    const auto order = getChainOrder();
    for (int k = 0; k < mb::variations::numKinds; ++k)
    {
        std::map<juce::String, float> values;
        for (const auto& [id, v] : mb::variations::make (base, k)) values[juce::String (id)] = v;
        auto o = order;
        if (k == mb::variations::warm)
        {
            // Warm needs the EQ and Saturate in the chain: put back any that were removed.
            auto has = [&o] (int m) { return std::find (o.begin(), o.end(), m) != o.end(); };
            if (! has (mb::modEq)) o.insert (o.begin(), mb::modEq);
            if (! has (mb::modSat))
            {
                auto clip = std::find (o.begin(), o.end(), (int) mb::modClip);
                o.insert (clip, mb::modSat);
            }
        }
        auto t = valuesToTree (values);
        t.setProperty ("__chainOrder", orderToString (o), nullptr);
        snapshots[(size_t) k] = t;
        snapshotLabels[(size_t) k] = mb::variations::name (k);
    }
    activeSnapshot = 0; // A = Balanced = the live settings
}

juce::ValueTree MasterBlasterProcessor::snapshotsToTree() const
{
    juce::ValueTree t ("Snapshots");
    t.setProperty ("active", activeSnapshot, nullptr);
    for (int i = 0; i < 4; ++i)
        if (snapshotLabels[(size_t) i].isNotEmpty()) t.setProperty ("label" + juce::String (i), snapshotLabels[(size_t) i], nullptr);
    for (int i = 0; i < 4; ++i)
    {
        // The active slot always holds the live settings.
        auto snap = i == activeSnapshot ? currentSnapshot() : snapshots[(size_t) i];
        if (snap.isValid()) t.appendChild (snap.createCopy().setProperty ("slot", i, nullptr), nullptr);
    }
    return t;
}

void MasterBlasterProcessor::snapshotsFromTree (const juce::ValueTree& t)
{
    for (auto& s : snapshots) s = {};
    for (auto& l : snapshotLabels) l = {};
    activeSnapshot = 0;
    if (! t.isValid()) return;
    activeSnapshot = juce::jlimit (0, 3, (int) t.getProperty ("active", 0));
    for (int i = 0; i < 4; ++i) snapshotLabels[(size_t) i] = t.getProperty ("label" + juce::String (i), "").toString();
    for (auto child : t)
    {
        const int slot = child.getProperty ("slot", -1);
        if (juce::isPositiveAndBelow (slot, 4))
        {
            auto copy = child.createCopy();
            copy.removeProperty ("slot", nullptr);
            snapshots[(size_t) slot] = copy;
        }
    }
}

void MasterBlasterProcessor::readHistory (float* shortTerm, float* momentary, int num) const
{
    num = juce::jmin (num, historySize);
    const uint32_t w = histWrite.load (std::memory_order_acquire);
    for (int i = 0; i < num; ++i)
    {
        const uint32_t idx = w + (uint32_t) (historySize - num + i);
        const bool valid = (uint32_t) (num - i) <= w;
        shortTerm[i] = valid ? histShort[(size_t) (idx % historySize)] : -150.0f;
        momentary[i] = valid ? histMomentary[(size_t) (idx % historySize)] : -150.0f;
    }
}

// Estimated playback gain per streaming service, for the loudness report.
static juce::String streamingReport (float integrated, float tp)
{
    juce::String r ("\nStreaming normalisation (estimated playback gain; reference values may change):\n");
    if (integrated <= -69.0f) return r + "  --  (nothing measured yet)\n\n";
    for (int p = mb::streaming::spotify; p < mb::streaming::numPlatforms; ++p)
    {
        const auto& rule = mb::streaming::rule (p);
        const double g = mb::streaming::normalisationGainDb (p, integrated, tp);
        juce::String name = juce::String (rule.name) + ":";
        r << "  " << name.paddedRight (' ', 10) << (g > 0.05 ? "+" : "") << juce::String (std::abs (g) < 0.05 ? 0.0 : g, 1) << " dB"
          << "   (" << juce::String (rule.targetLufs, 0) << " LUFS, "
          << (rule.turnsUp ? "turns up quiet tracks only as far as " + juce::String (rule.upCeilingDbtp, 0) + " dBTP allows" : juce::String ("turns down only"))
          << ")\n";
    }
    return r + "\n";
}

juce::String MasterBlasterProcessor::loudnessReport() const
{
    auto f = [] (float v, int dec, const char* unit) { return v < -69.0f ? juce::String ("--") : juce::String (v, dec) + " " + unit; };
    const float integrated = meters.integrated.load(), tp = meters.truePeakMax.load();
    const auto& st = state;
    auto val = [&st] (const char* id) { return st.getRawParameterValue (id)->load(); };
    juce::StringArray order;
    for (int slot : getChainOrder())
        order.add (juce::String (mb::moduleName (mb::moduleOfSlot (slot))) + (mb::isSecondCopy (slot) ? " 2" : ""));

    juce::String r;
    r << "Master Blaster loudness report\n"
      << "==============================\n"
      << "Date:            " << juce::Time::getCurrentTime().toString (true, true, false, true) << "\n"
      << "Plugin version:  " <<
#ifdef JucePlugin_VersionString
                                JucePlugin_VersionString
#else
                                "dev"
#endif
                             << "\n"
      << "Preset:          " << currentPresetName << "\n"
      << "Sample rate:     " << juce::String (currentSampleRate, 0) << " Hz\n"
      << "Measured:        " << juce::String (meters.measuredSeconds.load(), 1) << " s (since the last Reset)\n\n"
      << "Integrated loudness:   " << f (integrated, 1, "LUFS") << "\n"
      << "Target:                " << juce::String (val ("targetLufs"), 1) << " LUFS"
      << (integrated > -69.0f ? "  (" + juce::String (integrated - val ("targetLufs"), 1) + " LU from target)" : juce::String()) << "\n"
      << "Max short-term (3 s):  " << f (meters.shortTermMax.load(), 1, "LUFS") << "\n"
      << "Max momentary (0.4 s): " << f (meters.momentaryMax.load(), 1, "LUFS") << "\n"
      << "Loudness range (LRA):  " << (integrated > -69.0f ? juce::String (meters.loudnessRange.load(), 1) + " LU" : juce::String ("--")) << "\n"
      << "True peak (max):       " << (tp > -100.0f ? juce::String (tp, 1) + " dBTP" : juce::String ("--")) << "\n"
      << "Peak to loudness (PLR):" << (integrated > -69.0f && tp > -100.0f ? juce::String (tp - integrated, 1) + " dB" : juce::String ("--")) << "\n"
      << "Lowest PSR (3 s):      " << (meters.psrValid.load() ? juce::String (meters.psrMin.load(), 1) + " dB" : juce::String ("--"))
      << (meters.psrValid.load() && meters.psrMin.load() < 6.0f ? "  (very dense: the loudest part is heavily limited)" : "") << "\n"
      << [&]
         {
             const int genre = (int) std::lround (val ("genre"));
             if (genre <= 0) return juce::String();
             const auto z = mb::targets::evaluate (genre, integrated > -69.0f && tp > -100.0f ? tp - integrated : -100.0,
                                                   integrated > -69.0f && meters.measuredSeconds.load() >= 30.0f ? (double) meters.loudnessRange.load() : -100.0);
             return "Genre:                 " + juce::String (mb::targets::profile (genre).name)
                    + (z.text.empty() ? juce::String() : "  (" + juce::String (z.text) + ")") + "\n";
         }()
      << "Crest factor (3 s):    " << (meters.psrValid.load() ? juce::String (meters.crest.load(), 1) + " dB" : juce::String ("--")) << "\n\n"
      << "Ceiling:               " << juce::String (val ("limCeiling"), 1) << " dBTP"
      << (val ("liveMode") > 0.5f ? "  (Live mode was on: sample-peak limiting)" : "") << "\n"
      << (integrated > -14.0f && val ("limCeiling") > -1.95f
              ? juce::String ("Note:                  louder than -14 LUFS with a ceiling above -2 dBTP: lossy streaming\n"
                              "                       encoders can push peaks ~1 dB higher; -2 dBTP is recommended.\n")
              : juce::String())
      << streamingReport (integrated, tp)
      << "Effects chain:         " << (order.isEmpty() ? juce::String ("(none)") : order.joinIntoString (" > ")) << " > Drive > Limiter\n"
      << "\nMeasured to ITU-R BS.1770-4 / EBU R128 (LRA: EBU Tech 3342). Play the whole song from the start after\n"
      << "pressing Reset for a complete integrated / LRA / true-peak reading.\n";
    if (preview.load() != mb::streaming::off)
        r << "\nWARNING: Streaming preview (" << mb::streaming::rule (preview.load()).name << ") was ON: the plugin's output had a\n"
          << "monitoring gain applied. Turn it off before exporting. (The figures above are measured before it.)\n";
    return r;
}

void MasterBlasterProcessor::readScope (float* left, float* right, int num) const
{
    num = juce::jmin (num, scopeSize);
    const uint32_t w = scopeWrite.load (std::memory_order_acquire);
    for (int i = 0; i < num; ++i)
    {
        const auto idx = (size_t) ((w - (uint32_t) num + (uint32_t) i) & (scopeSize - 1));
        left[i] = scopeL[idx];
        right[i] = scopeR[idx];
    }
}

void MasterBlasterProcessor::applyMatchCurve (const std::vector<double>& freqs, const std::vector<double>& diffDb)
{
    const double fs = currentSampleRate > 0.0 ? currentSampleRate : 48000.0;
    // The output spectrum already includes any Match EQ that is applied, so add the
    // applied curve back: the fit then targets the whole correction, not just the rest.
    std::array<double, mb::MatchEq::kBands> applied {};
    const bool on = state.getRawParameterValue ("matchOn")->load() > 0.5f;
    const double amount = state.getRawParameterValue ("matchAmount")->load() * 0.01;
    for (int b = 0; b < mb::MatchEq::kBands; ++b)
        applied[(size_t) b] = on ? state.getRawParameterValue ("match" + juce::String (b))->load() * amount : 0.0;
    std::vector<double> target (diffDb.size());
    for (size_t k = 0; k < freqs.size(); ++k) target[k] = diffDb[k] + mb::MatchEq::responseDb (applied, freqs[k], fs);

    // Fit the full correction, then store it so that gain x amount reproduces it.
    // At low amounts that would need gains above the limit, so store the full
    // correction and let Amount scale it.
    const auto gains = mb::MatchEq::fit (freqs, target, fs);
    std::map<juce::String, float> values;
    for (int b = 0; b < mb::MatchEq::kBands; ++b) values["match" + juce::String (b)] = (float) gains[(size_t) b];
    values["matchOn"] = 1.0f;
    applyValues (values, false);
}

void MasterBlasterProcessor::readAnalyzer (float* dest, int num) const
{
    num = juce::jmin (num, analyzerSize);
    const uint32_t w = analyzerWrite.load (std::memory_order_acquire);
    for (int i = 0; i < num; ++i)
        dest[i] = analyzerRing[(size_t) ((w - (uint32_t) num + (uint32_t) i) & (analyzerSize - 1))];
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new MasterBlasterProcessor(); }

//==============================================================================
void AutoMatchRunner::start()
{
    logic.start();
    running = true;
    verified = false;
    proc.undoManager.beginNewTransaction(); // one Undo restores everything Auto Match changed
    beginListening (true);
    startTimerHz (20);
}

void AutoMatchRunner::cancel()
{
    running = false;
    stopTimer();
    setStatus ("Auto Match cancelled.");
}

void AutoMatchRunner::beginListening (bool allowExisting)
{
    // If you've been playing since the last Reset, use that measurement right away.
    const bool haveMeasurement = proc.meters.measuredSeconds.load() >= (float) listenSeconds && proc.meters.integrated.load() > -69.0f;
    grSum = grMax = 0.0;
    grCount = 0;
    if (allowExisting && haveMeasurement)
    {
        listenStartMs = -1.0e9; // evaluate on the next tick
        grSum = proc.meters.limGr.load(); grCount = 1; grMax = grSum;
        return;
    }
    proc.requestLoudnessReset();
    listenStartMs = juce::Time::getMillisecondCounterHiRes();
    setStatus ("Listening... (pass " + juce::String (logic.passCount() + 1) + ")");
}

mb::AutoMatchSettings AutoMatchRunner::currentSettings (juce::String& clipParamId) const
{
    auto& st = proc.state;
    auto val = [&st] (const juce::String& id) { return (double) st.getRawParameterValue (id)->load(); };
    mb::AutoMatchSettings s;
    s.targetLufs = val ("targetLufs");
    s.genre = (int) std::lround (val ("genre"));
    s.ceilingDb = val ("limCeiling");
    s.drive = val ("limGain");
    const auto range = st.getParameterRange ("limGain");
    s.driveMin = range.start; s.driveMax = range.end;
    // The clipper can share the work if a copy of it is in the chain and switched on.
    const auto order = proc.getChainOrder();
    auto inChain = [&order] (int slot) { return std::find (order.begin(), order.end(), slot) != order.end(); };
    clipParamId.clear();
    if (inChain (mb::modClip) && val ("clipOn") > 0.5) clipParamId = "clipLevel";
    else if (inChain (mb::modClip + mb::kNumModules) && val ("clipOn_2") > 0.5) clipParamId = "clipLevel_2";
    s.clipperActive = clipParamId.isNotEmpty();
    if (s.clipperActive) s.clipLevelDb = val (clipParamId);
    return s;
}

void AutoMatchRunner::setParam (const juce::String& id, float plainValue)
{
    auto* p = proc.state.getParameter (id);
    const auto range = proc.state.getParameterRange (id);
    p->beginChangeGesture();
    p->setValueNotifyingHost (range.convertTo0to1 (juce::jlimit (range.start, range.end, plainValue)));
    p->endChangeGesture();
}

void AutoMatchRunner::timerCallback()
{
    if (! running) { stopTimer(); return; }
    const double now = juce::Time::getMillisecondCounterHiRes();
    const double elapsed = (now - listenStartMs) / 1000.0;
    const float gr = proc.meters.limGr.load();
    grSum += gr; grMax = std::max (grMax, (double) gr); ++grCount;

    const float measured = proc.meters.measuredSeconds.load();
    const float integrated = proc.meters.integrated.load();
    const bool resetSeen = elapsed > 0.5; // the meter reset has reached the audio thread
    if (! (resetSeen && measured >= (float) listenSeconds && integrated > -69.0f))
    {
        if (elapsed > 25.0 && integrated <= -69.0f)
        {
            running = false; stopTimer();
            setStatus ("Auto Match: no audio playing. Start playback (a loud section), then press Auto Match again.");
        }
        else if (listenStartMs > 0.0)
            setStatus ("Listening... " + juce::String (juce::jmax (0.0, listenSeconds - (double) measured), 1)
                       + " s  (pass " + juce::String (logic.passCount() + 1) + ")");
        return;
    }

    mb::AutoMatchMeasurement m;
    m.integratedLufs = integrated;
    m.avgLimiterGrDb = grCount > 0 ? grSum / grCount : 0.0;
    m.maxLimiterGrDb = grMax;
    m.truePeakDb = proc.meters.truePeakMax.load();
    juce::String clipId;
    const auto settings = currentSettings (clipId);
    const auto action = logic.next (m, settings);
    switch (action.kind)
    {
        case mb::AutoMatchAction::setDrive:
            setParam ("limGain", (float) action.value);
            setStatus (action.message);
            beginListening (false);
            break;
        case mb::AutoMatchAction::setClipLevel:
            if (clipId.isNotEmpty()) setParam (clipId, (float) action.value);
            setStatus (action.message);
            beginListening (false);
            break;
        case mb::AutoMatchAction::done:
        case mb::AutoMatchAction::gaveUp:
            if (grCount < 20 && ! verified)
            {
                // Finished on the measurement you'd already made: listen once more so the
                // verdict on the limiter is based on a proper average, not a single reading.
                verified = true;
                beginListening (false);
                setStatus ("On target; checking how hard the limiter is working...");
                break;
            }
            running = false; stopTimer();
            setStatus (action.message);
            break;
    }
}
