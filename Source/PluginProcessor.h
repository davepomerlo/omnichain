#pragma once
#include <JuceHeader.h>
#include "MidiMap.h"
#include "dsp/Engine.h"
#include "dsp/Looper.h"
#include "dsp/ToneMatch.h"
#include "dsp/Practice.h"
#include "dsp/Meters.h"
#include "Presets.h"
#include "Tone3000.h"

// "OmniChain MIDI" is the macOS Audio Unit that Logic Pro and MainStage list as a MIDI-controlled effect (aumf).
// It is built with MIDI input, so footswitch / pedal mapping works there just as in the standalone app.
// Every other plugin build takes no MIDI.
#if defined (JucePlugin_WantsMidiInput) && JucePlugin_WantsMidiInput
 constexpr bool kMidiControl = true;
#else
 constexpr bool kMidiControl = false;
#endif

class OmniChainProcessor : public juce::AudioProcessor, private juce::Timer
{
public:
    OmniChainProcessor();
    ~OmniChainProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return usesMidi(); }   // footswitches in the app and in OmniChain MIDI; other plugins stay audio-only
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 10.0; }

    int getNumPrograms() override;
    int getCurrentProgram() override { return currentProgram; }
    void setCurrentProgram (int index) override;
    const juce::String getProgramName (int index) override;
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    // ---- slot editing helpers (message thread) ----
    static juce::String pid (int slot, const juce::String& what) { return "s" + juce::String (slot + 1) + "_" + what; }
    juce::RangedAudioParameter* param (int slot, const juce::String& what) { return apvts.getParameter (pid (slot, what)); }
    int getSlotType (int slot) const;
    void setSlotType (int slot, int type, bool applyDefaults);
    void resetSlotParams (int slot);
    void moveSlot (int from, int to);
    void copySlot (int from, int to);
    void applyPreset (const PresetDef& p);
    bool loadPresetFile (const juce::File& f);
    bool savePresetFile (const juce::File& f);
    static juce::File getUserPresetFolder();

    // ---- easy patch management ----
    juce::File userPresetFile (const juce::String& name) const { return getUserPresetFolder().getChildFile (juce::File::createLegalFileName (name.trim()) + ".ocpreset"); }
    bool saveUserPreset (const juce::String& name) { return savePresetFile (userPresetFile (name)); }
    double paramChecksum() const;
    void markClean() { cleanChecksum = paramChecksum(); }
    bool isModified() const { return std::abs (paramChecksum() - cleanChecksum) > 1.0e-6; }
    // single-effect patches (one slot's effect + settings + file), sorted into a folder per effect
    static juce::File getSlotPatchRoot();
    static juce::File getSlotPatchFolder (int type);
    bool saveSlotPatch (int slot, const juce::File& f);
    bool loadSlotPatch (int slot, const juce::File& f);
    // window size (saved with the project, and remembered as the default for new windows)
    float getUiScale();
    void setUiScale (float s);
    // the window's shape (v2.10): its size at 100 %, at least the design size; the layout stretches to fill it
    juce::Point<int> getUiLogicalSize (juce::Point<int> design);
    void setUiLogicalSize (juce::Point<int> design, juce::Point<int> size);

    // ---- file-based slots (Cab IR / NAM) ----
    static bool isIrFile (const juce::File& f)  { return f.hasFileExtension ("wav;aif;aiff;flac"); }
    static bool isNamFile (const juce::File& f) { return f.hasFileExtension ("nam"); }
    bool loadSlotFile (int slot, const juce::File& f);          // sets the slot type if needed
    // loadSlotFile for a file the player picked: a bass cabinet IR also lowers the Cab IR Loader's Low Cut (still at its
    // 70 Hz default) to 35 Hz so a bass keeps its fundamentals; a guitar IR afterwards puts it back.
    bool loadSlotFileFromUser (int slot, const juce::File& f);
    static bool looksLikeBassCab (const juce::File& f);
    void stepSlotFile (int slot, int delta);                    // next / previous file in the same folder
    juce::File getSlotFile (int slot) const;
    juce::File getSlotFileB (int slot) const;                   // Cab IR Loader: second IR blended with the first
    bool loadSlotFileB (int slot, const juce::File& f);
    void clearSlotFileB (int slot);
    juce::String getSlotFileText (int slot, int& severity);     // severity: 0 ok, 1 warning, 2 error
    static juce::File getContentFolder (bool nam);
    static juce::File getLibraryFolder();                       // factory NAM captures + IRs ({} if not installed)
    static juce::Array<juce::File> getLibrarySearchPlaces();
    static bool installLibrary (const juce::File& zipOrFolder, juce::String& message, const juce::File& destParent = {});
    static juce::File findLibraryZip();
    void reloadMissingFiles();
    static juce::File resolveLibraryFile (const juce::File& saved);
    static juce::File savedPathToFile (const juce::String& stored);
    static juce::String portablePath (const juce::File& f);   // library files as "OmniChain Library/..."
    static bool getNamLight();                                  // run NAM A2 captures at their Lite size (less CPU)
    void setNamLight (bool on);
    static juce::Array<juce::File> importToneFiles (const juce::Array<juce::File>& files, bool nam);   // .nam / .wav / .zip
    // offline-first downloads inbox: new captures / IRs you downloaded by hand (Downloads folder by default)
    static juce::File getInboxFolder();
    // preset packs (v2.10): a NAM capture or IR with this file name in your folders or the factory library, or {}
    static juce::File findResourceByName (const juce::String& fileName, bool nam);
    static void setInboxFolder (const juce::File& dir);
    static juce::Array<juce::File> findNewDownloads();
    static void markDownloadsSeen (const juce::Array<juce::File>& files);
    static juce::Array<juce::File> importDownloads (const juce::Array<juce::File>& files);
    juce::File lastFileFolder;
    // optional "Pick a tone on TONE3000" (browser sign-in, downloads into your Documents folders); idle unless used
    oc_t3k::Picker& getTone3000() { if (tone3000 == nullptr) tone3000 = std::make_unique<oc_t3k::Picker>(); return *tone3000; }

    // ---- standalone-app helpers (also harmless inside a DAW) ----
    bool isStandalone() const { return wrapperType == wrapperType_Standalone; }
    bool usesMidi() const { return isStandalone() || kMidiControl; }   // footswitch / pedal mapping is on
    std::atomic<float> hostlessBpm { 120.0f };   // tempo used when the host gives none (standalone app)
    std::atomic<bool> hostHasTempo { false };
    std::atomic<int> quality { 3 };               // 0 Eco, 1 High, 2 Ultra, 3 Auto (High live, Ultra when rendering)
    // Which input channels feed the chain. A guitar in input 1 of a 2-input interface must reach both ears,
    // and the empty input 2 (just hiss) must not. Saved with the project / app, never with presets.
    enum InputMode { InMono1 = 0, InMono2, InMonoMix, InStereo, NumInputModes };
    std::atomic<int> inputMode { InMono1 };
    static juce::String inputModeName (int mode);
    // Stereo input with sound on one side only for a few seconds (a guitar in input 1, nothing in input 2): 1 = only
    // input 1 / left, 2 = only input 2 / right. The editor offers to switch to that input in both ears.
    std::atomic<int> oneSidedInput { 0 };
    std::atomic<juce::uint32> blocksStarted { 0 }, blocksFinished { 0 };   // heartbeat for the app's AudioWatchdog
    std::atomic<int> badOutputBlocks { 0 };       // blocks where NaN / runaway audio was removed at the output (tests, diagnosis)
    void finalSafety (juce::AudioBuffer<float>& buffer, int n, int numOut);
    std::atomic<bool> oneSidedDismissed { false };

    // ---- MIDI footswitches / pedals (standalone app and OmniChain MIDI) ----
    MidiMap midiMap;
    juce::String describeMidiTarget (const juce::String& target);
    void startMidiLearn (const juce::String& target);
    void forgetMidi (const juce::String& target);
    void saveMidiMap();
    void loadMidiMap();
    void handleMidiEvents();                      // message thread
    bool loadPresetByName (const juce::String& name);   // factory or yours
    bool isFollowingClock() const;                // MIDI clock is coming in and sets the tempo
    double getClockBpm() const { return clockBpm.load(); }
    void stepPreset (int delta);                  // next / previous in the preset list (factory, then yours)
    void tapTempo (double nowMs);
    static juce::String getGlobalSetting (const juce::String& key);
    static void setGlobalSetting (const juce::String& key, const juce::String& value);
    std::atomic<float> currentBpm { 120.0f };     // tempo of the last audio block (DAW or app)

    // ---- delay helpers ----
    float tapDelay (int slot, double nowMs = 0.0);   // returns the tapped interval in ms (0 until two taps)
    bool setDelayFromText (int slot, const juce::String& text);   // "375 ms", "1.2 s", "1/8D", "92.5 bpm"
    void setTwist (int slot, bool on) { engine.sendCommand (slot, on ? 1 : 2); }
    bool getTrails() const { return engine.trails.load(); }
    void setTrails (bool on);                    // delays / reverbs keep ringing after bypass

    // ---- snapshots: 8 variations of the knobs in one preset, switched gaplessly (Snapshot parameter is automatable) ----
    static constexpr int kNumSnaps = 8;
    int activeSnap = 0;
    void selectSnapshot (int i);                 // 0..7: from buttons / footswitches
    bool snapshotUsed (int i);
    juce::String getSnapshotName (int i);
    void setSnapshotName (int i, const juce::String& name);
    void storeSnapshot (int i);
    void clearSnapshots();

    // ---- parallel routing: slots [split, merge) run as paths A and B, then merge (stored in the state, saved in presets) ----
    // xoverHz > 0: split by frequency (path A = lows below it, path B = highs) instead of giving both paths everything
    struct Routing { bool parallel = false; int split = 0, merge = 4; juce::uint32 lanes = 0b1100; float levelA = -3.0f, levelB = -3.0f, panA = 0.0f, panB = 0.0f, xoverHz = 0.0f; };
    static constexpr float kXoverMinHz = 40.0f, kXoverMaxHz = 2000.0f;
    Routing getRouting() const;
    void setRouting (const Routing& r);
    void pushRoutingToEngine();

    // ---- modulation: 4 modulators (LFO, envelope, 8 steps, random), each moving up to 2 knobs (stored in the state) ----
    struct ModDef
    {
        int source = 0, shape = 0, sync = 0;          // source: 0 off, 1 LFO, 2 envelope, 3 steps, 4 random; sync 0 = Hz, else 1 + division
        float rateHz = 1.0f, attackMs = 10.0f, releaseMs = 250.0f, sens = 0.5f;
        float steps[8] = { 1.0f, 0.0f, 0.5f, 0.0f, 0.75f, 0.0f, 0.25f, 0.0f };
        int tSlot[2] = { -1, -1 }, tKnob[2] = { 0, 0 };
        float depth[2] = { 0.5f, 0.5f };              // -1..1 of the knob's range
    };
    ModDef getMod (int i) const;
    void setMod (int i, const ModDef& d);
    void pushModsToEngine();
    void clearMods();
    juce::String describeModTarget (int slot, int knob);   // "2 Chorus: Rate"
    static const char* const kModSources[5];
    static const char* const kModShapes[5];

    // ---- undo / redo and A/B compare: snapshots of the whole sound (knobs, effects, files) ----
    // Looper (v2.9). Settings per slot (oc::loop::Opt): kept with the project and the app, not in presets or snapshots.
    float getLoopOpt (int slot, int k) const;
    void setLoopOpt (int slot, int k, float v);
    // Buttons, MIDI and the Live view share these names: main, play, stop, rec, dub, undo, redo, clear, x2, half,
    // retrig, reverse, mute, speed, oneshot (each with ".N" for track N, else the selected track), select.N, next, prev,
    // stopall, playall, toggleall, clearall
    void looperAction (int slot, const juce::String& action);
    static juce::String describeLooperAction (const juce::String& action);
    int findLooperSlot() const;                  // first slot holding a Looper, -1 if none
    // save a track as a 24-bit WAV / load an audio file into a track: the copying happens on the audio thread in
    // slices, then serviceLoopTransfers() (the timer) writes the file. loopMessage tells the Looper view how it went.
    bool exportLoopTrack (int slot, int track, const juce::File& wav);
    bool importLoopTrack (int slot, int track, const juce::File& audio, juce::String& error);
    int exportAllLoops (int slot, const juce::File& folder);   // every track that has a loop; returns how many
    static juce::File getLoopsFolder();
    void serviceLoopTransfers();
    bool loopTransfersPending() const { return ! loopJobs.empty(); }
    juce::String loopMessage; int loopMessageSerial = 0;
    juce::File lastLoopFile;

    // Tone Match (v2.10). Its measured curves are state properties "matchN" (and the reference's name "matchNameN"),
    // so they travel with the project, presets, A/B and undo.
    struct ToneMatchData { bool hasRef = false, hasMine = false; float ref[oc::match::kBands] = {}, mine[oc::match::kBands] = {}; juce::String refName; };
    ToneMatchData getToneMatch (int slot) const;
    void setToneMatch (int slot, const ToneMatchData& d);
    // learnmine, learnref, finish, cancel, clearref, clearmine
    void toneMatchAction (int slot, const juce::String& action);
    // measures an audio file (a song, a recording of a tone you like) as the reference
    bool loadToneMatchReference (int slot, const juce::File& audio, juce::String& error);
    static juce::String encodeToneMatch (const ToneMatchData& d);
    static ToneMatchData decodeToneMatch (const juce::String& s);

    juce::ValueTree captureSound();
    void applySound (const juce::ValueTree& snapshot);
    void historyTick (bool userEdit = true);     // message thread: records a step once an edit has settled
    bool canUndo() const { return ! undoStack.empty(); }
    bool canRedo() const { return ! redoStack.empty(); }
    int undoDepth() const { return (int) undoStack.size(); }
    void undo();
    void redo();
    int abActive = 0;                            // 0 = A, 1 = B
    void switchAB (int which);
    void copyABToOther();
    bool abHasOther() const { return abSlots[1 - abActive].isValid(); }
    std::atomic<bool> metronomeOn { false };
    std::atomic<float> metronomeVol { 0.5f };
    std::atomic<bool> tunerOn { false };
    void copyTunerInput (float* dest, int n) const;  // newest n mono input samples (message thread)
    bool startRecording();
    void stopRecording();
    bool isRecording() const { return activeWriter.load() != nullptr; }
    double getRecordingSeconds() const { return getSampleRate() > 0 ? (double) recordedSamples.load() / getSampleRate() : 0.0; }
    juce::File lastRecording;
    static juce::File getRecordingsFolder();

    // DI recording and reamping (v2.10). Record also writes the dry input ("... DI.wav") so the part can be played
    // through another sound later: reamping plays a DI file into the chain in place of the input (you hear it and can
    // tweak while it loops), and rendering runs a DI file through a copy of the current sound to a WAV in the background.
    std::atomic<bool> recordDI { true };
    juce::File lastDIRecording;
    bool startReamp (const juce::File& di, juce::String& error);
    void stopReamp();
    bool isReamping() const { return reampActive.load() != nullptr; }
    double getReampSeconds() const;
    double getReampLength() const;
    std::atomic<bool> reampLoop { true };
    bool startRender (const juce::File& di, juce::String& error);
    bool isRendering() const { return renderer != nullptr; }
    float getRenderProgress() const;
    juce::String renderMessage; int renderSerial = 0;
    juce::File lastRender;
    void serviceRender();

    // Practice tools (v2.10): a drum machine on the beat clock and a backing-track player that slows a song down or
    // changes its key, with an A-B loop. Both are mixed in after the recorder, like the metronome: heard, not recorded.
    std::atomic<bool> drumsOn { false }, drumFills { true };
    std::atomic<int> drumStyle { 0 };
    std::atomic<float> drumVol { 0.6f };
    static juce::StringArray drumStyleNames();
    // the app's time signature (a DAW's own wins in the plugin): drums, metronome and the looper's bars follow it
    std::atomic<int> timeSigNum { 4 }, timeSigDen { 4 };
    static juce::StringArray timeSigNames();
    int timeSigIndex() const;           // in timeSigNames(), -1 if none
    void setTimeSig (int index);
    bool loadBacking (const juce::File& f, juce::String& error);
    void unloadBacking();
    bool hasBacking() const { return backingActive.load() != nullptr; }
    juce::File backingFile;
    std::vector<float> backingPeaks;              // for the waveform: max |sample| per 1/200 s
    std::atomic<bool> backingPlaying { false }, backingLoop { false };
    std::atomic<float> backingSpeed { 1.0f }, backingSemis { 0.0f }, backingVol { 0.8f };
    std::atomic<double> backingA { 0.0 }, backingB { 0.0 };   // A-B loop, seconds (B <= A: loop the whole song)
    void seekBacking (double seconds) { backingSeek.store (juce::jmax (0.0, seconds)); }
    double getBackingSeconds() const { return backingRate > 0 ? backingPos.load() / backingRate : 0.0; }
    double getBackingLength() const { return backingLen; }

    // Pro metering (v2.10): loudness of the output (what's recorded / sent to the DAW), the analyser's audio, CPU
    std::atomic<float> lufsM { -100.0f }, lufsS { -100.0f }, lufsI { -100.0f }, truePeak { -100.0f }, lufsMax { -100.0f };
    void resetLoudness() { loudReset = true; }
    void copyScope (float* dest, int n) const { scope.copyLatest (dest, n); }
    float getCpuLoad() const { return cpuLoad.load (std::memory_order_relaxed); }   // the whole plugin's share of real time

    juce::AudioProcessorValueTreeState apvts;
    oc::Engine engine;
    juce::String currentPresetName { "Init (empty chain)" };
    double cleanChecksum = 0.0;

