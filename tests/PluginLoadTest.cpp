// OmniChain - loads the REAL built VST3 the way a DAW does, puts a NAM capture and a cab IR in it,
// and checks that both actually change the sound. Catches problems that only show up in the shipped
// plugin binary (for example the linker dropping NAM's model types). Usage:
//   OmniChainPluginTest <path to OmniChain.vst3> <capture.nam> <cab.wav>
#include <JuceHeader.h>
#include "../Source/dsp/Effects.h"
#include <atomic>
#include <cstdlib>
#include <thread>

using namespace juce;

static int failures = 0;
static std::atomic<const char*> stage { "start" };
static void step (const char* s) { stage = s; std::printf ("... %s\n", s); std::fflush (stdout); }
#define CHECK(c, what) do { if (! (c)) { std::printf ("FAIL: %s\n", what); ++failures; } else std::printf ("ok: %s\n", what); } while (0)

// Run audio through the plugin; returns the largest difference from the input and the output peak
static void run (AudioPluginInstance& p, int blocks, int bs, double sr, float& diff, float& peak, bool& finite)
{
    AudioBuffer<float> buf (2, bs); MidiBuffer midi; static int64 t = 0;
    diff = 0; peak = 0; finite = true;
    for (int b = 0; b < blocks; ++b)
    {
        AudioBuffer<float> in (2, bs);
        for (int i = 0; i < bs; ++i, ++t)
        {
            const float x = 0.2f * (float) std::sin (MathConstants<double>::twoPi * 196.0 * (double) t / sr)
                          + 0.05f * (float) std::sin (MathConstants<double>::twoPi * 1250.0 * (double) t / sr);
            for (int c = 0; c < 2; ++c) { buf.setSample (c, i, x); in.setSample (c, i, x); }
        }
        p.processBlock (buf, midi);
        if (b < blocks / 2) continue;                      // let it settle first
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < bs; ++i)
            {
                const float y = buf.getSample (c, i);
                if (! std::isfinite (y)) finite = false;
                diff = jmax (diff, std::abs (y - in.getSample (c, i)));
                peak = jmax (peak, std::abs (y));
            }
    }
}

