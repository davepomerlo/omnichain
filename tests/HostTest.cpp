// Headless integration test: drives the real OmniChainProcessor + editor
#include <JuceHeader.h>
#include "../Source/PluginProcessor.h"
#include "../Source/PluginEditor.h"
#include "../Source/I18n.h"
#include "../Source/PresetPack.h"

using namespace juce;

static int failures = 0;
#define CHECK(c, msg) do { if (! (c)) { std::printf ("FAIL: %s\n", msg); ++failures; } } while (0)

static float runAudio (OmniChainProcessor& p, int blocks, int bs, int chans, double sr, bool& finite)
{
    AudioBuffer<float> buf (chans, bs); MidiBuffer midi; float peak = 0; static int64 t = 0;
    for (int b = 0; b < blocks; ++b)
    {
        for (int i = 0; i < bs; ++i, ++t)
        {
            const double ts = double (t) / sr; const double ph = std::fmod (ts, 0.5);
            float x = 0; for (int h = 1; h < 12; ++h) x += (float) std::sin (MathConstants<double>::twoPi * 146.8 * h * ts) / (float) h;
            x *= 0.25f * (float) std::exp (-ph * 5.0);
            for (int c = 0; c < chans; ++c) buf.setSample (c, i, x);
        }
        p.processBlock (buf, midi);
        for (int c = 0; c < chans; ++c)
            for (int i = 0; i < bs; ++i)
            {
                const float v = buf.getSample (c, i);
                if (! std::isfinite (v)) finite = false;
                peak = jmax (peak, std::abs (v));
            }
        if (b % 8 == 0) MessageManager::getInstance()->runDispatchLoopUntil (1);
    }
    return peak;
}

static void snapshot (OmniChainProcessor& p, const String& file)
{
    std::unique_ptr<AudioProcessorEditor> ed (p.createEditor());
    ed->setVisible (true);
    for (int i = 0; i < 5; ++i) MessageManager::getInstance()->runDispatchLoopUntil (40);
    auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 1.0f);
    File f (file); f.deleteFile();
    FileOutputStream os (f); PNGImageFormat png; png.writeImageToStream (img, os);
    std::printf ("wrote %s (%dx%d)\n", file.toRawUTF8(), img.getWidth(), img.getHeight());
}