private:
    void timerCallback() override
    {
        engine.service();
        if (const int i = snapParamIndex(); i != activeSnap) switchSnapshot (i);
        if (! loopJobs.empty()) serviceLoopTransfers();
        tempoFromLoops();
        collectToneMatch();
        if (reampEnded.exchange (false)) stopReamp();
        if (renderer != nullptr) serviceRender();
        if (backingReload.exchange (false) && backingFile.existsAsFile())
        {
            const auto a = backingA.load(), b = backingB.load(); const auto t = getBackingSeconds(); juce::String e;
            if (loadBacking (backingFile, e)) { backingA = a; backingB = b; seekBacking (t); }
        }
    }
    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    void setParamValue (juce::RangedAudioParameter* p, float normalised);
    void setSlotPath (int slot, const juce::String& path);
    void setSlotPathB (int slot, const juce::String& path);
    void migrateOldState (int fromVersion);
    void syncParametersFromState();
    void defaultMissingParams (const juce::ValueTree& t);
    juce::ValueTree snapshotsTree();
    void recallSnapshot (int i);
    void switchSnapshot (int i);
    int snapParamIndex() const;
    void migrateSlot (int slot, int fromVersion);
    void clearSlotResource (int slot);
    void reloadResourcesFromState();
    std::shared_ptr<const oc::Resource> loadIr (const juce::File& f, juce::String& error, double maxSeconds = oc::kMaxCabIrSeconds);
    juce::String slotError[oc::kNumSlots];
    bool autoBassLowCut[oc::kNumSlots] = {};   // Low Cut was lowered for a bass IR by loadSlotFileFromUser
    juce::Array<double> tapTimes[oc::kNumSlots], tempoTaps;
    std::vector<juce::ValueTree> undoStack, redoStack;
    juce::ValueTree committed; juce::String committedSig;
    juce::ValueTree abSlots[2];
    static juce::String soundSignature (const juce::ValueTree& t);
    bool twistLatched[oc::kNumSlots] = {};
    void runMidiAction (const MidiBinding& b, float value, bool press, bool down, double timeMs);
    struct MidiTimer : juce::Timer { OmniChainProcessor& p; explicit MidiTimer (OmniChainProcessor& o) : p (o) {} void timerCallback() override { p.handleMidiEvents(); } };
    MidiTimer midiTimer { *this };
    juce::AudioFormatManager formats;

    int currentProgram = 0;
    std::vector<float> monoScratch;

    static constexpr int kTunerRing = 16384;   // >= YinTuner::samplesNeeded() at 192 kHz
    std::vector<float> tunerRing = std::vector<float> ((size_t) kTunerRing, 0.0f);
    std::atomic<int> tunerWrite { 0 };
    juce::int64 metroLastBeat = 0; bool metroWasOn = false; float clickEnv = 0.0f, clickPhase = 0.0f, clickFreq = 1400.0f;
    double hostBeat = 0.0;                        // the beat clock while no DAW is playing (looper quantize, metronome)
    std::atomic<double> beatResync { -1.0 };     // >= 0: set the beat clock to this (tempo taken from a loop)
    float loopOpts[oc::kNumSlots][oc::loop::kNumOpts] = {};
    float tempoLoopLen[oc::kNumSlots] = {};
    void pushLoopOpts();
    void pushToneMatch (int slot);
    void pushAllToneMatch() { for (int s = 0; s < oc::kNumSlots; ++s) pushToneMatch (s); }
    void collectToneMatch();
    void copyMatchProps (const juce::ValueTree& from);
    int matchSerial[oc::kNumSlots] = {};
    void loadLoopOpts (const juce::ValueTree& st);
    void tempoFromLoops();
    struct LoopJob { std::unique_ptr<oc::AudioTransfer> x; int slot = 0; juce::File file; bool posted = false; double sampleRate = 0.0; };
    std::vector<LoopJob> loopJobs;
    juce::TimeSliceThread writerThread { "OmniChain recorder" };
    std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> threadedWriter;
    juce::CriticalSection writerLock;
    std::atomic<juce::AudioFormatWriter::ThreadedWriter*> activeWriter { nullptr };
    std::atomic<juce::int64> recordedSamples { 0 };
    std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> diWriter;
    std::atomic<juce::AudioFormatWriter::ThreadedWriter*> activeDiWriter { nullptr };
    int diChans = 1;
    juce::AudioBuffer<float> diScratch;
    std::unique_ptr<juce::AudioBuffer<float>> reampBuf;
    std::atomic<juce::AudioBuffer<float>*> reampActive { nullptr };
    juce::CriticalSection reampLock;
    std::atomic<juce::int64> reampPos { 0 };
    std::atomic<bool> reampEnded { false };
    struct Renderer;
    std::unique_ptr<Renderer> renderer;
    oc::practice::Drums drums;
    // MIDI clock in (audio thread): 24 ticks a beat, averaged over two beats
    std::atomic<double> clockBpm { 0.0 }, clockAge { 1.0e9 };
    juce::int64 clockSamples = 0, clockLastTick = -1;
    double clockIntervals[48] = {}; int clockN = 0, clockW = 0;
    oc::meter::Loudness loud;
    oc::meter::Scope scope;
    std::atomic<bool> loudReset { false };
    std::atomic<float> cpuLoad { 0.0f };
    double cpuNs = 0.0; int cpuN = 0;
    bool drumsWasOn = false;
    float inEnergyL = 0.0f, inEnergyR = 0.0f;
    double oneSideSecs = 0.0;
    oc::practice::Stretcher stretcher;
    std::unique_ptr<juce::AudioBuffer<float>> backingBuf;
    std::atomic<juce::AudioBuffer<float>*> backingActive { nullptr };
    juce::CriticalSection backingLock;
    std::atomic<double> backingPos { 0.0 }, backingSeek { -1.0 };
    double backingRate = 0.0, backingLen = 0.0;
    std::atomic<bool> backingReload { false };
    void mixPractice (juce::AudioBuffer<float>& buffer, int n, int numOut, double blockBeat, const oc::Context& ctx, bool dawRolling);
    std::unique_ptr<oc_t3k::Picker> tone3000;     // last member: stopped first when the plugin closes

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (OmniChainProcessor)
};