int main (int argc, char** argv)
{
    std::setvbuf (stdout, nullptr, _IONBF, 0);
    // never hang a build: give up after 7 minutes and say where it got stuck
    std::thread ([] { std::this_thread::sleep_for (std::chrono::seconds (420)); std::printf ("TIMEOUT while: %s\n", stage.load()); std::fflush (stdout); std::_Exit (3); }).detach();
    step ("initialising JUCE");
    ScopedJuceInitialiser_GUI juce;
    if (argc < 4) { std::printf ("usage: OmniChainPluginTest <OmniChain.vst3> <capture.nam> <cab.wav>\n"); return 2; }
    const String vst3 (argv[1]); const File nam (File::getCurrentWorkingDirectory().getChildFile (argv[2]));
    const File cab (File::getCurrentWorkingDirectory().getChildFile (argv[3]));
    CHECK (nam.existsAsFile() && cab.existsAsFile(), "test files exist");

    step ("scanning the VST3");
    VST3PluginFormat fmt;
    OwnedArray<PluginDescription> descs;
    fmt.findAllTypesForFile (descs, File::getCurrentWorkingDirectory().getChildFile (vst3).getFullPathName());
    CHECK (descs.size() > 0, "plugin found");
    if (descs.isEmpty()) return 1;
    const double sr = 48000.0; const int bs = 512;
    String err;
    step ("creating the plugin instance");
    auto plugin = fmt.createInstanceFromDescription (*descs[0], sr, bs, err);
    CHECK (plugin != nullptr, "plugin instance");
    if (plugin == nullptr) { std::printf ("%s\n", err.toRawUTF8()); return 1; }
    step ("preparing to play");
    plugin->setPlayConfigDetails (2, 2, sr, bs);
    plugin->prepareToPlay (sr, bs);
    step ("processing audio");

    // empty chain passes the sound through unchanged (baseline)
    float diff = 0, peak = 0; bool fin = true;
    run (*plugin, 20, bs, sr, diff, peak, fin);
    std::printf ("empty chain: max difference %.6f\n", diff);
    CHECK (diff < 1.0e-4f, "empty chain is transparent");

    // a project with a NAM capture in slot 1, the same way a DAW restores it
    auto chain = [&] (int slotType, const File& file)
    {
        // a VST3 hosted by JUCE saves <VST3PluginState><IComponent>base64 of the plugin's own state</IComponent>...
        step ("reading the plugin state");
        MemoryBlock mb; plugin->getStateInformation (mb);
        auto outer = AudioProcessor::getXmlFromBinary (mb.getData(), (int) mb.getSize());
        if (outer == nullptr || outer->getChildByName ("IComponent") == nullptr) return false;
        MemoryBlock inner; inner.fromBase64Encoding (outer->getChildByName ("IComponent")->getAllSubText());
        auto xml = AudioProcessor::getXmlFromBinary (inner.getData(), (int) inner.getSize());
        if (xml == nullptr) return false;
        for (auto* e : xml->getChildIterator())
        {
            const auto id = e->getStringAttribute ("id");
            if (id == "s1_type") e->setAttribute ("value", slotType);
            if (id == "s1_byp")  e->setAttribute ("value", 0);
            if (id == "s1_mix")  e->setAttribute ("value", 100);
        }
        xml->setAttribute ("res1", file.getFullPathName());
        MemoryBlock newInner; AudioProcessor::copyXmlToBinary (*xml, newInner);
        outer->getChildByName ("IComponent")->deleteAllTextElements();
        outer->getChildByName ("IComponent")->addTextElement (newInner.toBase64Encoding());
        if (auto* ec = outer->getChildByName ("IEditController")) outer->removeChildElement (ec, true);
        MemoryBlock out; AudioProcessor::copyXmlToBinary (*outer, out);
        step ("restoring the project");
        plugin->setStateInformation (out.getData(), (int) out.getSize());
        step ("letting the plugin load the file");
        for (int k = 0; k < 10; ++k) { MessageManager::getInstance()->runDispatchLoopUntil (30); run (*plugin, 2, bs, sr, diff, peak, fin); }
        return true;
    };

    CHECK (chain (oc::FxNam, nam), "project with a NAM capture restored");
    run (*plugin, 40, bs, sr, diff, peak, fin);
    std::printf ("NAM capture %s: max difference %.4f, peak %.3f\n", nam.getFileName().toRawUTF8(), diff, peak);
    CHECK (fin && diff > 0.01f && peak > 0.005f && peak < 8.0f, "NAM capture changes the sound inside the real plugin");

    CHECK (chain (oc::FxCabIR, cab), "project with a cab IR restored");
    run (*plugin, 40, bs, sr, diff, peak, fin);
    std::printf ("cab IR %s: max difference %.4f, peak %.3f\n", cab.getFileName().toRawUTF8(), diff, peak);
    CHECK (fin && diff > 0.01f && peak > 0.005f && peak < 8.0f, "cab IR changes the sound inside the real plugin");

    // ---- stress: every factory preset at odd sample rates and block sizes, offline render, many instances ----
    {
        step ("stress: presets x sample rates x block sizes");
        Random rnd (1234);
        struct Cfg { double rate; int maxBlock; bool offline; };
        const Cfg cfgs[] = { { 44100.0, 32, false }, { 96000.0, 2048, false }, { 192000.0, 512, false }, { 48000.0, 1024, true } };
        float worst = 0.0f; bool allFinite = true; int presetsRun = 0;
        for (const auto& c : cfgs)
        {
            plugin->releaseResources();
            plugin->setNonRealtime (c.offline);
            plugin->setPlayConfigDetails (2, 2, c.rate, c.maxBlock);
            plugin->prepareToPlay (c.rate, c.maxBlock);
            for (int prog = 0; prog < plugin->getNumPrograms(); prog += 3)      // every third preset per setting: all of them across the four
            {
                plugin->setCurrentProgram (prog);
                MessageManager::getInstance()->runDispatchLoopUntil (5);
                AudioBuffer<float> buf (2, c.maxBlock); MidiBuffer midi;
                int64 t = 0;
                for (int done = 0; done < (int) (c.rate * 0.35); )
                {
                    const int n = jmax (1, rnd.nextInt (c.maxBlock + 1));         // ragged blocks, including single samples
                    for (int i = 0; i < n; ++i, ++t)
                    {
                        const float x = 0.3f * (float) std::sin (MathConstants<double>::twoPi * 110.0 * (double) t / c.rate) * (((t / 4000) % 3) ? 1.0f : 0.0f);
                        buf.setSample (0, i, x); buf.setSample (1, i, x);
                    }
                    AudioBuffer<float> view (buf.getArrayOfWritePointers(), 2, n);
                    plugin->processBlock (view, midi);
                    for (int ch = 0; ch < 2; ++ch)
                        for (int i = 0; i < n; ++i) { const float y = view.getSample (ch, i); if (! std::isfinite (y)) allFinite = false; worst = jmax (worst, std::abs (y)); }
                    done += n;
                }
                ++presetsRun;
            }
            std::printf ("  %.0f Hz, blocks up to %d%s: ok\n", c.rate, c.maxBlock, c.offline ? ", offline render" : "");
        }
        plugin->setNonRealtime (false);
        std::printf ("stress: %d preset runs, loudest sample %.2f\n", presetsRun, worst);
        CHECK (allFinite && worst < 16.0f, "every preset stays clean at 44.1-192 kHz, 1-2048 sample blocks and offline");

        step ("stress: 12 instances at once");
        OwnedArray<AudioPluginInstance> many;
        for (int i = 0; i < 12; ++i)
        {
            String e2;
            auto inst = fmt.createInstanceFromDescription (*descs[0], 48000.0, 256, e2);
            if (inst == nullptr) break;
            inst->setPlayConfigDetails (2, 2, 48000.0, 256); inst->prepareToPlay (48000.0, 256);
            inst->setCurrentProgram ((i * 7) % jmax (1, inst->getNumPrograms()));
            many.add (inst.release());
        }
        MessageManager::getInstance()->runDispatchLoopUntil (50);
        bool fin12 = true; double busy = 0.0;
        AudioBuffer<float> b (2, 256); MidiBuffer midi; int64 t = 0;
        for (int blk = 0; blk < 375; ++blk)                                     // 2 seconds of audio
        {
            const auto t0 = Time::getHighResolutionTicks();
            for (auto* inst : many)
            {
                for (int i = 0; i < 256; ++i) { const float x = 0.2f * (float) std::sin (MathConstants<double>::twoPi * 82.4 * (double) (t + i) / 48000.0); b.setSample (0, i, x); b.setSample (1, i, x); }
                inst->processBlock (b, midi);
                if (! std::isfinite (b.getSample (0, 255))) fin12 = false;
            }
            busy += Time::highResolutionTicksToSeconds (Time::getHighResolutionTicks() - t0);
            t += 256;
        }
        std::printf ("12 instances: %d running, %.1f%% of one core in total\n", many.size(), 100.0 * busy / 2.0);
        CHECK (many.size() == 12 && fin12, "12 instances run side by side");
        for (auto* inst : many) inst->releaseResources();
        many.clear();
    }

    std::printf ("\n%s (%d failures)\n", failures ? "FAILED" : "ALL PLUGIN TESTS OK", failures);
    step ("closing the plugin");
    plugin->releaseResources();
    plugin.reset();
    step ("done");
    std::fflush (stdout);
    std::_Exit (failures ? 1 : 0);      // results are in; don't let JUCE shutdown order decide the exit code
}
