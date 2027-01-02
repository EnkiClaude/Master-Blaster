// Renders the plugin editor offscreen to a PNG (used for docs and UI checks).
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <cstdio>

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    MasterBlasterProcessor proc;
    proc.setPlayConfigDetails (2, 2, 48000.0, 512);
    proc.prepareToPlay (48000.0, 512);
    juce::AudioBuffer<float> buf (2, 512);
    juce::MidiBuffer midi;
    juce::Random rnd (1);
    float lp[2] {};
    int sampleIndex = 0;
    auto feed = [&] (int blocks)
    {
        for (int b = 0; b < blocks; ++b)
        {
            for (int i = 0; i < 512; ++i)
            {
                // Pink-ish noise plus a decaying 55 Hz "kick": a rough stand-in for music
                const int n = sampleIndex + i;
                const float kick = 0.5f * std::sin (2.0f * 3.14159265f * 55.0f * (float) n / 48000.0f) * std::exp (-(float) (n % 24000) / 4000.0f);
                for (int ch = 0; ch < 2; ++ch)
                {
                    lp[ch] = 0.96f * lp[ch] + 0.04f * (rnd.nextFloat() * 2.0f - 1.0f);
                    buf.setSample (ch, i, 1.5f * lp[ch] + kick);
                }
            }
            sampleIndex += 512;
            proc.processBlock (buf, midi);
        }
    };
    feed (400); // about 4 s, so the meters show something

    // Processor-level checks of presets, snapshots and undo
    int failures = 0;
    auto check = [&failures] (bool ok, const char* what) { std::printf ("[%s] %s\n", ok ? " OK " : "FAIL", what); if (! ok) ++failures; };
    auto value = [&proc] (const char* id) { return proc.state.getRawParameterValue (id)->load(); };
    auto setValue = [&proc] (const char* id, float v)
    {
        auto* p = proc.state.getParameter (id);
        p->setValueNotifyingHost (proc.state.getParameterRange (id).convertTo0to1 (v));
    };

    proc.setCurrentProgram (3); // Loud EDM / Club
    check (std::abs (value ("targetLufs") + 8.0f) < 0.01f && value ("mbOn") > 0.5f && value ("satOn") > 0.5f, "factory preset applies its values");
    proc.setCurrentProgram (0);
    check (std::abs (value ("targetLufs") + 14.0f) < 0.01f && value ("mbOn") < 0.5f, "Default preset resets everything");

    setValue ("limGain", 6.0f);
    proc.selectSnapshot (1);           // B starts as a copy of A
    setValue ("limGain", 3.0f);
    proc.selectSnapshot (0);           // back to A
    check (std::abs (value ("limGain") - 6.0f) < 0.01f, "snapshot A recalls its drive");
    proc.selectSnapshot (1);
    check (std::abs (value ("limGain") - 3.0f) < 0.01f, "snapshot B recalls its drive");

    // APVTS copies parameter values into its (undoable) state on a timer, so let the message loop run.
    auto pump = [] { juce::MessageManager::getInstance()->runDispatchLoopUntil (100); };
    pump();
    proc.undoManager.beginNewTransaction();
    setValue ("compRatio", 4.0f);
    pump();
    proc.undoManager.beginNewTransaction();
    proc.undoManager.undo();
    pump();
    check (std::abs (value ("compRatio") - 4.0f) > 0.01f, "undo restores the previous value");

    setValue ("highShelfDb", 2.5f);
    check (proc.saveUserPreset ("__mb_test__"), "user preset saved");
    setValue ("highShelfDb", 0.0f);
    const auto file = MasterBlasterProcessor::userPresetFolder().getChildFile ("__mb_test__.mbpreset");
    check (proc.loadUserPreset (file) && std::abs (value ("highShelfDb") - 2.5f) < 0.01f, "user preset loads its values");
    file.deleteFile();

    // Chain order: state save/restore, undo, snapshots, user presets, factory presets
    {
        using V = std::vector<int>;
        const V custom { mb::modSat, mb::modEq, mb::modGlue, mb::modStereo }; // others removed
        proc.undoManager.beginNewTransaction();
        proc.setChainOrder (custom);
        check (proc.getChainOrder() == custom, "chain order set");

        juce::MemoryBlock st;
        proc.getStateInformation (st);
        MasterBlasterProcessor p3;
        p3.setStateInformation (st.getData(), (int) st.getSize());
        check (p3.getChainOrder() == custom, "chain order survives a session save/restore");

        proc.undoManager.beginNewTransaction();
        proc.setChainOrder (MasterBlasterProcessor::defaultChainOrder());
        proc.undoManager.beginNewTransaction();
        proc.undoManager.undo();
        check (proc.getChainOrder() == custom, "undo restores the previous chain order");

        check (proc.saveUserPreset ("__mb_order__"), "user preset with custom order saved");
        proc.setChainOrder (MasterBlasterProcessor::defaultChainOrder());
        const auto f = MasterBlasterProcessor::userPresetFolder().getChildFile ("__mb_order__.mbpreset");
        check (proc.loadUserPreset (f) && proc.getChainOrder() == custom, "user preset restores its chain order");
        f.deleteFile();

        const int other = (proc.getActiveSnapshot() + 1) % 4;
        const int here = proc.getActiveSnapshot();
        proc.selectSnapshot (other);           // copies the custom order into the new slot
        proc.setChainOrder (MasterBlasterProcessor::defaultChainOrder());
        proc.selectSnapshot (here);
        check (proc.getChainOrder() == custom, "snapshot recalls its chain order");
        proc.selectSnapshot (other);
        check (proc.getChainOrder() == MasterBlasterProcessor::defaultChainOrder(), "other snapshot keeps its own order");
        proc.selectSnapshot (here);

        proc.setCurrentProgram (0);
        check (proc.getChainOrder() == MasterBlasterProcessor::defaultChainOrder(), "factory preset restores the standard order");
        feed (50); // let the audio thread pick it up
    }

    // Starting points: A Balanced (live settings), B Gentle, C Loud, D Warm
    {
        proc.setCurrentProgram (0);
        setValue ("limGain", 5.0f);
        std::vector<int> noSat;
        for (int m : MasterBlasterProcessor::defaultChainOrder()) if (m != mb::modSat) noSat.push_back (m);
        proc.setChainOrder (noSat);
        proc.fillStartingPoints();
        check (proc.getActiveSnapshot() == 0 && std::abs (value ("limGain") - 5.0f) < 0.01f, "starting points: A is active and keeps the live settings");
        proc.selectSnapshot (1);
        check (std::abs (value ("limGain") - 3.0f) < 0.01f && proc.snapshotLabel (1) == "Gentle", "starting points: B Gentle has 2 dB less drive");
        proc.selectSnapshot (2);
        check (std::abs (value ("limGain") - 7.0f) < 0.01f && value ("limMb") > 1.5f, "starting points: C Loud has 2 dB more drive and multiband limiting");
        proc.selectSnapshot (3);
        const auto o = proc.getChainOrder();
        check (value ("satOn") > 0.5f && std::find (o.begin(), o.end(), (int) mb::modSat) != o.end(), "starting points: D Warm puts Saturate back in the chain and turns it on");
        proc.selectSnapshot (0);
        check (std::abs (value ("limGain") - 5.0f) < 0.01f && proc.getChainOrder() == noSat, "starting points: back to A restores settings and chain");
        proc.selectSnapshot (1); // the save/restore check below expects B active
        proc.setCurrentProgram (0);
        feed (50);
    }

    // Second copies, Listen, Live mode, loudness report
    {
        setValue ("lowMidDb_2", 4.0f);
        proc.setChainOrder ({ mb::modEq, mb::modGlue, mb::modEq + mb::kNumModules, mb::modSat });
        juce::MemoryBlock st;
        proc.getStateInformation (st);
        MasterBlasterProcessor p4;
        p4.setStateInformation (st.getData(), (int) st.getSize());
        check (p4.getChainOrder() == proc.getChainOrder()
               && std::abs (p4.state.getRawParameterValue ("lowMidDb_2")->load() - 4.0f) < 1e-3f
               && std::abs (p4.state.getRawParameterValue ("lowMidDb")->load()) < 1e-3f,
               "second EQ copy: own settings and place in the chain survive save/restore");

        proc.listenSlot.store (mb::modGlue);
        feed (100);
        bool finite = true;
        for (int ch = 0; ch < 2; ++ch) for (int i = 0; i < buf.getNumSamples(); ++i) finite &= std::isfinite (buf.getSample (ch, i));
        check (finite, "Listen on Glue Comp: output valid");
        proc.listenSlot.store (-1);

        const int normalLatency = proc.getLatencySamples();
        setValue ("liveMode", 1.0f);
        feed (4);
        const int liveLatency = proc.getLatencySamples();
        check (liveLatency <= 24 && normalLatency > 100, ("Live mode lowers latency: " + juce::String (normalLatency) + " -> " + juce::String (liveLatency) + " samples").toRawUTF8());
        setValue ("liveMode", 0.0f);
        feed (4);

        proc.requestLoudnessReset();
        feed (300);
        const auto report = proc.loudnessReport();
        check (report.contains ("Integrated loudness:") && report.contains ("LUFS") && report.contains ("Loudness range (LRA)")
               && report.contains ("EQ > Glue Comp > EQ 2 > Saturate > Drive > Limiter"),
               "loudness report has the figures and the chain");
        std::printf ("%s\n", report.toRawUTF8());
        setValue ("lowMidDb_2", 0.0f);
        proc.setChainOrder (MasterBlasterProcessor::defaultChainOrder());
    }

    // Auto Match end to end: real audio through the plugin, timer-driven passes, target -12 LUFS.
    {
        proc.setCurrentProgram (0);
        setValue ("targetLufs", -12.0f);
        proc.requestLoudnessReset();
        feed (20);
        proc.autoMatch.start();
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        while (proc.autoMatch.isRunning() && juce::Time::getMillisecondCounterHiRes() - t0 < 90000.0)
        {
            feed (8);
            juce::MessageManager::getInstance()->runDispatchLoopUntil (15);
        }
        // Measure the result independently over 8 s of fresh audio.
        proc.requestLoudnessReset();
        feed (4);
        juce::MessageManager::getInstance()->runDispatchLoopUntil (20);
        feed (750);
        const float got = proc.meters.integrated.load();
        std::printf ("       Auto Match status: %s\n", proc.autoMatch.getStatus().toRawUTF8());
        check (! proc.autoMatch.isRunning() && proc.autoMatch.getStatus().contains ("On target") && std::abs (got + 12.0f) < 0.5f,
               ("Auto Match lands on -12 LUFS with real audio (measured " + juce::String (got, 2) + ")").toRawUTF8());
        proc.undoManager.beginNewTransaction();
        juce::MessageManager::getInstance()->runDispatchLoopUntil (100);
        proc.undoManager.undo();
        juce::MessageManager::getInstance()->runDispatchLoopUntil (100);
        check (std::abs (value ("limGain")) < 0.01f, "one Undo reverts Auto Match's drive change");
        proc.setCurrentProgram (0);
    }

    // Reference playback: the output becomes the (loudness-matched) reference; the meters keep reading the master.
    {
        auto t = std::make_unique<mb::ReferenceTrack>();
        t->sampleRate = 44100.0;
        t->l.resize (44100 * 3);
        for (size_t i = 0; i < t->l.size(); ++i) t->l[i] = 0.1f * std::sin (2.0f * 3.14159265f * 1000.0f * (float) i / 44100.0f);
        t->r = t->l;
        t->measureLoudness();
        proc.setReference (std::move (t));
        feed (100);
        const float before = proc.meters.shortTerm.load();
        proc.referenceOn = true;
        feed (100);
        // Goertzel at 1 kHz on the last block: nearly all of the output energy should be the reference tone.
        double s1 = 0, s2 = 0, e = 0;
        const double c = 2.0 * std::cos (2.0 * 3.14159265358979 * 1000.0 / 48000.0);
        for (int i = 0; i < 480; ++i) { const double x = buf.getSample (0, i); const double s0 = x + c * s1 - s2; s2 = s1; s1 = s0; e += x * x; }
        const double tone = (s1 * s1 + s2 * s2 - c * s1 * s2) * 2.0 / 480.0;
        const float during = proc.meters.shortTerm.load();
        check (e > 0.0 && tone / e > 0.95, "reference on: the output is the reference track");
        check (std::abs (during - before) < 2.0f, "reference on: the meters keep measuring the master");
        check (proc.referenceAudible(), "reference on: player reports audible");
        proc.referenceOn = false;
        feed (10);
        check (! proc.referenceAudible(), "reference off: faded back to the master");
        proc.clearReference();
        feed (5);
        proc.collectReferenceGarbage();
        check (! proc.hasReference(), "reference cleared");
    }

    juce::MemoryBlock mb;
    proc.getStateInformation (mb);
    MasterBlasterProcessor proc2;
    proc2.setStateInformation (mb.getData(), (int) mb.getSize());
    check (proc2.getActiveSnapshot() == 1 && proc2.snapshotUsed (0), "snapshots survive a state save/restore");
    check (proc2.snapshotLabel (3) == "Warm", "snapshot labels survive a state save/restore");
    {
        // A new instance uses the Clean limiter; a session saved before v1.7 (no limStyle) keeps Classic.
        MasterBlasterProcessor fresh;
        check (std::lround (fresh.state.getRawParameterValue ("limStyle")->load()) == 1, "new instance: limiter style Clean");
        juce::MemoryBlock st;
        fresh.getStateInformation (st);
        auto xml = juce::AudioProcessor::getXmlFromBinary (st.getData(), (int) st.getSize());
        if (auto* e = xml->getChildByAttribute ("id", "limStyle")) xml->removeChildElement (e, true);
        juce::MemoryBlock old;
        juce::AudioProcessor::copyXmlToBinary (*xml, old);
        MasterBlasterProcessor restored;
        restored.setStateInformation (old.getData(), (int) old.getSize());
        check (std::lround (restored.state.getRawParameterValue ("limStyle")->load()) == 0, "pre-1.7 session restores with the Classic limiter");
    }
    proc.setCurrentProgram (0);
    feed (200);

    // Streaming preview: monitoring state only (never in the saved state), shows up in the report.
    {
        proc.preview.store (mb::streaming::youtube);
        feed (4);
        juce::MemoryBlock pmb;
        proc.getStateInformation (pmb);
        MasterBlasterProcessor proc3;
        proc3.setStateInformation (pmb.getData(), (int) pmb.getSize());
        check (proc3.preview.load() == mb::streaming::off, "streaming preview is not saved in the session state");
        const auto rep = proc.loudnessReport();
        check (rep.contains ("Spotify:") && rep.contains ("Deezer:") && rep.contains ("Streaming preview (YouTube) was ON"),
               "loudness report lists the platforms and warns that the preview is on");
        proc.preview.store (mb::streaming::off);
        check (! proc.loudnessReport().contains ("was ON"), "no preview warning in the report when it is off");
    }

    std::unique_ptr<juce::AudioProcessorEditor> ed (proc.createEditor());
    // Reference track: write 20 s of pink-ish noise to a WAV and analyse it.
    {
        const auto wav = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("mb_ref_test.wav");
        wav.deleteFile();
        {
            juce::WavAudioFormat fmt;
            std::unique_ptr<juce::AudioFormatWriter> w (fmt.createWriterFor (new juce::FileOutputStream (wav), 44100.0, 2, 24, {}, 0));
            juce::AudioBuffer<float> b (2, 44100);
            juce::Random rnd (3);
            float lp = 0.0f;
            for (int sec = 0; sec < 20; ++sec)
            {
                for (int i = 0; i < 44100; ++i)
                {
                    lp = 0.97f * lp + 0.03f * (rnd.nextFloat() * 2.0f - 1.0f);
                    b.setSample (0, i, lp * 2.0f); b.setSample (1, i, lp * 2.0f);
                }
                w->writeFromAudioSampleBuffer (b, 0, 44100);
            }
        }
        if (auto* mbEd = dynamic_cast<MasterBlasterEditor*> (ed.get()))
        {
            mbEd->getAnalyzer().computeReference (wav);
            for (int i = 0; i < 100 && ! mbEd->getAnalyzer().hasReference(); ++i)
                juce::MessageManager::getInstance()->runDispatchLoopUntil (50);
            check (mbEd->getAnalyzer().hasReference(), "reference track analysed");
            {
                // A reopened editor shows the reference that is still loaded in the processor.
                std::remove_reference_t<decltype (mbEd->getAnalyzer())> reopened (proc);
                check (proc.hasReference() && reopened.hasReference(), "reference loaded: playable, and restored in a reopened editor");
            }

            // Learn a Match EQ from the (noise-like) output vs. the reference, then make sure
            // a factory preset keeps it.
            for (int i = 0; i < 80; ++i) { feed (8); juce::MessageManager::getInstance()->runDispatchLoopUntil (40); }
            mbEd->getAnalyzer().learnMatch();
            float maxGain = 0.0f;
            for (int b = 0; b < 10; ++b) maxGain = std::max (maxGain, std::abs (value (("match" + juce::String (b)).toRawUTF8())));
            check (value ("matchOn") > 0.5f && maxGain > 0.1f && maxGain <= 6.0f, "Match EQ learned from the reference");
            const float before = value ("match3");
            proc.setCurrentProgram (1);
            check (value ("matchOn") > 0.5f && std::abs (value ("match3") - before) < 1e-4f, "factory preset keeps the learned Match EQ");
            proc.setCurrentProgram (0);
        }
        wav.deleteFile();
    }
    // Genre tonal range: measure three generated "songs" with the plugin's own code, check the
    // saved file, then remove it (any range the user already had is put back afterwards).
    const bool showTonal = argc > 2 && juce::String (argv[2]) == "tonal";
    const auto popFile = MasterBlasterProcessor::tonalRangeFile (mb::targets::pop);
    const auto userPopRange = popFile.existsAsFile() ? popFile.loadFileAsString() : juce::String();
    if (auto* mbEd = dynamic_cast<MasterBlasterEditor*> (ed.get()))
    {
        popFile.deleteFile();
        juce::Array<juce::File> songs;
        for (int k = 0; k < 3; ++k)
        {
            const auto wav = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("mb_song_" + juce::String (k) + ".wav");
            wav.deleteFile();
            juce::WavAudioFormat fmt;
            std::unique_ptr<juce::AudioFormatWriter> w (fmt.createWriterFor (new juce::FileOutputStream (wav), 44100.0, 2, 24, {}, 0));
            juce::AudioBuffer<float> b (2, 44100);
            juce::Random rnd (10 + k);
            const float a = 0.90f + 0.03f * (float) k; // slightly different tonal balance per song
            float lp = 0.0f;
            for (int sec = 0; sec < 8; ++sec)
            {
                for (int i = 0; i < 44100; ++i)
                {
                    lp = a * lp + (1.0f - a) * (rnd.nextFloat() * 2.0f - 1.0f);
                    b.setSample (0, i, lp * 3.0f); b.setSample (1, i, lp * 3.0f);
                }
                w->writeFromAudioSampleBuffer (b, 0, 44100);
            }
            songs.add (wav);
        }
        auto& an = mbEd->getAnalyzer();
        an.measureGenreRange (mb::targets::pop, juce::Array<juce::File> { songs[0] });
        check (! MasterBlasterProcessor::loadTonalRange (mb::targets::pop).valid(), "genre range: one song is refused");
        an.measureGenreRange (mb::targets::pop, songs);
        for (int i = 0; i < 200 && ! MasterBlasterProcessor::loadTonalRange (mb::targets::pop).valid(); ++i)
            juce::MessageManager::getInstance()->runDispatchLoopUntil (50);
        const auto pr = MasterBlasterProcessor::loadTonalRange (mb::targets::pop);
        check (pr.valid() && pr.songs == 3 && MasterBlasterProcessor::tonalRangeSongs (mb::targets::pop).size() == 3,
               "genre range: measured from 3 songs, saved with their names");
        // Darker songs (a closer to 1) have less top end: the range must show the highs falling away.
        check (pr.valid() && pr.centre[(size_t) mb::tonal::kPoints - 1] < pr.centre[4] - 6.0f, "genre range: the measured shape follows the songs");
        check (! MasterBlasterProcessor::loadTonalRange (mb::targets::rock).valid(), "genre range: other genres are not affected");
        if (showTonal) setValue ("genre", (float) mb::targets::pop);
        else
        {
            MasterBlasterProcessor::saveTonalRange (mb::targets::pop, {}, {});
            check (! popFile.existsAsFile(), "genre range: Remove deletes the file");
        }
        for (auto& f : songs) f.deleteFile();
    }
    // For the screenshot: a rearranged chain with a second EQ, the clipper removed, and Listen on the Glue Comp.
    proc.setChainOrder ({ mb::modEq, mb::modMatch, mb::modDynEq, mb::modMulti, mb::modStereo, mb::modSat, mb::modGlue, mb::modEq + mb::kNumModules });
    proc.listenSlot.store (mb::modGlue);
    if (argc > 2 && juce::String (argv[2]) == "preview") proc.preview.store (mb::streaming::spotify); // renders the PREVIEW ON state
    if (argc > 2 && juce::String (argv[2]) == "mblimit") { setValue ("limMb", 2.0f); setValue ("limGain", 8.0f); } // renders the multiband band meters
    // Keep audio flowing while the editor runs so the analyzer and meters fill in.
    for (int i = 0; i < 60; ++i)
    {
        feed (8);
        juce::MessageManager::getInstance()->runDispatchLoopUntil (40);
    }
    auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 2.0f);
    juce::File out { juce::String (argc > 1 ? argv[1] : "ui.png") };
    out.deleteFile();
    juce::FileOutputStream os (out);
    juce::PNGImageFormat().writeImageToStream (img, os);
    proc.listenSlot.store (-1);
    if (userPopRange.isNotEmpty()) popFile.replaceWithText (userPopRange);
    else popFile.deleteFile();
    std::printf (failures ? "%d FAILURE(S)\n" : "PROCESSOR CHECKS PASSED\n", failures);
    return failures ? 1 : 0;
}