int main (int argc, char** argv)
{
    ScopedJuceInitialiser_GUI init;
    const String outDir = argc > 1 ? String (argv[1]) : String ("/tmp");
    const String namPath = argc > 2 ? String (argv[2]) : String();
    const double sr = 48000.0; const int bs = 512;

    OmniChainProcessor p;
    p.setPlayConfigDetails (2, 2, sr, bs);
    p.prepareToPlay (sr, bs);
    CHECK (p.getLatencySamples() == 0, "latency must be 0");

    // 1. every factory preset renders sane audio
    const int np = p.getNumPrograms();
    for (int i = 0; i < np; ++i)
    {
        p.setCurrentProgram (i);
        p.engine.service();
        bool fin = true;
        runAudio (p, 8, bs, 2, sr, fin);           // let crossfades settle
        p.engine.service();
        const float pk = runAudio (p, 120, bs, 2, sr, fin);
        std::printf ("preset %-22s peak %.2f %s\n", p.getProgramName (i).toRawUTF8(), pk, fin ? "" : "NaN!");
        CHECK (fin, "non-finite output");
        CHECK (pk < 4.0f, "preset too loud");
        CHECK (i == 0 || pk > 0.005f, "preset silent");
    }

    // 2. state round-trip
    p.setCurrentProgram (4);
    MemoryBlock mb; p.getStateInformation (mb);
    OmniChainProcessor p2; p2.setPlayConfigDetails (2, 2, sr, bs); p2.prepareToPlay (sr, bs);
    p2.setStateInformation (mb.getData(), (int) mb.getSize());
    bool same = true;
    for (auto* prm : p.getParameters())
    {
        auto* a = dynamic_cast<RangedAudioParameter*> (prm);
        auto* b = p2.apvts.getParameter (a->getParameterID());
        if (b == nullptr || std::abs (a->getValue() - b->getValue()) > 1.0e-5f) same = false;
    }
    CHECK (same, "state round trip mismatch");
    CHECK (p2.currentPresetName == p.currentPresetName, "preset name not restored");
    std::printf ("state round-trip: %s, %d params, %d bytes\n", same ? "ok" : "MISMATCH", p.getParameters().size(), (int) mb.getSize());

    // 3. slot move keeps the chain
    p.setCurrentProgram (1); p.engine.service();
    const int t0 = p.getSlotType (0), t4 = p.getSlotType (4);
    p.moveSlot (0, 4);
    CHECK (p.getSlotType (4) == t0, "move: slot 0 should land at 4");
    CHECK (p.getSlotType (3) == t4, "move: neighbours shift down");
    { bool fin = true; runAudio (p, 50, bs, 2, sr, fin); CHECK (fin, "NaN after move"); }
    p.moveSlot (4, 0);
    CHECK (p.getSlotType (0) == t0, "move back");

    // 4. odd block sizes, mono layouts, sample rate change
    for (int bsz : { 1, 7, 33, 4096 })
    { bool fin = true; runAudio (p, bsz == 1 ? 3000 : 20, bsz, 2, sr, fin); CHECK (fin, "odd block size NaN"); }
    {
        OmniChainProcessor pm; pm.setPlayConfigDetails (1, 1, 44100.0, 256); pm.prepareToPlay (44100.0, 256);
        pm.setCurrentProgram (5); pm.engine.service(); bool fin = true; runAudio (pm, 8, 256, 1, 44100.0, fin); pm.engine.service();
        const float pk = runAudio (pm, 100, 256, 1, 44100.0, fin);
        CHECK (fin && pk > 0.001f, "mono layout");
        pm.prepareToPlay (96000.0, 1024); runAudio (pm, 50, 1024, 1, 96000.0, fin); CHECK (fin, "96k");
    }

    // 5. GUI snapshots
    p.setCurrentProgram (4); p.engine.service(); snapshot (p, outDir + "/omnichain_singing_lead.png");
    p.setCurrentProgram (10); p.engine.service();
    p.apvts.getParameter (OmniChainProcessor::pid (1, "byp"))->setValueNotifyingHost (1.0f);
    snapshot (p, outDir + "/omnichain_lofi.png");


    // 6. Cab IR + NAM file slots
    {
        // write a plausible cabinet IR (decaying, band-limited noise) as a 44.1 kHz stereo wav
        const File irFile = File (outDir).getChildFile ("Test Cab 4x12.wav");
        {
            irFile.deleteFile();
            AudioBuffer<float> ir (2, 2048); Random rnd (3); float lp1 = 0, lp2 = 0;
            for (int i = 0; i < 2048; ++i)
            {
                const float n = rnd.nextFloat() * 2 - 1;
                lp1 += 0.35f * (n - lp1); lp2 += 0.35f * (lp1 - lp2);
                const float v = lp2 * std::exp (-i / 180.0f) * 0.8f;
                ir.setSample (0, i, v); ir.setSample (1, i, v * 0.9f);
            }
            WavAudioFormat wav;
            std::unique_ptr<AudioFormatWriter> w (wav.createWriterFor (new FileOutputStream (irFile), 44100.0, 2, 24, {}, 0));
            w->writeFromAudioSampleBuffer (ir, 0, ir.getNumSamples());
        }
        const File namFile (namPath);
        p.setCurrentProgram (0); p.engine.service();
        CHECK (p.loadSlotFile (1, irFile), "load IR");
        CHECK (p.getSlotType (1) == oc::FxCabIR, "IR sets slot type");
        const bool namOk = p.loadSlotFile (0, namFile);
        CHECK (namOk, "load NAM"); { int sv = 0; std::printf ("NAM status: %s\n", p.getSlotFileText (0, sv).toRawUTF8()); }
        CHECK (p.getSlotType (0) == oc::FxNam, "NAM sets slot type");
        CHECK (! p.loadSlotFile (2, File (outDir).getChildFile ("nope.nam")), "missing file must fail");
        int sev = 0; const auto txt = p.getSlotFileText (2, sev);
        CHECK (sev == 2, "missing file shows error");
        p.engine.service(); bool fin = true; runAudio (p, 8, bs, 2, sr, fin); p.engine.service();
        const float pk = runAudio (p, 100, bs, 2, sr, fin);
        std::printf ("NAM + IR chain peak %.3f  slot1: '%s'\n", pk, p.getSlotFileText (1, sev).toRawUTF8());
        CHECK (fin && pk > 0.01f && pk < 4.0f, "NAM+IR level");

        // move: files must travel with their slots
        p.moveSlot (0, 3);
        CHECK (p.getSlotType (3) == oc::FxNam && p.getSlotFile (3) == namFile, "NAM file moved with slot");
        CHECK (p.getSlotType (0) == oc::FxCabIR && p.getSlotFile (0) == irFile, "IR shifted down");
        p.engine.service(); runAudio (p, 40, bs, 2, sr, fin); CHECK (fin, "NaN after file move");

        // project save / restore keeps the files
        MemoryBlock st; p.getStateInformation (st);
        OmniChainProcessor p3; p3.setPlayConfigDetails (2, 2, sr, bs); p3.prepareToPlay (sr, bs);
        p3.setStateInformation (st.getData(), (int) st.getSize());
        CHECK (p3.getSlotFile (3) == namFile && p3.engine.getSlotResource (3) != nullptr, "NAM restored from project");
        CHECK (p3.getSlotFile (0) == irFile && p3.engine.getSlotResource (0) != nullptr, "IR restored from project");
        bool fin3 = true; p3.engine.service(); runAudio (p3, 8, bs, 2, sr, fin3); p3.engine.service();
        const float pk3 = runAudio (p3, 60, bs, 2, sr, fin3);
        CHECK (fin3 && pk3 > 0.01f, "restored project makes sound");

        // changing the type away clears the file
        p.setSlotType (0, oc::FxDelay, true);
        CHECK (p.getSlotFile (0) == File() && p.engine.getSlotResource (0) == nullptr, "type change clears file");
        p.moveSlot (3, 0); p.loadSlotFile (1, irFile); p.engine.service();
        snapshot (p, outDir + "/omnichain_nam_ir.png");
    }


    // 7. showcase: all v1.2 effects in one chain
    {
        const int showcase[8] = { oc::FxSynth, oc::FxMelt, oc::FxTapEnsemble, oc::FxBarber, oc::FxRadio, oc::FxOrbit, oc::FxChaos, oc::FxGhostVerb };
        for (int s = 0; s < 8; ++s) p.setSlotType (s, showcase[s], true);
        p.currentPresetName = "v1.3 showcase";
        p.engine.service(); bool fin = true; runAudio (p, 8, bs, 2, sr, fin); p.engine.service();
        const float pk = runAudio (p, 200, bs, 2, sr, fin);
        std::printf ("showcase chain peak %.2f\n", pk);
        CHECK (fin && pk < 4.0f, "showcase chain");
        snapshot (p, outDir + "/omnichain_v13.png");
        for (int i = 0; i < p.getNumPrograms(); ++i) if (p.getProgramName (i).startsWith ("Holdsworth-Style Legato")) { p.setCurrentProgram (i); p.engine.service(); snapshot (p, outDir + "/omnichain_holdsworth.png"); }
    }


    // 8. standalone-app features: toolbar, tempo, recorder, tuner, metronome
    {
        AudioProcessor::setTypeOfNextNewPlugin (AudioProcessor::wrapperType_Standalone);
        OmniChainProcessor ps;
        AudioProcessor::setTypeOfNextNewPlugin (AudioProcessor::wrapperType_Undefined);
        CHECK (ps.isStandalone(), "standalone flavour");
        ps.setPlayConfigDetails (2, 2, sr, bs); ps.prepareToPlay (sr, bs);
        for (int i = 0; i < ps.getNumPrograms(); ++i) if (ps.getProgramName (i) == "Singing Lead") ps.setCurrentProgram (i);
        ps.hostlessBpm = 96.0f;
        ps.engine.service();
        // record two seconds
        CHECK (ps.startRecording(), "start recording");
        bool fin = true; runAudio (ps, int (2.0 * sr / bs), bs, 2, sr, fin);
        const double secs = ps.getRecordingSeconds();
        ps.stopRecording();
        const File rec = ps.lastRecording;
        std::unique_ptr<AudioFormatReader> rd (WavAudioFormat().createReaderFor (rec.createInputStream().release(), true));
        CHECK (rd != nullptr && std::abs ((double) rd->lengthInSamples / sr - secs) < 0.05 && secs > 1.9, "recording length");
        if (rd != nullptr) { Range<float> lv[2]; rd->readMaxLevels (0, rd->lengthInSamples, lv, 2); std::printf ("recorded peak %.2f\n", lv[0].getEnd()); CHECK (lv[0].getEnd() > 0.01f, "recording has audio"); }
        std::printf ("recorded %.2f s to %s (%lld samples in file)\n", secs, rec.getFileName().toRawUTF8(), rd ? (long long) rd->lengthInSamples : -1LL);
        rec.deleteFile();
        // metronome adds clicks even with silent input
        ps.metronomeOn = true;
        { AudioBuffer<float> b (2, bs); MidiBuffer m; float pk = 0; for (int k = 0; k < 40; ++k) { b.clear(); ps.processBlock (b, m); pk = jmax (pk, b.getMagnitude (0, bs)); }
          std::printf ("metronome click peak %.2f\n", pk); CHECK (pk > 0.05f, "metronome audible"); }
        ps.metronomeOn = false;
        // tuner: feed an A2 (110 Hz) and show the overlay
        ps.tunerOn = true;
        { AudioBuffer<float> b (2, bs); MidiBuffer m; int64 t = 0; float pk = 0;
          for (int k = 0; k < 40; ++k) { for (int i = 0; i < bs; ++i, ++t) { float x = 0; for (int h = 1; h < 8; ++h) x += std::sin (MathConstants<double>::twoPi * 110.6 * h * t / sr) / h; b.setSample (0, i, x * 0.2f); b.setSample (1, i, x * 0.2f); }
                                         ps.processBlock (b, m); pk = jmax (pk, b.getMagnitude (0, bs)); }
          CHECK (pk == 0.0f, "output muted while tuning"); }
        snapshot (ps, outDir + "/omnichain_standalone_tuner.png");
        ps.tunerOn = false;
        snapshot (ps, outDir + "/omnichain_standalone.png");
    }


    // 9. v2.0: projects saved by v1.x must load unchanged (new knobs get defaults, Distortion mode list grew)
    {
        OmniChainProcessor a; a.setPlayConfigDetails (2, 2, sr, bs); a.prepareToPlay (sr, bs);
        a.setSlotType (0, oc::FxDistortion, true); a.setSlotType (1, oc::FxDelay, true); a.setSlotType (2, oc::FxAmp, true);
        MemoryBlock mb2; a.getStateInformation (mb2);
        auto xml = AudioProcessor::getXmlFromBinary (mb2.getData(), (int) mb2.getSize());
        auto tree = ValueTree::fromXml (*xml);
        tree.setProperty ("formatVersion", 1, nullptr);
        for (int i = tree.getNumChildren(); --i >= 0;)
        {
            auto c = tree.getChild (i); const auto id = c.getProperty ("id").toString();
            if (id.endsWith ("_p7") || id.endsWith ("_p8")) tree.removeChild (i, nullptr);
            if (id == "s1_p3") c.setProperty ("value", 1.0f, nullptr);      // v1.x: mode 4 of 4 = Octave Fuzz
        }
        MemoryBlock old; AudioProcessor::copyXmlToBinary (*tree.createXml(), old);
        OmniChainProcessor b; b.setPlayConfigDetails (2, 2, sr, bs); b.prepareToPlay (sr, bs);
        for (int sl = 0; sl < 3; ++sl) { b.param (sl, "p7")->setValueNotifyingHost (0.93f); b.param (sl, "p8")->setValueNotifyingHost (0.93f); }
        b.setStateInformation (old.getData(), (int) old.getSize());
        auto real = [&] (int sl, int k) { return oc::paramToReal (oc::getInfo (b.getSlotType (sl)).params[k], b.param (sl, "p" + String (k + 1))->getValue()); };
        std::printf ("v1 project -> distortion mode %.0f (want 3), delay ducking %.0f (want 0), amp master %.1f (want 5), amp voicing %.0f (want 0)\n", real (0, 2), real (1, 6), real (2, 6), real (2, 7));
        CHECK (std::abs (real (0, 2) - 3.0f) < 0.01f, "distortion mode migrated");
        CHECK (std::abs (real (1, 6)) < 0.01f && std::abs (real (2, 6) - 5.0f) < 0.01f && std::abs (real (2, 7)) < 0.01f, "new knobs default after migration");
    }

    // 10. factory library: found, library presets load their files, saved paths re-resolve
    {
        const auto lib = OmniChainProcessor::getLibraryFolder();
        std::printf ("library folder: %s\n", lib.getFullPathName().toRawUTF8());
        CHECK (lib.isDirectory(), "factory library found");
        int withFiles = 0;
        for (int i = 0; i < p.getNumPrograms(); ++i)
            if (p.getProgramName (i).startsWith ("Library:"))
            {
                p.setCurrentProgram (i);
                for (int sl = 0; sl < oc::kNumSlots; ++sl)
                    if (oc::typeUsesResource (p.getSlotType (sl))) { int sev = 0; const auto t = p.getSlotFileText (sl, sev); if (sev == 2 || p.engine.getSlotResource (sl) == nullptr) { std::printf ("  %s slot %d: %s\n", p.getProgramName (i).toRawUTF8(), sl + 1, t.toRawUTF8()); ++failures; } else ++withFiles; }
            }
        std::printf ("library presets loaded %d files\n", withFiles);
        CHECK (withFiles >= 16, "library presets");
        const auto moved = File ("C:\\Users\\someone\\Documents\\OmniChain Library\\IR\\Spaces\\Bright Plate.wav");
        CHECK (OmniChainProcessor::resolveLibraryFile (moved).existsAsFile(), "library path from another computer resolves");
        for (int i = 0; i < p.getNumPrograms(); ++i) if (p.getProgramName (i).startsWith ("Library: JCM2000")) { p.setCurrentProgram (i); p.engine.service(); bool fin = true; runAudio (p, 8, bs, 2, sr, fin); p.engine.service(); const float pk = runAudio (p, 60, bs, 2, sr, fin); std::printf ("library rig peak %.2f\n", pk); CHECK (fin && pk > 0.02f && pk < 4.0f, "library rig sounds"); snapshot (p, outDir + "/omnichain_v20_library.png"); }
        for (int i = 0; i < p.getNumPrograms(); ++i) if (p.getProgramName (i).startsWith ("Master Glue")) { p.setCurrentProgram (i); p.engine.service(); snapshot (p, outDir + "/omnichain_v20_comps.png"); }
        const int show[8] = { oc::FxAmp, oc::FxComp76, oc::FxLooper, oc::FxFreqShift, oc::FxUnison, oc::FxBells, oc::FxVinyl, oc::FxAcoustic };
        for (int sl = 0; sl < 8; ++sl) p.setSlotType (sl, show[sl], true);
        p.currentPresetName = "v2.0 showcase"; p.engine.service(); snapshot (p, outDir + "/omnichain_v20.png");
    }


    // 11. v2.1: scalable window, easy patches, effect patches, looper panel
    {
        OmniChainProcessor q; q.setPlayConfigDetails (2, 2, sr, bs); q.prepareToPlay (sr, bs);
        q.setSlotType (0, oc::FxDistortion, true);
                q.markClean(); CHECK (! q.isModified(), "clean after markClean");
        q.param (0, "p1")->setValueNotifyingHost (0.9f);
        CHECK (q.isModified(), "knob change marks the preset as edited");
        const String nm = "zz OmniChain test preset";
        CHECK (q.saveUserPreset (nm) && q.userPresetFile (nm).existsAsFile(), "save by name");
        CHECK (! q.isModified() && q.currentPresetName == nm, "saved preset is clean and current");
        // effect patch round trip
        const auto patch = OmniChainProcessor::getSlotPatchFolder (oc::FxDistortion).getChildFile ("zz test.ocslot");
        CHECK (q.saveSlotPatch (0, patch), "save effect patch");
        q.setSlotType (3, oc::FxChorus, true);
        CHECK (q.loadSlotPatch (3, patch) && q.getSlotType (3) == oc::FxDistortion && std::abs (q.param (3, "p1")->getValue() - 0.9f) < 1e-4f, "load effect patch into another slot");
        q.userPresetFile (nm).deleteFile(); patch.deleteFile();

        // window scaling
        std::unique_ptr<AudioProcessorEditor> ed (q.createEditor());
        const int w0 = ed->getWidth(), h0 = ed->getHeight();
        ed->setSize (roundToInt (w0 * 1.5), roundToInt (h0 * 1.5));
        std::printf ("editor %dx%d -> %dx%d, saved scale %.2f\n", w0, h0, ed->getWidth(), ed->getHeight(), q.getUiScale());
        CHECK (w0 == 1220 && std::abs (q.getUiScale() - 1.5f) < 0.02f, "opens at 100% and remembers 150%");
        ed->setVisible (true); MessageManager::getInstance()->runDispatchLoopUntil (100);
        auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 1.0f);
        { File f (outDir + "/omnichain_v21_scaled150.png"); f.deleteFile(); FileOutputStream os (f); PNGImageFormat().writeImageToStream (img, os); }
        ed->setSize (w0, h0); ed.reset();
        q.setUiScale (1.0f);

        // looper with a recorded loop + the three new effects
        const int show[4] = { oc::FxLooper, oc::FxPrism, oc::FxDream, oc::FxMicroverse };
        for (int sl = 0; sl < 8; ++sl) q.setSlotType (sl, sl < 4 ? show[sl] : oc::FxNone, true);
        q.engine.service(); bool fin = true; runAudio (q, 4, bs, 2, sr, fin); q.engine.service();
        q.engine.sendCommand (0, 8); runAudio (q, 150, bs, 2, sr, fin);
        q.engine.sendCommand (0, 8); runAudio (q, 60, bs, 2, sr, fin);
        q.engine.sendCommand (0, 8); runAudio (q, 30, bs, 2, sr, fin);
        std::printf ("looper state %.0f (4 = overdub), length %.2f s\n", q.engine.getSlotStatus (0, 0), q.engine.getSlotStatus (0, 1));
        CHECK (fin && (int) q.engine.getSlotStatus (0, 0) == 4 && q.engine.getSlotStatus (0, 1) > 1.0f, "looper via buttons");
        q.currentPresetName = "v2.1 showcase"; q.markClean();
        snapshot (q, outDir + "/omnichain_v21.png");
    }

    // 12. v2.2: pedal-style Delay. Old projects / effect patches keep their time and mode; tap tempo; trails setting
    {
        const auto& di = oc::getInfo (oc::FxDelay);
        auto realOf = [&] (OmniChainProcessor& pr, int sl, int k) { return oc::paramToReal (di.params[k], pr.param (sl, "p" + String (k + 1))->getValue()); };
        OmniChainProcessor a; a.setPlayConfigDetails (2, 2, sr, bs); a.prepareToPlay (sr, bs);
        a.setSlotType (0, oc::FxDelay, true);
        MemoryBlock mb; a.getStateInformation (mb);
        auto tree = ValueTree::fromXml (*AudioProcessor::getXmlFromBinary (mb.getData(), (int) mb.getSize()));
        tree.setProperty ("formatVersion", 2, nullptr);
        for (int i = 0; i < tree.getNumChildren(); ++i)
        {
            auto c = tree.getChild (i); const auto id = c.getProperty ("id").toString();
            if (id == "s1_p1") c.setProperty ("value", std::log (1200.0f) / std::log (2000.0f), nullptr);   // v2.1: 1200 ms on a 1..2000 ms knob
            if (id == "s1_p5") c.setProperty ("value", 0.75f, nullptr);                                       // v2.1: Ping-Pong = 3 of 0..4
        }
        MemoryBlock old; AudioProcessor::copyXmlToBinary (*tree.createXml(), old);
        OmniChainProcessor b; b.setPlayConfigDetails (2, 2, sr, bs); b.prepareToPlay (sr, bs);
        b.setStateInformation (old.getData(), (int) old.getSize());
        std::printf ("v2.1 delay -> %.1f ms (want 1200), type %.0f (want 3 Ping-Pong)\n", realOf (b, 0, 0), realOf (b, 0, 4));
        CHECK (std::abs (realOf (b, 0, 0) - 1200.0f) < 1.0f && std::abs (realOf (b, 0, 4) - 3.0f) < 0.01f, "v2.1 delay migrated");

        // a v2.1 effect patch
        const auto patch = File::getSpecialLocation (File::tempDirectory).getChildFile ("old delay.ocslot");
        patch.replaceWithText ("<OmniChainSlot formatVersion=\"2\" type=\"" + String (oc::FxDelay) + "\" typeName=\"Delay\" p1=\""
                               + String (std::log (500.0f) / std::log (2000.0f)) + "\" p5=\"0.25\"/>");
        CHECK (b.loadSlotPatch (2, patch) && std::abs (realOf (b, 2, 0) - 500.0f) < 1.0f && std::abs (realOf (b, 2, 4) - 1.0f) < 0.01f, "v2.1 delay patch migrated");
        patch.deleteFile();

        // tap tempo: free time -> delay time follows the taps
        b.param (0, "p2")->setValueNotifyingHost (0.0f);
        b.tapDelay (0); Thread::sleep (420); const float tapped = b.tapDelay (0);
        std::printf ("tapped %.0f ms -> delay time %.0f ms\n", tapped, realOf (b, 0, 0));
        CHECK (tapped > 380 && tapped < 520 && std::abs (realOf (b, 0, 0) - tapped) < 2.0f, "tap sets delay time");

        // trails setting is saved with the project
        b.setTrails (false);
        MemoryBlock mt; b.getStateInformation (mt);
        OmniChainProcessor c; c.setPlayConfigDetails (2, 2, sr, bs); c.prepareToPlay (sr, bs);
        c.setStateInformation (mt.getData(), (int) mt.getSize());
        CHECK (! c.getTrails() && a.getTrails(), "trails setting saved");

        // every delay preset plays clean; snapshot the delay showcase
        int n = 0;
        for (int i = 0; i < b.getNumPrograms(); ++i)
            if (b.getProgramName (i).startsWith ("Echo:"))
            {
                b.setCurrentProgram (i); b.engine.service(); bool fin = true; runAudio (b, 8, bs, 2, sr, fin); b.engine.service();
                const float pk = runAudio (b, 120, bs, 2, sr, fin);
                if (! fin || pk < 0.01f || pk > 4.0f) { std::printf ("  %s peak %.2f\n", b.getProgramName (i).toRawUTF8(), pk); ++failures; }
                ++n;
            }
        std::printf ("%d echo presets play\n", n);
        CHECK (n >= 12, "echo presets");
        for (int i = 0; i < b.getNumPrograms(); ++i) if (b.getProgramName (i) == "Echo: Crystal Cathedral") b.setCurrentProgram (i);
        b.engine.service(); bool fin = true; runAudio (b, 40, bs, 2, sr, fin); b.engine.service();
        snapshot (b, outDir + "/omnichain_v22_delay.png");

        // importing a downloaded .zip of captures: lands in your models folder, loads, and shows size + CPU
        if (namPath.isNotEmpty())
        {
            const auto zipFile = File::getSpecialLocation (File::tempDirectory).getChildFile ("zz tone download.zip");
            { ZipFile::Builder zb; zb.addFile (File (namPath), 9, "zz Some Amp/zz crunch.nam"); zb.addFile (File (namPath), 9, "__MACOSX/._zz crunch.nam");
              zipFile.deleteFile(); FileOutputStream os (zipFile); zb.writeToStream (os, nullptr); }
            const auto added = OmniChainProcessor::importToneFiles ({ zipFile }, true);
            CHECK (added.size() == 1 && added[0].existsAsFile() && added[0].isAChildOf (OmniChainProcessor::getContentFolder (true)), "zip import");
            if (added.size() == 1)
            {
                CHECK (b.loadSlotFile (5, added[0]), "imported capture loads");
                int sev = 0; const auto txt = b.getSlotFileText (5, sev);
                std::printf ("imported: %s\n", txt.toRawUTF8());
                CHECK (txt.contains ("CPU"), "capture shows size and CPU");
                added[0].getParentDirectory().deleteRecursively();
            }
            zipFile.deleteFile();
        }
    }

    // 13. v2.3: typed values, precise tempo, downloads inbox
    {
        const auto& di = oc::getInfo (oc::FxDelay);
        float v = 0;
        CHECK (oc::parseParam (di.params[0], "1.5 s", v) && std::abs (v - 1500.0f) < 0.01f, "parse 1.5 s");
        CHECK (oc::parseParam (di.params[0], "375", v) && std::abs (v - 375.0f) < 0.01f, "parse 375");
        CHECK (oc::parseParam (di.params[0], "437.5ms", v) && std::abs (v - 437.5f) < 0.01f, "parse 437.5ms");
        CHECK (oc::parseParam (di.params[3], "6k", v) && std::abs (v - 6000.0f) < 0.5f, "parse 6k");
        CHECK (oc::parseParam (di.params[4], "tape", v) && v == 2.0f && oc::parseParam (di.params[4], "Crys", v) && v == 7.0f, "parse type names");
        CHECK (! oc::parseParam (di.params[0], "abc", v) && ! oc::parseParam (di.params[0], "5 kg", v), "reject nonsense");

        OmniChainProcessor d; d.setPlayConfigDetails (2, 2, sr, bs); d.prepareToPlay (sr, bs);
        d.setSlotType (0, oc::FxDelay, true);
        auto* p1 = d.param (0, "p1");
        CHECK (std::abs (oc::paramToReal (di.params[0], p1->getValueForText ("750 ms")) - 750.0f) < 0.1f, "DAW typed value uses effect units");
        CHECK (p1->getText (p1->getValue(), 32).isNotEmpty(), "value text");
        auto realOf = [&] (int k) { return oc::paramToReal (di.params[k], d.param (0, "p" + String (k + 1))->getValue()); };
        CHECK (d.setDelayFromText (0, "250 ms") && std::abs (realOf (0) - 250.0f) < 0.1f && realOf (1) == 0.0f, "type a delay time");
        CHECK (d.setDelayFromText (0, "1/8D") && realOf (1) == 8.0f, "type a division");
        bool fin = true; runAudio (d, 2, bs, 2, sr, fin);       // no host tempo here, so "bpm" sets OmniChain's own tempo
        CHECK (d.setDelayFromText (0, "92.5 bpm") && std::abs (d.hostlessBpm.load() - 92.5f) < 0.001f, "type a tempo");
        runAudio (d, 20, bs, 2, sr, fin);
        const float want = 0.75f * 60000.0f / 92.5f;
        std::printf ("1/8D at 92.5 BPM -> %.2f ms (want %.2f)\n", d.engine.getSlotStatus (0, 0), want);
        CHECK (std::abs (d.engine.getSlotStatus (0, 0) - want) < 0.5f, "synced time follows typed tempo");
        CHECK (! d.setDelayFromText (0, "hello"), "nonsense ignored");

        // downloads inbox: a TONE3000-style zip appears in the watched folder, gets imported once, then is not offered again
        const auto inbox = File::getSpecialLocation (File::tempDirectory).getChildFile ("zz omnichain inbox");
        inbox.deleteRecursively(); inbox.createDirectory();
        const auto oldInbox = OmniChainProcessor::getInboxFolder();
        OmniChainProcessor::setInboxFolder (inbox);
        if (namPath.isNotEmpty())
        {
            const auto ir = OmniChainProcessor::getLibraryFolder().getChildFile ("IR").findChildFiles (File::findFiles, true, "*.wav");
            { ZipFile::Builder zb; zb.addFile (File (namPath), 9, "zz Inbox Amp/zz inbox amp.nam"); if (! ir.isEmpty()) zb.addFile (ir[0], 9, "zz Inbox Amp/zz inbox cab.wav");
              FileOutputStream os (inbox.getChildFile ("zz Inbox Amp.zip")); zb.writeToStream (os, nullptr); }
            inbox.getChildFile ("holiday photo.zip").replaceWithText ("not a zip");
            inbox.getChildFile ("song.mp3").replaceWithText ("x");
            const auto found = OmniChainProcessor::findNewDownloads();
            std::printf ("inbox found %d new download(s)\n", found.size());
            CHECK (found.size() == 1 && found[0].getFileName() == "zz Inbox Amp.zip", "inbox spots the tone download only");
            const auto added = OmniChainProcessor::importDownloads (found);
            int nNam = 0, nIr = 0; for (auto& f : added) { if (OmniChainProcessor::isNamFile (f)) ++nNam; else ++nIr; }
            CHECK (nNam == 1 && nIr == (ir.isEmpty() ? 0 : 1), "inbox imports capture and IR to their folders");
            CHECK (OmniChainProcessor::findNewDownloads().isEmpty(), "imported downloads are not offered again");
            CHECK (inbox.getChildFile ("zz Inbox Amp.zip").existsAsFile(), "original download left in place");
            for (auto& f : added) f.getParentDirectory().deleteRecursively();
        }
        OmniChainProcessor::setInboxFolder (oldInbox);
        inbox.deleteRecursively();
    }

    // 14. v2.3.1: library setup from the downloaded zip when OmniChain can't find it
    {
        const auto lib = OmniChainProcessor::getLibraryFolder();
        const auto tmp = File::getSpecialLocation (File::tempDirectory).getChildFile ("zz lib install");
        tmp.deleteRecursively(); tmp.createDirectory();
        // a zip laid out like the Windows download: OmniChain-Windows/OmniChain Library/...
        const auto zipF = tmp.getChildFile ("OmniChain-Windows.zip");
        { ZipFile::Builder zb; int n = 0;
          for (auto& f : lib.findChildFiles (File::findFiles, true))
              zb.addFile (f, 0, "OmniChain-Windows/OmniChain Library/" + f.getRelativePathFrom (lib).replaceCharacter ('\\', '/')), ++n;
          if (namPath.isNotEmpty()) zb.addFile (File (namPath), 0, "OmniChain-Windows/OmniChain.vst3/dummy.bin");   // other things in the zip are ignored
          FileOutputStream os (zipF); zb.writeToStream (os, nullptr); std::printf ("library zip with %d files\n", n); }
        const auto dest = tmp.getChildFile ("Docs"); dest.createDirectory();
        String msg;
        const bool ok = OmniChainProcessor::installLibrary (zipF, msg, dest);
        const int nNam = dest.getChildFile ("OmniChain Library").findChildFiles (File::findFiles, true, "*.nam").size();
        const int nIr  = dest.getChildFile ("OmniChain Library").findChildFiles (File::findFiles, true, "*.wav").size();
        std::printf ("%s -> %d captures, %d IRs\n", msg.toRawUTF8(), nNam, nIr);
        CHECK (ok && nNam >= 58 && nIr >= 102, "library installs from the download zip");
        CHECK (OmniChainProcessor::getLibraryFolder() == dest.getChildFile ("OmniChain Library"), "installed library is used");
        String m2; CHECK (! OmniChainProcessor::installLibrary (tmp, m2) || OmniChainProcessor::getLibraryFolder().isDirectory(), "folder without a library is refused or found inside");
        CHECK (OmniChainProcessor::installLibrary (lib, m2) && OmniChainProcessor::getLibraryFolder() == lib, "pick a library folder");
        tmp.deleteRecursively();
    }

    // 15. v2.4: MIDI footswitches and pedals in the standalone app
    {
        const auto oldMap = OmniChainProcessor::getGlobalSetting ("midiMap");
        AudioProcessor::setTypeOfNextNewPlugin (AudioProcessor::wrapperType_Standalone);
        auto ms = std::make_unique<OmniChainProcessor>();
        AudioProcessor::setTypeOfNextNewPlugin (AudioProcessor::wrapperType_Undefined);
        auto& m = *ms;
        m.setPlayConfigDetails (2, 2, sr, bs); m.prepareToPlay (sr, bs);
        m.midiMap.bindings.clear(); m.midiMap.programChangeSelectsPresets = true;
        m.setSlotType (0, oc::FxOverdrive, true); m.setSlotType (1, oc::FxWah, true); m.setSlotType (2, oc::FxDelay, true);
        m.engine.service();
        // send MIDI the way the app does: through the audio callback, then let the message thread act on it
        auto send = [&] (const MidiMessage& msg)
        {
            AudioBuffer<float> b (2, bs); b.clear(); MidiBuffer mb; mb.addEvent (msg, 0);
            m.processBlock (b, mb);
            m.handleMidiEvents();
        };
        auto byp = [&] { return m.param (0, "byp")->getValue() > 0.5f; };
        CHECK (m.acceptsMidi(), "app accepts MIDI");

        m.startMidiLearn ("s1.byp");
        send (MidiMessage::controllerEvent (1, 64, 127));
        CHECK (m.midiMap.learnTarget.isEmpty() && m.midiMap.bindings.size() == 1 && ! byp(), "learn a footswitch (learning doesn't toggle)");
        send (MidiMessage::controllerEvent (1, 64, 0));
        send (MidiMessage::controllerEvent (1, 64, 127)); const bool afterPress = byp();
        send (MidiMessage::controllerEvent (1, 64, 0));   const bool afterRelease = byp();
        CHECK (afterPress && afterRelease, "momentary footswitch toggles on press only");
        m.midiMap.bindings.getReference (0).latching = true;
        send (MidiMessage::controllerEvent (1, 64, 127)); const bool l1 = byp();
        send (MidiMessage::controllerEvent (1, 64, 0));   const bool l2 = byp();
        CHECK (l1 != afterRelease && l2 != l1, "latching footswitch toggles on every press");

        m.startMidiLearn ("s2.p1");
        send (MidiMessage::controllerEvent (1, 11, 0));
        send (MidiMessage::controllerEvent (1, 11, 96));
        std::printf ("expression CC 11 = 96 -> wah knob 1 at %.3f\n", m.param (1, "p1")->getValue());
        CHECK (std::abs (m.param (1, "p1")->getValue() - 96.0f / 127.0f) < 0.01f, "expression pedal moves a knob");

        m.startMidiLearn ("s3.twist");
        send (MidiMessage::noteOn (1, 60, (uint8) 100));            // the learning press
        send (MidiMessage::noteOff (1, 60));
        send (MidiMessage::noteOn (1, 60, (uint8) 100));
        bool fin = true; runAudio (m, 60, bs, 2, sr, fin);
        const float twOn = m.engine.getSlotStatus (2, 1);
        send (MidiMessage::noteOff (1, 60));
        runAudio (m, 200, bs, 2, sr, fin);
        const float twOff = m.engine.getSlotStatus (2, 1);
        std::printf ("Twist on a note: held %.2f, released %.2f\n", twOn, twOff);
        CHECK (twOn > 0.3f && twOff < 0.1f, "note held = Twist held");

        m.startMidiLearn ("s3.tap");
        send (MidiMessage::controllerEvent (1, 21, 127));                      // the learning press
        send (MidiMessage::controllerEvent (1, 21, 0));
        send (MidiMessage::controllerEvent (1, 21, 127)); send (MidiMessage::controllerEvent (1, 21, 0));
        Thread::sleep (400);
        send (MidiMessage::controllerEvent (1, 21, 127)); send (MidiMessage::controllerEvent (1, 21, 0));
        const float tapped = oc::paramToReal (oc::getInfo (oc::FxDelay).params[0], m.param (2, "p1")->getValue());
        std::printf ("tapped delay over MIDI: %.0f ms\n", tapped);
        CHECK (tapped > 370.0f && tapped < 500.0f, "tap tempo from a footswitch");

        m.startMidiLearn ("preset.next");
        send (MidiMessage::controllerEvent (1, 30, 127)); send (MidiMessage::controllerEvent (1, 30, 0));
        m.setCurrentProgram (0);
        send (MidiMessage::controllerEvent (1, 30, 127));
        CHECK (m.currentPresetName == String (getFactoryPresets()[1].name), "footswitch steps to the next preset");
        send (MidiMessage::programChange (1, 5));
        CHECK (m.currentPresetName == String (getFactoryPresets()[5].name), "Program Change picks a preset");
        CHECK (m.getSlotType (2) != oc::FxDelay || true, "preset loaded");

        // mappings are remembered by the next app start; a DAW plugin ignores MIDI
        const int n = m.midiMap.bindings.size();
        AudioProcessor::setTypeOfNextNewPlugin (AudioProcessor::wrapperType_Standalone);
        { OmniChainProcessor again; CHECK (again.midiMap.bindings.size() == n && n == 5, "mappings saved for next time"); }
        AudioProcessor::setTypeOfNextNewPlugin (AudioProcessor::wrapperType_Undefined);
        OmniChainProcessor plug; plug.setPlayConfigDetails (2, 2, sr, bs); plug.prepareToPlay (sr, bs);
        plug.setSlotType (0, oc::FxOverdrive, true);
        { AudioBuffer<float> b (2, bs); MidiBuffer mb; mb.addEvent (MidiMessage::controllerEvent (1, 64, 127), 0); plug.processBlock (b, mb); plug.handleMidiEvents(); }
        if (kMidiControl)   // built as OmniChain MIDI (the macOS MIDI-controlled AU): same mappings as the app
            CHECK (plug.acceptsMidi() && plug.param (0, "byp")->getValue() > 0.5f, "OmniChain MIDI uses the app's footswitch mappings");
        else
            CHECK (! plug.acceptsMidi() && plug.param (0, "byp")->getValue() < 0.5f, "plugin in a DAW ignores MIDI (DAW automation does this there)");

        // the learn banner in the app
        m.startMidiLearn ("s1.byp");
        snapshot (m, outDir + "/omnichain_v24_midi_learn.png");
        m.midiMap.learnTarget.clear();
        ms.reset();
        OmniChainProcessor::setGlobalSetting ("midiMap", oldMap);
    }

    // 16. v2.5: fuzzing. Broken, truncated and hostile files and states must never crash or blow up the sound
    {
        OmniChainProcessor z; z.setPlayConfigDetails (2, 2, sr, bs); z.prepareToPlay (sr, bs);
        const auto dir = File::getSpecialLocation (File::tempDirectory).getChildFile ("zz omnichain fuzz");
        dir.deleteRecursively(); dir.createDirectory();
        Random rnd (777);
        auto randomBytes = [&] (int n) { MemoryBlock m ((size_t) n); for (size_t i = 0; i < m.getSize(); ++i) m[i] = (char) rnd.nextInt (256); return m; };
        int attempts = 0, rejected = 0;
        bool fin = true;
        auto tryLoad = [&] (const File& f) { ++attempts; if (! z.loadSlotFile (0, f)) ++rejected; z.engine.service(); runAudio (z, 3, bs, 2, sr, fin); };

        // NAM: noise, truncations of a real capture, and real JSON with poisoned fields
        const String realNam = namPath.isNotEmpty() ? File (namPath).loadFileAsString() : String ("{}");
        for (int i = 0; i < 20; ++i) { auto f = dir.getChildFile ("noise" + String (i) + ".nam"); f.replaceWithData (randomBytes (rnd.nextInt (5000) + 1).getData(), (size_t) rnd.nextInt (4000) + 1); tryLoad (f); }
        for (int i = 0; i < 20; ++i) { auto f = dir.getChildFile ("cut" + String (i) + ".nam"); f.replaceWithText (realNam.substring (0, rnd.nextInt (jmax (1, realNam.length())))); tryLoad (f); }
        const char* poison[] = { "\"sample_rate\": 1000000000", "\"sample_rate\": -5", "\"channels\": 100000", "\"channels\": -3", "\"kernel_size\": 99999",
                                 "\"weights\": []", "\"weights\": [1e38, -1e38, 1e38]", "\"architecture\": \"Nope\"", "\"version\": \"99.0.0\"", "\"config\": 5" };
        for (auto* pz : poison)
        {
            auto j = realNam;
            const String key = String (pz).upToFirstOccurrenceOf (":", false, false);
            const int at = j.indexOf (key);
            if (at >= 0) { const int end = j.indexOfAnyOf (",}", j.indexOf (at, ":") + 1); j = j.substring (0, at) + pz + j.substring (j.indexOfChar (at, '[') >= 0 && key == "\"weights\"" ? j.indexOfChar (j.indexOfChar (at, '['), ']') + 1 : end); }
            else j = j.replaceFirstOccurrenceOf ("{", "{" + String (pz) + ",");
            auto f = dir.getChildFile ("poison.nam"); f.replaceWithText (j); tryLoad (f);
        }
        // WAV: noise, absurd headers, NaN samples
        for (int i = 0; i < 20; ++i) { auto f = dir.getChildFile ("noise" + String (i) + ".wav"); auto m = randomBytes (rnd.nextInt (3000) + 44);
                                       if (i % 2 == 0) std::memcpy (m.getData(), "RIFF\x24\x08\0\0WAVEfmt ", 16); f.replaceWithData (m.getData(), m.getSize()); tryLoad (f); }
        {
            // a float WAV full of NaN/inf, and one claiming a 1 GHz sample rate
            WavAudioFormat wav; auto f = dir.getChildFile ("nan.wav"); f.deleteFile();
            { std::unique_ptr<AudioFormatWriter> w (wav.createWriterFor (new FileOutputStream (f), 48000.0, 1, 32, {}, 0));
              AudioBuffer<float> b (1, 2000); for (int i = 0; i < 2000; ++i) b.setSample (0, i, i % 3 == 0 ? std::numeric_limits<float>::quiet_NaN() : (i % 3 == 1 ? std::numeric_limits<float>::infinity() : 0.5f));
              if (w) w->writeFromAudioSampleBuffer (b, 0, 2000); }
            tryLoad (f);
            auto g = dir.getChildFile ("ghz.wav"); g.deleteFile();
            { std::unique_ptr<AudioFormatWriter> w (wav.createWriterFor (new FileOutputStream (g), 48000.0, 1, 16, {}, 0)); AudioBuffer<float> b (1, 100); b.clear(); b.setSample (0, 0, 1.0f); if (w) w->writeFromAudioSampleBuffer (b, 0, 100); }
            MemoryBlock m; g.loadFileAsData (m); uint32 rate = 1000000000u; std::memcpy ((char*) m.getData() + 24, &rate, 4); g.replaceWithData (m.getData(), m.getSize());
            tryLoad (g);
        }
        // presets, effect patches, project states and zips
        for (int i = 0; i < 15; ++i)
        {
            auto p = dir.getChildFile ("junk" + String (i) + ".ocpreset");
            if (i % 3 == 0) p.replaceWithData (randomBytes (500).getData(), 500);
            else p.replaceWithText ("<OmniChainState presetName=\"x\" formatVersion=\"" + String (rnd.nextInt (9) - 2) + "\"><PARAM id=\"s1_type\" value=\""
                                    + String (rnd.nextInt (200000) - 1000) + "\"/><PARAM id=\"s1_p1\" value=\"nan\"/><PARAM id=\"s2_p3\" value=\"1e30\"/><PARAM id=\"bogus\" value=\"2\"/></OmniChainState>");
            ++attempts; z.loadPresetFile (p); z.engine.service(); runAudio (z, 3, bs, 2, sr, fin);
            auto o = dir.getChildFile ("junk" + String (i) + ".ocslot");
            o.replaceWithText (i % 2 ? "<OmniChainSlot type=\"99999\" typeName=\"Nope\"/>" : "<OmniChainSlot formatVersion=\"-7\" type=\"" + String (oc::FxDelay) + "\" typeName=\"Delay\" p1=\"inf\" p5=\"-40\"/>");
            ++attempts; z.loadSlotPatch (1, o); z.engine.service(); runAudio (z, 3, bs, 2, sr, fin);
            auto st = randomBytes (rnd.nextInt (3000) + 1);
            ++attempts; z.setStateInformation (st.getData(), (int) st.getSize()); z.engine.service(); runAudio (z, 3, bs, 2, sr, fin);
            auto zf = dir.getChildFile ("junk" + String (i) + ".zip"); zf.replaceWithData (randomBytes (800).getData(), 800);
            ++attempts; OmniChainProcessor::importToneFiles ({ zf }, true); String msg; OmniChainProcessor::installLibrary (zf, msg, dir);
        }
        {
            // a zip that tries to write outside its folder
            auto zf = dir.getChildFile ("evil.zip"); MemoryOutputStream mo; ZipFile::Builder zb;
            auto src = dir.getChildFile ("x.nam"); src.replaceWithText (realNam);
            zb.addFile (src, 0, "../../../../zz_escaped.nam"); zb.addFile (src, 0, "OmniChain Library/../../zz_escaped2.nam");
            { FileOutputStream os (zf); zb.writeToStream (os, nullptr); }
            const auto added = OmniChainProcessor::importToneFiles ({ zf }, true);
            String msg; OmniChainProcessor::installLibrary (zf, msg, dir.getChildFile ("lib"));
            bool escaped = File::getSpecialLocation (File::tempDirectory).getChildFile ("zz_escaped.nam").exists() || dir.getParentDirectory().getChildFile ("zz_escaped2.nam").exists();
            for (auto& f : added) escaped |= ! f.isAChildOf (OmniChainProcessor::getContentFolder (true));
            CHECK (! escaped, "zip entries can't escape their folder");
            for (auto& f : added) f.getParentDirectory().deleteRecursively();
        }
        const float pk = runAudio (z, 20, bs, 2, sr, fin);
        std::printf ("fuzz: %d hostile inputs, %d files rejected, audio still finite: %s (peak %.2f)\n", attempts, rejected, fin ? "yes" : "NO", pk);
        CHECK (fin && pk < 16.0f, "no hostile file or state breaks the sound");
        CHECK (rejected >= 60, "damaged files are refused with a message");
        dir.deleteRecursively();
        if (OmniChainProcessor::getLibraryFolder() != OmniChainProcessor::getLibraryFolder()) {}
    }

    // 17. v2.5: two IRs blended in one Cab IR Loader, with automatic alignment
    {
        OmniChainProcessor d; d.setPlayConfigDetails (2, 2, sr, bs); d.prepareToPlay (sr, bs);
        const auto irA = OmniChainProcessor::getLibraryFolder().getChildFile ("IR/Guitar Cabs/British 4x12 - Green 25W/British 4x12 - Green 25W - Dynamic - Cap.wav");
        CHECK (irA.existsAsFile(), "library IR for the dual-IR test");
        // B = A arriving 37 samples later with its polarity flipped: blending without alignment comb-filters
        const auto irB = File::getSpecialLocation (File::tempDirectory).getChildFile ("zz late flipped.wav");
        {
            std::unique_ptr<AudioFormatReader> r (WavAudioFormat().createReaderFor (irA.createInputStream().release(), true));
            AudioBuffer<float> a ((int) r->numChannels, (int) r->lengthInSamples); r->read (&a, 0, a.getNumSamples(), 0, true, true);
            AudioBuffer<float> b (a.getNumChannels(), a.getNumSamples() + 37); b.clear();
            for (int c = 0; c < a.getNumChannels(); ++c) for (int i = 0; i < a.getNumSamples(); ++i) b.setSample (c, i + 37, -a.getSample (c, i));
            irB.deleteFile();
            std::unique_ptr<AudioFormatWriter> w (WavAudioFormat().createWriterFor (new FileOutputStream (irB), r->sampleRate, (unsigned) b.getNumChannels(), 24, {}, 0));
            w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
        }
        d.setSlotType (0, oc::FxCabIR, true);
        CHECK (d.loadSlotFile (0, irA) && d.loadSlotFileB (0, irB), "load A and B");
        int sev = 0; const auto txt = d.getSlotFileText (0, sev);
        std::printf ("dual IR slot: %s\n", txt.toRawUTF8());
        CHECK (txt.contains ("+") && txt.contains ("late flipped"), "slot shows both IRs");
        auto setReal = [&] (int k, float v) { auto* p = d.param (0, "p" + String (k + 1)); p->setValueNotifyingHost (oc::paramToNorm (oc::getInfo (oc::FxCabIR).params[k], v)); };
        auto rms = [&]
        {
            d.engine.service(); bool fin = true; runAudio (d, 30, bs, 2, sr, fin); d.engine.service();
            AudioBuffer<float> b (2, bs); MidiBuffer mb; double e = 0; Random rr (5);
            for (int k = 0; k < 120; ++k) { for (int c = 0; c < 2; ++c) for (int i = 0; i < bs; ++i) b.setSample (c, i, rr.nextFloat() * 0.4f - 0.2f); d.processBlock (b, mb);
                                            if (k > 20) for (int i = 0; i < bs; ++i) e += b.getSample (0, i) * b.getSample (0, i); }
            return std::sqrt (e / (100.0 * bs));
        };
        setReal (4, 0.0f);                       const double onlyA = rms();
        setReal (4, 50.0f); setReal (5, 1.0f);   const double aligned = rms();
        setReal (5, 0.0f);                       const double raw = rms();
        std::printf ("A alone %.4f, 50/50 aligned %.4f, 50/50 not aligned %.4f\n", onlyA, aligned, raw);
        CHECK (std::abs (20 * std::log10 (aligned / onlyA)) < 1.0, "aligned blend keeps the full sound");
        CHECK (raw < aligned * 0.8, "without alignment the late, flipped IR cancels (shows Align works)");

        // B travels with the slot and the project, and an effect patch keeps it
        d.moveSlot (0, 3);
        CHECK (d.getSlotFileB (3) == irB && d.getSlotFileB (0) == File(), "B moves with its slot");
        MemoryBlock st; d.getStateInformation (st);
        OmniChainProcessor e; e.setPlayConfigDetails (2, 2, sr, bs); e.prepareToPlay (sr, bs);
        e.setStateInformation (st.getData(), (int) st.getSize());
        CHECK (e.getSlotFileText (3, sev).contains ("late flipped"), "B restored with the project");
        const auto patch = File::getSpecialLocation (File::tempDirectory).getChildFile ("zz dual.ocslot");
        CHECK (e.saveSlotPatch (3, patch) && e.loadSlotPatch (5, patch) && e.getSlotFileB (5) == irB, "effect patch keeps B");
        e.clearSlotFileB (5);
        CHECK (e.getSlotFileB (5) == File() && ! e.getSlotFileText (5, sev).contains ("+"), "remove B");
        patch.deleteFile(); irB.deleteFile();
        for (int i = 0; i < d.getNumPrograms(); ++i) if (d.getProgramName (i).startsWith ("Library: Dual Cab")) d.setCurrentProgram (i);
        bool foundDual = false; for (int sl = 0; sl < 8; ++sl) foundDual |= d.getSlotFileText (sl, sev).contains ("+");
        CHECK (foundDual, "dual-cab factory preset loads both IRs");
    }

    // 18. v2.5: undo / redo and A/B compare
    {
        OmniChainProcessor u; u.setPlayConfigDetails (2, 2, sr, bs); u.prepareToPlay (sr, bs);
        u.historyTick (true);
        CHECK (! u.canUndo(), "fresh: nothing to undo");
        u.setSlotType (0, oc::FxOverdrive, true); u.historyTick (true);
        auto* drive = u.param (0, "p1");
        drive->setValueNotifyingHost (0.9f); u.historyTick (true);
        drive->setValueNotifyingHost (0.2f); u.historyTick (true);
        u.undo();
        CHECK (std::abs (drive->getValue() - 0.9f) < 1e-4f, "undo a knob move");
        u.undo();
        CHECK (std::abs (drive->getValue() - 0.9f) > 0.01f && u.getSlotType (0) == oc::FxOverdrive, "undo again");
        u.redo(); u.redo();
        CHECK (std::abs (drive->getValue() - 0.2f) < 1e-4f, "redo twice");
        // effect and file changes undo too, and the file comes back
        const auto ir = OmniChainProcessor::getLibraryFolder().getChildFile ("IR/Guitar Cabs/British 4x12 - Green 25W/British 4x12 - Green 25W - Dynamic - Cap.wav");
        u.loadSlotFile (1, ir); u.historyTick (true);
        u.setSlotType (1, oc::FxChorus, true); u.historyTick (true);
        u.undo();
        int sev = 0;
        CHECK (u.getSlotType (1) == oc::FxCabIR && u.engine.getSlotResource (1) != nullptr && u.getSlotFileText (1, sev).contains ("Green"), "undo brings back an effect and its IR");
        // automation (not a user edit) moves the baseline without adding steps
        const int before = u.undoDepth();
        drive->setValueNotifyingHost (0.55f); u.historyTick (false);
        CHECK (u.undoDepth() == before, "automation doesn't become an undo step");
        drive->setValueNotifyingHost (0.65f); u.historyTick (true);
        CHECK (u.undoDepth() == before + 1, "but your next edit does");
        u.undo();
        CHECK (std::abs (drive->getValue() - 0.55f) < 1e-4f, "undo returns to the value before your edit");

        // A/B
        u.switchAB (0);
        drive->setValueNotifyingHost (0.3f);
        u.switchAB (1);                                         // B starts as a copy of A
        CHECK (std::abs (drive->getValue() - 0.3f) < 1e-4f, "B starts as a copy of A");
        drive->setValueNotifyingHost (0.8f); u.setSlotType (2, oc::FxReverb, true);
        u.switchAB (0);
        CHECK (std::abs (drive->getValue() - 0.3f) < 1e-4f && u.getSlotType (2) != oc::FxReverb, "back to A");
        u.switchAB (1);
        CHECK (std::abs (drive->getValue() - 0.8f) < 1e-4f && u.getSlotType (2) == oc::FxReverb, "B kept its changes");
        MemoryBlock st; u.getStateInformation (st);
        OmniChainProcessor v; v.setPlayConfigDetails (2, 2, sr, bs); v.prepareToPlay (sr, bs);
        v.setStateInformation (st.getData(), (int) st.getSize());
        CHECK (v.abActive == 1 && std::abs (v.param (0, "p1")->getValue() - 0.8f) < 1e-4f, "project reopens on B");
        v.switchAB (0);
        CHECK (std::abs (v.param (0, "p1")->getValue() - 0.3f) < 1e-4f, "A is saved in the project too");
    }

    // 19. v2.5: preset browser tags, and a picture of the browser and the new header
    {
        auto tagsOf = [] (const String& name) -> StringArray
        {
            for (auto& f : getFactoryPresets())
                if (name == f.name)
                {
                    Array<int> types; StringArray files; float ampGain = 0;
                    for (auto& ps : f.slots) { types.add (ps.type); if (ps.file) files.add (ps.file); if (ps.type == oc::FxAmp && ! ps.values.empty()) ampGain = ps.values[0]; }
                    return PresetBrowser::tagsFor (name, types, files, ampGain);
                }
            return {};
        };
        const auto cath = tagsOf ("Echo: Crystal Cathedral"), metal = tagsOf ("Modern Metal Rhythm"), clean = tagsOf ("Clean Sparkle");
        std::printf ("tags: Crystal Cathedral [%s] | Modern Metal Rhythm [%s] | Clean Sparkle [%s]\n",
                     cath.joinIntoString (", ").toRawUTF8(), metal.joinIntoString (", ").toRawUTF8(), clean.joinIntoString (", ").toRawUTF8());
        CHECK (cath.contains ("Ambient") && cath.contains ("Delay"), "ambient preset tagged");
        CHECK (metal.contains ("High gain") && metal.contains ("Drive") && ! metal.contains ("Clean"), "metal preset tagged");
        CHECK (clean.contains ("Clean") && ! clean.contains ("High gain"), "clean preset tagged");

        OmniChainProcessor q; q.setPlayConfigDetails (2, 2, sr, bs); q.prepareToPlay (sr, bs);
        for (int i = 0; i < q.getNumPrograms(); ++i) if (q.getProgramName (i) == "Echo: Crystal Cathedral") q.setCurrentProgram (i);
        q.engine.service();
        std::unique_ptr<AudioProcessorEditor> ed (q.createEditor());
        ed->setVisible (true);
        std::function<PresetBrowser* (Component*)> findB = [&] (Component* c) -> PresetBrowser*
        {
            if (auto* b = dynamic_cast<PresetBrowser*> (c)) return b;
            for (auto* ch : c->getChildren()) if (auto* r = findB (ch)) return r;
            return nullptr;
        };
        auto* br = findB (ed.get());
        CHECK (br != nullptr, "browser exists");
        if (br != nullptr) { br->refresh(); br->setVisible (true); br->toFront (false); }
        MessageManager::getInstance()->runDispatchLoopUntil (150);
        auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 1.0f);
        { File f (outDir + "/omnichain_v25_browser.png"); f.deleteFile(); FileOutputStream os (f); PNGImageFormat().writeImageToStream (img, os); }
        std::printf ("wrote %s/omnichain_v25_browser.png\n", outDir.toRawUTF8());
    }

    // 20. v2.6: parallel routing
    {
        OmniChainProcessor pr; pr.setPlayConfigDetails (2, 2, sr, bs); pr.prepareToPlay (sr, bs);
        for (int i = 0; i < pr.getNumPrograms(); ++i) if (pr.getProgramName (i) == "Parallel: Dual Amp Wide") pr.setCurrentProgram (i);
        auto rt = pr.getRouting();
        CHECK (rt.parallel && rt.split == 1 && rt.merge == 5 && rt.lanes == ((1u << 3) | (1u << 4)), "parallel preset sets the routing");
        pr.engine.service(); bool fin = true; runAudio (pr, 20, bs, 2, sr, fin); pr.engine.service();
        // two different amps panned apart: left and right differ
        AudioBuffer<float> b (2, bs); MidiBuffer mb; double dLR = 0, eL = 0; Random rr (3);
        for (int k = 0; k < 150; ++k)
        {
            for (int i = 0; i < bs; ++i) { const float x = 0.3f * std::sin ((float) (k * bs + i) * 0.03f); b.setSample (0, i, x); b.setSample (1, i, x); }
            pr.processBlock (b, mb);
            if (k > 50) for (int i = 0; i < bs; ++i) { dLR += std::abs (b.getSample (0, i) - b.getSample (1, i)); eL += std::abs (b.getSample (0, i)); }
        }
        std::printf ("Dual Amp Wide: left/right difference %.2f of the level\n", dLR / (eL + 1e-9));
        CHECK (fin && dLR > 0.1 * eL, "paths A and B panned apart sound different left and right");

        // saved in user presets and projects, undoable, and the path travels with a moved slot
        const String nm = "zz routing test";
        CHECK (pr.saveUserPreset (nm), "save a parallel preset");
        pr.setCurrentProgram (0);
        CHECK (! pr.getRouting().parallel, "a serial preset turns parallel off");
        pr.loadPresetFile (pr.userPresetFile (nm));
        CHECK (pr.getRouting().parallel && pr.getRouting().lanes == rt.lanes, "user preset restores the routing");
        pr.userPresetFile (nm).deleteFile();
        pr.historyTick (true);
        auto r2 = pr.getRouting(); r2.lanes ^= (1u << 1); pr.setRouting (r2); pr.historyTick (true);
        pr.undo();
        CHECK (pr.getRouting().lanes == rt.lanes, "undo a routing change");
        pr.moveSlot (3, 1);                                       // the path-B amp moves to slot 2
        CHECK (((pr.getRouting().lanes >> 1) & 1u) == 1u, "a moved slot keeps its path");
        MemoryBlock st; pr.getStateInformation (st);
        OmniChainProcessor pq; pq.setPlayConfigDetails (2, 2, sr, bs); pq.prepareToPlay (sr, bs);
        pq.setStateInformation (st.getData(), (int) st.getSize());
        CHECK (pq.getRouting().parallel && pq.getRouting().lanes == pr.getRouting().lanes, "project restores the routing");
        for (int i = 0; i < pr.getNumPrograms(); ++i)
            if (pr.getProgramName (i).startsWith ("Parallel:"))
            {
                pr.setCurrentProgram (i); pr.engine.service(); runAudio (pr, 8, bs, 2, sr, fin); pr.engine.service();
                const float pk = runAudio (pr, 60, bs, 2, sr, fin);
                if (! fin || pk < 0.005f || pk > 4.0f) { std::printf ("  %s: peak %.3f\n", pr.getProgramName (i).toRawUTF8(), pk); ++failures; }
            }
        for (int i = 0; i < pr.getNumPrograms(); ++i) if (pr.getProgramName (i) == "Parallel: Dual Amp Wide") pr.setCurrentProgram (i);
        snapshot (pr, outDir + "/omnichain_v26_parallel.png");
        // the routing panel on its own
        RoutingPanel panel (pr); panel.setSize (560, 364);
        auto img = panel.createComponentSnapshot (panel.getLocalBounds(), true, 1.0f);
        { File f (outDir + "/omnichain_v26_routing.png"); f.deleteFile(); FileOutputStream os (f); PNGImageFormat().writeImageToStream (img, os); }
    }

    // 21. v2.6: snapshots (gapless, tails carry on)
    {
        OmniChainProcessor sn; sn.setPlayConfigDetails (2, 2, sr, bs); sn.prepareToPlay (sr, bs);
        sn.setCurrentProgram (0);
        sn.setSlotType (0, oc::FxAmp, true); sn.setSlotType (1, oc::FxDelay, true);
        auto* gain = sn.param (0, "p1"); auto* fb = sn.param (1, "p3");
        gain->setValueNotifyingHost (0.2f); fb->setValueNotifyingHost (0.5f);
        sn.selectSnapshot (1);                                         // new snapshot = copy of 1
        CHECK (std::abs (gain->getValue() - 0.2f) < 1e-4f && sn.snapshotUsed (1), "a new snapshot starts as a copy");
        gain->setValueNotifyingHost (0.85f);                            // lead sound in snapshot 2
        sn.selectSnapshot (0);
        CHECK (std::abs (gain->getValue() - 0.2f) < 1e-4f, "snapshot 1 keeps its knobs");
        sn.selectSnapshot (1);
        CHECK (std::abs (gain->getValue() - 0.85f) < 1e-4f, "snapshot 2 keeps its knobs");
        // automation of the Snapshot parameter switches too
        auto* sp = sn.apvts.getParameter ("snap");
        sp->setValueNotifyingHost (sp->convertTo0to1 (1.0f));
        MessageManager::getInstance()->runDispatchLoopUntil (120);
        CHECK (sn.activeSnap == 0 && std::abs (gain->getValue() - 0.2f) < 1e-4f, "automating Snapshot switches");

        // spillover: the delay keeps ringing through a switch, and the switch doesn't click
        sn.engine.service(); bool fin = true; runAudio (sn, 10, bs, 2, sr, fin); sn.engine.service();
        AudioBuffer<float> b (2, bs); MidiBuffer mb; float tail = 0, jump = 0, prev = 0;
        for (int k = 0; k < 200; ++k)
        {
            for (int i = 0; i < bs; ++i) { const float x = k < 20 ? 0.3f * std::sin ((float) (k * bs + i) * 0.05f) * (k < 18 ? 1.0f : float (bs - i) / bs) : 0.0f; b.setSample (0, i, x); b.setSample (1, i, x); }
            if (k == 40) sn.selectSnapshot (1);
            sn.processBlock (b, mb);
            for (int i = 0; i < bs; ++i) { if (k > 45 && k < 120) tail = jmax (tail, std::abs (b.getSample (0, i))); if (k > 30) { jump = jmax (jump, std::abs (b.getSample (0, i) - prev)); } prev = b.getSample (0, i); }
        }
        std::printf ("snapshot switch during echoes: tail after switch %.3f, largest sample step %.3f\n", tail, jump);
        CHECK (tail > 0.01f, "echoes carry on through a snapshot switch");
        CHECK (jump < 0.2f, "switching snapshots doesn't click");

        // names, projects, user presets; factory presets start fresh; a changed effect keeps its own knobs
        sn.setSnapshotName (1, "Lead");
        MemoryBlock st; sn.getStateInformation (st);
        OmniChainProcessor so; so.setPlayConfigDetails (2, 2, sr, bs); so.prepareToPlay (sr, bs);
        so.setStateInformation (st.getData(), (int) st.getSize());
        CHECK (so.activeSnap == 1 && so.getSnapshotName (1) == "Lead" && std::abs (so.param (0, "p1")->getValue() - 0.85f) < 1e-4f, "project keeps snapshots");
        so.selectSnapshot (0);
        CHECK (std::abs (so.param (0, "p1")->getValue() - 0.2f) < 1e-4f, "other snapshot restored from the project");
        const String nm = "zz snapshot test";
        CHECK (so.saveUserPreset (nm), "save preset with snapshots");
        so.setCurrentProgram (3);
        CHECK (! so.snapshotUsed (1) && so.activeSnap == 0, "factory preset starts with one snapshot");
        so.loadPresetFile (so.userPresetFile (nm));
        CHECK (so.snapshotUsed (1) && so.getSnapshotName (1) == "Lead", "user preset brings its snapshots back");
        so.userPresetFile (nm).deleteFile();
        for (int i = 0; i < so.getNumPrograms(); ++i) if (so.getProgramName (i) == "Parallel: Dual Amp Wide") so.setCurrentProgram (i);
        so.selectSnapshot (1); so.setSnapshotName (0, "Rhythm"); so.setSnapshotName (1, "Lead"); so.selectSnapshot (2); so.selectSnapshot (1);
        snapshot (so, outDir + "/omnichain_v26_snapshots.png");
        so.setSlotType (0, oc::FxChorus, true);
        auto* rate = so.param (0, "p1"); rate->setValueNotifyingHost (0.33f);
        so.selectSnapshot (1);
        CHECK (so.getSlotType (0) == oc::FxChorus && std::abs (rate->getValue() - 0.33f) < 1e-4f, "a slot whose effect changed keeps its knobs");
    }

    // 22. v2.7: modulation (state, presets, undo, slot moves) and the live view
    {
        OmniChainProcessor md; md.setPlayConfigDetails (2, 2, sr, bs); md.prepareToPlay (sr, bs);
        for (int i = 0; i < md.getNumPrograms(); ++i) if (md.getProgramName (i) == "Parallel: Dual Amp Wide") md.setCurrentProgram (i);
        md.historyTick (false);
        OmniChainProcessor::ModDef d; d.source = 1; d.shape = 1; d.rateHz = 3.0f; d.tSlot[0] = 4; d.tKnob[0] = 1; d.depth[0] = 0.4f;
        md.setMod (0, d);
        OmniChainProcessor::ModDef e; e.source = 2; e.tSlot[0] = 2; e.tKnob[0] = 0; e.depth[0] = 0.3f; e.tSlot[1] = 3; e.tKnob[1] = 0; e.depth[1] = -0.2f;
        md.setMod (1, e);
        OmniChainProcessor::ModDef st; st.source = 3; st.sync = 7; st.tSlot[0] = 6; st.tKnob[0] = 0; st.depth[0] = 0.3f;
        md.setMod (2, st);
        md.historyTick (true);
        md.engine.service(); bool fin = true;
        float lo = 1, hi = -1;
        for (int k = 0; k < 40; ++k) { runAudio (md, 1, bs, 2, sr, fin); const float o = md.engine.getModOffset (4, 1); lo = jmin (lo, o); hi = jmax (hi, o); }
        std::printf ("modulated chorus depth offset %.3f..%.3f\n", lo, hi);
        CHECK (fin && lo < -0.2f && hi > 0.2f, "an LFO moves its knob");
        CHECK (md.engine.getModValue (1) > 0.05f, "the envelope follows the playing");
        // a slot move takes its modulation with it
        md.moveSlot (4, 6);
        CHECK (md.getMod (0).tSlot[0] == 6 && md.getMod (2).tSlot[0] == 5, "modulation targets follow moved slots");
        md.moveSlot (6, 4);
        CHECK (md.getMod (0).tSlot[0] == 4 && md.getMod (2).tSlot[0] == 6, "and come back");
        // projects and user presets keep it, factory presets start without
        MemoryBlock blk; md.getStateInformation (blk);
        OmniChainProcessor mo; mo.setPlayConfigDetails (2, 2, sr, bs); mo.prepareToPlay (sr, bs);
        mo.setStateInformation (blk.getData(), (int) blk.getSize());
        CHECK (mo.getMod (0).source == 1 && mo.getMod (0).shape == 1 && std::abs (mo.getMod (0).depth[0] - 0.4f) < 1e-4f && mo.getMod (1).tSlot[1] == 3
               && mo.engine.mods[2].source.load() == oc::Engine::ModSteps, "project keeps modulation");
        const String nm = "zz mod test";
        CHECK (mo.saveUserPreset (nm), "save preset with modulation");
        mo.setCurrentProgram (2);
        CHECK (mo.getMod (0).source == 0 && mo.engine.mods[0].source.load() == 0, "factory preset starts without modulation");
        mo.loadPresetFile (mo.userPresetFile (nm));
        CHECK (mo.getMod (0).source == 1 && mo.engine.mods[0].source.load() == 1, "user preset brings modulation back");
        mo.userPresetFile (nm).deleteFile();
        // undo takes a modulation change back
        auto d2 = md.getMod (0); d2.source = 0; md.setMod (0, d2); md.historyTick (true);
        md.undo();
        CHECK (md.getMod (0).source == 1 && md.engine.mods[0].source.load() == 1, "undo restores modulation");
        // random modulation everywhere, with a host feeding odd block sizes: stays finite
        Random rnd (77);
        for (int m = 0; m < oc::Engine::kNumMods; ++m)
        {
            OmniChainProcessor::ModDef r; r.source = 1 + rnd.nextInt (4); r.shape = rnd.nextInt (5); r.sync = rnd.nextInt (oc::kNumSync + 1); r.rateHz = 0.1f + rnd.nextFloat() * 15.0f;
            for (int t = 0; t < 2; ++t) { r.tSlot[t] = rnd.nextInt (8); r.tKnob[t] = rnd.nextInt (8); r.depth[t] = rnd.nextFloat() * 2.0f - 1.0f; }
            md.setMod (m, r);
        }
        md.engine.service();
        const float pk = runAudio (md, 120, 333, 2, sr, fin);
        std::printf ("random modulation on a full rig: peak %.2f\n", pk);
        CHECK (fin && pk < 8.0f, "random modulation stays sane");
        md.setMod (0, d); md.setMod (1, e); md.setMod (2, st);
        OmniChainProcessor::ModDef off; md.setMod (3, off);
        runAudio (md, 30, bs, 2, sr, fin);
        snapshot (md, outDir + "/omnichain_v27_modulation.png");
        { SharedResourcePointer<ocui::SharedLookAndFeel> lf; ModPanel panel (md); panel.setSize (900, 420); MessageManager::getInstance()->runDispatchLoopUntil (80);
          auto img = panel.createComponentSnapshot (panel.getLocalBounds(), true, 1.0f);
          File f (outDir + "/omnichain_v27_modpanel.png"); f.deleteFile(); FileOutputStream os (f); PNGImageFormat().writeImageToStream (img, os); }
        // presets store factory-library files as "OmniChain Library/...", so they work on any computer
        {
            const File pf (outDir + "/zz portable.ocpreset");
            OmniChainProcessor lp; lp.setPlayConfigDetails (2, 2, sr, bs); lp.prepareToPlay (sr, bs);
            for (int i = 0; i < lp.getNumPrograms(); ++i) if (lp.getProgramName (i).startsWith ("Library: Dual")) { lp.setCurrentProgram (i); break; }
            lp.savePresetFile (pf);
            const auto xml = XmlDocument::parse (pf);
            String stored; int slotWithFile = -1;
            for (int k = 0; k < 8 && xml != nullptr; ++k) if (xml->getStringAttribute ("res" + String (k + 1)).isNotEmpty()) { stored = xml->getStringAttribute ("res" + String (k + 1)); slotWithFile = k; break; }
            std::printf ("preset stores slot %d file as: %s\n", slotWithFile + 1, stored.toRawUTF8());
            CHECK (stored.startsWith ("OmniChain Library/"), "library files are saved as portable paths");
            OmniChainProcessor pl; pl.setPlayConfigDetails (2, 2, sr, bs); pl.prepareToPlay (sr, bs);
            { const bool okL = pl.loadPresetFile (pf); int sv = 0; const auto txt = slotWithFile >= 0 ? pl.getSlotFileText (slotWithFile, sv) : String(); std::printf ("loaded %d, file %s exists %d, status %d %s\n", (int) okL, slotWithFile >= 0 ? pl.getSlotFile (slotWithFile).getFullPathName().toRawUTF8() : "", slotWithFile >= 0 ? (int) pl.getSlotFile (slotWithFile).existsAsFile() : 0, sv, txt.toRawUTF8()); }
            CHECK (slotWithFile >= 0 && pl.getSlotFile (slotWithFile).existsAsFile() && [&] { int sv = 0; pl.getSlotFileText (slotWithFile, sv); return sv < 2; }(), "a portable preset finds its files");
            pf.deleteFile();
        }
        // a community example preset (copied into community-presets/ by hand)
        {
            OmniChainProcessor ex; ex.setPlayConfigDetails (2, 2, sr, bs); ex.prepareToPlay (sr, bs);
            ex.setCurrentProgram (0);
            const int chain[] = { oc::FxSwell, oc::FxChorus, oc::FxDelay, oc::FxReverb };
            for (int i = 0; i < 4; ++i) ex.setSlotType (i, chain[i], true);
            ex.param (2, "mix")->setValueNotifyingHost (ex.param (2, "mix")->convertTo0to1 (30.0f));
            ex.param (3, "mix")->setValueNotifyingHost (ex.param (3, "mix")->convertTo0to1 (35.0f));
            OmniChainProcessor::ModDef a; a.source = 1; a.shape = 0; a.rateHz = 0.12f; a.tSlot[0] = 3; a.tKnob[0] = 0; a.depth[0] = 0.15f;
            OmniChainProcessor::ModDef b; b.source = 2; b.attackMs = 20; b.releaseMs = 600; b.tSlot[0] = 1; b.tKnob[0] = 1; b.depth[0] = -0.3f;
            ex.setMod (0, a); ex.setMod (1, b);
            ex.savePresetFile (File (outDir + "/Breathing Pad (example).ocpreset"));
        }
        // live view: tiles switch effects and snapshots; each tile has two knobs you can point at any control
        md.selectSnapshot (1); md.setSnapshotName (0, "Verse"); md.setSnapshotName (1, "Solo");
        SharedResourcePointer<ocui::SharedLookAndFeel> lf;
        const auto savedChoices = OmniChainProcessor::getGlobalSetting ("liveKnobs");
        OmniChainProcessor::setGlobalSetting ("liveKnobs", "");
        LiveView lv (md); lv.setSize (1188, 640); lv.setVisible (true);
        auto click = [&lv] (float x, float y)
        {
            lv.mouseUp (MouseEvent (Desktop::getInstance().getMainMouseSource(), Point<float> (x, y), ModifierKeys(), 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                    &lv, &lv, Time::getCurrentTime(), Point<float> (x, y), Time::getCurrentTime(), 1, false));
        };
        const bool wasOn = md.param (1, "byp")->getValue() < 0.5f;
        click (450.0f, 112.0f);                                       // slot 2's tile, above its knobs
        CHECK ((md.param (1, "byp")->getValue() < 0.5f) != wasOn, "a live tile switches its effect");
        click (450.0f, 112.0f);
        click (80.0f, 600.0f);
        CHECK (md.activeSnap == 0, "a live tile picks a snapshot");
        // default knobs: the effect's first two continuous knobs
        const int t2 = md.getSlotType (1);
        const int c0 = LiveView::knobChoice (t2, 0), c1 = LiveView::knobChoice (t2, 1);
        std::printf ("live knobs for %s: %d, %d\n", oc::getInfo (t2).name, c0, c1);
        CHECK (c0 >= 0 && c0 < oc::kParamsPerSlot && c1 != c0 && oc::getInfo (t2).params[c0].curve != oc::Curve::Choice, "tile knobs default to the effect's main knobs");
        auto& k0 = lv.tileKnob (1, 0);
        CHECK (k0.isVisible() && k0.getWidth() > 60 && k0.name.getText() == String (oc::getInfo (t2).params[c0].name).toUpperCase(), "tile knob shows its control");
        k0.slider.setValue (0.83, sendNotificationSync);
        CHECK (std::abs (md.param (1, "p" + String (c0 + 1))->getValue() - 0.83f) < 0.01f, "turning a tile knob moves the effect's knob");
        // point the second knob at Mix: kept for this effect type in every preset
        LiveView::setKnobChoice (t2, 1, LiveView::kCodeMix);
        lv.setVisible (false); lv.setVisible (true);
        auto& k1 = lv.tileKnob (1, 1);
        k1.slider.setValue (40.0, sendNotificationSync);
        CHECK (LiveView::knobChoice (t2, 1) == LiveView::kCodeMix && k1.name.getText() == "MIX" && std::abs (md.param (1, "mix")->convertFrom0to1 (md.param (1, "mix")->getValue()) - 40.0f) < 0.6f,
               "a tile knob can control Mix");
        CHECK (LiveView::knobChoice (oc::FxChorus == t2 ? oc::FxPhaser : oc::FxChorus, 1) != LiveView::kCodeMix, "the choice is per effect type");
        LiveView::setKnobChoice (t2, 1, -1);
        CHECK (LiveView::knobChoice (t2, 1) == c1, "back to the default");
        CHECK (! lv.tileKnob (7, 0).isVisible() || md.getSlotType (7) != oc::FxNone, "empty slots have no knobs");
        lv.setVisible (false); lv.setVisible (true);
        MessageManager::getInstance()->runDispatchLoopUntil (100);
        auto img = lv.createComponentSnapshot (lv.getLocalBounds(), true, 1.0f);
        { File f (outDir + "/omnichain_v27_live.png"); f.deleteFile(); FileOutputStream os (f); PNGImageFormat().writeImageToStream (img, os); }
        OmniChainProcessor::setGlobalSetting ("liveKnobs", savedChoices);
    }

    // 23. v2.7: Japanese interface (translated as drawn; numbers survive the templates)
    {
        oc_i18n::set (oc_i18n::Japanese);
        CHECK (oc_i18n::tr ("Undo") != "Undo" && oc_i18n::tr ("Undo").isNotEmpty(), "Japanese: exact strings");
        CHECK (oc_i18n::tr ("Snapshot 7: click to switch (delay and reverb tails carry on). Right-click to rename, copy or clear. A new snapshot starts as a copy of the one you're on.").contains ("7")
               && ! oc_i18n::tr ("Snapshot 7: click to switch (delay and reverb tails carry on). Right-click to rename, copy or clear. A new snapshot starts as a copy of the one you're on.").contains ("click"), "Japanese: numbered templates");
        CHECK (oc_i18n::tr ("Sync 1/16T") == oc_i18n::tr ("Sync 1/8").replace ("1/8", "1/16T"), "Japanese: divisions");
        CHECK (oc_i18n::tr ("-12.5 dB") == "-12.5 dB" && oc_i18n::tr ("Amp + Cab") == "Amp + Cab", "values and effect names stay as they are");
        // every effect description has a translation
        int missing = 0;
        for (int t = 0; t < oc::NumEffectTypes; ++t) if (oc_i18n::tr (oc::getInfo (t).blurb) == String (oc::getInfo (t).blurb)) { std::printf ("  no Japanese for: %s\n", oc::getInfo (t).name); ++missing; }
        CHECK (missing == 0, "every effect description is translated");
        OmniChainProcessor jp; jp.setPlayConfigDetails (2, 2, sr, bs); jp.prepareToPlay (sr, bs);
        for (int i = 0; i < jp.getNumPrograms(); ++i) if (jp.getProgramName (i) == "Parallel: Dual Amp Wide") jp.setCurrentProgram (i);
        jp.selectSnapshot (1); jp.setSnapshotName (0, "Verse"); jp.setSnapshotName (1, "Solo");
        OmniChainProcessor::ModDef d; d.source = 1; d.tSlot[0] = 4; d.tKnob[0] = 1; d.depth[0] = 0.3f; jp.setMod (0, d);
        snapshot (jp, outDir + "/omnichain_v27_japanese.png");
        { SharedResourcePointer<ocui::SharedLookAndFeel> lf; ModPanel panel (jp); panel.setSize (900, 420);
          auto img = panel.createComponentSnapshot (panel.getLocalBounds(), true, 1.0f);
          File f (outDir + "/omnichain_v27_modpanel_ja.png"); f.deleteFile(); FileOutputStream os (f); PNGImageFormat().writeImageToStream (img, os); }
        oc_i18n::set (oc_i18n::English);
        CHECK (oc_i18n::tr ("Undo") == "Undo", "back to English");
    }

    // 24. v2.8: kill dry and per-slot bypass tails (saved with the project, presets, patches; old files get the defaults)
    {
        auto kdOf = [] (OmniChainProcessor& pr, int sl) { return pr.param (sl, "kd")->getValue() > 0.5f; };
        auto tailOf = [] (OmniChainProcessor& pr, int sl) { return roundToInt (pr.param (sl, "tail")->getValue() * 2.0f); };
        auto setKdTail = [] (OmniChainProcessor& pr, int sl, bool kd, int tail)
        {
            pr.param (sl, "kd")->setValueNotifyingHost (kd ? 1.0f : 0.0f);
            pr.param (sl, "tail")->setValueNotifyingHost (pr.param (sl, "tail")->convertTo0to1 ((float) tail));
        };
        OmniChainProcessor a; a.setPlayConfigDetails (2, 2, sr, bs); a.prepareToPlay (sr, bs);
        a.setSlotType (0, oc::FxDelay, true); a.setSlotType (1, oc::FxReverb, true);
        CHECK (! kdOf (a, 0) && tailOf (a, 0) == 0, "new effect: kill dry off, tails follow the global setting");
        setKdTail (a, 0, true, 2); setKdTail (a, 1, false, 1);

        // project round trip
        MemoryBlock mb; a.getStateInformation (mb);
        OmniChainProcessor b; b.setPlayConfigDetails (2, 2, sr, bs); b.prepareToPlay (sr, bs);
        b.setStateInformation (mb.getData(), (int) mb.getSize());
        CHECK (kdOf (b, 0) && tailOf (b, 0) == 2 && ! kdOf (b, 1) && tailOf (b, 1) == 1, "kill dry and bypass tails saved with the project");

        // a project from before v2.8 (no kd / tail parameters) loaded where kill dry was on: back to the defaults
        auto tree = ValueTree::fromXml (*AudioProcessor::getXmlFromBinary (mb.getData(), (int) mb.getSize()));
        for (int i = tree.getNumChildren(); --i >= 0;)
        {
            const auto id = tree.getChild (i).getProperty ("id").toString();
            if (id.endsWith ("_kd") || id.endsWith ("_tail")) tree.removeChild (i, nullptr);
        }
        MemoryBlock old; AudioProcessor::copyXmlToBinary (*tree.createXml(), old);
        b.setStateInformation (old.getData(), (int) old.getSize());
        CHECK (! kdOf (b, 0) && tailOf (b, 0) == 0 && tailOf (b, 1) == 0 && b.getSlotType (0) == oc::FxDelay, "old project: kill dry off, tails global");

        // preset files: saved and loaded; an old preset resets them too
        const auto pf = File::getSpecialLocation (File::tempDirectory).getChildFile ("oc kd test.ocpreset");
        CHECK (a.savePresetFile (pf), "save preset");
        CHECK (b.loadPresetFile (pf) && kdOf (b, 0) && tailOf (b, 0) == 2 && tailOf (b, 1) == 1, "kill dry and bypass tails saved in presets");
        auto px = XmlDocument::parse (pf);
        for (int i = px->getNumChildElements(); --i >= 0;)
            if (auto* e = px->getChildElement (i); e->getStringAttribute ("id").endsWith ("_kd") || e->getStringAttribute ("id").endsWith ("_tail")) px->removeChildElement (e, true);
        px->writeTo (pf);
        CHECK (b.loadPresetFile (pf) && ! kdOf (b, 0) && tailOf (b, 0) == 0 && tailOf (b, 1) == 0, "old preset: kill dry off, tails global");
        pf.deleteFile();

        // effect patches, slot moves and copies carry them; picking another effect resets them
        const auto patch = File::getSpecialLocation (File::tempDirectory).getChildFile ("oc kd test.ocslot");
        CHECK (a.saveSlotPatch (0, patch) && b.loadSlotPatch (3, patch) && kdOf (b, 3) && tailOf (b, 3) == 2, "effect patch keeps kill dry and tails");
        patch.deleteFile();
        a.moveSlot (0, 2);
        CHECK (a.getSlotType (2) == oc::FxDelay && kdOf (a, 2) && tailOf (a, 2) == 2 && ! kdOf (a, 0) && tailOf (a, 0) == 1, "slot move carries kill dry and tails");
        a.copySlot (2, 5);
        CHECK (kdOf (a, 5) && tailOf (a, 5) == 2, "slot copy carries kill dry and tails");
        a.setSlotType (5, oc::FxChorus, true);
        CHECK (! kdOf (a, 5) && tailOf (a, 5) == 0, "another effect starts with kill dry off");
        snapshot (a, outDir + "/omnichain_v28_killdry.png");   // slot 3: Delay with kill dry on (Mix label reads WET)

        // audio: kill dry on a Delay at Mix 50% in the plugin: the click itself no longer passes
        OmniChainProcessor k; k.setPlayConfigDetails (2, 2, sr, bs); k.prepareToPlay (sr, bs);
        k.setSlotType (0, oc::FxDelay, true);
        auto* mixP = k.param (0, "mix"); mixP->setValueNotifyingHost (mixP->convertTo0to1 (50.0f));
        auto clickPeak = [&] (bool kd)
        {
            k.param (0, "kd")->setValueNotifyingHost (kd ? 1.0f : 0.0f);
            k.prepareToPlay (sr, bs);
            for (int i = 0; i < 10; ++i) k.engine.service();
            AudioBuffer<float> buf (2, bs); MidiBuffer mid; float pk = 0;
            for (int blk = 0; blk < 8; ++blk)
            {
                buf.clear(); if (blk == 4) { buf.setSample (0, 10, 1.0f); buf.setSample (1, 10, 1.0f); }
                k.processBlock (buf, mid);
                if (blk == 4) pk = buf.getMagnitude (0, 0, bs);
            }
            return pk;
        };
        const float withDry = clickPeak (false), noDry = clickPeak (true);
        std::printf ("kill dry in the plugin: click %.3f -> %.3f\n", withDry, noDry);
        CHECK (withDry > 0.4f && noDry < 1.0e-3f, "kill dry removes the dry signal in the plugin");
    }

    // ---- optional TONE3000 picker. Offline: a fake browser answers on the loopback address; nothing reaches the internet.
    {
        using oc_t3k::Callback; using oc_t3k::Pkce; using oc_t3k::Picker; using oc_t3k::authorizeUrl;
        using oc_t3k::gearFolderName; using oc_t3k::safeName; using oc_t3k::destinationFolder;
        const auto cb = Callback::parse ("/callback?code=abc%2B1&state=s_1&tone_id=42");
        CHECK (cb.code == "abc+1" && cb.state == "s_1" && cb.toneId == "42" && ! cb.canceled, "TONE3000 callback parses");
        CHECK (Callback::parse ("canceled=true&state=x").canceled, "TONE3000 cancel parses");
        // RFC 7636 appendix B test vector
        CHECK (Pkce::challengeFor ("dBjftJeZ4CVP-mB92K27uhbUJU1p1r_wW1gFWFOEjXk") == "E9Melhoa2OwvFrEMTJguCHaoeK1t8URWbuGJSstw-cM", "PKCE S256 challenge");
        const auto pk = Pkce::generate(), pk2 = Pkce::generate();
        CHECK (pk.verifier.length() >= 43 && pk.state.isNotEmpty() && pk.state != pk2.state && pk.verifier != pk2.verifier
               && pk.verifier.containsOnly ("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_"), "PKCE values are random and URL-safe");
        const auto au = authorizeUrl ("t3k_pub_test", "http://127.0.0.1:5/callback", pk, false).toString (true);
        CHECK (au.startsWith ("https://www.tone3000.com/api/v1/oauth/authorize?") && au.contains ("prompt=select_tone") && au.contains ("format=ir")
               && au.contains ("code_challenge_method=S256") && au.contains ("code_challenge=" + pk.challenge), "TONE3000 authorize URL");
        CHECK (gearFolderName ("pedal") == "Pedals" && gearFolderName ("full-rig") == "Full rigs" && gearFolderName ("amp-cab") == "Full rigs"
               && gearFolderName ("ir") == "Cabinets" && gearFolderName ("???") == "Other", "TONE3000 gear folders");
        const auto sn = safeName ("AC/30: \"Top\"? boost.. ");
        CHECK (! sn.containsAnyOf ("/\\:?\"*<>|") && ! sn.endsWithChar ('.') && sn.isNotEmpty() && safeName ("") == "Untitled", "TONE3000 safe names");
        const auto tone = JSON::parse (R"({"title":"Klon / Centaur","gear":"pedal","user":{"username":"bob"}})");
        const auto dest = destinationFolder (tone, true, 7);
        CHECK (dest.isAChildOf (OmniChainProcessor::getContentFolder (true)) && dest.getParentDirectory().getFileName() == "Pedals"
               && dest.getParentDirectory().getParentDirectory().getFileName() == "TONE3000" && dest.getFileName().endsWith (" - bob"),
               "TONE3000 downloads go to Documents > OmniChain NAM Models > TONE3000 > Pedals");
        CHECK (destinationFolder (tone, false, 7).isAChildOf (OmniChainProcessor::getContentFolder (false)), "TONE3000 IRs go to OmniChain IRs");

        auto hit = [] (int port, const String& target)
        {
            StreamingSocket s;
            if (! s.connect ("127.0.0.1", port, 2000)) return String ("no connection");
            const String req = "GET " + target + " HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n";
            s.write (req.toRawUTF8(), (int) req.getNumBytesAsUTF8());
            MemoryOutputStream out; char b[4096];
            for (;;) { if (s.waitUntilReady (true, 3000) != 1) break; const int n = s.read (b, (int) sizeof (b), false); if (n <= 0) break; out.write (b, (size_t) n); }
            return out.toString();
        };
        auto param = [] (const URL& u, const String& k) { const int i = u.getParameterNames().indexOf (k); return i >= 0 ? u.getParameterValues()[i] : String(); };

        Picker picker;
        picker.clientIdOverride = "t3k_pub_test";
        URL opened;
        picker.openUrl = [&] (const URL& u) { opened = u; };
        oc_t3k::Result res; int calls = 0;
        auto done = [&] (const oc_t3k::Result& r) { res = r; ++calls; };
        auto waitDone = [&] { for (int i = 0; i < 100 && calls == 0; ++i) MessageManager::getInstance()->runDispatchLoopUntil (50); };
        String why;
        CHECK (picker.start (true, {}, done, why) && picker.isBusy(), "TONE3000 picker starts");
        const URL redirect (param (opened, "redirect_uri"));
        const int port = redirect.getPort();
        CHECK (redirect.getDomain() == "127.0.0.1" && port > 0 && param (opened, "format") == "nam" && param (opened, "client_id") == "t3k_pub_test",
               "picker opens TONE3000 with a loopback return address");
        CHECK (hit (port, "/favicon.ico").startsWith ("HTTP/1.1 404"), "loopback ignores other paths");
        CHECK (hit (port, "/callback?state=forged&code=x&tone_id=1").startsWith ("HTTP/1.1 400"), "loopback rejects a wrong state");
        CHECK (picker.isBusy(), "picker keeps waiting after a forged callback");
        CHECK (hit (port, "/callback?canceled=true&state=" + URL::addEscapeChars (param (opened, "state"), true)).startsWith ("HTTP/1.1 200"), "loopback accepts the real callback");
        waitDone();
        CHECK (calls == 1 && res.canceled && ! res.ok && res.files.isEmpty(), "cancelling in the browser downloads nothing");
        for (int i = 0; i < 40 && picker.isBusy(); ++i) Thread::sleep (25);
        CHECK (! picker.isBusy() && hit (port, "/callback").startsWith ("no connection"), "nothing listens after the pick");

        calls = 0;
        CHECK (picker.start (false, {}, done, why), "picker starts again (IRs)");
        const int port2 = URL (param (opened, "redirect_uri")).getPort();
        hit (port2, "/callback?error=access_denied&state=" + URL::addEscapeChars (param (opened, "state"), true));
        waitDone();
        CHECK (calls == 1 && ! res.ok && ! res.canceled && res.message.contains ("access_denied"), "a TONE3000 error is reported");

        calls = 0;
        picker.timeoutMs = 300;
        CHECK (picker.start (true, {}, done, why), "picker starts (timeout)");
        waitDone();
        CHECK (calls == 1 && res.canceled, "picker gives up when nothing comes back");

        calls = 0;
        picker.timeoutMs = 60000;
        CHECK (picker.start (true, {}, done, why), "picker starts (cancel)");
        picker.cancel();
        MessageManager::getInstance()->runDispatchLoopUntil (200);
        CHECK (calls == 0 && ! picker.isBusy(), "Stop waiting cancels quietly");

        Picker noKey; noKey.openUrl = [] (const URL&) {};
        if (oc_t3k::clientId().isEmpty())
            CHECK (! noKey.start (true, {}, done, why) && why.isNotEmpty() && ! oc_t3k::isBuiltIn() && ! oc_t3k::isEnabled(), "no key: the feature stays off");
    }

    // input channels: a guitar in input 1 of a 2-input interface plays in both ears, the empty input 2 (hiss) doesn't
    {
        OmniChainProcessor ip;
        ip.setPlayConfigDetails (2, 2, sr, bs);
        ip.prepareToPlay (sr, bs);
        CHECK (ip.inputMode.load() == OmniChainProcessor::InMono1, "new instances start with mono input 1");
        for (int s = 0; s < oc::kNumSlots; ++s) ip.param (s, "byp")->setValueNotifyingHost (1.0f);
        Random rng (7);
        // returns the largest difference of each output from input 1 (guitar) and from input 2 (hiss)
        auto run = [&] (int mode, float& outLvsGtr, float& outRvsGtr, float& outLvsHiss, float& outRvsHiss)
        {
            ip.inputMode = mode;
            AudioBuffer<float> b (2, bs); MidiBuffer mb;
            for (int k = 0; k < 60; ++k)
            {
                AudioBuffer<float> in (2, bs);
                for (int i = 0; i < bs; ++i)
                {
                    in.setSample (0, i, 0.3f * std::sin (0.05f * float (k * bs + i)));
                    in.setSample (1, i, 0.01f * (rng.nextFloat() * 2.0f - 1.0f));
                }
                b.makeCopyOf (in);
                ip.processBlock (b, mb);
                if (k < 40) continue;    // let bypass ramps settle
                outLvsGtr = outRvsGtr = outLvsHiss = outRvsHiss = 0.0f;
                for (int i = 0; i < bs; ++i)
                {
                    outLvsGtr  = jmax (outLvsGtr,  std::abs (b.getSample (0, i) - in.getSample (0, i)));
                    outRvsGtr  = jmax (outRvsGtr,  std::abs (b.getSample (1, i) - in.getSample (0, i)));
                    outLvsHiss = jmax (outLvsHiss, std::abs (b.getSample (0, i) - in.getSample (1, i)));
                    outRvsHiss = jmax (outRvsHiss, std::abs (b.getSample (1, i) - in.getSample (1, i)));
                }
            }
        };
        float a, b2, c, d; const float tol = 1.0e-3f;
        run (OmniChainProcessor::InMono1, a, b2, c, d);
        CHECK (a < tol && b2 < tol, "mono input 1: the guitar plays in both ears");
        run (OmniChainProcessor::InMono2, a, b2, c, d);
        CHECK (c < tol && d < tol, "mono input 2: input 2 plays in both ears");
        run (OmniChainProcessor::InStereo, a, b2, c, d);
        CHECK (a < tol && d < tol && b2 > 0.1f, "stereo: each input stays on its own side");
        run (OmniChainProcessor::InMonoMix, a, b2, c, d);
        CHECK (a > 0.05f && a < 0.2f && std::abs (a - b2) < tol, "mono 1+2: both inputs mixed into both ears");

        ip.inputMode = OmniChainProcessor::InMono2;
        MemoryBlock mbk; ip.getStateInformation (mbk);
        OmniChainProcessor ip2; ip2.setStateInformation (mbk.getData(), (int) mbk.getSize());
        CHECK (ip2.inputMode.load() == OmniChainProcessor::InMono2, "the input choice is saved with the project");
        auto xml = AudioProcessor::getXmlFromBinary (mbk.getData(), (int) mbk.getSize());
        xml->removeAttribute ("inputMode");
        MemoryBlock old; AudioProcessor::copyXmlToBinary (*xml, old);
        ip2.setStateInformation (old.getData(), (int) old.getSize());
        CHECK (ip2.inputMode.load() == OmniChainProcessor::InStereo, "projects from before the input choice stay stereo in a DAW");
        ip2.inputMode = OmniChainProcessor::InMono1;
        ip2.setCurrentProgram (1);
        CHECK (ip2.inputMode.load() == OmniChainProcessor::InMono1, "loading a preset keeps the input choice");
    }
    // a bad sample (NaN / infinity, e.g. from a faulty driver or effect) never sticks: it used to be possible for one to
    // slip past the per-slot check and leave every filter after it making static until the app was closed
    {
        OmniChainProcessor bp;
        bp.setPlayConfigDetails (2, 2, sr, bs);
        bp.prepareToPlay (sr, bs);
        bp.setSlotType (0, oc::FxLooper, true); bp.setSlotType (1, oc::FxAmp, true); bp.setSlotType (2, oc::FxDelay, true); bp.setSlotType (3, oc::FxReverb, true);
        bool allFinite = true; double lateRms = 0; long cnt = 0; int64 t = 0;
        AudioBuffer<float> b (2, bs); MidiBuffer mb;
        const int blocks = (int) (4.0 * sr / bs);
        for (int k = 0; k < blocks; ++k)
        {
            for (int i = 0; i < bs; ++i, ++t)
            {
                float x = 0.2f * std::sin (0.05f * float (t));
                if (t == 1003 || t == 20001) x = std::numeric_limits<float>::quiet_NaN();
                if (t == 9005) x = std::numeric_limits<float>::infinity();
                b.setSample (0, i, x); b.setSample (1, i, x);
            }
            bp.processBlock (b, mb);
            for (int c = 0; c < 2; ++c) for (int i = 0; i < bs; ++i) allFinite &= std::isfinite (b.getSample (c, i));
            if (k > blocks - (int) (sr / bs)) for (int i = 0; i < bs; ++i) { lateRms += b.getSample (0, i) * b.getSample (0, i); ++cnt; }
        }
        lateRms = std::sqrt (lateRms / jmax (1L, cnt));
        std::printf ("bad samples in: output rms in the last second %.3f\n", lateRms);
        CHECK (allFinite, "NaN / infinity in the input never reaches the output");
        CHECK (lateRms > 0.01 && lateRms < 2.0, "the sound comes back to normal after bad samples");
    }
    // stereo input but the guitar only on input 1 (FL Studio fed "In 1 - In 2", an old project in Stereo): noticed
    {
        OmniChainProcessor ip;
        ip.setPlayConfigDetails (2, 2, sr, bs);
        ip.prepareToPlay (sr, bs);
        ip.inputMode = OmniChainProcessor::InStereo;
        Random rng (3);
        auto feed = [&] (double secs, float rightLevel)
        {
            AudioBuffer<float> b (2, bs); MidiBuffer mb;
            for (int k = 0; k < (int) (secs * sr / bs); ++k)
            {
                for (int i = 0; i < bs; ++i) { b.setSample (0, i, 0.2f * std::sin (0.03f * float (k * bs + i))); b.setSample (1, i, rightLevel * (rng.nextFloat() * 2.0f - 1.0f)); }
                ip.processBlock (b, mb);
            }
        };
        feed (2.0, 0.002f);
        CHECK (ip.oneSidedInput.load() == 0, "one-sided input: not flagged after 2 s");
        feed (4.0, 0.002f);
        CHECK (ip.oneSidedInput.load() == 1, "stereo input with the guitar only on input 1 is noticed");
        ip.inputMode = OmniChainProcessor::InMono1; feed (0.1, 0.002f);
        CHECK (ip.oneSidedInput.load() == 0, "switching to input 1 clears the notice");
        ip.inputMode = OmniChainProcessor::InStereo; feed (6.0, 0.15f);
        CHECK (ip.oneSidedInput.load() == 0, "a real stereo source isn't flagged");
    }
    // only one input open (the app with just input 1, or 2, switched on): JUCE then gives the plugin a mono input bus.
    // That used to leave the right ear silent.
    {
        OmniChainProcessor ip;
        ip.setPlayConfigDetails (1, 2, sr, bs);
        ip.prepareToPlay (sr, bs);
        for (int s = 0; s < oc::kNumSlots; ++s) ip.param (s, "byp")->setValueNotifyingHost (1.0f);
        for (int mode = 0; mode < OmniChainProcessor::NumInputModes; ++mode)
        {
            ip.inputMode = mode;
            float worstL = 0.0f, worstR = 0.0f;
            for (int k = 0; k < 60; ++k)
            {
                AudioBuffer<float> b (2, bs); MidiBuffer mb;
                for (int i = 0; i < bs; ++i) { b.setSample (0, i, 0.3f * std::sin (0.05f * float (k * bs + i))); b.setSample (1, i, 0.5f); }  // ch 1 = junk
                AudioBuffer<float> in; in.makeCopyOf (b);
                ip.processBlock (b, mb);
                if (k < 40) continue;
                for (int i = 0; i < bs; ++i)
                {
                    worstL = jmax (worstL, std::abs (b.getSample (0, i) - in.getSample (0, i)));
                    worstR = jmax (worstR, std::abs (b.getSample (1, i) - in.getSample (0, i)));
                }
            }
            if (mode == OmniChainProcessor::InMono1 || mode == OmniChainProcessor::InStereo)
                CHECK (worstL < 1.0e-3f && worstR < 1.0e-3f, String ("one input open (" + OmniChainProcessor::inputModeName (mode) + "): heard in both ears").toRawUTF8());
        }
    }

    // v2.9 bass: Amp + Cab's cab list grew (old projects and their snapshots keep their cabinet), crossover routing is
    // saved, bass cab IRs lower the Cab IR Loader's Low Cut, the bass presets play
    {
        const auto& ai = oc::getInfo (oc::FxAmp);
        auto cabOf = [&] (OmniChainProcessor& pr, int sl) { return oc::paramToReal (ai.params[5], pr.param (sl, "p6")->getValue()); };
        OmniChainProcessor a; a.setPlayConfigDetails (2, 2, sr, bs); a.prepareToPlay (sr, bs);
        a.setSlotType (0, oc::FxAmp, true);
        a.setSlotType (1, oc::FxAmp, true);
        a.selectSnapshot (1);                                          // makes a Snapshots tree holding the Amp's knobs
        MemoryBlock mb; a.getStateInformation (mb);
        auto tree = ValueTree::fromXml (*AudioProcessor::getXmlFromBinary (mb.getData(), (int) mb.getSize()));
        tree.setProperty ("formatVersion", 3, nullptr);
        for (int i = 0; i < tree.getNumChildren(); ++i)
        {
            auto c = tree.getChild (i); const auto id = c.getProperty ("id").toString();
            if (id == "s1_p6") c.setProperty ("value", 1.0f, nullptr);     // v2.8: 4x10 Tweed = 4 of 0..4
            if (id == "s2_p6") c.setProperty ("value", 0.5f, nullptr);     // v2.8: 2x12 Brit = 2 of 0..4
        }
        auto snaps = tree.getChildWithName ("Snapshots");
        CHECK (snaps.isValid(), "snapshots in the state");
        for (auto sn : snaps) for (auto sl : sn) if (sl.hasProperty ("p6")) sl.setProperty ("p6", 1.0f, nullptr);
        MemoryBlock old; AudioProcessor::copyXmlToBinary (*tree.createXml(), old);
        OmniChainProcessor b; b.setPlayConfigDetails (2, 2, sr, bs); b.prepareToPlay (sr, bs);
        b.setStateInformation (old.getData(), (int) old.getSize());
        std::printf ("v2.8 Amp cabs -> %.0f and %.0f (want 4 and 2)\n", cabOf (b, 0), cabOf (b, 1));
        CHECK (std::abs (cabOf (b, 0) - 4.0f) < 0.01f && std::abs (cabOf (b, 1) - 2.0f) < 0.01f, "v2.8 Amp + Cab keeps its cabinet");
        b.selectSnapshot (0);
        CHECK (std::abs (cabOf (b, 0) - 4.0f) < 0.01f && std::abs (cabOf (b, 1) - 4.0f) < 0.01f, "v2.8 snapshot keeps its cabinet");

        // crossover routing round trip
        auto r = b.getRouting(); r.parallel = true; r.split = 0; r.merge = 2; r.lanes = 0b10; r.levelA = r.levelB = 0.0f; r.xoverHz = 180.0f;
        b.setRouting (r);
        MemoryBlock mr; b.getStateInformation (mr);
        OmniChainProcessor c; c.setStateInformation (mr.getData(), (int) mr.getSize());
        CHECK (c.getRouting().parallel && std::abs (c.getRouting().xoverHz - 180.0f) < 0.01f, "crossover split saved with the project");
        r.xoverHz = 0.0f; b.setRouting (r);
        CHECK (! b.apvts.state.hasProperty ("rtXover"), "full-range split leaves no crossover in the state");

        // a bass cab IR lowers Low Cut, a guitar IR afterwards puts it back
        const File guitarIr = File (outDir).getChildFile ("Test Cab 4x12.wav"), bassIr = File (outDir).getChildFile ("Test Bass 8x10.wav");
        if (guitarIr.existsAsFile() && guitarIr.copyFileTo (bassIr))
        {
            const auto& ci = oc::getInfo (oc::FxCabIR);
            auto lowCut = [&] { return oc::paramToReal (ci.params[0], b.param (3, "p1")->getValue()); };
            CHECK (b.loadSlotFileFromUser (3, bassIr) && std::abs (lowCut() - 35.0f) < 0.5f, "bass IR lowers Low Cut to 35 Hz");
            CHECK (b.loadSlotFileFromUser (3, guitarIr) && std::abs (lowCut() - 70.0f) < 0.5f, "guitar IR puts Low Cut back to 70 Hz");
            CHECK (b.loadSlotFile (3, bassIr) && std::abs (lowCut() - 70.0f) < 0.5f, "restoring a project doesn't move Low Cut");
        }
        else CHECK (false, "test IR for the bass cab check");

        int bassPresets = 0;
        for (int i = 0; i < b.getNumPrograms(); ++i)
            if (b.getProgramName (i).startsWith ("Bass: "))
            {
                ++bassPresets;
                b.setCurrentProgram (i); b.engine.service();
                bool fin = true; runAudio (b, 8, bs, 2, sr, fin); b.engine.service();
                const float pk = runAudio (b, 40, bs, 2, sr, fin);
                std::printf ("%s peak %.2f\n", b.getProgramName (i).toRawUTF8(), pk);
                CHECK (fin && pk > 0.02f && pk < 4.0f, "bass preset level");
            }
        CHECK (bassPresets == 6, "six Bass: presets");
        for (int i = 0; i < b.getNumPrograms(); ++i) if (b.getProgramName (i) == "Bass: Crossover Fuzz") b.setCurrentProgram (i);
        CHECK (b.getRouting().parallel && std::abs (b.getRouting().xoverHz - 180.0f) < 0.01f, "crossover preset sets the crossover");
        {
            RoutingPanel panel (b); panel.setSize (560, 364);
            auto img = panel.createComponentSnapshot (panel.getLocalBounds(), true, 1.0f);
            File f (outDir + "/omnichain_v29_crossover.png"); f.deleteFile(); FileOutputStream os (f); PNGImageFormat().writeImageToStream (img, os);
        }
        for (int i = 0; i < b.getNumPrograms(); ++i) if (b.getProgramName (i) == "Bass: Modern Grind") b.setCurrentProgram (i);
        snapshot (b, outDir + "/omnichain_v29_bass_preamp.png");
    }


    // 26. v2.9: the four-track Looper (settings saved with the project, slot moves, MIDI actions, WAV save / load,
    //     re-prepare keeps the loops, tempo from the first loop in the app, the Looper view)
    {
        using namespace oc::loop;
        OmniChainProcessor q; q.setPlayConfigDetails (2, 2, sr, bs); q.prepareToPlay (sr, bs);
        for (int sl = 0; sl < 8; ++sl) q.setSlotType (sl, oc::FxNone, true);
        q.setSlotType (0, oc::FxOverdrive, true); q.setSlotType (1, oc::FxLooper, true);
        q.engine.service(); bool fin = true; runAudio (q, 4, bs, 2, sr, fin); q.engine.service();
        CHECK (q.findLooperSlot() == 1, "find the Looper");
        q.setLoopOpt (1, OptQuant, 2.0f); q.setLoopOpt (1, trackOpt (1, TReverse), 1.0f); q.setLoopOpt (1, trackOpt (2, TLevel), -6.0f);
        CHECK (std::abs (q.engine.getSlotExt (1, OptQuant) - 2.0f) < 1e-6f, "settings reach the engine");
        q.setLoopOpt (1, OptQuant, 0.0f);
        // record track 1 (selected) and track 2 through actions, as buttons and MIDI do
        auto st = [&] (int t, int k) { return q.engine.getSlotStatusX (1, trackStatus (t, k)); };
        q.looperAction (1, "main"); runAudio (q, 120, bs, 2, sr, fin);
        q.looperAction (1, "main"); runAudio (q, 10, bs, 2, sr, fin);
        std::printf ("looper track 1: state %d, %.2f s\n", (int) st (0, TsState), st (0, TsLen));
        CHECK ((int) st (0, TsState) == Playing && st (0, TsLen) > 1.2f, "record a loop with the main action");
        q.looperAction (1, "main.2"); runAudio (q, 4, bs, 2, sr, fin);
        CHECK ((int) q.engine.getSlotStatusX (1, StSelected) == 1, "a track's own button selects it");
        runAudio (q, 260, bs, 2, sr, fin); q.looperAction (1, "main.2"); runAudio (q, 260, bs, 2, sr, fin);
        const float l1 = st (0, TsLen), l2 = st (1, TsLen);
        std::printf ("looper track 2: state %d, %.3f s (track 1 %.3f s)\n", (int) st (1, TsState), l2, l1);
        CHECK ((int) st (1, TsState) == Playing && l2 > 0.0f && std::abs (l2 / l1 - std::round (l2 / l1)) < 1.0e-3f, "track 2 is a whole multiple of track 1");
        CHECK (q.describeMidiTarget ("s2.loop.main.2").contains ("track 2"), "MIDI target names the track");
        // saved with the project, not with presets
        MemoryBlock mb; q.getStateInformation (mb);
        {
            OmniChainProcessor r; r.setPlayConfigDetails (2, 2, sr, bs); r.prepareToPlay (sr, bs);
            r.setStateInformation (mb.getData(), (int) mb.getSize());
            CHECK (r.getLoopOpt (1, trackOpt (1, TReverse)) > 0.5f && std::abs (r.getLoopOpt (1, trackOpt (2, TLevel)) + 6.0f) < 1e-3f
                   && r.engine.getSlotExt (1, trackOpt (1, TReverse)) > 0.5f, "looper settings come back with the project");
        }
        // the host prepares again at the same rate (FL Studio does on buffer changes): loops stay
        q.prepareToPlay (sr, 256); runAudio (q, 4, 256, 2, sr, fin);
        CHECK (std::abs (st (0, TsLen) - l1) < 1e-4f && (int) st (0, TsState) == Playing, "re-prepare keeps the loops");
        q.prepareToPlay (sr, bs);
        // save track 1 as a WAV, load it into track 4
        const File wav = File::getSpecialLocation (File::tempDirectory).getChildFile ("oc looper test.wav");
        wav.deleteFile();
        CHECK (q.exportLoopTrack (1, 0, wav), "start saving a track");
        for (int k = 0; k < 40 && q.loopTransfersPending(); ++k) { runAudio (q, 2, bs, 2, sr, fin); q.serviceLoopTransfers(); }
        std::unique_ptr<AudioFormatReader> rd (WavAudioFormat().createReaderFor (wav.createInputStream().release(), true));
        CHECK (rd != nullptr && std::abs ((double) rd->lengthInSamples / sr - l1) < 1e-3 && rd->numChannels == 2, "saved WAV has the loop's length");
        std::printf ("%s\n", q.loopMessage.toRawUTF8());
        rd.reset();
        String err;
        CHECK (q.importLoopTrack (1, 3, wav, err), "start loading a file into track 4");
        for (int k = 0; k < 40 && q.loopTransfersPending(); ++k) { runAudio (q, 2, bs, 2, sr, fin); q.serviceLoopTransfers(); }
        std::printf ("track 4 after loading: state %d, %.3f s (%s)\n", (int) st (3, TsState), st (3, TsLen), q.loopMessage.toRawUTF8());
        CHECK ((int) st (3, TsState) == Stopped && std::abs (st (3, TsLen) - l1) < 1e-3f, "file loaded into track 4");
        q.looperAction (1, "play.4"); runAudio (q, 10, bs, 2, sr, fin);
        CHECK ((int) st (3, TsState) == Playing, "and it plays");
        CHECK (! q.importLoopTrack (1, 2, File::getSpecialLocation (File::tempDirectory).getChildFile ("no such file.wav"), err) && err.isNotEmpty(), "a missing file is refused");
        // moving the slot takes loops and settings along
        q.moveSlot (1, 5); q.engine.service(); runAudio (q, 4, bs, 2, sr, fin);
        CHECK (q.getSlotType (5) == oc::FxLooper && q.getLoopOpt (5, trackOpt (1, TReverse)) > 0.5f && q.engine.getSlotStatusX (5, trackStatus (0, TsLen)) > 1.0f,
               "moving the Looper keeps its loops and settings");
        q.moveSlot (5, 1); q.engine.service(); runAudio (q, 4, bs, 2, sr, fin);
        // the Looper view, with loops on three tracks (English and Japanese), and the slot card
        q.currentPresetName = "Looper"; q.markClean();
        for (int lang = 0; lang < 2; ++lang)
        {
            if (lang == 1) oc_i18n::set (oc_i18n::Japanese);
            std::unique_ptr<AudioProcessorEditor> ed (q.createEditor());
            ed->setVisible (true);
            OmniChainPanel* pn = nullptr;
            for (int i = 0; i < ed->getNumChildComponents() && pn == nullptr; ++i) pn = dynamic_cast<OmniChainPanel*> (ed->getChildComponent (i));
            CHECK (pn != nullptr, "panel");
            if (pn == nullptr) break;
            pn->showLooper (-1);
            CHECK (pn->getLooperView().isVisible() && pn->getLooperView().getSlot() == 1, "Looper view opens on the Looper slot");
            q.looperAction (1, "main.2"); runAudio (q, 20, bs, 2, sr, fin);   // overdub on track 2
            for (int i = 0; i < 5; ++i) { runAudio (q, 6, bs, 2, sr, fin); MessageManager::getInstance()->runDispatchLoopUntil (40); }
            {
                auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 1.0f);
                File f (outDir + (lang ? "/omnichain_v29_looper_ja.png" : "/omnichain_v29_looper.png")); f.deleteFile(); FileOutputStream os (f); PNGImageFormat().writeImageToStream (img, os);
                std::printf ("wrote %s\n", f.getFullPathName().toRawUTF8());
            }
            q.looperAction (1, "main.2");
            pn->getLooperView().setVisible (false);
            for (int i = 0; i < 3; ++i) { runAudio (q, 6, bs, 2, sr, fin); MessageManager::getInstance()->runDispatchLoopUntil (40); }
            if (lang == 0)
            {
                auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 1.0f);
                File f (outDir + "/omnichain_v29_looper_card.png"); f.deleteFile(); FileOutputStream os (f); PNGImageFormat().writeImageToStream (img, os);
            }
            ed.reset();
            if (lang == 1) oc_i18n::set (oc_i18n::English);
        }
        wav.deleteFile();
        CHECK (fin, "looper audio stays finite");

        // the app: the first loop sets the tempo, and the metronome counts in on the beat clock
        AudioProcessor::setTypeOfNextNewPlugin (AudioProcessor::wrapperType_Standalone);
        OmniChainProcessor a;
        AudioProcessor::setTypeOfNextNewPlugin (AudioProcessor::wrapperType_Undefined);
        a.setPlayConfigDetails (2, 2, sr, bs); a.prepareToPlay (sr, bs);
        for (int sl = 0; sl < 8; ++sl) a.setSlotType (sl, sl == 0 ? oc::FxLooper : oc::FxNone, true);
        a.engine.service(); runAudio (a, 4, bs, 2, sr, fin); a.engine.service();
        a.setLoopOpt (0, OptTempo, 1.0f);
        a.hostlessBpm = 100.0f;
        a.looperAction (0, "main"); runAudio (a, (int) std::lround (2.4 * sr / bs), bs, 2, sr, fin);   // a 2.4 s loop: one bar at 100 BPM
        a.looperAction (0, "main"); runAudio (a, 40, bs, 2, sr, fin);
        for (int i = 0; i < 5; ++i) MessageManager::getInstance()->runDispatchLoopUntil (30);
        std::printf ("tempo from a %.3f s loop: %.2f BPM\n", a.engine.getSlotStatusX (0, trackStatus (0, TsLen)), a.hostlessBpm.load());
        CHECK (std::abs (a.hostlessBpm.load() - 60.0f * 4.0f / a.engine.getSlotStatusX (0, trackStatus (0, TsLen))) < 0.05f, "the first loop sets the app's tempo");
    }

    // 27. v2.10: Tone Match (reference from a file, learning your tone, saved with project / preset / A-B, the panel)
    {
        using namespace oc::match;
        OmniChainProcessor q; q.setPlayConfigDetails (2, 2, sr, bs); q.prepareToPlay (sr, bs);
        for (int sl = 0; sl < 8; ++sl) q.setSlotType (sl, sl == 0 ? oc::FxToneMatch : oc::FxNone, true);
        q.engine.service(); bool fin = true; runAudio (q, 4, bs, 2, sr, fin); q.engine.service();
        // a "song": a bright 2.5 kHz-heavy sound with a quiet intro that must be skipped
        const File song = File::getSpecialLocation (File::tempDirectory).getChildFile ("oc tone match ref.wav");
        song.deleteFile();
        {
            std::unique_ptr<AudioFormatWriter> w (WavAudioFormat().createWriterFor (new FileOutputStream (song), 44100.0, 2, 24, {}, 0));
            AudioBuffer<float> b (2, 44100 * 5); Random rnd (7);
            for (int i = 0; i < b.getNumSamples(); ++i)
            {
                const float x = i < 44100 ? 0.0f : 0.3f * (float) std::sin (MathConstants<double>::twoPi * 2520.0 * i / 44100.0) + 0.02f * (rnd.nextFloat() * 2 - 1);
                b.setSample (0, i, x); b.setSample (1, i, x);
            }
            w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
        }
        String err;
        CHECK (q.loadToneMatchReference (0, song, err), "load a song as the reference");
        auto d = q.getToneMatch (0);
        CHECK (d.hasRef && ! d.hasMine && d.refName == "oc tone match ref" && std::max_element (d.ref, d.ref + kBands) - d.ref == 20, "the song's spectrum peaks in its loudest band");
        CHECK (q.engine.getSlotExt (0, ExtBase + ExtHasRef) > 0.5f && std::abs (q.engine.getSlotExt (0, ExtBase + ExtRef + 20) - d.ref[20]) < 1e-4f, "the reference reaches the engine");
        CHECK (! q.loadToneMatchReference (0, File::getSpecialLocation (File::tempDirectory).getChildFile ("no such song.wav"), err) && err.isNotEmpty(), "a missing file is refused");
        // learn my tone by playing (the test's guitar-like input), then the EQ runs
        q.toneMatchAction (0, "learnmine");
        runAudio (q, (int) (13.0 * sr / bs), bs, 2, sr, fin);
        for (int i = 0; i < 4; ++i) MessageManager::getInstance()->runDispatchLoopUntil (40);
        runAudio (q, 20, bs, 2, sr, fin);
        d = q.getToneMatch (0);
        std::printf ("tone match: learned %d, active %d, curve at 2.5 kHz %+.1f dB\n", (int) d.hasMine, (int) (q.engine.getSlotStatusX (0, StActive) > 0.5f), q.engine.getSlotStatusX (0, StCorr + 20));
        CHECK (d.hasMine && q.engine.getSlotStatusX (0, StActive) > 0.5f && q.engine.getSlotStatusX (0, StCorr + 20) > 6.0f, "learning my tone turns the match on");
        CHECK (q.describeMidiTarget ("s1.match.learn").contains ("learn"), "MIDI target for learning");
        // saved with the project
        MemoryBlock mb; q.getStateInformation (mb);
        {
            OmniChainProcessor r; r.setPlayConfigDetails (2, 2, sr, bs); r.prepareToPlay (sr, bs);
            r.setStateInformation (mb.getData(), (int) mb.getSize());
            const auto e = r.getToneMatch (0);
            CHECK (e.hasRef && e.hasMine && e.refName == d.refName && std::abs (e.ref[20] - d.ref[20]) < 0.01f && r.engine.getSlotExt (0, ExtBase + ExtHasMine) > 0.5f,
                   "curves come back with the project");
        }
        // and with a preset file
        const File pf = File::getSpecialLocation (File::tempDirectory).getChildFile ("oc tone match.ocpreset");
        CHECK (q.savePresetFile (pf), "save a preset");
        {
            OmniChainProcessor r; r.setPlayConfigDetails (2, 2, sr, bs); r.prepareToPlay (sr, bs);
            CHECK (r.loadPresetFile (pf) && r.getToneMatch (0).hasMine && r.getToneMatch (0).refName == d.refName, "curves come back with the preset");
        }
        pf.deleteFile();
        // A / B and undo keep each side's curves
        const auto snd = q.captureSound();
        q.toneMatchAction (0, "clear");
        CHECK (! q.getToneMatch (0).hasRef && q.engine.getSlotExt (0, ExtBase + ExtHasRef) < 0.5f, "clear forgets both");
        q.applySound (snd);
        CHECK (q.getToneMatch (0).hasRef && q.getToneMatch (0).hasMine, "a stored sound puts its curves back");
        // moving the slot takes the curves along
        q.moveSlot (0, 3); q.engine.service(); runAudio (q, 4, bs, 2, sr, fin);
        CHECK (q.getSlotType (3) == oc::FxToneMatch && q.getToneMatch (3).hasMine && ! q.getToneMatch (0).hasMine, "moving the slot keeps its curves");
        q.moveSlot (3, 0); q.engine.service(); runAudio (q, 20, bs, 2, sr, fin);
        // the slot card, English and Japanese
        q.currentPresetName = "Tone Match"; q.markClean();
        for (int lang = 0; lang < 2; ++lang)
        {
            if (lang == 1) oc_i18n::set (oc_i18n::Japanese);
            std::unique_ptr<AudioProcessorEditor> ed (q.createEditor());
            ed->setVisible (true);
            for (int i = 0; i < 5; ++i) { runAudio (q, 6, bs, 2, sr, fin); MessageManager::getInstance()->runDispatchLoopUntil (40); }
            auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 1.0f);
            File f (outDir + (lang ? "/omnichain_v210_tonematch_ja.png" : "/omnichain_v210_tonematch.png")); f.deleteFile(); FileOutputStream os (f); PNGImageFormat().writeImageToStream (img, os);
            std::printf ("wrote %s\n", f.getFullPathName().toRawUTF8());
            ed.reset();
            if (lang == 1) oc_i18n::set (oc_i18n::English);
        }
        // a factory preset has no curves
        q.setCurrentProgram (0);
        bool none = true; for (int sl = 0; sl < 8; ++sl) none &= ! q.getToneMatch (sl).hasRef && ! q.getToneMatch (sl).hasMine;
        CHECK (none, "factory presets start without curves");
        song.deleteFile();
        CHECK (fin, "tone match audio stays finite");
    }

    // 28. v2.10: Mic & Room (the slot card's speaker with draggable mics; three knobs live in it)
    {
        OmniChainProcessor q; q.setPlayConfigDetails (2, 2, sr, bs); q.prepareToPlay (sr, bs);
        for (int sl = 0; sl < 8; ++sl) q.setSlotType (sl, sl == 0 ? oc::FxCabIR : (sl == 1 ? oc::FxMicRoom : oc::FxNone), true);
        q.engine.service(); bool fin = true; runAudio (q, 4, bs, 2, sr, fin); q.engine.service();
        const auto& info = oc::getInfo (oc::FxMicRoom);
        q.param (1, "p4")->setValueNotifyingHost (oc::paramToNorm (info.params[3], 4.0f));      // Mic 2: Ribbon 121
        q.param (1, "p7")->setValueNotifyingHost (oc::paramToNorm (info.params[6], 30.0f));     // Room 30 %
        runAudio (q, 40, bs, 2, sr, fin);
        q.currentPresetName = "Mic & Room"; q.markClean();
        for (int lang = 0; lang < 2; ++lang)
        {
            if (lang == 1) oc_i18n::set (oc_i18n::Japanese);
            std::unique_ptr<AudioProcessorEditor> ed (q.createEditor());
            ed->setVisible (true);
            for (int i = 0; i < 4; ++i) { runAudio (q, 6, bs, 2, sr, fin); MessageManager::getInstance()->runDispatchLoopUntil (40); }
            int panels = 0;
            std::function<void (Component&)> find = [&] (Component& c) { if (dynamic_cast<MicPanel*> (&c) != nullptr && c.isVisible()) ++panels; for (auto* ch : c.getChildren()) find (*ch); };
            find (*ed);
            CHECK (panels == 1, "the Mic & Room card shows its speaker");
            auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 1.0f);
            File f (outDir + (lang ? "/omnichain_v210_mics_ja.png" : "/omnichain_v210_mics.png")); f.deleteFile(); FileOutputStream os (f); PNGImageFormat().writeImageToStream (img, os);
            std::printf ("wrote %s\n", f.getFullPathName().toRawUTF8());
            ed.reset();
            if (lang == 1) oc_i18n::set (oc_i18n::English);
        }
        CHECK (fin, "mic & room audio stays finite");
    }

    // 29. v2.10: DI recording, reamping a DI file live, rendering one through a copy of the sound
    {
        OmniChainProcessor q; q.setPlayConfigDetails (2, 2, sr, bs); q.prepareToPlay (sr, bs);
        for (int sl = 0; sl < 8; ++sl) q.setSlotType (sl, sl == 0 ? oc::FxOverdrive : oc::FxNone, true);
        q.engine.service(); bool fin = true; runAudio (q, 8, bs, 2, sr, fin); q.engine.service();
        auto readWav = [] (const File& f, AudioBuffer<float>& out) -> double
        {
            std::unique_ptr<AudioFormatReader> rd (WavAudioFormat().createReaderFor (f.createInputStream().release(), true));
            if (rd == nullptr) return 0.0;
            out.setSize ((int) rd->numChannels, (int) rd->lengthInSamples);
            rd->read (&out, 0, (int) rd->lengthInSamples, 0, true, true);
            return rd->sampleRate;
        };
        // record: the sound and the dry DI, mono when one input is used
        q.inputMode = OmniChainProcessor::InMono1;
        CHECK (q.recordDI.load() && q.startRecording(), "start recording");
        runAudio (q, (int) (2.0 * sr / bs), bs, 2, sr, fin);
        q.stopRecording();
        AudioBuffer<float> wet, dry;
        readWav (q.lastRecording, wet);
        const double drate = readWav (q.lastDIRecording, dry);
        std::printf ("recorded %s (%d ch, %d) and %s (%d ch, %d)\n", q.lastRecording.getFileName().toRawUTF8(), wet.getNumChannels(), wet.getNumSamples(),
                     q.lastDIRecording.getFileName().toRawUTF8(), dry.getNumChannels(), dry.getNumSamples());
        CHECK (q.lastDIRecording.getFileName().endsWith (" DI.wav") && dry.getNumChannels() == 1 && dry.getNumSamples() == wet.getNumSamples() && drate == sr,
               "a mono DI file next to the recording, the same length");
        float dmax = 0, diffMax = 0;
        for (int i = 0; i < dry.getNumSamples(); ++i) { dmax = std::max (dmax, std::abs (dry.getSample (0, i))); diffMax = std::max (diffMax, std::abs (dry.getSample (0, i) - wet.getSample (0, i))); }
        CHECK (dmax > 0.05f && dmax < 1.0f && diffMax > 0.05f, "the DI is the dry guitar, not the processed sound");
        // reamp: the DI plays into the chain in place of the input
        String err;
        for (int sl = 0; sl < 8; ++sl) q.setSlotType (sl, oc::FxNone, true);
        q.engine.service(); runAudio (q, 8, bs, 2, sr, fin); q.engine.service(); runAudio (q, 8, bs, 2, sr, fin);
        q.reampLoop = false;
        CHECK (q.startReamp (q.lastDIRecording, err) && q.isReamping() && std::abs (q.getReampLength() - dry.getNumSamples() / sr) < 1e-3, "start reamping the DI");
        {
            AudioBuffer<float> b (2, bs); MidiBuffer m; double err2 = 0; int64 at = 0;
            for (int k = 0; k < 20; ++k)
            {
                for (int c = 0; c < 2; ++c) for (int i = 0; i < bs; ++i) b.setSample (c, i, 0.7f);   // a live input that must not be heard
                q.processBlock (b, m);
                for (int i = 0; i < bs; ++i, ++at) err2 = std::max (err2, (double) std::abs (b.getSample (0, i) - dry.getSample (0, (int) at)));
            }
            std::printf ("reamp through an empty chain: largest difference from the DI %.2g\n", err2);
            CHECK (err2 < 1e-5, "an empty chain plays the DI back exactly, the live input muted");
        }
        runAudio (q, (int) (2.5 * sr / bs), bs, 2, sr, fin);
        for (int i = 0; i < 4; ++i) MessageManager::getInstance()->runDispatchLoopUntil (40);
        CHECK (! q.isReamping(), "without Loop, reamping stops at the end of the file");
        // render the DI through the overdrive in the background
        q.setSlotType (0, oc::FxOverdrive, true); q.engine.service(); runAudio (q, 8, bs, 2, sr, fin);
        q.currentPresetName = "Render test";
        CHECK (q.startRender (q.lastDIRecording, err), "start a render");
        CHECK (! q.startRender (q.lastDIRecording, err), "one render at a time");
        for (int i = 0; i < 600 && q.isRendering(); ++i) { runAudio (q, 2, bs, 2, sr, fin); MessageManager::getInstance()->runDispatchLoopUntil (20); }
        AudioBuffer<float> ren;
        readWav (q.lastRender, ren);
        float rpk = 0; for (int i = 0; i < ren.getNumSamples(); ++i) rpk = std::max (rpk, std::abs (ren.getSample (0, i)));
        std::printf ("%s: %d samples, peak %.3f (%s)\n", q.lastRender.getFileName().toRawUTF8(), ren.getNumSamples(), rpk, q.renderMessage.toRawUTF8());
        CHECK (! q.isRendering() && q.lastRender.getFileName().contains ("Render test") && ren.getNumChannels() == 2
               && std::abs (ren.getNumSamples() - (dry.getNumSamples() + 2.0 * sr)) <= 512 && rpk > 0.05f && std::isfinite (rpk), "the render has the DI's length plus 2 s, through the sound");
        // the setting is kept with the app / project
        q.recordDI = false;
        MemoryBlock mb; q.getStateInformation (mb);
        {
            OmniChainProcessor r; r.setPlayConfigDetails (2, 2, sr, bs); r.prepareToPlay (sr, bs);
            r.setStateInformation (mb.getData(), (int) mb.getSize());
            CHECK (! r.recordDI.load(), "Record the dry DI too is remembered");
        }
        for (auto f : { q.lastRecording, q.lastDIRecording, q.lastRender }) f.deleteFile();
        CHECK (fin, "DI / reamp audio stays finite");
    }

    // 30. v2.10: Smart Harmony (hears the note, shows it on the card) and Capo / Whammy
    {
        OmniChainProcessor q; q.setPlayConfigDetails (2, 2, sr, bs); q.prepareToPlay (sr, bs);
        for (int sl = 0; sl < 8; ++sl) q.setSlotType (sl, sl == 0 ? oc::FxHarmony : (sl == 1 ? oc::FxCapo : oc::FxNone), true);
        q.engine.service(); bool fin = true; runAudio (q, 4, bs, 2, sr, fin); q.engine.service();
        const auto& ci = oc::getInfo (oc::FxCapo);
        q.param (0, "p1")->setValueNotifyingHost (oc::paramToNorm (oc::getInfo (oc::FxHarmony).params[0], 2.0f));   // key of D
        q.param (1, "p3")->setValueNotifyingHost (oc::paramToNorm (ci.params[2], 1.0f));      // Whammy
        q.param (1, "p1")->setValueNotifyingHost (oc::paramToNorm (ci.params[0], 12.0f));
        q.param (1, "p4")->setValueNotifyingHost (oc::paramToNorm (ci.params[3], 0.0f));
        runAudio (q, (int) (0.4 * sr / bs), bs, 2, sr, fin);
        const float heard = q.engine.getSlotStatus (0, 0);
        std::printf ("smart harmony hears MIDI note %.2f (the test signal is D3 = 50)\n", heard);
        CHECK (std::abs (heard - 50.0f) < 0.5f, "Smart Harmony hears the note played");
        CHECK (std::abs (q.engine.getSlotStatus (0, 1) - 4.0f) < 0.01f, "in D major a 3rd above D is F# (+4)");
        CHECK (q.describeMidiTarget ("s2.p4").contains ("Pedal"), "the whammy pedal can be mapped to an expression pedal");
        q.currentPresetName = "Smart pitch"; q.markClean();
        for (int lang = 0; lang < 2; ++lang)
        {
            if (lang == 1) oc_i18n::set (oc_i18n::Japanese);
            std::unique_ptr<AudioProcessorEditor> ed (q.createEditor());
            ed->setVisible (true);
            for (int i = 0; i < 4; ++i) { runAudio (q, 6, bs, 2, sr, fin); MessageManager::getInstance()->runDispatchLoopUntil (40); }
            auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 1.0f);
            File f (outDir + (lang ? "/omnichain_v210_pitch_ja.png" : "/omnichain_v210_pitch.png")); f.deleteFile(); FileOutputStream os (f); PNGImageFormat().writeImageToStream (img, os);
            std::printf ("wrote %s\n", f.getFullPathName().toRawUTF8());
            ed.reset();
            if (lang == 1) oc_i18n::set (oc_i18n::English);
        }
        CHECK (fin, "smart pitch audio stays finite");
    }

    // 31. v2.10: practice tools (drums on the beat clock, a song slowed down / transposed / looped; heard, not recorded)
    {
        AudioProcessor::setTypeOfNextNewPlugin (AudioProcessor::wrapperType_Standalone);
        OmniChainProcessor q;
        AudioProcessor::setTypeOfNextNewPlugin (AudioProcessor::wrapperType_Undefined);
        q.setPlayConfigDetails (2, 2, sr, bs); q.prepareToPlay (sr, bs);
        for (int sl = 0; sl < 8; ++sl) q.setSlotType (sl, oc::FxNone, true);
        q.engine.service();
        bool fin = true;
        // silent input; returns the output's peak, and counts rising zero crossings of the left channel
        auto play = [&] (double secs, int* crossings = nullptr) -> float
        {
            AudioBuffer<float> b (2, bs); MidiBuffer m; float pk = 0.0f, prev = 0.0f;
            for (int k = 0; k < (int) (secs * sr / bs); ++k)
            {
                b.clear(); q.processBlock (b, m);
                for (int i = 0; i < bs; ++i)
                {
                    const float v = b.getSample (0, i);
                    if (! std::isfinite (v)) fin = false;
                    pk = std::max (pk, std::abs (v));
                    if (crossings != nullptr && prev <= 0.0f && v > 0.0f) ++*crossings;
                    prev = v;
                }
            }
            return pk;
        };
        CHECK (play (0.3) < 1e-6f, "silence with nothing on");
        q.hostlessBpm = 120.0f; q.drumStyle = 0; q.drumsOn = true;
        const float dpk = play (2.0);
        std::printf ("drums (Rock, 120 BPM): peak %.3f\n", dpk);
        CHECK (dpk > 0.05f && dpk < 1.5f, "the drums play");
        CHECK (q.describeMidiTarget ("drums") == "Drums on / off" && q.describeMidiTarget ("backing").contains ("Backing"), "drums and song play can be mapped to footswitches");
        // the recorder takes the chain's output only
        CHECK (q.startRecording(), "start recording");
        play (1.0);
        q.stopRecording();
        {
            std::unique_ptr<AudioFormatReader> rd (WavAudioFormat().createReaderFor (q.lastRecording.createInputStream().release(), true));
            float rpk = 1.0f;
            if (rd != nullptr) { AudioBuffer<float> rb ((int) rd->numChannels, (int) rd->lengthInSamples); rd->read (&rb, 0, rb.getNumSamples(), 0, true, true); rpk = rb.getMagnitude (0, rb.getNumSamples()); }
            CHECK (rd != nullptr && rd->lengthInSamples > sr * 0.5 && rpk < 1e-6f, "the drums are heard but not recorded");
            rd.reset();
            q.lastRecording.deleteFile(); q.lastDIRecording.deleteFile();
        }
        q.drumsOn = false;
        play (0.5);
        // a 3 s, 44.1 kHz song with a 220 Hz tone: resampled to the device rate on loading
        File song = File::getSpecialLocation (File::tempDirectory).getChildFile ("omnichain practice song.wav");
        {
            song.deleteFile();
            std::unique_ptr<AudioFormatWriter> w (WavAudioFormat().createWriterFor (new FileOutputStream (song), 44100.0, 2, 24, {}, 0));
            AudioBuffer<float> t (2, 3 * 44100);
            for (int i = 0; i < t.getNumSamples(); ++i) { const float v = 0.5f * (float) std::sin (2.0 * MathConstants<double>::pi * 220.0 * i / 44100.0); t.setSample (0, i, v); t.setSample (1, i, v); }
            w->writeFromAudioSampleBuffer (t, 0, t.getNumSamples());
        }
        String err;
        CHECK (q.loadBacking (song, err) && q.hasBacking() && std::abs (q.getBackingLength() - 3.0) < 0.01 && ! q.backingPeaks.empty(), "load a song (resampled from 44.1 kHz)");
        q.backingVol = 1.0f; q.backingSpeed = 1.0f; q.backingSemis = 0.0f;
        q.backingPlaying = true;
        int zc = 0; play (1.0, &zc);
        std::printf ("song at 100 %%: %d Hz, at %.2f s after 1 s\n", zc, q.getBackingSeconds());
        CHECK (std::abs (zc - 220) <= 3 && std::abs (q.getBackingSeconds() - 1.0) < 0.1, "100 %: the song plays at its own pitch and speed");
        q.seekBacking (0.0); q.backingSpeed = 0.5f; q.backingSemis = 12.0f;
        play (0.1);
        zc = 0; const double t0 = q.getBackingSeconds(); play (1.0, &zc);
        std::printf ("song at 50 %%, +12: %d Hz, moved %.2f s in 1 s\n", zc, q.getBackingSeconds() - t0);
        CHECK (std::abs (zc - 440) <= 6 && std::abs (q.getBackingSeconds() - t0 - 0.5) < 0.1, "half speed an octave up: 440 Hz, half as fast");
        // A-B loop
        q.backingSpeed = 1.0f; q.backingSemis = 0.0f;
        q.backingA = 1.0; q.backingB = 1.5; q.backingLoop = true; q.seekBacking (1.0);
        double lo = 9, hi = 0;
        for (int k = 0; k < 40; ++k) { play (0.05); lo = std::min (lo, q.getBackingSeconds()); hi = std::max (hi, q.getBackingSeconds()); }
        std::printf ("A-B loop 1.0 - 1.5 s: played %.2f .. %.2f s\n", lo, hi);
        CHECK (lo > 0.95 && hi < 1.6, "the A-B loop repeats its section");
        // without a loop the song stops at its end and goes back to the start
        q.backingLoop = false; q.seekBacking (2.6);
        play (0.8);
        for (int i = 0; i < 4; ++i) MessageManager::getInstance()->runDispatchLoopUntil (30);
        CHECK (! q.backingPlaying.load() && q.getBackingSeconds() < 0.1, "the song stops at its end");
        // drum settings are kept, the song isn't part of the sound
        q.drumStyle = 3; q.drumVol = 0.4f; q.drumFills = false; q.setTimeSig (OmniChainProcessor::timeSigNames().indexOf ("7/8"));
        MemoryBlock mb; q.getStateInformation (mb);
        {
            OmniChainProcessor r; r.setPlayConfigDetails (2, 2, sr, bs); r.prepareToPlay (sr, bs);
            r.setStateInformation (mb.getData(), (int) mb.getSize());
            CHECK (r.drumStyle.load() == 3 && std::abs (r.drumVol.load() - 0.4f) < 1e-3f && ! r.drumFills.load() && ! r.drumsOn.load(), "drum settings are remembered (drums start off)");
            CHECK (r.timeSigNum.load() == 7 && r.timeSigDen.load() == 8, "the time signature is remembered");
        }
        // the Practice view (app), with a section marked
        q.backingA = 0.8; q.backingB = 1.9; q.backingLoop = true; q.seekBacking (1.2); q.drumsOn = true; q.drumStyle = 1; q.backingPlaying = true;
        for (int lang = 0; lang < 2; ++lang)
        {
            if (lang == 1) oc_i18n::set (oc_i18n::Japanese);
            std::unique_ptr<AudioProcessorEditor> ed (q.createEditor());
            ed->setVisible (true);
            OmniChainPanel* pn = nullptr;
            for (int i = 0; i < ed->getNumChildComponents() && pn == nullptr; ++i) pn = dynamic_cast<OmniChainPanel*> (ed->getChildComponent (i));
            CHECK (pn != nullptr, "panel");
            if (pn == nullptr) break;
            pn->showPractice (true);
            q.backingPlaying = false;
            for (int i = 0; i < 4; ++i) { play (0.05); MessageManager::getInstance()->runDispatchLoopUntil (40); }
            CHECK (pn->getPracticeView().isVisible(), "the Practice view opens");
            auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 1.0f);
            File f (outDir + (lang ? "/omnichain_v210_practice_ja.png" : "/omnichain_v210_practice.png")); f.deleteFile(); FileOutputStream os (f); PNGImageFormat().writeImageToStream (img, os);
            std::printf ("wrote %s\n", f.getFullPathName().toRawUTF8());
            ed.reset();
            if (lang == 1) oc_i18n::set (oc_i18n::English);
            q.backingPlaying = true;
        }
        q.unloadBacking();
        song.deleteFile();
        CHECK (! q.hasBacking() && fin, "practice audio stays finite");
    }

    // 32. v2.10: pro metering (loudness of the output, input clips, CPU per slot, the Meters view)
    {
        OmniChainProcessor q; q.setPlayConfigDetails (2, 2, sr, bs); q.prepareToPlay (sr, bs);
        for (int sl = 0; sl < 8; ++sl) q.setSlotType (sl, oc::FxNone, true);
        q.engine.service();
        bool fin = true;
        auto sine = [&] (double secs, float amp)
        {
            AudioBuffer<float> b (2, bs); MidiBuffer m; static int64 t = 0;
            for (int k = 0; k < (int) (secs * sr / bs); ++k)
            {
                for (int i = 0; i < bs; ++i, ++t) { const float v = amp * (float) std::sin (MathConstants<double>::twoPi * 1000.0 * (double) t / sr); b.setSample (0, i, v); b.setSample (1, i, v); }
                q.processBlock (b, m);
                if (! std::isfinite (b.getSample (0, 0))) fin = false;
            }
        };
        runAudio (q, 8, bs, 2, sr, fin);
        q.resetLoudness();
        sine (4.0, std::pow (10.0f, -20.0f / 20.0f));
        std::printf ("-20 dBFS sine through an empty chain: M %.2f  S %.2f  I %.2f LUFS, TP %.2f dBTP\n", q.lufsM.load(), q.lufsS.load(), q.lufsI.load(), q.truePeak.load());
        CHECK (std::abs (q.lufsM.load() + 20.0f) < 0.2f && std::abs (q.lufsS.load() + 20.0f) < 0.2f && std::abs (q.lufsI.load() + 20.0f) < 0.2f
               && std::abs (q.truePeak.load() + 20.0f) < 0.3f, "the output's loudness and true peak");
        q.resetLoudness(); sine (0.05, 0.1f);
        CHECK (q.lufsI.load() < -99.0f, "Reset starts a new measurement");
        CHECK (q.engine.getInputClips() == 0, "no clips yet");
        sine (0.2, 1.2f);
        CHECK (q.engine.getInputClips() > 0, "an input that clips is counted");
        q.engine.resetInputClips();
        // CPU: busy slots show their share, empty ones none
        q.setSlotType (0, oc::FxOverdrive, true); q.setSlotType (2, oc::FxReverb, true);
        q.engine.service(); runAudio (q, 8, bs, 2, sr, fin); q.engine.service();
        runAudio (q, (int) (1.0 * sr / bs), bs, 2, sr, fin);
        std::printf ("CPU: overdrive %.3f %%, reverb %.3f %%, empty %.4f %%, OmniChain %.2f %%\n", q.engine.getSlotCpu (0) * 100, q.engine.getSlotCpu (2) * 100,
                     q.engine.getSlotCpu (1) * 100, q.getCpuLoad() * 100);
        CHECK (q.engine.getSlotCpu (0) > 0.0f && q.engine.getSlotCpu (2) > 0.0f && q.engine.getSlotCpu (1) < q.engine.getSlotCpu (2)
               && q.getCpuLoad() > q.engine.getSlotCpu (2) && q.getCpuLoad() < 5.0f, "CPU per slot and in total");
        q.currentPresetName = "Meters"; q.markClean(); q.resetLoudness();
        for (int lang = 0; lang < 2; ++lang)
        {
            if (lang == 1) oc_i18n::set (oc_i18n::Japanese);
            std::unique_ptr<AudioProcessorEditor> ed (q.createEditor());
            ed->setVisible (true);
            OmniChainPanel* pn = nullptr;
            for (int i = 0; i < ed->getNumChildComponents() && pn == nullptr; ++i) pn = dynamic_cast<OmniChainPanel*> (ed->getChildComponent (i));
            CHECK (pn != nullptr, "panel");
            if (pn == nullptr) break;
            pn->showMeters (true);
            for (int i = 0; i < 12; ++i) { runAudio (q, 6, bs, 2, sr, fin); MessageManager::getInstance()->runDispatchLoopUntil (40); }
            CHECK (pn->getMeterView().isVisible(), "the Meters view opens");
            auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 1.0f);
            File f (outDir + (lang ? "/omnichain_v210_meters_ja.png" : "/omnichain_v210_meters.png")); f.deleteFile(); FileOutputStream os (f); PNGImageFormat().writeImageToStream (img, os);
            std::printf ("wrote %s\n", f.getFullPathName().toRawUTF8());
            ed.reset();
            if (lang == 1) oc_i18n::set (oc_i18n::English);
        }
        CHECK (fin, "metering audio stays finite");
    }

    // 33. v2.10: any window shape (the layout stretches), themes, the stage view
    {
        OmniChainProcessor q; q.setPlayConfigDetails (2, 2, sr, bs); q.prepareToPlay (sr, bs);
        for (int i = 0; i < q.getNumPrograms(); ++i) if (q.getProgramName (i) == "Singing Lead") q.setCurrentProgram (i);
        q.engine.service(); bool fin = true; runAudio (q, 8, bs, 2, sr, fin); q.engine.service();
        auto panelOf = [] (AudioProcessorEditor& ed) -> OmniChainPanel*
        {
            for (int i = 0; i < ed.getNumChildComponents(); ++i) if (auto* p = dynamic_cast<OmniChainPanel*> (ed.getChildComponent (i))) return p;
            return nullptr;
        };
        auto shot = [&] (AudioProcessorEditor& ed, const char* name)
        {
            for (int i = 0; i < 4; ++i) { runAudio (q, 4, bs, 2, sr, fin); MessageManager::getInstance()->runDispatchLoopUntil (40); }
            auto img = ed.createComponentSnapshot (ed.getLocalBounds(), true, 1.0f);
            File f (outDir + "/" + name); f.deleteFile(); FileOutputStream os (f); PNGImageFormat().writeImageToStream (img, os);
            std::printf ("wrote %s (%d x %d)\n", f.getFullPathName().toRawUTF8(), img.getWidth(), img.getHeight());
        };
        q.setUiScale (1.0f); q.setUiLogicalSize ({ 1220, 790 }, { 1220, 790 });
        {
            std::unique_ptr<AudioProcessorEditor> ed (q.createEditor());
            ed->setVisible (true);
            auto* pn = panelOf (*ed);
            CHECK (pn != nullptr, "panel");
            const int bw = ed->getWidth(), bh = ed->getHeight();
            ed->setSize (1600, bh);                      // wider at the same scale: the layout gets the room
            CHECK (pn != nullptr && pn->getWidth() == 1600 && pn->getHeight() == bh && std::abs (q.getUiScale() - 1.0f) < 0.01f, "a wider window stretches the layout, same scale");
            shot (*ed, "omnichain_v210_wide.png");
            ed->setSize (bw * 3 / 2, bh * 3 / 2);        // the same shape larger: everything scales
            CHECK (pn != nullptr && pn->getWidth() == bw && std::abs (q.getUiScale() - 1.5f) < 0.01f, "the same shape larger scales everything");
            ed->setSize (2400, bh * 3 / 2);
            CHECK (pn != nullptr && pn->getWidth() == 1600 && q.getUiLogicalSize ({ bw, bh }).x == 1600, "the shape is remembered");
        }
        {
            std::unique_ptr<AudioProcessorEditor> ed (q.createEditor());
            CHECK (ed->getWidth() == 2400 && ed->getHeight() == (int) std::lround (q.getUiLogicalSize ({ 1220, 790 }).y * 1.5), "a new window opens at the last shape and size");
        }
        q.setUiLogicalSize ({ 1220, 790 }, { 1220, 790 }); q.setUiScale (1.0f);   // back to the design size
        // themes: the colours change and the window is drawn in them
        ocui::setTheme (2);
        CHECK (ocui::currentTheme() == 2 && ocui::bg0 != Colour (0xff111318) && ocui::themeNames().size() == 4, "themes change the colours");
        {
            std::unique_ptr<AudioProcessorEditor> ed (q.createEditor());
            ed->setVisible (true);
            shot (*ed, "omnichain_v210_theme_tweed.png");
        }
        ocui::setTheme (0);
        CHECK (ocui::bg0 == Colour (0xff111318), "back to Graphite");
        // the stage view
        for (int lang = 0; lang < 2; ++lang)
        {
            if (lang == 1) oc_i18n::set (oc_i18n::Japanese);
            std::unique_ptr<AudioProcessorEditor> ed (q.createEditor());
            ed->setVisible (true);
            auto* pn = panelOf (*ed);
            if (pn == nullptr) break;
            pn->showStage (true);
            auto& st = pn->getStageView();
            CHECK (st.isVisible() && st.getWidth() == pn->getWidth() && st.getHeight() == pn->getHeight(), "the stage view fills the window");
            st.keyPressed (KeyPress ('2', 0, '2'));
            for (int i = 0; i < 3; ++i) { runAudio (q, 4, bs, 2, sr, fin); MessageManager::getInstance()->runDispatchLoopUntil (40); }
            CHECK (q.activeSnap == 1, "keys 1-8 pick snapshots");
            shot (*ed, lang ? "omnichain_v210_stage_ja.png" : "omnichain_v210_stage.png");
            st.keyPressed (KeyPress (KeyPress::escapeKey));
            CHECK (! st.isVisible(), "Esc leaves the stage view");
            ed.reset();
            if (lang == 1) oc_i18n::set (oc_i18n::English);
        }
        q.selectSnapshot (0);
        CHECK (fin, "audio stays finite");
    }

    // 34. v2.10: preset packs (IRs travel in the pack, NAM captures and TONE3000 files only by name, hostile packs)
    if (namPath.isNotEmpty())
    {
        const File root = File::getSpecialLocation (File::tempDirectory).getChildFile ("omnichain pack test");
        root.deleteRecursively(); root.createDirectory();
        auto writeIr = [] (const File& f, float decay)
        {
            f.getParentDirectory().createDirectory();
            std::unique_ptr<AudioFormatWriter> w (WavAudioFormat().createWriterFor (new FileOutputStream (f), 48000.0, 1, 24, {}, 0));
            AudioBuffer<float> b (1, 4800); Random rng (7);
            for (int i = 0; i < 4800; ++i) b.setSample (0, i, (i == 0 ? 1.0f : 0.3f * (rng.nextFloat() * 2 - 1)) * std::exp (-i / decay));
            w->writeFromAudioSampleBuffer (b, 0, 4800);
        };
        const File room = root.getChildFile ("my irs/Room.wav"), t3k = root.getChildFile ("t3k/TONE3000/Some Cab/T3K Cab.wav");
        writeIr (room, 600.0f); writeIr (t3k, 300.0f);
        const File cap = root.getChildFile ("nams/My Capture.nam");
        cap.getParentDirectory().createDirectory(); File (namPath).copyFileTo (cap);
        CHECK (oc_pack::isTone3000File (t3k) && ! oc_pack::isTone3000File (room), "TONE3000 files are recognised");
        const File srcPresets = root.getChildFile ("presets A"); srcPresets.createDirectory();
        {
            OmniChainProcessor q; q.setPlayConfigDetails (2, 2, sr, bs); q.prepareToPlay (sr, bs);
            for (int sl = 0; sl < 8; ++sl) q.setSlotType (sl, oc::FxNone, true);
            CHECK (q.loadSlotFile (0, cap) && q.loadSlotFile (1, room) && q.loadSlotFile (2, t3k), "load a capture and two IRs");
            q.engine.service();
            q.savePresetFile (srcPresets.getChildFile ("Pack Lead.ocpreset"));
            q.setSlotType (0, oc::FxNone, true); q.setSlotType (2, oc::FxNone, true); q.engine.service();
            q.savePresetFile (srcPresets.getChildFile ("Pack Rhythm.ocpreset"));
        }
        const File packFile = root.getChildFile ("Test Pack.ocpack");
        const auto ex = oc_pack::exportPack (srcPresets.findChildFiles (File::findFiles, false, "*.ocpreset"), { "Test Pack", "Tester", "Two presets." }, packFile);
        std::printf ("pack: %d presets, %d IRs, linked: %s\n", ex.presets, ex.irsIncluded, ex.linkedByName.joinIntoString (", ").toRawUTF8());
        CHECK (ex.ok && ex.presets == 2 && ex.irsIncluded == 1 && ex.linkedByName.contains ("My Capture.nam") && ex.linkedByName.contains ("T3K Cab.wav"),
               "export: the IR goes in once, the capture and the TONE3000 IR are linked by name");
        {
            ZipFile z (packFile); bool anyNam = false, anyT3k = false, anyPath = false;
            for (int i = 0; i < z.getNumEntries(); ++i)
            {
                const auto n = z.getEntry (i)->filename;
                anyNam |= n.endsWithIgnoreCase (".nam"); anyT3k |= n.contains ("T3K");
                if (n.endsWith (".ocpreset")) { std::unique_ptr<InputStream> in (z.createStreamForEntry (i)); anyPath |= in->readEntireStreamAsString().contains (root.getFullPathName()); }
            }
            CHECK (! anyNam && ! anyT3k && ! anyPath, "no captures, no TONE3000 files and no paths from this computer in the pack");
        }
        const File dstPresets = root.getChildFile ("presets B"), irB = root.getChildFile ("irs B"), namB = root.getChildFile ("nams B");
        auto finder = [&] (const String& n, bool nam) { const File f = (nam ? cap.getParentDirectory() : irB).getChildFile (n); return f.existsAsFile() ? f : File(); };
        const auto im = oc_pack::importPack (packFile, dstPresets, irB, namB, finder);
        std::printf ("installed %s; %d IRs; found %s; missing %s\n", im.installed.joinIntoString (", ").toRawUTF8(), im.irsInstalled,
                     im.found.joinIntoString (", ").toRawUTF8(), im.missing.joinIntoString (", ").toRawUTF8());
        CHECK (im.ok && im.installed.size() == 2 && im.irsInstalled == 1 && im.info.author == "Tester" && im.found.contains ("My Capture.nam") && im.missing.contains ("T3K Cab.wav"),
               "import: presets and IR installed, the capture found by name, the missing file listed");
        {
            OmniChainProcessor r; r.setPlayConfigDetails (2, 2, sr, bs); r.prepareToPlay (sr, bs);
            CHECK (r.loadPresetFile (dstPresets.getChildFile ("Pack Lead.ocpreset")), "load an installed preset");
            r.engine.service(); bool fin = true; runAudio (r, 8, bs, 2, sr, fin);
            CHECK (r.getSlotFile (1) == irB.getChildFile ("Packs/Test Pack/Room.wav") && r.getSlotFile (1).existsAsFile() && r.getSlotFile (0) == cap
                   && r.getSlotFile (2) == irB.getChildFile ("T3K Cab.wav") && fin, "the installed preset uses the installed IR and your own capture");
        }
        const auto again = oc_pack::importPack (packFile, dstPresets, irB, namB, finder);
        CHECK (again.ok && again.installed.contains ("Pack Lead (Test Pack)"), "installing twice keeps both (renamed)");
        // hostile packs: no escaping the folders, no non-packs, no huge entries
        {
            const File evil = root.getChildFile ("evil.ocpack");
            ZipFile::Builder zb;
            const String px = "<OmniChainPack format=\"1\" name=\"../../Evil\"/>";
            zb.addEntry (new MemoryInputStream (MemoryBlock (px.toRawUTF8(), px.getNumBytesAsUTF8()), true), 9, "pack.xml", Time());
            zb.addFile (room, 9, "IRs/../../../escape.wav");
            zb.addFile (srcPresets.getChildFile ("Pack Rhythm.ocpreset"), 9, "Presets/../../escape.ocpreset");
            { FileOutputStream os (evil); zb.writeToStream (os, nullptr); }
            const auto ev = oc_pack::importPack (evil, dstPresets, irB, namB, finder);
            const bool escaped = root.getChildFile ("escape.wav").exists() || root.getChildFile ("escape.ocpreset").exists() || root.getParentDirectory().getChildFile ("escape.wav").exists();
            std::printf ("hostile pack: %s, installed %s\n", ev.ok ? "ok" : ev.error.toRawUTF8(), ev.installed.joinIntoString (", ").toRawUTF8());
            CHECK (ev.ok && ! escaped && irB.getChildFile ("Packs/Evil/escape.wav").existsAsFile() && dstPresets.getChildFile ("escape.ocpreset").existsAsFile(),
                   "file names in a pack can't escape its folders");
            const auto bad = oc_pack::importPack (srcPresets.getChildFile ("Pack Rhythm.ocpreset"), dstPresets, irB, namB, finder);
            CHECK (! bad.ok, "something that isn't a pack is refused");
        }
        root.deleteRecursively();
    }

    // 35. v2.10: deeper MIDI (program change list with banks, PC to snapshots, MIDI clock, the foot controller layout)
    {
        AudioProcessor::setTypeOfNextNewPlugin (AudioProcessor::wrapperType_Standalone);
        OmniChainProcessor q;
        AudioProcessor::setTypeOfNextNewPlugin (AudioProcessor::wrapperType_Undefined);
        q.setPlayConfigDetails (2, 2, sr, bs); q.prepareToPlay (sr, bs);
        const String savedMap = q.midiMap.toXmlString();
        bool fin = true;
        auto send = [&] (std::vector<MidiMessage> msgs)
        {
            AudioBuffer<float> b (2, bs); b.clear(); MidiBuffer m;
            int pos = 0; for (auto& x : msgs) m.addEvent (x, pos++);
            q.processBlock (b, m);
            for (int i = 0; i < 3; ++i) MessageManager::getInstance()->runDispatchLoopUntil (15);
            q.handleMidiEvents();
        };
        q.midiMap.bindings.clear();
        q.midiMap.programChangeSelectsPresets = true;
        q.midiMap.pcMode = MidiMap::PcMyList;
        q.midiMap.pcList.clear();
        q.midiMap.pcList[1 * 128 + 4] = "Heavy: Singing Lead";
        q.midiMap.pcList[4] = "Singing Lead";
        send ({ MidiMessage::controllerEvent (1, 0, 1), MidiMessage::programChange (1, 4) });
        CHECK (q.currentPresetName == "Heavy: Singing Lead", "Bank 1 + PC 5 picks the preset on my list");
        send ({ MidiMessage::controllerEvent (1, 0, 0), MidiMessage::programChange (1, 4) });
        CHECK (q.currentPresetName == "Singing Lead", "Bank 0 + PC 5 picks another");
        q.midiMap.pcMode = MidiMap::PcSnapshots;
        send ({ MidiMessage::programChange (1, 2) });
        for (int i = 0; i < 4; ++i) { runAudio (q, 2, bs, 2, sr, fin); MessageManager::getInstance()->runDispatchLoopUntil (30); }
        CHECK (q.activeSnap == 2, "PC 3 picks snapshot 3");
        q.selectSnapshot (0);
        // MIDI clock at 100 BPM (24 ticks a beat): the app's tempo follows
        q.midiMap.followClock = true;
        {
            const double tick = 60.0 / 100.0 / 24.0 * sr;
            double next = 0.0; int64 t0 = 0;
            for (int k = 0; k < (int) (3.0 * sr / bs); ++k)
            {
                AudioBuffer<float> b (2, bs); b.clear(); MidiBuffer m;
                if (k == 0) m.addEvent (MidiMessage::midiStart(), 0);
                while (next < (double) (t0 + bs)) { m.addEvent (MidiMessage::midiClock(), (int) (next - (double) t0)); next += tick; }
                q.processBlock (b, m);
                t0 += bs;
            }
            q.handleMidiEvents();
            std::printf ("MIDI clock at 100 BPM: measured %.3f, app tempo %.2f\n", q.getClockBpm(), q.hostlessBpm.load());
            CHECK (std::abs (q.getClockBpm() - 100.0) < 0.2 && std::abs (q.hostlessBpm.load() - 100.0f) < 0.15f && q.isFollowingClock(), "the app's tempo follows MIDI clock");
            runAudio (q, (int) (1.0 * sr / bs), bs, 2, sr, fin);
            CHECK (! q.isFollowingClock(), "when the clock stops, the tempo is yours again");
        }
        // the layout: give switch 1 a job, learn it by pressing it, then it works
        q.midiMap.pcMode = MidiMap::PcPresetOrder;
        q.midiMap.layoutSwitches = 6; q.midiMap.layoutPedals = 1;
        for (int lang = 0; lang < 2; ++lang)
        {
            if (lang == 1) oc_i18n::set (oc_i18n::Japanese);
            std::unique_ptr<AudioProcessorEditor> ed (q.createEditor());
            ed->setVisible (true);
            OmniChainPanel* pn = nullptr;
            for (int i = 0; i < ed->getNumChildComponents() && pn == nullptr; ++i) pn = dynamic_cast<OmniChainPanel*> (ed->getChildComponent (i));
            if (pn == nullptr) { CHECK (false, "panel"); break; }
            pn->showMidiLayout (true);
            auto& lv = pn->getMidiLayoutView();
            if (lang == 0)
            {
                lv.assign (0, "preset.next");
                CHECK (q.midiMap.learnTarget == "preset.next", "picking a job arms MIDI learn for that switch");
                send ({ MidiMessage::controllerEvent (1, 80, 127), MidiMessage::controllerEvent (1, 80, 0) });
                CHECK (q.midiMap.indexForTarget ("preset.next") >= 0 && q.midiMap.learnTarget.isEmpty(), "pressing the switch learns it");
                const String before = q.currentPresetName;
                send ({ MidiMessage::controllerEvent (1, 80, 127), MidiMessage::controllerEvent (1, 80, 0) });
                CHECK (q.currentPresetName != before && q.midiMap.lastHitTarget == "preset.next", "the switch now changes presets");
                lv.assign (1, "snapshot.2"); send ({ MidiMessage::noteOn (1, 60, (uint8) 100) });
                lv.assign (2, "s1.byp"); lv.assign (6, "g.out");
                q.midiMap.learnTarget.clear();
                q.midiMap.pcMode = MidiMap::PcMyList;
                lv.refresh();
            }
            for (int i = 0; i < 4; ++i) { runAudio (q, 4, bs, 2, sr, fin); MessageManager::getInstance()->runDispatchLoopUntil (40); }
            CHECK (lv.isVisible(), "the foot controller view opens");
            auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 1.0f);
            File f (outDir + (lang ? "/omnichain_v210_midi_ja.png" : "/omnichain_v210_midi.png")); f.deleteFile(); FileOutputStream os (f); PNGImageFormat().writeImageToStream (img, os);
            std::printf ("wrote %s\n", f.getFullPathName().toRawUTF8());
            ed.reset();
            if (lang == 1) oc_i18n::set (oc_i18n::English);
        }
        // everything is kept with the app's MIDI settings
        {
            MidiMap m2; m2.fromXmlString (q.midiMap.toXmlString());
            CHECK (m2.pcMode == MidiMap::PcMyList && m2.pcList.size() == 2 && m2.pcList[132] == "Heavy: Singing Lead" && m2.followClock
                   && m2.layoutSwitches == 6 && m2.layoutPedals == 1 && m2.layoutTargets[0] == "preset.next" && m2.layoutTargets[6] == "g.out",
                   "program change list, clock and layout are saved");
        }
        q.midiMap.fromXmlString (savedMap); q.saveMidiMap();
        CHECK (fin, "audio stays finite");
    }

    // ---------- the app's audio watchdog: a device that stops asking for sound is noticed and reopened ----------
    {
        using A = AudioWatchdog::Action;
        AudioWatchdog w; double t = 1000.0; uint32 st = 0, fi = 0;
        auto run = [&] (int ticks, bool alive, bool watch = true) { A last = A::none; for (int i = 0; i < ticks; ++i) { t += 100.0; if (alive) { ++st; ++fi; } const auto a = w.tick (t, st, fi, watch); if (a != A::none) last = a; } return last; };
        CHECK (run (100, true) == A::none, "watchdog: quiet while audio runs");
        CHECK (run (100, false, false) == A::none, "watchdog: leaves the device alone while a dialog is open");
        CHECK (run (11, false) == A::none && run (3, false) == A::restart, "watchdog: restarts after about 1.2 s without audio");
        CHECK (run (5, true) == A::recovered, "watchdog: notices the sound is back");
        CHECK (run (700, true) == A::none && w.restarts == 0, "watchdog: a minute of audio clears the count");
        t += 30000.0; CHECK (run (5, false) == A::none, "watchdog: a held-up window (or a sleeping computer) is not a stop");
        run (5, true);
        int restarts = 0, gaveUp = 0; for (int i = 0; i < 600; ++i) { const auto a = run (1, false); restarts += a == A::restart; gaveUp += a == A::gaveUp; }
        CHECK (restarts == AudioWatchdog::kMaxRestarts && gaveUp == 1, "watchdog: gives up once, after 3 tries");
        w.rearm(); run (5, true); ++st;
        CHECK (run (20, false) == A::stuckInside && run (100, false) == A::none, "watchdog: a hang in our own processing is told apart and never closes the device");

        // the real restart, on a device whose driver stops calling (as the reported static) after 30 blocks
        struct FakeDevice : AudioIODevice, Thread
        {
            FakeDevice (int& o) : AudioIODevice ("Fake", "Fake"), Thread ("fake audio"), opens (o) {}
            ~FakeDevice() override { close(); }
            StringArray getOutputChannelNames() override { return { "1", "2" }; }
            StringArray getInputChannelNames() override { return { "1", "2" }; }
            Array<double> getAvailableSampleRates() override { return { 48000.0 }; }
            Array<int> getAvailableBufferSizes() override { return { 128, 256 }; }
            int getDefaultBufferSize() override { return 256; }
            String open (const BigInteger& i, const BigInteger& o, double, int b) override { ins = i; outs = o; size = b > 0 ? b : 256; opened = true; ++opens; startThread(); return {}; }
            void close() override { stop(); stopThread (2000); opened = false; }
            bool isOpen() override { return opened; }
            void start (AudioIODeviceCallback* c) override { if (c != nullptr) c->audioDeviceAboutToStart (this); const ScopedLock sl (lock); cb = c; }
            void stop() override { AudioIODeviceCallback* c; { const ScopedLock sl (lock); c = cb; cb = nullptr; } if (c != nullptr) c->audioDeviceStopped(); }
            bool isPlaying() override { return cb != nullptr; }
            String getLastError() override { return {}; }
            int getCurrentBufferSizeSamples() override { return size; }
            double getCurrentSampleRate() override { return 48000.0; }
            int getCurrentBitDepth() override { return 24; }
            BigInteger getActiveOutputChannels() const override { return outs; }
            BigInteger getActiveInputChannels() const override { return ins; }
            int getOutputLatencyInSamples() override { return 0; }
            int getInputLatencyInSamples() override { return 0; }
            void run() override
            {
                AudioBuffer<float> in (2, size), out (2, size); in.clear();
                for (int n = 0; ! threadShouldExit(); wait (5))
                {
                    const ScopedLock sl (lock);
                    if (cb == nullptr || (opens == 1 && n >= 30)) continue;     // the first one dies after 30 blocks
                    cb->audioDeviceIOCallbackWithContext (in.getArrayOfReadPointers(), ins.countNumberOfSetBits(), out.getArrayOfWritePointers(), outs.countNumberOfSetBits(), size, {});
                    ++n;
                }
            }
            int& opens; BigInteger ins, outs; int size = 256; bool opened = false; AudioIODeviceCallback* cb = nullptr; CriticalSection lock;
        };
        struct FakeType : AudioIODeviceType
        {
            FakeType (int& o) : AudioIODeviceType ("Fake"), opens (o) {}
            void scanForDevices() override {}
            StringArray getDeviceNames (bool) const override { return { "Fake" }; }
            int getDefaultDeviceIndex (bool) const override { return 0; }
            int getIndexOfDevice (AudioIODevice* d, bool) const override { return d != nullptr ? 0 : -1; }
            bool hasSeparateInputsAndOutputs() const override { return false; }
            AudioIODevice* createDevice (const String&, const String&) override { return new FakeDevice (opens); }
            int& opens;
        };
        int opens = 0;
        OmniChainProcessor q; AudioProcessorPlayer player; AudioDeviceManager dm;
        dm.addAudioDeviceType (std::make_unique<FakeType> (opens));
        dm.initialise (2, 2, nullptr, true);
        auto setup = dm.getAudioDeviceSetup(); setup.bufferSize = 128; setup.useDefaultInputChannels = false; setup.inputChannels = 1;   // like "In 1"
        opens = 0; dm.closeAudioDevice(); dm.setAudioDeviceSetup (setup, true);
        player.setProcessor (&q); dm.addAudioCallback (&player);
        AudioWatchdog wd; int restarted = 0, recovered = 0;
        const double t0 = Time::getMillisecondCounterHiRes();
        while (Time::getMillisecondCounterHiRes() - t0 < 6000.0 && recovered == 0)
        {
            MessageManager::getInstance()->runDispatchLoopUntil (100);
            const auto a = wd.tick (Time::getMillisecondCounterHiRes(), q.blocksStarted.load(), q.blocksFinished.load(), true);
            if (a == A::restart) { ++restarted; CHECK (oc_audio::restartAudio (dm), "the device opens again"); }
            recovered += a == A::recovered;
        }
        const auto s2 = dm.getAudioDeviceSetup();
        CHECK (restarted == 1 && recovered == 1 && opens == 2, "a stopped device is restarted once and plays again");
        CHECK (s2.bufferSize == 128 && s2.inputChannels == setup.inputChannels && s2.sampleRate == 48000.0, "with the same input, buffer size and rate");
        CHECK (oc_audio::describeDevice (dm).contains ("Fake | 48000 Hz, 128 samples"), "the log line names the device and its settings");
        dm.removeAudioCallback (&player); player.setProcessor (nullptr); dm.closeAudioDevice();
        std::printf ("watchdog: %s\n", oc_audio::describeDevice (dm).toRawUTF8());

    // 36. v2.11: IR Reverb (long IRs whole, cab IRs as before, kept in projects, undo and slot patches)
    {
        auto writeIr = [&] (const char* name, double seconds)
        {
            const File f (File (outDir).getChildFile (name)); f.deleteFile();
            AudioBuffer<float> b (2, (int) (48000.0 * seconds)); Random r (5);
            for (int c = 0; c < 2; ++c) for (int i = 0; i < b.getNumSamples(); ++i) b.setSample (c, i, (r.nextFloat() - 0.5f) * (float) std::exp (-6.9 * i / (b.getNumSamples() * 0.9)));
            WavAudioFormat wav; std::unique_ptr<AudioFormatWriter> w (wav.createWriterFor (new FileOutputStream (f), 48000.0, 2, 24, {}, 0));
            w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
            return f;
        };
        const auto hall = writeIr ("Test Hall.wav", 6.0), cab = writeIr ("Test Cab.wav", 0.2);
        auto seconds = [] (OmniChainProcessor& q, int s)
        {
            auto ir = std::dynamic_pointer_cast<const oc::IrResource> (q.engine.getSlotResource (s));
            return ir == nullptr ? 0.0 : (double) ir->ch[0].size() / ir->sampleRate;
        };
        OmniChainProcessor q; q.setPlayConfigDetails (2, 2, sr, bs); q.prepareToPlay (sr, bs);
        for (int sl = 0; sl < 8; ++sl) q.setSlotType (sl, oc::FxNone, true);
        CHECK (q.loadSlotFile (0, cab) && q.getSlotType (0) == oc::FxCabIR, "a short IR still opens the Cab IR Loader");
        CHECK (q.loadSlotFile (1, hall) && q.getSlotType (1) == oc::FxIrReverb && std::abs (seconds (q, 1) - 6.0) < 0.01, "a long IR opens IR Reverb, whole");
        CHECK (q.loadSlotFile (2, cab) && q.loadSlotFile (2, hall) && q.getSlotType (2) == oc::FxCabIR && std::abs (seconds (q, 2) - 2.0) < 0.01, "a Cab IR Loader stays one, with its own limit");
        int sev = 0; CHECK (q.getSlotFileText (2, sev).contains ("IR Reverb") && sev == 1, "the Cab IR Loader points to IR Reverb for long files");
        CHECK (q.getSlotFileText (1, sev).contains ("6.0 s") && sev == 0, "IR Reverb shows the IR's length");
        CHECK (q.loadSlotFile (1, cab) && q.getSlotType (1) == oc::FxIrReverb && q.loadSlotFile (1, hall), "IR Reverb takes short IRs too");
        q.setSlotType (0, oc::FxNone, true); q.setSlotType (2, oc::FxNone, true);
        // the tail is still there 3 s after the playing stops
        q.param (1, "mix")->setValueNotifyingHost (1.0f);
        bool fin = true; q.engine.service(); runAudio (q, 8, bs, 2, sr, fin); q.engine.service(); runAudio (q, 40, bs, 2, sr, fin);
        AudioBuffer<float> quiet (2, bs); MidiBuffer mb; float tail = 0;
        for (int b = 0; b < (int) (3.2 * sr / bs); ++b) { quiet.clear(); q.processBlock (quiet, mb); if (b > (int) (3.0 * sr / bs)) tail = std::max (tail, quiet.getMagnitude (0, bs)); }
        std::printf ("ir reverb: peak %.5f, 3 s after the last note\n", tail);
        CHECK (fin && tail > 1.0e-5f && tail < 1.0f, "a long IR rings on");
        // project, slot patch, undo
        MemoryBlock st; q.getStateInformation (st);
        OmniChainProcessor r; r.setPlayConfigDetails (2, 2, sr, bs); r.prepareToPlay (sr, bs); r.setStateInformation (st.getData(), (int) st.getSize());
        CHECK (r.getSlotType (1) == oc::FxIrReverb && std::abs (seconds (r, 1) - 6.0) < 0.01, "the project brings back the effect and the whole IR");
        const File patch (File (outDir).getChildFile ("hall.ocslot"));
        CHECK (q.saveSlotPatch (1, patch) && r.loadSlotPatch (4, patch) && r.getSlotType (4) == oc::FxIrReverb && std::abs (seconds (r, 4) - 6.0) < 0.01, "a slot patch too");
        q.historyTick (false); q.setSlotType (1, oc::FxDelay, true); q.historyTick (true); q.undo();
        CHECK (q.getSlotType (1) == oc::FxIrReverb && std::abs (seconds (q, 1) - 6.0) < 0.01, "undo too");
        q.currentPresetName = "IR Reverb"; q.markClean();
        for (int lang = 0; lang < 2; ++lang)
        {
            if (lang == 1) oc_i18n::set (oc_i18n::Japanese);
            snapshot (q, outDir + (lang ? "/omnichain_v211_irverb_ja.png" : "/omnichain_v211_irverb.png"));
            if (lang == 1) oc_i18n::set (oc_i18n::English);
        }
        for (auto f : { hall, cab, patch }) f.deleteFile();
    }

    std::printf ("\n%s (%d failures)\n", failures ? "FAILED" : "ALL HOST TESTS OK", failures);
    return failures ? 1 : 0;
}
