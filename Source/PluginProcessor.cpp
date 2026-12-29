#include <chrono>
#include "PluginProcessor.h"
#include <map>
#include <mutex>
static juce::PropertiesFile& globalSettings();
#include "PluginEditor.h"
#include "dsp/NamEffect.h"
#include "I18n.h"

using namespace juce;

static const char* const kSlotParamIds[] = { "type", "byp", "mix", "lvl", "p1", "p2", "p3", "p4", "p5", "p6", "p7", "p8", "kd", "tail" };
constexpr int kNumSlotParamIds = 14;
constexpr int kStateFormat = 4;   // 1 = v1.x (6 knobs per slot), 2 = v2.0 (8 knobs, longer Distortion mode list), 3 = v2.2 (10 s Delay, 15 types),
                                  // 4 = v2.9 (Amp + Cab: three bass cabinets added to the Cab list)

// Amp + Cab's Cab knob (p6) had 5 choices before format 4 and has 8 now (the first five kept their place).
static float remapAmpCabFromV3 (float norm)
{
    const int oldIdx = jlimit (0, 4, roundToInt (norm * 4.0f));
    return oc::paramToNorm (oc::getInfo (oc::FxAmp).params[5], (float) oldIdx);
}

// Snapshots keep each slot's knobs (normalised) with its effect type: re-map the ones that changed meaning.
static void migrateSnapshotsTree (ValueTree snaps, int fromVersion)
{
    if (fromVersion >= 4 || ! snaps.isValid()) return;
    for (int i = 0; i < snaps.getNumChildren(); ++i)
        for (auto sl : snaps.getChild (i))
            if ((int) sl.getProperty ("type", -1) == oc::FxAmp && sl.hasProperty ("p6"))
                sl.setProperty ("p6", remapAmpCabFromV3 ((float) (double) sl.getProperty ("p6")), nullptr);
}

// An A/B "Sound" (the parameters as id / value children, like the state itself) from an older project.
static void migrateSoundTree (ValueTree t, int fromVersion)
{
    if (fromVersion >= 4 || ! t.isValid()) return;
    for (int s = 1; s <= oc::kNumSlots; ++s)
    {
        auto typeNode = t.getChildWithProperty ("id", "s" + String (s) + "_type");
        auto cabNode = t.getChildWithProperty ("id", "s" + String (s) + "_p6");
        if (typeNode.isValid() && cabNode.isValid() && roundToInt ((float) (double) typeNode.getProperty ("value")) == oc::FxAmp)
            cabNode.setProperty ("value", remapAmpCabFromV3 ((float) (double) cabNode.getProperty ("value")), nullptr);
    }
}

OmniChainProcessor::OmniChainProcessor()
    : AudioProcessor (BusesProperties().withInput ("Input", AudioChannelSet::stereo(), true)
                                       .withOutput ("Output", AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "OmniChainState", createLayout())
{
    for (int s = 0; s < oc::kNumSlots; ++s)
    {
        oc::SlotParamRefs r;
        r.type   = apvts.getRawParameterValue (pid (s, "type"));
        r.bypass = apvts.getRawParameterValue (pid (s, "byp"));
        r.mix    = apvts.getRawParameterValue (pid (s, "mix"));
        r.level  = apvts.getRawParameterValue (pid (s, "lvl"));
        r.killDry  = apvts.getRawParameterValue (pid (s, "kd"));
        r.tailMode = apvts.getRawParameterValue (pid (s, "tail"));
        for (int k = 0; k < oc::kParamsPerSlot; ++k) r.p[k] = apvts.getRawParameterValue (pid (s, "p" + String (k + 1)));
        engine.setSlotParams (s, r);
    }
    engine.setGlobalParams (apvts.getRawParameterValue ("in"), apvts.getRawParameterValue ("out"), apvts.getRawParameterValue ("mix"));
    formats.registerBasicFormats();
    markClean();
    startTimerHz (40);
    if (usesMidi()) { loadMidiMap(); midiTimer.startTimerHz (100); }
}

OmniChainProcessor::~OmniChainProcessor()
{
    stopTimer();
    midiTimer.stopTimer();
    stopRecording();
    stopReamp();
    renderer.reset();
}

AudioProcessorValueTreeState::ParameterLayout OmniChainProcessor::createLayout()
{
    AudioProcessorValueTreeState::ParameterLayout layout;
    StringArray typeNames;
    for (int t = 0; t < oc::NumEffectTypes; ++t) typeNames.add (oc::getInfo (t).name);

    auto dbText = [] (float v, int) { return String (v, 1) + " dB"; };
    auto pctText = [] (float v, int) { return String (roundToInt (v)) + "%"; };

    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { "in", 1 }, "Input", NormalisableRange<float> (-24.0f, 24.0f, 0.1f), 0.0f,
                                                       AudioParameterFloatAttributes().withLabel ("dB").withStringFromValueFunction (dbText)));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { "out", 1 }, "Output", NormalisableRange<float> (-24.0f, 24.0f, 0.1f), 0.0f,
                                                       AudioParameterFloatAttributes().withLabel ("dB").withStringFromValueFunction (dbText)));
    // snapshots: up to 8 variations of the knobs inside one preset, switched without gaps (automatable)
    layout.add (std::make_unique<AudioParameterInt> (ParameterID { "snap", 1 }, "Snapshot", 1, 8, 1));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { "mix", 1 }, "Global Mix", NormalisableRange<float> (0.0f, 100.0f, 0.1f), 100.0f,
                                                       AudioParameterFloatAttributes().withLabel ("%").withStringFromValueFunction (pctText)));

    for (int s = 0; s < oc::kNumSlots; ++s)
    {
        const String n = "Slot " + String (s + 1);
        auto grp = std::make_unique<AudioProcessorParameterGroup> ("slot" + String (s + 1), n, "|");
        auto type = std::make_unique<AudioParameterChoice> (ParameterID { pid (s, "type"), 1 }, n + " Type", typeNames, 0);
        auto* typePtr = type.get();
        grp->addChild (std::move (type));
        grp->addChild (std::make_unique<AudioParameterBool> (ParameterID { pid (s, "byp"), 1 }, n + " Bypass", false));
        grp->addChild (std::make_unique<AudioParameterFloat> (ParameterID { pid (s, "mix"), 1 }, n + " Mix", NormalisableRange<float> (0.0f, 100.0f, 0.1f), 100.0f,
                                                              AudioParameterFloatAttributes().withLabel ("%").withStringFromValueFunction (pctText)));
        grp->addChild (std::make_unique<AudioParameterFloat> (ParameterID { pid (s, "lvl"), 1 }, n + " Level", NormalisableRange<float> (-24.0f, 12.0f, 0.1f), 0.0f,
                                                              AudioParameterFloatAttributes().withLabel ("dB").withStringFromValueFunction (dbText)));
        for (int k = 0; k < oc::kParamsPerSlot; ++k)
        {
            auto fmt = [typePtr, k] (float v, int) { return String (oc::formatParamNorm (typePtr->getIndex(), k, v)); };
            // typing a value (in OmniChain or in the DAW) uses the loaded effect's own units: "375 ms", "1.5 s", "Tape"...
            auto parse = [typePtr, k] (const String& t) -> float
            {
                const auto& pi = oc::getInfo (typePtr->getIndex()).params[k];
                float real = 0.0f;
                if (oc::parseParam (pi, t.toStdString(), real)) return oc::paramToNorm (pi, real);
                return oc::paramToNorm (pi, pi.def);      // not understood: back to the default
            };
            grp->addChild (std::make_unique<AudioParameterFloat> (ParameterID { pid (s, "p" + String (k + 1)), 1 }, n + " Knob " + String (k + 1),
                                                                  NormalisableRange<float> (0.0f, 1.0f), 0.5f,
                                                                  AudioParameterFloatAttributes().withStringFromValueFunction (fmt).withValueFromStringFunction (parse)));
        }
        layout.add (std::move (grp));
    }
    // v2.8: per-slot kill dry and bypass behaviour. Added after every older parameter so hosts that number
    // parameters by position keep their automation.
    for (int s = 0; s < oc::kNumSlots; ++s)
    {
        const String n = "Slot " + String (s + 1);
        auto grp = std::make_unique<AudioProcessorParameterGroup> ("slot" + String (s + 1) + "opt", n + " Options", "|");
        grp->addChild (std::make_unique<AudioParameterBool> (ParameterID { pid (s, "kd"), 1 }, n + " Kill Dry", false));
        grp->addChild (std::make_unique<AudioParameterChoice> (ParameterID { pid (s, "tail"), 1 }, n + " Bypass Tails",
                                                               StringArray { "Global", "Trails", "Cut" }, 0));
        layout.add (std::move (grp));
    }
    return layout;
}

void OmniChainProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    engine.prepare (sampleRate, samplesPerBlock);
    monoScratch.assign ((size_t) jmax (samplesPerBlock, 4096), 0.0f);
    diScratch.setSize (2, jmax (2 * samplesPerBlock, 4096));
    drums.prepare (sampleRate);
    loud.prepare (sampleRate);
    stretcher.prepare (sampleRate);
    if (hasBacking() && std::abs (backingRate - sampleRate) > 0.5) backingReload = true;   // re-read at the new rate
    setLatencySamples (0);
}

bool OmniChainProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto in = layouts.getMainInputChannelSet(), out = layouts.getMainOutputChannelSet();
    if (out != AudioChannelSet::mono() && out != AudioChannelSet::stereo()) return false;
    if (in != AudioChannelSet::mono() && in != AudioChannelSet::stereo()) return false;
    return in.size() <= out.size();
}

void OmniChainProcessor::processBlock (AudioBuffer<float>& buffer, MidiBuffer& midi)
{
    struct Heartbeat
    {
        OmniChainProcessor& p;
        explicit Heartbeat (OmniChainProcessor& pr) : p (pr) { p.blocksStarted.fetch_add (1, std::memory_order_relaxed); }
        ~Heartbeat() { p.blocksFinished.fetch_add (1, std::memory_order_release); }
    } heartbeat { *this };
    if (usesMidi() && ! midi.isEmpty())
    {
        const double now = Time::getMillisecondCounterHiRes();
        for (const auto meta : midi)
        {
            const auto msg = meta.getMessage();
            if (msg.isMidiClock())
            {
                const int64 at = clockSamples + meta.samplePosition;
                if (clockLastTick >= 0 && at > clockLastTick)
                {
                    const double iv = (double) (at - clockLastTick);
                    // a gap of more than 4x the last tick (clock stopped and restarted) starts over
                    if (clockN > 0 && iv > 4.0 * clockIntervals[(clockW + 47) % 48]) clockN = 0;
                    clockIntervals[clockW] = iv; clockW = (clockW + 1) % 48; clockN = jmin (48, clockN + 1);
                    if (clockN >= 12)
                    {
                        double sum = 0; for (int k = 0; k < clockN; ++k) sum += clockIntervals[(clockW - 1 - k + 48) % 48];
                        const double sr = getSampleRate() > 0 ? getSampleRate() : 48000.0;
                        clockBpm.store (jlimit (20.0, 400.0, 60.0 * sr / (24.0 * sum / clockN)));
                    }
                }
                clockLastTick = at;
            }
            else if (msg.isMidiStart() && midiMap.followClock) beatResync.store (0.0);   // Start: bar 1, beat 1
            else midiMap.push (msg, now);                                                // acted on by the message thread
        }
    }
    clockSamples += buffer.getNumSamples();
    clockAge.store (clockLastTick >= 0 ? (double) (clockSamples - clockLastTick) : 1.0e9);
    ScopedNoDenormals noDenormals;
    const auto cpuStart = std::chrono::steady_clock::now();
    struct CpuMeter
    {
        OmniChainProcessor& p; std::chrono::steady_clock::time_point t; int n;
        ~CpuMeter()
        {
            p.cpuNs += (double) std::chrono::duration_cast<std::chrono::nanoseconds> (std::chrono::steady_clock::now() - t).count();
            p.cpuN += n;
            const double sr = p.getSampleRate();
            if (sr > 0 && p.cpuN >= (int) (0.3 * sr)) { p.cpuLoad.store ((float) (p.cpuNs / (p.cpuN / sr * 1.0e9)), std::memory_order_relaxed); p.cpuNs = 0; p.cpuN = 0; }
        }
    } cpuMeter { *this, cpuStart, buffer.getNumSamples() };
    const int n = buffer.getNumSamples();
    const int numIn = getTotalNumInputChannels(), numOut = getTotalNumOutputChannels();
    for (int c = numIn; c < numOut; ++c) buffer.clear (c, 0, n);
    if (numOut == 0 || n == 0) return;

    oc::Context ctx;
    ctx.sampleRate = getSampleRate();
    bool hostTempo = false, hostPpq = false, hostMeter = false;
    if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition())
        {
            if (auto b = pos->getBpm()) { ctx.bpm = *b; hostTempo = true; }
            if (auto p = pos->getPpqPosition()) { ctx.ppq = *p; hostPpq = true; }
            if (auto ts = pos->getTimeSignature(); ts.hasValue() && ts->numerator > 0 && ts->denominator > 0)
            {
                ctx.beatsPerBar = jlimit (1.0, 32.0, ts->numerator * 4.0 / ts->denominator);
                ctx.meterNum = jlimit (1, 32, ts->numerator); ctx.meterDen = ts->denominator;
                hostMeter = true;
            }
            ctx.playing = pos->getIsPlaying();
        }
    if (! hostTempo) ctx.bpm = jlimit (30.0, 300.0, (double) hostlessBpm.load());
    if (! hostMeter)
    {
        // no time signature from a host (the app): our own, chosen in the Practice view
        ctx.meterNum = jlimit (1, 32, timeSigNum.load (std::memory_order_relaxed));
        ctx.meterDen = timeSigDen.load (std::memory_order_relaxed) >= 8 ? 8 : 4;
        ctx.beatsPerBar = oc::practice::Meter::make (ctx.meterNum, ctx.meterDen).barQ;
    }
    // beat clock: the DAW's position while it plays, else our own (so the looper's quantize and the metronome agree)
    const bool dawRolling = ctx.playing && hostPpq;
    const bool metro = metronomeOn.load (std::memory_order_relaxed);
    if (const double rs = beatResync.exchange (-1.0); rs >= 0.0) hostBeat = rs;
    const bool drumsNow = drumsOn.load (std::memory_order_relaxed);
    if (drumsNow && ! drumsWasOn) drums.reset();
    // count in from a bar line (the drums only move the clock when the metronome isn't already keeping it)
    if (((metro && ! metroWasOn) || (drumsNow && ! drumsWasOn && ! metro)) && ! dawRolling)
        hostBeat = std::ceil (hostBeat / ctx.beatsPerBar - 1.0e-9) * ctx.beatsPerBar;
    drumsWasOn = drumsNow;
    ctx.beatPos = dawRolling ? ctx.ppq : hostBeat;
    const double blockBeat = ctx.beatPos;
    hostHasTempo.store (hostTempo, std::memory_order_relaxed);
    {
        const int q = quality.load (std::memory_order_relaxed);
        ctx.quality = q == 3 ? (isNonRealtime() ? 2 : 1) : q;        // Auto: High while playing, Ultra when the DAW renders
    }
    currentBpm.store ((float) ctx.bpm, std::memory_order_relaxed);

    float* L = buffer.getWritePointer (0);
    if (numIn >= 2 && numOut >= 2 && inputMode.load (std::memory_order_relaxed) == InStereo && ! oneSidedDismissed.load (std::memory_order_relaxed))
    {
        // is one side playing and the other (nearly) silent? Then a mono guitar is only heard in one ear
        const float* inR = buffer.getReadPointer (1);
        double sl = 0.0, sr2 = 0.0;
        for (int i = 0; i < n; ++i) { sl += (double) L[i] * L[i]; sr2 += (double) inR[i] * inR[i]; }
        const float k = 1.0f - std::exp (-(float) n / (0.5f * (float) ctx.sampleRate));
        inEnergyL += k * ((float) (sl / n) - inEnergyL);
        inEnergyR += k * ((float) (sr2 / n) - inEnergyR);
        const float hi = jmax (inEnergyL, inEnergyR), lo = jmin (inEnergyL, inEnergyR);
        if (hi > 1.0e-5f && lo < hi * 1.0e-2f) oneSideSecs += n / ctx.sampleRate;      // playing (> -50 dB), other side 20 dB down
        else if (hi > 1.0e-5f) oneSideSecs = 0.0;
        if (oneSideSecs > 4.0) oneSidedInput.store (inEnergyL >= inEnergyR ? 1 : 2, std::memory_order_relaxed);
    }
    else if (oneSideSecs != 0.0 || oneSidedInput.load (std::memory_order_relaxed) != 0)
    {
        oneSideSecs = 0.0; inEnergyL = inEnergyR = 0.0f; oneSidedInput.store (0, std::memory_order_relaxed);
    }
    if (numIn >= 2 && numOut >= 2)
    {
        float* inR = buffer.getWritePointer (1);
        switch (inputMode.load (std::memory_order_relaxed))
        {
            case InMono1:   FloatVectorOperations::copy (inR, L, n); break;
            case InMono2:   FloatVectorOperations::copy (L, inR, n); break;
            case InMonoMix: FloatVectorOperations::add (L, inR, n); FloatVectorOperations::multiply (L, 0.5f, n);
                            FloatVectorOperations::copy (inR, L, n); break;
            default: break;   // stereo: both inputs as they come
        }
    }
    // reamping: a DI file plays into the chain in place of the input
    if (reampActive.load (std::memory_order_acquire) != nullptr)
    {
        const ScopedTryLock sl (reampLock);
        if (sl.isLocked())
            if (auto* rb = reampActive.load())
            {
                const int len = rb->getNumSamples(), rc = rb->getNumChannels();
                int64 pos = reampPos.load (std::memory_order_relaxed);
                float* outR = numOut > 1 ? buffer.getWritePointer (1) : nullptr;
                for (int i = 0; i < n; ++i)
                {
                    if (pos >= len) { if (reampLoop.load (std::memory_order_relaxed) && len > 0) pos = 0; else { reampEnded = true; } }
                    const bool on = pos < len;
                    L[i] = on ? rb->getSample (0, (int) pos) : 0.0f;
                    if (outR != nullptr) outR[i] = on ? rb->getSample (rc > 1 ? 1 : 0, (int) pos) : 0.0f;
                    if (on) ++pos;
                }
                reampPos.store (pos, std::memory_order_relaxed);
            }
    }
    // the dry input, for the DI file next to a recording
    const bool diRec = activeDiWriter.load (std::memory_order_acquire) != nullptr && n <= diScratch.getNumSamples();
    if (diRec)
    {
        diScratch.copyFrom (0, 0, L, n);
        diScratch.copyFrom (1, 0, numOut > 1 && numIn > 1 ? buffer.getReadPointer (1) : L, n);
    }
    const bool tuning = tunerOn.load (std::memory_order_relaxed);
    if (tuning)
    {
        const float* inR = numIn > 1 ? buffer.getReadPointer (1) : L;
        int w = tunerWrite.load (std::memory_order_relaxed);
        for (int i = 0; i < n; ++i) { tunerRing[(size_t) w] = 0.5f * (L[i] + inR[i]); w = (w + 1) & (kTunerRing - 1); }
        tunerWrite.store (w, std::memory_order_release);
    }
    if (numOut >= 2)
    {
        float* R = buffer.getWritePointer (1);
        if (numIn == 1) FloatVectorOperations::copy (R, L, n);
        engine.process (L, R, n, ctx);
    }
    else
    {
        int done = 0;
        while (done < n)
        {
            const int m = jmin (n - done, (int) monoScratch.size());
            float* R = monoScratch.data();
            FloatVectorOperations::copy (R, L + done, m);
            engine.process (L + done, R, m, ctx);
            for (int i = 0; i < m; ++i) L[done + i] = 0.5f * (L[done + i] + R[i]);
            ctx.ppq += double (m) * ctx.bpm / (60.0 * ctx.sampleRate);
            ctx.beatPos += double (m) * ctx.bpm / (60.0 * ctx.sampleRate);
            done += m;
        }
    }

    // meters: the chain's output
    {
        if (loudReset.exchange (false)) loud.reset();
        const float* mL = buffer.getReadPointer (0); const float* mR = buffer.getReadPointer (numOut > 1 ? 1 : 0);
        loud.process (mL, mR, n);
        scope.push (mL, mR, n);
        lufsM.store (loud.momentary(), std::memory_order_relaxed); lufsS.store (loud.shortTerm(), std::memory_order_relaxed);
        lufsI.store (loud.integrated(), std::memory_order_relaxed); truePeak.store (loud.truePeakDb(), std::memory_order_relaxed);
        lufsMax.store (loud.maxMomentary(), std::memory_order_relaxed);
    }
    // recorder: the chain's output (before the metronome click)
    if (activeWriter.load (std::memory_order_acquire) != nullptr)
    {
        const ScopedTryLock sl (writerLock);
        if (sl.isLocked())
            if (auto* wr = activeWriter.load())
            {
                const float* chans[2] = { buffer.getReadPointer (0), buffer.getReadPointer (numOut > 1 ? 1 : 0) };
                wr->write (chans, n);
                recordedSamples += n;
                if (diRec)
                    if (auto* dw = activeDiWriter.load())
                    {
                        const float* dch[2] = { diScratch.getReadPointer (0), diScratch.getReadPointer (1) };
                        dw->write (dch, n);
                    }
            }
    }

    const double beatsPerSample = ctx.bpm / (60.0 * ctx.sampleRate);
    hostBeat = dawRolling ? blockBeat + n * beatsPerSample : hostBeat + n * beatsPerSample;
    if (tuning) { buffer.clear(); metroWasOn = metro; return; }    // mute while tuning
    mixPractice (buffer, n, numOut, blockBeat, ctx, dawRolling);

    if (metro)
    {
        const float vol = metronomeVol.load() * 0.5f;
        const float decay = std::exp (-1.0f / (0.018f * (float) ctx.sampleRate));
        const auto meter = oc::practice::Meter::make (ctx.meterNum, ctx.meterDen);
        for (int i = 0; i < n; ++i)
        {
            // a click on every beat of the time signature (each quarter in x/4, each group of eighths in x/8),
            // the first of each bar higher
            const double b = blockBeat + i * beatsPerSample;
            const int64 bar = (int64) std::floor ((b + 1.0e-9) / meter.barQ);
            const double inBar = jmax (0.0, b - (double) bar * meter.barQ);
            const int gi = meter.groupAt (inBar);
            const int64 bi = bar * 64 + gi;
            if (bi != metroLastBeat)
            {
                if (metroWasOn || inBar - meter.start[gi] < 2.0 * beatsPerSample)
                {
                    clickEnv = 1.0f; clickPhase = 0.0f; clickFreq = gi == 0 ? 2000.0f : 1400.0f;
                }
                metroLastBeat = bi;
            }
            metroWasOn = true;
            if (clickEnv > 1.0e-4f)
            {
                clickPhase += clickFreq / (float) ctx.sampleRate;
                const float c = std::sin (MathConstants<float>::twoPi * clickPhase) * clickEnv * vol;
                clickEnv *= decay;
                for (int ch = 0; ch < numOut; ++ch) buffer.getWritePointer (ch)[i] += c;
            }
        }
    }
    metroWasOn = metro;
    if (! metro) metroLastBeat = std::numeric_limits<int64>::min();
    finalSafety (buffer, n, numOut);
}

// the very last step: no NaN / infinity ever reaches the audio driver (on Windows that becomes loud static that only
// stops when the app is closed). In the app, anything over full scale is rounded off instead of hard-clipping in the
// interface; in a DAW the level is left alone (the DAW's mixer has headroom).
void OmniChainProcessor::finalSafety (AudioBuffer<float>& buffer, int n, int numOut)
{
    const bool app = isStandalone();
    bool hadBad = false;
    for (int ch = 0; ch < numOut; ++ch)
    {
        float* d = buffer.getWritePointer (ch);
        for (int i = 0; i < n; ++i)
        {
            float x = d[i];
            if (! (x == x) || std::abs (x) > 1.0e6f) { x = 0.0f; hadBad = true; }
            if (app)
            {
                const float a = std::abs (x);
                if (a > 0.9f) x = std::copysign (0.9f + 0.1f * std::tanh ((a - 0.9f) * 10.0f), x);
            }
            d[i] = x;
        }
    }
    if (hadBad) badOutputBlocks.fetch_add (1, std::memory_order_relaxed);
}

String OmniChainProcessor::inputModeName (int mode)
{
    switch (mode)
    {
        case InMono1:   return "Mono: input 1 / left";
        case InMono2:   return "Mono: input 2 / right";
        case InMonoMix: return "Mono: inputs 1 + 2 mixed";
        default:        return "Stereo: both inputs";
    }
}

AudioProcessorEditor* OmniChainProcessor::createEditor() { return new OmniChainEditor (*this); }

// ------------------------------------------------------------------ programs
int OmniChainProcessor::getNumPrograms() { return (int) getFactoryPresets().size(); }
const String OmniChainProcessor::getProgramName (int i)
{
    const auto& p = getFactoryPresets();
    return isPositiveAndBelow (i, (int) p.size()) ? String (p[(size_t) i].name) : String();
}
void OmniChainProcessor::setCurrentProgram (int i)
{
    const auto& p = getFactoryPresets();
    if (! isPositiveAndBelow (i, (int) p.size())) return;
    currentProgram = i;
    applyPreset (p[(size_t) i]);
}

// ------------------------------------------------------------------ state
void OmniChainProcessor::getStateInformation (MemoryBlock& destData)
{
    if (apvts.state.getChildWithName ("Snapshots").isValid() && MessageManager::existsAndIsCurrentThread()) storeSnapshot (activeSnap);
    auto state = apvts.copyState();
    state.setProperty ("presetName", currentPresetName, nullptr);
    state.setProperty ("formatVersion", kStateFormat, nullptr);
    state.setProperty ("bpm", hostlessBpm.load(), nullptr);
    state.setProperty ("metronomeVol", metronomeVol.load(), nullptr);
    state.setProperty ("trails", engine.trails.load(), nullptr);
    state.setProperty ("program", currentProgram, nullptr);
    state.setProperty ("quality", quality.load(), nullptr);
    state.setProperty ("inputMode", inputMode.load(), nullptr);
    state.setProperty ("recordDI", recordDI.load(), nullptr);
    state.setProperty ("drumStyle", drumStyle.load(), nullptr);
    state.setProperty ("drumVol", drumVol.load(), nullptr);
    state.setProperty ("drumFills", drumFills.load(), nullptr);
    state.setProperty ("timeSig", String (timeSigNum.load()) + "/" + String (timeSigDen.load()), nullptr);
    for (int sl = 0; sl < oc::kNumSlots; ++sl)
    {
        // Looper settings: "index=value" pairs for the ones not at their default
        String o;
        for (int k = 0; k < oc::loop::kNumOpts; ++k) if (loopOpts[sl][k] != 0.0f) o << k << '=' << String (loopOpts[sl][k], 3) << ' ';
        if (o.isNotEmpty()) state.setProperty ("loop" + String (sl + 1), o.trim(), nullptr); else state.removeProperty ("loop" + String (sl + 1), nullptr);
    }
    // the other A/B compare slot travels with the project (the active one is simply the current sound)
    for (int k = 0; k < 2; ++k)
        if (k != abActive && abSlots[k].isValid())
        {
            ValueTree ab ("ABSlot");
            ab.setProperty ("ab", k, nullptr);
            ab.appendChild (abSlots[k].createCopy(), nullptr);
            state.appendChild (ab, nullptr);
        }
    state.setProperty ("abActive", abActive, nullptr);
    if (auto xml = state.createXml()) copyXmlToBinary (*xml, destData);
}

void OmniChainProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
        if (xml->hasTagName (apvts.state.getType()))
        {
            const auto loaded = ValueTree::fromXml (*xml);
            apvts.replaceState (loaded);
            syncParametersFromState();
            defaultMissingParams (loaded);
            currentPresetName = apvts.state.getProperty ("presetName", "Custom").toString();
            hostlessBpm = (float) (double) apvts.state.getProperty ("bpm", 120.0);
            metronomeVol = (float) (double) apvts.state.getProperty ("metronomeVol", 0.5);
            engine.trails = (bool) apvts.state.getProperty ("trails", true);
            quality = jlimit (0, 3, (int) apvts.state.getProperty ("quality", 3));
            // projects from before v2.9 played both inputs in stereo; keep that in a DAW so their sound doesn't change.
            // The app is for playing a guitar, so it starts in mono there (the 2i2's input 2 hiss in the right ear).
            inputMode = jlimit (0, (int) NumInputModes - 1, (int) apvts.state.getProperty ("inputMode", isStandalone() ? (int) InMono1 : (int) InStereo));
            recordDI = (bool) apvts.state.getProperty ("recordDI", true);
            drumStyle = jlimit (0, oc::practice::kNumStyles - 1, (int) apvts.state.getProperty ("drumStyle", 0));
            drumVol = (float) (double) apvts.state.getProperty ("drumVol", 0.6);
            drumFills = (bool) apvts.state.getProperty ("drumFills", true);
            {
                const auto ts = apvts.state.getProperty ("timeSig", "4/4").toString();
                const int tn = ts.upToFirstOccurrenceOf ("/", false, false).getIntValue(), td = ts.fromFirstOccurrenceOf ("/", false, false).getIntValue();
                timeSigNum = tn >= 1 && tn <= 32 ? tn : 4; timeSigDen = td >= 8 ? 8 : 4;
            }
            loadLoopOpts (apvts.state);
            pushAllToneMatch();
            pushRoutingToEngine();
            pushModsToEngine();
            activeSnap = snapParamIndex();
            abActive = jlimit (0, 1, (int) apvts.state.getProperty ("abActive", 0));
            abSlots[0] = abSlots[1] = ValueTree();
            for (int i = apvts.state.getNumChildren(); --i >= 0;)
            {
                auto c = apvts.state.getChild (i);
                if (! c.hasType ("ABSlot")) continue;
                const int k = jlimit (0, 1, (int) c.getProperty ("ab"));
                if (auto snd = c.getChildWithName ("Sound"); snd.isValid() && k != abActive) abSlots[k] = snd.createCopy();
                apvts.state.removeChild (i, nullptr);
            }
            undoStack.clear(); redoStack.clear(); committed = ValueTree();
            currentProgram = jlimit (0, jmax (0, getNumPrograms() - 1), (int) apvts.state.getProperty ("program", 0));   // the host's program number
            {
                const int fv = (int) apvts.state.getProperty ("formatVersion", 1);
                for (auto& ab : abSlots) migrateSoundTree (ab, fv);   // the other A/B sound came from the same (older) project
                migrateOldState (fv);
            }
            reloadResourcesFromState();
            markClean();
            if (MessageManager::existsAndIsCurrentThread()) engine.service();
        }
}

// Projects, presets and A/B / undo snapshots from before a parameter existed: give it its default
// (otherwise it would keep whatever the previous sound had, e.g. kill dry left on).
void OmniChainProcessor::defaultMissingParams (const ValueTree& t)
{
    StringArray ids;
    for (int i = 0; i < t.getNumChildren(); ++i) if (t.getChild (i).hasProperty ("id")) ids.add (t.getChild (i).getProperty ("id").toString());
    for (auto* p : getParameters())
        if (auto* rp = dynamic_cast<RangedAudioParameter*> (p))
            if (rp->paramID != "snap" && ! ids.contains (rp->paramID)) setParamValue (rp, rp->getDefaultValue());
}

// replaceState() skips parameters whose stored value matches its cache. A switch the host had set to an
// in-between value (0.22 is still "off") would then keep 0.22 instead of the saved 0: push every value explicitly.
void OmniChainProcessor::syncParametersFromState()
{
    for (int i = 0; i < apvts.state.getNumChildren(); ++i)
    {
        const auto c = apvts.state.getChild (i);
        if (! c.hasProperty ("id") || ! c.hasProperty ("value")) continue;
        if (auto* p = apvts.getParameter (c.getProperty ("id").toString()))
        {
            const float n = p->convertTo0to1 ((float) c.getProperty ("value"));
            if (std::abs (p->getValue() - n) > 1.0e-6f) p->setValueNotifyingHost (n);
        }
    }
}

// Projects and presets saved by older versions: give new knobs their defaults and re-map ranges / choice lists that grew.
void OmniChainProcessor::migrateOldState (int fromVersion)
{
    if (fromVersion >= kStateFormat) return;
    for (int s = 0; s < oc::kNumSlots; ++s) migrateSlot (s, fromVersion);
    migrateSnapshotsTree (apvts.state.getChildWithName ("Snapshots"), fromVersion);
    apvts.state.setProperty ("formatVersion", kStateFormat, nullptr);
}

void OmniChainProcessor::migrateSlot (int s, int fromVersion)
{
    const int type = getSlotType (s);
    const auto& info = oc::getInfo (type);
    if (fromVersion < 2)
    {
        for (int k = 6; k < oc::kParamsPerSlot; ++k)
            setParamValue (param (s, "p" + String (k + 1)), info.params[k].name ? oc::paramToNorm (info.params[k], info.params[k].def) : 0.5f);
        if (type == oc::FxDistortion)   // Mode had 4 choices, now 6
        {
            auto* m = param (s, "p3");
            const int oldIdx = roundToInt (m->getValue() * 3.0f);
            setParamValue (m, (float) oldIdx / 5.0f);
        }
    }
    if (fromVersion < 3 && type == oc::FxDelay)
    {
        // Time was 1..2000 ms (log), now 1..10000 ms; Type had 5 choices, now 15 (the first five kept their place)
        auto* t = param (s, "p1");
        const float ms = std::pow (2000.0f, jlimit (0.0f, 1.0f, t->getValue()));
        setParamValue (t, oc::paramToNorm (info.params[0], ms));
        auto* m = param (s, "p5");
        const int oldIdx = roundToInt (m->getValue() * 4.0f);
        setParamValue (m, oc::paramToNorm (info.params[4], (float) oldIdx));
    }
    if (fromVersion < 4 && type == oc::FxAmp)
    {
        auto* c = param (s, "p6");
        setParamValue (c, remapAmpCabFromV3 (c->getValue()));
    }
}

// ------------------------------------------------------------------ delay tap tempo
// Tap twice or more: free time -> the taps set the delay time; synced -> they set the tempo
// (or, when the host owns the tempo, the delay switches to free time at tapped quarter x subdivision).
float OmniChainProcessor::tapDelay (int slot, double nowMs)
{
    if (getSlotType (slot) != oc::FxDelay) return 0.0f;
    const double now = nowMs > 0.0 ? nowMs : Time::getMillisecondCounterHiRes();
    auto& t = tapTimes[slot];
    if (! t.isEmpty() && now - t.getLast() > 2500.0) t.clearQuick();
    t.add (now);
    while (t.size() > 5) t.remove (0);
    if (t.size() < 2) return 0.0f;
    const float ms = (float) ((t.getLast() - t.getFirst()) / (t.size() - 1));
    const auto& info = oc::getInfo (oc::FxDelay);
    auto* sync = param (slot, "p2");
    auto* time = param (slot, "p1");
    const int si = roundToInt (oc::paramToReal (info.params[1], sync->getValue()));
    if (si <= 0)
        setParamValue (time, oc::paramToNorm (info.params[0], jlimit (1.0f, 10000.0f, ms)));
    else if (! hostHasTempo.load())
        hostlessBpm = jlimit (30.0f, 300.0f, 60000.0f / ms);
    else
    {
        setParamValue (time, oc::paramToNorm (info.params[0], jlimit (1.0f, 10000.0f, ms * oc::kSyncBeats[si - 1])));
        setParamValue (sync, 0.0f);
    }
    return ms;
}

// Typed into the delay read-out: "375", "375 ms", "1.25 s" set the time (free), "1/8D" picks a sync division,
// "92.5 bpm" sets the tempo (or, when the DAW owns the tempo, the time for one beat at that tempo x the division).
bool OmniChainProcessor::setDelayFromText (int slot, const String& text)
{
    if (getSlotType (slot) != oc::FxDelay) return false;
    const auto& info = oc::getInfo (oc::FxDelay);
    auto* sync = param (slot, "p2");
    auto* time = param (slot, "p1");
    const auto t = text.trim().toLowerCase().removeCharacters (" ");
    if (t.isEmpty()) return false;
    if (t == "off" || t == "free") { setParamValue (sync, 0.0f); return true; }
    for (int i = 0; i < oc::kNumSync; ++i)
        if (t == String (oc::kSyncNames[i]).toLowerCase()) { setParamValue (sync, oc::paramToNorm (info.params[1], (float) (i + 1))); return true; }
    if (t.endsWith ("bpm"))
    {
        const float bpm = t.dropLastCharacters (3).getFloatValue();
        if (bpm < 30.0f || bpm > 300.0f) return false;
        const int si = roundToInt (oc::paramToReal (info.params[1], sync->getValue()));
        if (! hostHasTempo.load()) { hostlessBpm = bpm; if (si <= 0) setParamValue (sync, oc::paramToNorm (info.params[1], 4.0f)); }   // 4 = 1/4
        else
        {
            const float beats = si > 0 ? oc::kSyncBeats[si - 1] : 1.0f;
            setParamValue (time, oc::paramToNorm (info.params[0], jlimit (1.0f, 10000.0f, 60000.0f / bpm * beats)));
            setParamValue (sync, 0.0f);
        }
        return true;
    }
    float ms = 0.0f;
    if (! oc::parseParam (info.params[0], t.toStdString(), ms)) return false;
    setParamValue (time, oc::paramToNorm (info.params[0], ms));
    setParamValue (sync, 0.0f);
    return true;
}

// ------------------------------------------------------------------ snapshots
// Each snapshot keeps every slot's knobs, mix, level and on/off (not the effects or files themselves: those
// are the rig, shared by all snapshots). Switching only moves knobs, so nothing is rebuilt and delay / reverb
// tails carry on through the change.
ValueTree OmniChainProcessor::snapshotsTree()
{
    auto t = apvts.state.getOrCreateChildWithName ("Snapshots", nullptr);
    while (t.getNumChildren() < kNumSnaps) t.appendChild (ValueTree ("Snap"), nullptr);
    return t;
}

void OmniChainProcessor::storeSnapshot (int i)
{
    auto snap = snapshotsTree().getChild (jlimit (0, kNumSnaps - 1, i));
    const auto name = snap.getProperty ("name");
    snap.removeAllChildren (nullptr);
    snap.removeAllProperties (nullptr);
    if (name.toString().isNotEmpty()) snap.setProperty ("name", name, nullptr);
    snap.setProperty ("used", true, nullptr);
    for (int s = 0; s < oc::kNumSlots; ++s)
    {
        ValueTree sl ("Slot");
        sl.setProperty ("type", getSlotType (s), nullptr);
        for (int j = 1; j < kNumSlotParamIds; ++j) sl.setProperty (kSlotParamIds[j], param (s, kSlotParamIds[j])->getValue(), nullptr);
        snap.appendChild (sl, nullptr);
    }
}

void OmniChainProcessor::recallSnapshot (int i)
{
    const auto snap = snapshotsTree().getChild (jlimit (0, kNumSnaps - 1, i));
    for (int s = 0; s < oc::kNumSlots && s < snap.getNumChildren(); ++s)
    {
        const auto sl = snap.getChild (s);
        if ((int) sl.getProperty ("type", -1) != getSlotType (s)) continue;   // the effect changed since: keep its knobs as they are
        for (int j = 1; j < kNumSlotParamIds; ++j)
            if (sl.hasProperty (kSlotParamIds[j])) setParamValue (param (s, kSlotParamIds[j]), (float) sl.getProperty (kSlotParamIds[j]));
    }
}

bool OmniChainProcessor::snapshotUsed (int i) { return (bool) snapshotsTree().getChild (jlimit (0, kNumSnaps - 1, i)).getProperty ("used", false); }

String OmniChainProcessor::getSnapshotName (int i)
{
    const auto n = snapshotsTree().getChild (jlimit (0, kNumSnaps - 1, i)).getProperty ("name").toString();
    return n.isNotEmpty() ? n : String (i + 1);
}

void OmniChainProcessor::setSnapshotName (int i, const String& name)
{
    snapshotsTree().getChild (jlimit (0, kNumSnaps - 1, i)).setProperty ("name", name.trim().substring (0, 10), nullptr);
}

void OmniChainProcessor::selectSnapshot (int i)
{
    i = jlimit (0, kNumSnaps - 1, i);
    if (auto* p = apvts.getParameter ("snap")) setParamValue (p, p->convertTo0to1 ((float) (i + 1)));
    switchSnapshot (i);
}

// message thread (timer / UI): act on the Snapshot parameter, whoever changed it (button, footswitch, automation)
void OmniChainProcessor::switchSnapshot (int i)
{
    if (i == activeSnap) return;
    storeSnapshot (activeSnap);                         // edits always belong to the snapshot you're on
    if (! snapshotUsed (i)) storeSnapshot (i);          // a new snapshot starts as a copy
    else recallSnapshot (i);
    activeSnap = i;
}

void OmniChainProcessor::clearSnapshots()
{
    apvts.state.removeChild (apvts.state.getChildWithName ("Snapshots"), nullptr);
    activeSnap = 0;
    if (auto* p = apvts.getParameter ("snap")) setParamValue (p, 0.0f);
}

int OmniChainProcessor::snapParamIndex() const
{
    if (auto* p = apvts.getRawParameterValue ("snap")) return jlimit (0, kNumSnaps - 1, roundToInt (p->load()) - 1);
    return 0;
}

// ------------------------------------------------------------------ parallel routing
static const char* const kRtProps[] = { "rtParallel", "rtSplit", "rtMerge", "rtLanes", "rtLevelA", "rtLevelB", "rtPanA", "rtPanB", "rtXover" };

OmniChainProcessor::Routing OmniChainProcessor::getRouting() const
{
    const auto& st = apvts.state;
    Routing r;
    r.parallel = (bool) st.getProperty ("rtParallel", false);
    r.split = jlimit (0, oc::kNumSlots - 1, (int) st.getProperty ("rtSplit", 0));
    r.merge = jlimit (r.split + 1, oc::kNumSlots, (int) st.getProperty ("rtMerge", 4));
    r.lanes = (uint32) (int) st.getProperty ("rtLanes", 0b1100);
    r.levelA = jlimit (-60.0f, 6.0f, (float) (double) st.getProperty ("rtLevelA", -3.0));
    r.levelB = jlimit (-60.0f, 6.0f, (float) (double) st.getProperty ("rtLevelB", -3.0));
    r.panA = jlimit (-1.0f, 1.0f, (float) (double) st.getProperty ("rtPanA", 0.0));
    r.panB = jlimit (-1.0f, 1.0f, (float) (double) st.getProperty ("rtPanB", 0.0));
    const float xo = (float) (double) st.getProperty ("rtXover", 0.0);
    r.xoverHz = xo > 0.0f ? jlimit (kXoverMinHz, kXoverMaxHz, xo) : 0.0f;
    return r;
}

void OmniChainProcessor::setRouting (const Routing& r)
{
    auto& st = apvts.state;
    st.setProperty ("rtParallel", r.parallel, nullptr);
    st.setProperty ("rtSplit", jlimit (0, oc::kNumSlots - 1, r.split), nullptr);
    st.setProperty ("rtMerge", jlimit (jlimit (0, oc::kNumSlots - 1, r.split) + 1, oc::kNumSlots, r.merge), nullptr);
    st.setProperty ("rtLanes", (int) (r.lanes & 0xff), nullptr);
    st.setProperty ("rtLevelA", r.levelA, nullptr); st.setProperty ("rtLevelB", r.levelB, nullptr);
    st.setProperty ("rtPanA", r.panA, nullptr);     st.setProperty ("rtPanB", r.panB, nullptr);
    if (r.xoverHz > 0.0f) st.setProperty ("rtXover", jlimit (kXoverMinHz, kXoverMaxHz, r.xoverHz), nullptr);
    else st.removeProperty ("rtXover", nullptr);   // full-band split: leave no trace, so older versions read the state as before
    pushRoutingToEngine();
}

void OmniChainProcessor::pushRoutingToEngine()
{
    const auto r = getRouting();
    if (! r.parallel) { engine.setRouting (-1, -1, 0u, 1.0f, 1.0f, 0.0f, 0.0f); return; }
    engine.setRouting (r.split, r.merge, r.lanes, oc::dbToGain (r.levelA), oc::dbToGain (r.levelB), r.panA, r.panB, r.xoverHz);
}

// ------------------------------------------------------------------ modulation
const char* const OmniChainProcessor::kModSources[5] = { "Off", "LFO", "Envelope", "Steps", "Random" };
const char* const OmniChainProcessor::kModShapes[5]  = { "Sine", "Triangle", "Square", "Saw up", "Saw down" };

OmniChainProcessor::ModDef OmniChainProcessor::getMod (int i) const
{
    ModDef d;
    const auto mods = apvts.state.getChildWithName ("Mods");
    const auto t = mods.getChildWithProperty ("i", i);
    if (! t.isValid()) return d;
    d.source = jlimit (0, 4, (int) t.getProperty ("src", 0));
    d.shape = jlimit (0, 4, (int) t.getProperty ("shape", 0));
    d.sync = jlimit (0, oc::kNumSync, (int) t.getProperty ("sync", 0));
    d.rateHz = jlimit (0.01f, 40.0f, (float) (double) t.getProperty ("rate", 1.0));
    d.attackMs = jlimit (1.0f, 2000.0f, (float) (double) t.getProperty ("att", 10.0));
    d.releaseMs = jlimit (5.0f, 5000.0f, (float) (double) t.getProperty ("rel", 250.0));
    d.sens = jlimit (0.0f, 1.0f, (float) (double) t.getProperty ("sens", 0.5));
    StringArray st; st.addTokens (t.getProperty ("steps").toString(), ",", "");
    for (int k = 0; k < 8 && k < st.size(); ++k) d.steps[k] = jlimit (0.0f, 1.0f, st[k].getFloatValue());
    for (int k = 0; k < 2; ++k)
    {
        const String n (k + 1);
        d.tSlot[k] = jlimit (-1, oc::kNumSlots - 1, (int) t.getProperty ("slot" + n, -1));
        d.tKnob[k] = jlimit (0, oc::kParamsPerSlot - 1, (int) t.getProperty ("knob" + n, 0));
        d.depth[k] = jlimit (-1.0f, 1.0f, (float) (double) t.getProperty ("depth" + n, 0.5));
    }
    return d;
}

void OmniChainProcessor::setMod (int i, const ModDef& d)
{
    if (! isPositiveAndBelow (i, oc::Engine::kNumMods)) return;
    auto mods = apvts.state.getOrCreateChildWithName ("Mods", nullptr);
    auto t = mods.getChildWithProperty ("i", i);
    if (! t.isValid()) { t = ValueTree ("Mod"); t.setProperty ("i", i, nullptr); mods.appendChild (t, nullptr); }
    t.setProperty ("src", d.source, nullptr); t.setProperty ("shape", d.shape, nullptr); t.setProperty ("sync", d.sync, nullptr);
    t.setProperty ("rate", d.rateHz, nullptr); t.setProperty ("att", d.attackMs, nullptr); t.setProperty ("rel", d.releaseMs, nullptr);
    t.setProperty ("sens", d.sens, nullptr);
    StringArray st; for (float v : d.steps) st.add (String (v, 3));
    t.setProperty ("steps", st.joinIntoString (","), nullptr);
    for (int k = 0; k < 2; ++k)
    {
        const String n (k + 1);
        t.setProperty ("slot" + n, d.tSlot[k], nullptr); t.setProperty ("knob" + n, d.tKnob[k], nullptr); t.setProperty ("depth" + n, d.depth[k], nullptr);
    }
    pushModsToEngine();
}

void OmniChainProcessor::clearMods()
{
    apvts.state.removeChild (apvts.state.getChildWithName ("Mods"), nullptr);
    pushModsToEngine();
}

void OmniChainProcessor::pushModsToEngine()
{
    for (int i = 0; i < oc::Engine::kNumMods; ++i)
    {
        const auto d = getMod (i);
        auto& m = engine.mods[i];
        m.shape = d.shape; m.sync = d.sync; m.rateHz = d.rateHz; m.attackMs = d.attackMs; m.releaseMs = d.releaseMs; m.sens = d.sens;
        for (int k = 0; k < 8; ++k) m.steps[k] = d.steps[k];
        for (int k = 0; k < 2; ++k) { m.tSlot[k] = d.tSlot[k]; m.tKnob[k] = d.tKnob[k]; m.depth[k] = d.depth[k]; }
        m.source = d.source;                             // last: the engine only reads a modulator once it's on
    }
}

String OmniChainProcessor::describeModTarget (int slot, int knob)
{
    if (! isPositiveAndBelow (slot, oc::kNumSlots)) return "None";
    const auto& info = oc::getInfo (getSlotType (slot));
    const char* kn = isPositiveAndBelow (knob, oc::kParamsPerSlot) ? info.params[knob].name : nullptr;
    return String (slot + 1) + " " + String (info.name) + ": " + (kn ? String (kn) : String ("(no knob)"));
}

// ------------------------------------------------------------------ undo / redo, A/B
ValueTree OmniChainProcessor::captureSound()
{
    const auto st = apvts.copyState();                     // flushes knob values into the tree first
    ValueTree t ("Sound");
    for (int i = 0; i < st.getNumChildren(); ++i)
    {
        const auto c = st.getChild (i);
        if (c.hasProperty ("id") && c.hasProperty ("value") && c.getProperty ("id").toString() != "snap") t.appendChild (c.createCopy(), nullptr);
    }
    for (int s = 0; s < oc::kNumSlots; ++s)
    {
        t.setProperty ("res" + String (s + 1), getSlotFile (s).getFullPathName(), nullptr);
        t.setProperty ("res" + String (s + 1) + "b", getSlotFileB (s).getFullPathName(), nullptr);
    }
    for (auto* k : kRtProps) if (st.hasProperty (k)) t.setProperty (k, st.getProperty (k), nullptr);
    for (int s = 0; s < oc::kNumSlots; ++s)
        for (const String k : { "match" + String (s + 1), "matchName" + String (s + 1) })
            if (st.hasProperty (k)) t.setProperty (k, st.getProperty (k), nullptr);
    if (auto m = st.getChildWithName ("Mods"); m.isValid()) t.appendChild (m.createCopy(), nullptr);
    return t;
}

String OmniChainProcessor::soundSignature (const ValueTree& t)
{
    String sig;
    if (auto m = t.getChildWithName ("Mods"); m.isValid()) sig << m.toXmlString (XmlElement::TextFormat().singleLine());
    for (int i = 0; i < t.getNumChildren(); ++i) { const auto c = t.getChild (i); if (! c.hasProperty ("id")) continue; sig << c.getProperty ("id").toString() << '=' << String ((double) c.getProperty ("value"), 4) << ';'; }
    for (int s = 0; s < oc::kNumSlots; ++s) sig << t.getProperty ("res" + String (s + 1)).toString() << '|' << t.getProperty ("res" + String (s + 1) + "b").toString() << ';';
    for (auto* k : kRtProps) sig << t.getProperty (k).toString() << ';';
    for (int s = 0; s < oc::kNumSlots; ++s) sig << t.getProperty ("match" + String (s + 1)).toString() << ';';
    return sig;
}

// Put a snapshot back. Only slots whose effect or files changed reload their files (NAM captures take a moment).
void OmniChainProcessor::applySound (const ValueTree& t)
{
    if (! t.isValid()) return;
    for (auto* k : kRtProps) { if (t.hasProperty (k)) apvts.state.setProperty (k, t.getProperty (k), nullptr); else apvts.state.removeProperty (k, nullptr); }
    pushRoutingToEngine();
    copyMatchProps (t);
    apvts.state.removeChild (apvts.state.getChildWithName ("Mods"), nullptr);
    if (auto m = t.getChildWithName ("Mods"); m.isValid()) apvts.state.appendChild (m.createCopy(), nullptr);
    pushModsToEngine();
    int oldType[oc::kNumSlots]; String oldA[oc::kNumSlots], oldB[oc::kNumSlots];
    for (int s = 0; s < oc::kNumSlots; ++s) { oldType[s] = getSlotType (s); oldA[s] = getSlotFile (s).getFullPathName(); oldB[s] = getSlotFileB (s).getFullPathName(); }
    for (int i = 0; i < t.getNumChildren(); ++i)
    {
        const auto c = t.getChild (i);
        if (auto* p = apvts.getParameter (c.getProperty ("id").toString())) setParamValue (p, p->convertTo0to1 ((float) c.getProperty ("value")));
    }
    defaultMissingParams (t);
    for (int s = 0; s < oc::kNumSlots; ++s)
    {
        const String a = t.getProperty ("res" + String (s + 1)).toString(), b = t.getProperty ("res" + String (s + 1) + "b").toString();
        const int type = getSlotType (s);
        setSlotPath (s, a); setSlotPathB (s, b);
        if (! oc::typeUsesResource (type)) { if (oc::typeUsesResource (oldType[s])) engine.setSlotResource (s, nullptr); slotError[s].clear(); continue; }
        if (type == oldType[s] && a == oldA[s] && b == oldB[s]) continue;
        if (a.isEmpty()) { engine.setSlotResource (s, nullptr); slotError[s].clear(); }
        else if (! loadSlotFile (s, resolveLibraryFile (savedPathToFile (a)))) { engine.setSlotResource (s, nullptr); setSlotPath (s, a); }
    }
}

// userEdit = the change came from someone using the window; other changes (automation, MIDI) only move the baseline
void OmniChainProcessor::historyTick (bool userEdit)
{
    auto now = captureSound();
    const auto sig = soundSignature (now);
    if (! committed.isValid()) { committed = now; committedSig = sig; return; }
    if (sig == committedSig) return;
    if (! userEdit) { committed = now; committedSig = sig; return; }
    undoStack.push_back (committed);
    if (undoStack.size() > 100) undoStack.erase (undoStack.begin());
    redoStack.clear();
    committed = now; committedSig = sig;
}

void OmniChainProcessor::undo()
{
    historyTick (true);
    if (undoStack.empty()) return;
    redoStack.push_back (committed);
    committed = undoStack.back(); undoStack.pop_back();
    applySound (committed);
    committedSig = soundSignature (captureSound());
}

void OmniChainProcessor::redo()
{
    historyTick (true);
    if (redoStack.empty()) return;
    undoStack.push_back (committed);
    committed = redoStack.back(); redoStack.pop_back();
    applySound (committed);
    committedSig = soundSignature (captureSound());
}

void OmniChainProcessor::switchAB (int which)
{
    which = jlimit (0, 1, which);
    if (which == abActive) return;
    abSlots[abActive] = captureSound();
    if (! abSlots[which].isValid()) abSlots[which] = abSlots[abActive].createCopy();   // B starts as a copy of A
    applySound (abSlots[which]);
    abActive = which;
}

void OmniChainProcessor::copyABToOther()
{
    abSlots[1 - abActive] = captureSound();
}

void OmniChainProcessor::setTrails (bool on)
{
    engine.trails = on;
    apvts.state.setProperty ("trails", on, nullptr);
}

// ------------------------------------------------------------------ slot helpers
void OmniChainProcessor::setParamValue (RangedAudioParameter* p, float normalised)
{
    if (p == nullptr) return;
    normalised = jlimit (0.0f, 1.0f, normalised);
    if (std::abs (p->getValue() - normalised) < 1.0e-7f) return;
    p->beginChangeGesture();
    p->setValueNotifyingHost (normalised);
    p->endChangeGesture();
}

int OmniChainProcessor::getSlotType (int slot) const
{
    return jlimit (0, oc::NumEffectTypes - 1, (int) std::lround (apvts.getRawParameterValue (pid (slot, "type"))->load()));
}

void OmniChainProcessor::resetSlotParams (int slot)
{
    const auto& info = oc::getInfo (getSlotType (slot));
    for (int k = 0; k < oc::kParamsPerSlot; ++k)
        setParamValue (param (slot, "p" + String (k + 1)), info.params[k].name ? oc::paramToNorm (info.params[k], info.params[k].def) : 0.5f);
    auto* mix = param (slot, "mix"); setParamValue (mix, mix->convertTo0to1 (info.defaultMix * 100.0f));
    auto* lvl = param (slot, "lvl"); setParamValue (lvl, lvl->convertTo0to1 (0.0f));
}

void OmniChainProcessor::setSlotType (int slot, int type, bool applyDefaults)
{
    auto* tp = param (slot, "type");
    if (type != getSlotType (slot)) clearSlotResource (slot);
    setParamValue (tp, tp->convertTo0to1 ((float) type));
    if (applyDefaults)
    {
        resetSlotParams (slot);
        setParamValue (param (slot, "byp"), 0.0f);
        setParamValue (param (slot, "kd"), 0.0f);
        setParamValue (param (slot, "tail"), 0.0f);
    }
}

void OmniChainProcessor::moveSlot (int from, int to)
{
    if (from == to || ! isPositiveAndBelow (from, oc::kNumSlots) || ! isPositiveAndBelow (to, oc::kNumSlots)) return;
    engine.requestMove (from, to);
    std::vector<std::array<float, kNumSlotParamIds>> v ((size_t) oc::kNumSlots);
    for (int s = 0; s < oc::kNumSlots; ++s)
        for (int j = 0; j < kNumSlotParamIds; ++j) v[(size_t) s][(size_t) j] = param (s, kSlotParamIds[j])->getValue();
    const auto item = v[(size_t) from];
    v.erase (v.begin() + from);
    v.insert (v.begin() + to, item);
    StringArray paths, pathsB, errs;
    for (int s = 0; s < oc::kNumSlots; ++s) { paths.add (getSlotFile (s).getFullPathName()); pathsB.add (getSlotFileB (s).getFullPathName()); errs.add (slotError[s]); }
    paths.move (from, to); pathsB.move (from, to); errs.move (from, to);
    {
        // the slot keeps its path (A or B) when it moves
        auto r = getRouting();
        Array<int> bits; for (int s = 0; s < oc::kNumSlots; ++s) bits.add ((int) ((r.lanes >> s) & 1u));
        bits.move (from, to);
        r.lanes = 0; for (int s = 0; s < oc::kNumSlots; ++s) if (bits[s]) r.lanes |= (1u << s);
        if (apvts.state.hasProperty ("rtLanes")) setRouting (r);
    }
    for (int s = 0; s < oc::kNumSlots; ++s) { setSlotPath (s, paths[s]); setSlotPathB (s, pathsB[s]); slotError[s] = errs[s]; }
    {
        // Looper settings travel with the slot, like its loops
        std::vector<std::array<float, oc::loop::kNumOpts>> lo ((size_t) oc::kNumSlots);
        for (int s = 0; s < oc::kNumSlots; ++s) std::copy (std::begin (loopOpts[s]), std::end (loopOpts[s]), lo[(size_t) s].begin());
        const auto row = lo[(size_t) from];
        lo.erase (lo.begin() + from); lo.insert (lo.begin() + to, row);
        for (int s = 0; s < oc::kNumSlots; ++s) std::copy (lo[(size_t) s].begin(), lo[(size_t) s].end(), loopOpts[s]);
        pushLoopOpts();
        // and so do Tone Match curves
        std::vector<ToneMatchData> tm; for (int s = 0; s < oc::kNumSlots; ++s) tm.push_back (getToneMatch (s));
        const auto one = tm[(size_t) from];
        tm.erase (tm.begin() + from); tm.insert (tm.begin() + to, one);
        for (int s = 0; s < oc::kNumSlots; ++s) setToneMatch (s, tm[(size_t) s]);
    }
    for (int s = 0; s < oc::kNumSlots; ++s)
        for (int j = 0; j < kNumSlotParamIds; ++j) setParamValue (param (s, kSlotParamIds[j]), v[(size_t) s][(size_t) j]);
    // modulation targets follow their effect to its new place
    Array<int> where; for (int s = 0; s < oc::kNumSlots; ++s) where.add (s);
    where.move (from, to);                               // where[newIndex] = oldIndex
    for (int m = 0; m < oc::Engine::kNumMods; ++m)
    {
        auto d = getMod (m); bool changed = false;
        for (int t = 0; t < 2; ++t)
            if (d.tSlot[t] >= 0) { const int ni = where.indexOf (d.tSlot[t]); if (ni != d.tSlot[t]) { d.tSlot[t] = ni; changed = true; } }
        if (changed) setMod (m, d);
    }
}

void OmniChainProcessor::copySlot (int from, int to)
{
    if (from == to) return;
    engine.setSlotResource (to, engine.getSlotResource (from));
    setSlotPath (to, getSlotFile (from).getFullPathName());
    setSlotPathB (to, getSlotFileB (from).getFullPathName());
    slotError[to] = slotError[from];
    std::copy (std::begin (loopOpts[from]), std::end (loopOpts[from]), loopOpts[to]);
    pushLoopOpts();
    setToneMatch (to, getToneMatch (from));
    for (int j = 0; j < kNumSlotParamIds; ++j)
        setParamValue (param (to, kSlotParamIds[j]), param (from, kSlotParamIds[j])->getValue());
}

void OmniChainProcessor::applyPreset (const PresetDef& p)
{
    for (int s = 0; s < oc::kNumSlots; ++s)
    {
        if (s < (int) p.slots.size())
        {
            const auto& ps = p.slots[(size_t) s];
            setSlotType (s, ps.type, true);
            const auto& info = oc::getInfo (ps.type);
            for (int k = 0; k < (int) ps.values.size() && k < oc::kParamsPerSlot; ++k)
                if (! std::isnan (ps.values[(size_t) k]) && info.params[k].name)
                    setParamValue (param (s, "p" + String (k + 1)), oc::paramToNorm (info.params[k], ps.values[(size_t) k]));
            if (! std::isnan (ps.mix)) { auto* m = param (s, "mix"); setParamValue (m, m->convertTo0to1 (ps.mix)); }
            auto* l = param (s, "lvl"); setParamValue (l, l->convertTo0to1 (ps.level));
            setParamValue (param (s, "byp"), ps.bypass ? 1.0f : 0.0f);
            if (ps.file != nullptr)
            {
                const auto lib = getLibraryFolder();
                const auto f = lib.getChildFile (String::fromUTF8 (ps.file));
                if (ps.fileB != nullptr && lib.isDirectory()) setSlotPathB (s, lib.getChildFile (String::fromUTF8 (ps.fileB)).getFullPathName());
                if (lib.isDirectory() && f.existsAsFile()) loadSlotFile (s, f);
                else slotError[s] = "Needs the OmniChain Library: " + String::fromUTF8 (ps.file).fromLastOccurrenceOf ("/", false, false);
            }
        }
        else setSlotType (s, oc::FxNone, true);
    }
    auto* in = apvts.getParameter ("in");   setParamValue (in, in->convertTo0to1 (p.inDb));
    auto* out = apvts.getParameter ("out"); setParamValue (out, out->convertTo0to1 (p.outDb));
    auto* mx = apvts.getParameter ("mix");  setParamValue (mx, 1.0f);
    Routing r;
    r.parallel = p.split >= 0;
    if (r.parallel) { r.split = p.split; r.merge = p.merge; r.lanes = p.lanes; r.levelA = p.levelA; r.levelB = p.levelB; r.panA = p.panA; r.panB = p.panB; r.xoverHz = p.xoverHz; }
    setRouting (r);
    clearMods();
    copyMatchProps (ValueTree ("none"));                 // no Tone Match curves in factory presets
    clearSnapshots();                                    // factory presets start with one snapshot
    currentPresetName = p.name;
    markClean();
}

File OmniChainProcessor::getUserPresetFolder()
{
    auto f = File::getSpecialLocation (File::userDocumentsDirectory).getChildFile ("OmniChain Presets");
    if (! f.exists()) f.createDirectory();
    return f;
}

bool OmniChainProcessor::savePresetFile (const File& f)
{
    if (apvts.state.getChildWithName ("Snapshots").isValid()) storeSnapshot (activeSnap);   // the snapshot you're on keeps its latest edits
    auto state = apvts.copyState();
    state.setProperty ("presetName", f.getFileNameWithoutExtension(), nullptr);
    state.setProperty ("formatVersion", kStateFormat, nullptr);
    for (int s = 0; s < oc::kNumSlots; ++s)
        for (const String k : { "res" + String (s + 1), "res" + String (s + 1) + "b" })
            if (state.hasProperty (k) && state.getProperty (k).toString().isNotEmpty()) state.setProperty (k, portablePath (savedPathToFile (state.getProperty (k).toString())), nullptr);
    auto xml = state.createXml();
    if (xml == nullptr || ! xml->writeTo (f)) return false;
    currentPresetName = f.getFileNameWithoutExtension();
    markClean();
    return true;
}

bool OmniChainProcessor::loadPresetFile (const File& f)
{
    auto xml = XmlDocument::parse (f);
    if (xml == nullptr || ! xml->hasTagName (apvts.state.getType())) return false;
    auto tree = ValueTree::fromXml (*xml);
    for (int i = 0; i < tree.getNumChildren(); ++i)
    {
        auto c = tree.getChild (i);
        if (! c.hasProperty ("id")) continue;
        if (auto* p = apvts.getParameter (c.getProperty ("id").toString()))
            setParamValue (p, p->convertTo0to1 ((float) c.getProperty ("value")));
    }
    defaultMissingParams (tree);
    for (int s = 0; s < oc::kNumSlots; ++s)
    {
        setSlotPath (s, tree.getProperty ("res" + String (s + 1)).toString());
        setSlotPathB (s, tree.getProperty ("res" + String (s + 1) + "b").toString());
    }
    for (auto* k : kRtProps) { if (tree.hasProperty (k)) apvts.state.setProperty (k, tree.getProperty (k), nullptr); else apvts.state.removeProperty (k, nullptr); }
    pushRoutingToEngine();
    copyMatchProps (tree);
    apvts.state.removeChild (apvts.state.getChildWithName ("Snapshots"), nullptr);
    if (auto sn = tree.getChildWithName ("Snapshots"); sn.isValid()) apvts.state.appendChild (sn.createCopy(), nullptr);
    apvts.state.removeChild (apvts.state.getChildWithName ("Mods"), nullptr);
    if (auto m = tree.getChildWithName ("Mods"); m.isValid()) apvts.state.appendChild (m.createCopy(), nullptr);
    pushModsToEngine();
    activeSnap = snapParamIndex();
    migrateOldState ((int) tree.getProperty ("formatVersion", 1));
    reloadResourcesFromState();
    currentPresetName = f.getFileNameWithoutExtension();
    markClean();
    return true;
}

// ------------------------------------------------------------------ file-based slots
void OmniChainProcessor::setSlotPath (int slot, const String& path)
{
    apvts.state.setProperty ("res" + String (slot + 1), path, nullptr);
}

void OmniChainProcessor::setSlotPathB (int slot, const String& path)
{
    apvts.state.setProperty ("res" + String (slot + 1) + "b", path, nullptr);
}

// Paths are stored as full paths, except factory-library files in presets: "OmniChain Library/IR/...", so a preset
// works on any computer (and shared presets don't carry your user name).
File OmniChainProcessor::savedPathToFile (const String& p)
{
    if (p.isEmpty()) return {};
    if (p.startsWith ("OmniChain Library/"))
    {
        const auto lib = getLibraryFolder();
        const auto rest = p.fromFirstOccurrenceOf ("/", false, false);
        return lib.isDirectory() ? lib.getChildFile (rest) : File::getSpecialLocation (File::userDocumentsDirectory).getChildFile (p);
    }
    return File (p);
}

String OmniChainProcessor::portablePath (const File& f)
{
    const auto lib = getLibraryFolder();
    if (f != File() && lib.isDirectory() && f.isAChildOf (lib)) return "OmniChain Library/" + f.getRelativePathFrom (lib).replaceCharacter ('\\', '/');
    return f.getFullPathName();
}

File OmniChainProcessor::getSlotFileB (int slot) const
{
    return savedPathToFile (apvts.state.getProperty ("res" + String (slot + 1) + "b").toString());
}

File OmniChainProcessor::getSlotFile (int slot) const
{
    return savedPathToFile (apvts.state.getProperty ("res" + String (slot + 1)).toString());
}

void OmniChainProcessor::clearSlotResource (int slot)
{
    engine.setSlotResource (slot, nullptr);
    setSlotPath (slot, {});
    setSlotPathB (slot, {});
    slotError[slot].clear();
}

// The factory library (NAM captures + IRs) can live in several places; the first one found wins.
// After the library appears: retry slots that were waiting for it (a factory preset is simply loaded again)
void OmniChainProcessor::reloadMissingFiles()
{
    bool missing = false;
    for (int s = 0; s < oc::kNumSlots; ++s) missing |= slotError[s].isNotEmpty();
    if (! missing) return;
    for (int i = 0; i < getNumPrograms(); ++i)
        if (getProgramName (i) == currentPresetName && ! isModified()) { setCurrentProgram (i); return; }
    reloadResourcesFromState();
}

// A folder counts as the library when it holds the NAM and IR sub-folders.
static bool looksLikeLibrary (const File& f) { return f.isDirectory() && (f.getChildFile ("NAM").isDirectory() || f.getChildFile ("IR").isDirectory()); }

Array<File> OmniChainProcessor::getLibrarySearchPlaces()
{
    const String name ("OmniChain Library");
    Array<File> c;
    const File chosen (globalSettings().getValue ("libraryFolder"));
    if (chosen.getFullPathName().isNotEmpty()) c.add (chosen);
    const auto home = File::getSpecialLocation (File::userHomeDirectory);
    c.add (File::getSpecialLocation (File::userDocumentsDirectory).getChildFile (name));
    c.add (home.getChildFile ("Documents").getChildFile (name));
    // Windows 11 often keeps Documents inside OneDrive ("OneDrive" or "OneDrive - Company")
    for (auto& od : home.findChildFiles (File::findDirectories, false, "OneDrive*"))
        for (auto* sub : { "Documents", "Dokumente", "Documentos", "Documenti", "ドキュメント" })
            c.add (od.getChildFile (sub).getChildFile (name));
    c.add (File::getSpecialLocation (File::commonApplicationDataDirectory).getChildFile ("OmniChain").getChildFile (name));   // Windows installer
    c.add (File::getSpecialLocation (File::userApplicationDataDirectory).getChildFile ("OmniChain").getChildFile (name));
   #if JUCE_MAC
    c.add (File ("~/Library/Application Support/OmniChain").getChildFile (name));
    c.add (File ("/Library/Application Support/OmniChain").getChildFile (name));
   #endif
    // next to the app or plugin, up to a few folders above it (e.g. the unzipped download kept as it is)
    for (auto start : { File::getSpecialLocation (File::currentExecutableFile), File::getSpecialLocation (File::currentApplicationFile) })
    {
        auto d = start.getParentDirectory();
        for (int up = 0; up < 5 && d.getParentDirectory() != d; ++up, d = d.getParentDirectory())
        {
            c.add (d.getChildFile (name));
            c.add (d.getChildFile ("Resources").getChildFile (name));
        }
    }
    // an unzipped download left in Downloads or on the Desktop
    for (auto* where : { "Downloads", "Desktop" })
    {
        const auto base = home.getChildFile (where);
        c.add (base.getChildFile (name));
        for (auto& sub : base.findChildFiles (File::findDirectories, false, "OmniChain*"))
        {
            c.add (sub.getChildFile (name));
            for (auto& sub2 : sub.findChildFiles (File::findDirectories, false, "OmniChain*")) c.add (sub2.getChildFile (name));
        }
    }
    return c;
}

static std::mutex libMutex;
static File libCached;
static uint32 libLastLook = 0;

File OmniChainProcessor::getLibraryFolder()
{
    // remembered once found; looked for again at most every 2 s while missing
    std::lock_guard<std::mutex> lock (libMutex);
    auto& cached = libCached; auto& lastLook = libLastLook;
    if (looksLikeLibrary (cached)) return cached;
    const auto now = Time::getMillisecondCounter();
    if (lastLook != 0 && now - lastLook < 2000) return {};
    lastLook = now;
    for (auto& f : getLibrarySearchPlaces()) if (looksLikeLibrary (f)) { cached = f; return f; }
    cached = File();
    return {};
}

// Set up the library from a downloaded zip (OmniChain-Library.zip or a whole OmniChain download zip) or a folder.
// A zip is unpacked into Documents/OmniChain Library; a folder is used where it is.
bool OmniChainProcessor::installLibrary (const File& src, String& message, const File& destParent)
{
    const String name ("OmniChain Library");
    if (src.isDirectory())
    {
        File lib = looksLikeLibrary (src) ? src : src.getChildFile (name);
        if (! looksLikeLibrary (lib))
            for (auto& d : src.findChildFiles (File::findDirectories, true, name)) if (looksLikeLibrary (d)) { lib = d; break; }
        if (! looksLikeLibrary (lib)) { message = "That folder doesn't contain the OmniChain Library (it should hold NAM and IR folders)."; return false; }
        globalSettings().setValue ("libraryFolder", lib.getFullPathName());
        globalSettings().saveIfNeeded();
        { std::lock_guard<std::mutex> lock (libMutex); libCached = lib; }
        message = "Using the library in " + lib.getFullPathName();
        return true;
    }
    if (! src.hasFileExtension ("zip")) { message = "Pick OmniChain-Library.zip (or the OmniChain download zip), or the unzipped OmniChain Library folder."; return false; }
    ZipFile zip (src);
    const auto dest = (destParent.isDirectory() ? destParent : File::getSpecialLocation (File::userDocumentsDirectory)).getChildFile (name);
    int written = 0;
    for (int i = 0; i < zip.getNumEntries(); ++i)
    {
        const auto* e = zip.getEntry (i);
        if (e == nullptr || e->isSymbolicLink) continue;
        const auto path = e->filename.replaceCharacter ('\\', '/');
        const int at = path.indexOf (name + "/");
        if (at < 0 || path.endsWithChar ('/') || path.contains ("__MACOSX")) continue;
        const auto rel = path.substring (at + name.length() + 1);
        if (rel.isEmpty() || rel.contains ("..")) continue;
        const auto out = dest.getChildFile (rel);
        out.getParentDirectory().createDirectory();
        std::unique_ptr<InputStream> in (zip.createStreamForEntry (i));
        if (in == nullptr) continue;
        out.deleteFile();
        FileOutputStream os (out);
        if (os.openedOk() && os.writeFromInputStream (*in, -1) >= 0) { os.flush(); ++written; }
    }
    if (written == 0 || ! looksLikeLibrary (dest)) { message = "No OmniChain Library was found inside " + src.getFileName() + "."; return false; }
    globalSettings().setValue ("libraryFolder", dest.getFullPathName());
    globalSettings().saveIfNeeded();
    { std::lock_guard<std::mutex> lock (libMutex); libCached = dest; }
    message = "Installed " + String (written) + " files to " + dest.getFullPathName();
    return true;
}

// A downloaded zip that holds the library, if one is lying in Downloads or on the Desktop
File OmniChainProcessor::findLibraryZip()
{
    const auto home = File::getSpecialLocation (File::userHomeDirectory);
    Array<File> zips;
    for (auto* where : { "Downloads", "Desktop" })
        zips.addArray (home.getChildFile (where).findChildFiles (File::findFiles, false, "OmniChain*.zip"));
    File best;
    for (auto& z : zips)
    {
        ZipFile zip (z);
        bool has = false;
        for (int i = 0; i < zip.getNumEntries() && ! has; ++i) if (auto* e = zip.getEntry (i)) has = e->filename.contains ("OmniChain Library/NAM/");
        if (has && (best == File() || z.getLastModificationTime() > best.getLastModificationTime())) best = z;
    }
    return best;
}

// A path saved on another computer (or before the library moved) is re-found inside the local library.
File OmniChainProcessor::resolveLibraryFile (const File& saved)
{
    if (saved.existsAsFile()) return saved;
    const auto path = saved.getFullPathName().replaceCharacter ('\\', '/');
    const int i = path.indexOf ("OmniChain Library/");
    const auto lib = getLibraryFolder();
    if (i >= 0 && lib.isDirectory())
    {
        const auto f = lib.getChildFile (path.substring (i + 18));
        if (f.existsAsFile()) return f;
    }
    return saved;
}

File OmniChainProcessor::findResourceByName (const String& fileName, bool nam)
{
    if (fileName.isEmpty()) return {};
    Array<File> roots { getContentFolder (nam), getContentFolder (! nam) };
    if (auto lib = getLibraryFolder(); lib.isDirectory()) roots.add (lib);
    for (const auto& r : roots)
    {
        if (r.getChildFile (fileName).existsAsFile()) return r.getChildFile (fileName);
        for (const auto& f : r.findChildFiles (File::findFiles, true, fileName)) if (f.getFileName().equalsIgnoreCase (fileName)) return f;
    }
    if (auto in = getInboxFolder().getChildFile (fileName); in.existsAsFile()) return in;    // Downloads: top level only
    return {};
}

File OmniChainProcessor::getContentFolder (bool nam)
{
    auto f = File::getSpecialLocation (File::userDocumentsDirectory).getChildFile (nam ? "OmniChain NAM Models" : "OmniChain IRs");
    if (! f.exists()) f.createDirectory();
    return f;
}

std::shared_ptr<const oc::Resource> OmniChainProcessor::loadIr (const File& f, String& error, double maxSeconds)
{
    std::unique_ptr<AudioFormatReader> reader (formats.createReaderFor (f));
    if (reader == nullptr) { error = "Can't read this audio file."; return nullptr; }
    if (reader->sampleRate <= 0 || reader->lengthInSamples <= 0) { error = "Empty audio file."; return nullptr; }
    if (! (reader->sampleRate >= 8000.0 && reader->sampleRate <= 384000.0)) { error = "This file's sample rate makes no sense; it may be damaged."; return nullptr; }
    const int len = (int) jmin<int64> (reader->lengthInSamples, (int64) (reader->sampleRate * maxSeconds));
    const int nch = (int) jmin<unsigned int> (2u, reader->numChannels);
    AudioBuffer<float> buf (nch, len);
    reader->read (&buf, 0, len, 0, true, nch > 1);
    auto ir = std::make_shared<oc::IrResource>();
    ir->sampleRate = reader->sampleRate;
    ir->name = f.getFileName().toStdString();
    float peak = 0.0f;
    for (int c = 0; c < nch; ++c)
    {
        ir->ch[c].assign (buf.getReadPointer (c), buf.getReadPointer (c) + len);
        for (auto& x : ir->ch[c]) { if (! std::isfinite (x)) x = 0.0f; peak = jmax (peak, std::abs (x)); }   // a damaged file can't blow up the sound
    }
    if (peak <= 0.0f) { error = "This IR is silent."; return nullptr; }
    if (peak > 16.0f) for (auto& ch : ir->ch) for (auto& x : ch) x /= peak;
    return ir;
}

static double irFileSeconds (AudioFormatManager& fm, const File& f)
{
    std::unique_ptr<AudioFormatReader> reader (fm.createReaderFor (f));
    return reader != nullptr && reader->sampleRate > 0 ? (double) reader->lengthInSamples / reader->sampleRate : 0.0;
}

bool OmniChainProcessor::loadSlotFile (int slot, const File& f)
{
    const bool nam = isNamFile (f);
    if (! nam && ! isIrFile (f)) { slotError[slot] = "Unsupported file type: " + f.getFileName(); return false; }
    if (! f.existsAsFile()) { slotError[slot] = "File not found: " + f.getFileName(); return false; }
    // An IR goes to the effect that is there. Any other slot becomes a Cab IR Loader, or an IR Reverb when the file is
    // longer than a cabinet ever rings.
    const int cur = getSlotType (slot);
    const int type = nam ? oc::FxNam : (cur == oc::FxCabIR || cur == oc::FxIrReverb) ? cur
                         : irFileSeconds (formats, f) > oc::kMaxCabIrSeconds ? oc::FxIrReverb : oc::FxCabIR;
    std::shared_ptr<const oc::Resource> res;
    String err;
    if (nam)
    {
        auto r = oc::loadNamFile (f.getFullPathName().toStdString(), getNamLight());
        res = r.resource; err = String (r.error);
    }
    else
    {
        res = loadIr (f, err, type == oc::FxIrReverb ? oc::kMaxIrReverbSeconds : oc::kMaxCabIrSeconds);
        // a second IR to blend with (B) stays with the slot while A changes
        const auto fb = resolveLibraryFile (getSlotFileB (slot));
        if (res != nullptr && getSlotType (slot) == oc::FxCabIR && fb.existsAsFile())
        {
            String errB;
            if (auto b = std::dynamic_pointer_cast<const oc::IrResource> (loadIr (fb, errB)))
            {
                auto both = std::make_shared<oc::IrResource> (*std::static_pointer_cast<const oc::IrResource> (res));
                both->chB[0] = b->ch[0]; both->chB[1] = b->ch[1]; both->sampleRateB = b->sampleRate; both->nameB = b->name;
                res = both;
            }
        }
    }
    if (res == nullptr) { slotError[slot] = err; return false; }

    if (getSlotType (slot) != type) setSlotType (slot, type, true);
    engine.setSlotResource (slot, res);
    setSlotPath (slot, f.getFullPathName());
    slotError[slot].clear();
    lastFileFolder = f.getParentDirectory();
    return true;
}

bool OmniChainProcessor::looksLikeBassCab (const File& f)
{
    // the file and the two folders above it (the library's "IR/Bass Cabs/<cab>/..."), not the whole path: a user name
    // or a project folder with "bass" in it shouldn't count
    const auto p = (f.getFileName() + "/" + f.getParentDirectory().getFileName() + "/" + f.getParentDirectory().getParentDirectory().getFileName()).toLowerCase();
    for (auto* k : { "bass", "8x10", "1x15", "2x15", "svt", "fridge" }) if (p.contains (k)) return true;
    return false;
}

bool OmniChainProcessor::loadSlotFileFromUser (int slot, const File& f)
{
    if (! loadSlotFile (slot, f)) return false;
    if (getSlotType (slot) != oc::FxCabIR) { autoBassLowCut[slot] = false; return true; }
    const auto& lc = oc::getInfo (oc::FxCabIR).params[0];
    auto* p = param (slot, "p1");
    const float hz = oc::paramToReal (lc, p->getValue());
    if (looksLikeBassCab (f))
    {
        if (std::abs (hz - lc.def) < 1.0f) { setParamValue (p, oc::paramToNorm (lc, 35.0f)); autoBassLowCut[slot] = true; }
    }
    else if (autoBassLowCut[slot])
    {
        if (std::abs (hz - 35.0f) < 1.0f) setParamValue (p, oc::paramToNorm (lc, lc.def));
        autoBassLowCut[slot] = false;
    }
    return true;
}

// Blend a second IR (B) into a Cab IR slot; with no A loaded yet it becomes A.
bool OmniChainProcessor::loadSlotFileB (int slot, const File& f)
{
    if (! isIrFile (f)) { slotError[slot] = "The second IR must be a .wav, .aif or .flac file."; return false; }
    const auto a = getSlotFile (slot);
    if (getSlotType (slot) != oc::FxCabIR || engine.getSlotResource (slot) == nullptr || a == File()) return loadSlotFile (slot, f);
    const auto keep = getSlotFileB (slot);
    setSlotPathB (slot, f.getFullPathName());
    if (! loadSlotFile (slot, resolveLibraryFile (a))) { setSlotPathB (slot, keep.getFullPathName()); return false; }
    return true;
}

void OmniChainProcessor::clearSlotFileB (int slot)
{
    if (getSlotFileB (slot) == File()) return;
    setSlotPathB (slot, {});
    if (getSlotFile (slot) != File()) loadSlotFile (slot, resolveLibraryFile (getSlotFile (slot)));
}

void OmniChainProcessor::stepSlotFile (int slot, int delta)
{
    const auto cur = getSlotFile (slot);
    if (! cur.existsAsFile()) return;
    const bool nam = isNamFile (cur);
    auto files = cur.getParentDirectory().findChildFiles (File::findFiles, false, nam ? "*.nam" : "*.wav;*.aif;*.aiff;*.flac");
    if (files.size() < 2) return;
    files.sort();
    const int idx = files.indexOf (cur);
    loadSlotFileFromUser (slot, files[((idx < 0 ? 0 : idx) + delta + files.size()) % files.size()]);
}

void OmniChainProcessor::reloadResourcesFromState()
{
    for (int s = 0; s < oc::kNumSlots; ++s)
    {
        const auto f = getSlotFile (s);
        const int t = getSlotType (s);
        if (! oc::typeUsesResource (t) || f == File())
        {
            engine.setSlotResource (s, nullptr);
            if (! oc::typeUsesResource (t)) { setSlotPath (s, {}); setSlotPathB (s, {}); }
            slotError[s].clear();
            continue;
        }
        if (! loadSlotFile (s, resolveLibraryFile (f)))
        {
            engine.setSlotResource (s, nullptr);
            setSlotPath (s, f.getFullPathName());    // keep the path so the project can be fixed later
        }
    }
}

String OmniChainProcessor::getSlotFileText (int slot, int& severity)
{
    severity = 0;
    if (slotError[slot].isNotEmpty()) { severity = 2; return slotError[slot]; }
    const auto res = engine.getSlotResource (slot);
    if (res == nullptr)
    {
        if (! getLibraryFolder().isDirectory()) { severity = 1; return "Factory library not found - click Load to set it up"; }
        return getSlotType (slot) == oc::FxNam ? "No model loaded - click Load to pick one, or drop a .nam file here"
                                                : "No IR loaded - click Load to pick one, or drop a .wav file here";
    }
    String txt = String::fromUTF8 (res->name.c_str());
    if (auto ir = std::dynamic_pointer_cast<const oc::IrResource> (res))
        if (! ir->nameB.empty()) txt << "  +  " << String::fromUTF8 (ir->nameB.c_str());
    if (getSlotType (slot) == oc::FxNam && ! res->detail.empty())
    {
        // size class and what it really costs on this computer, so heavy captures are easy to spot
        txt << "  |  " << String::fromUTF8 (res->detail.c_str()) << ", CPU " << String (jmax (1, roundToInt (res->cpuPct))) << "%";
        if (res->cpuPct > 12.0f) { severity = 1; txt << " (heavy: try a lite / feather version)"; }
    }
    if (getSlotType (slot) == oc::FxIrReverb)
        if (auto ir = std::dynamic_pointer_cast<const oc::IrResource> (res))
            txt << "  |  " << String ((double) ir->ch[0].size() / ir->sampleRate, 1) << " s";
    if (getSlotType (slot) == oc::FxCabIR)
        if (auto ir = std::dynamic_pointer_cast<const oc::IrResource> (res))
            if ((double) ir->ch[0].size() >= ir->sampleRate * oc::kMaxCabIrSeconds - 1.0) { severity = 1; txt << "  |  long IR: use the IR Reverb effect to hear all of it"; }
    const double sr = engine.getSampleRate();
    if (getSlotType (slot) == oc::FxNam && sr > 0 && std::abs (sr - res->sampleRate) > 1.0)
    {
        severity = 1;
        txt << "  |  model is " << String (res->sampleRate / 1000.0, 1) << " kHz, project " << String (sr / 1000.0, 1) << " kHz";
    }
    return txt;
}

// ------------------------------------------------------------------ standalone helpers
void OmniChainProcessor::copyTunerInput (float* dest, int n) const
{
    const int w = tunerWrite.load (std::memory_order_acquire);
    n = jmin (n, kTunerRing);
    for (int i = 0; i < n; ++i) dest[i] = tunerRing[(size_t) ((w - n + i) & (kTunerRing - 1))];
}

File OmniChainProcessor::getRecordingsFolder()
{
    auto f = File::getSpecialLocation (File::userDocumentsDirectory).getChildFile ("OmniChain Recordings");
    if (! f.exists()) f.createDirectory();
    return f;
}

bool OmniChainProcessor::startRecording()
{
    stopRecording();
    const double sr = getSampleRate();
    if (sr <= 0) return false;
    auto file = getRecordingsFolder().getNonexistentChildFile ("OmniChain " + Time::getCurrentTime().formatted ("%Y-%m-%d %H-%M-%S"), ".wav");
    auto stream = file.createOutputStream();
    if (stream == nullptr) return false;
    WavAudioFormat wav;
    std::unique_ptr<OutputStream> os (stream.release());
    auto* writer = wav.createWriterFor (os.get(), sr, 2, 24, {}, 0);
    if (writer == nullptr) return false;
    os.release();   // the writer owns the stream now
    writerThread.startThread();
    threadedWriter = std::make_unique<AudioFormatWriter::ThreadedWriter> (writer, writerThread, 32768);
    // the DI: mono when OmniChain takes one input, stereo when it takes both
    lastDIRecording = File();
    if (recordDI.load())
    {
        diChans = inputMode.load() == InStereo ? 2 : 1;
        const auto dfile = file.getSiblingFile (file.getFileNameWithoutExtension() + " DI.wav");
        if (auto ds = dfile.createOutputStream())
        {
            std::unique_ptr<OutputStream> dos (ds.release());
            if (auto* dwr = wav.createWriterFor (dos.get(), sr, (unsigned int) diChans, 24, {}, 0))
            {
                dos.release();
                diWriter = std::make_unique<AudioFormatWriter::ThreadedWriter> (dwr, writerThread, 32768);
                lastDIRecording = dfile;
            }
        }
    }
    recordedSamples = 0;
    lastRecording = file;
    const ScopedLock sl (writerLock);
    activeDiWriter = diWriter.get();
    activeWriter = threadedWriter.get();
    return true;
}

void OmniChainProcessor::stopRecording()
{
    {
        const ScopedLock sl (writerLock);
        activeWriter = nullptr;
        activeDiWriter = nullptr;
    }
    threadedWriter.reset();   // flushes and closes the file
    diWriter.reset();
}

// ------------------------------------------------------------------ patches
double OmniChainProcessor::paramChecksum() const
{
    double sum = 0.0; int i = 0;
    for (auto* prm : getParameters()) sum += (double) prm->getValue() * (1.0 + 0.6180339887 * (double) ++i);
    for (int s = 0; s < oc::kNumSlots; ++s) sum += (double) apvts.state.getProperty ("res" + String (s + 1)).toString().hashCode() * 1.0e-9
                                                + (double) apvts.state.getProperty ("res" + String (s + 1) + "b").toString().hashCode() * 1.3e-9;
    return sum;
}

File OmniChainProcessor::getSlotPatchRoot()
{
    auto f = getUserPresetFolder().getChildFile ("Effect Patches");
    if (! f.exists()) f.createDirectory();
    return f;
}

File OmniChainProcessor::getSlotPatchFolder (int type)
{
    return getSlotPatchRoot().getChildFile (File::createLegalFileName (oc::getInfo (type).name));
}

bool OmniChainProcessor::saveSlotPatch (int slot, const File& f)
{
    const int type = getSlotType (slot);
    if (type == oc::FxNone) return false;
    XmlElement x ("OmniChainSlot");
    x.setAttribute ("formatVersion", kStateFormat);
    x.setAttribute ("type", type);
    x.setAttribute ("typeName", oc::getInfo (type).name);
    for (int j = 1; j < kNumSlotParamIds; ++j) x.setAttribute (kSlotParamIds[j], (double) param (slot, kSlotParamIds[j])->getValue());
    x.setAttribute ("res", getSlotFile (slot).getFullPathName());
    if (getSlotFileB (slot) != File()) x.setAttribute ("resB", getSlotFileB (slot).getFullPathName());
    f.getParentDirectory().createDirectory();
    return x.writeTo (f);
}

bool OmniChainProcessor::loadSlotPatch (int slot, const File& f)
{
    auto x = XmlDocument::parse (f);
    if (x == nullptr || ! x->hasTagName ("OmniChainSlot")) return false;
    int type = x->getIntAttribute ("type", -1);
    if (! isPositiveAndBelow (type, oc::NumEffectTypes) || x->getStringAttribute ("typeName") != oc::getInfo (type).name)
    {
        type = -1;                                          // the list grew: find the effect by its name instead
        for (int t = 0; t < oc::NumEffectTypes; ++t) if (x->getStringAttribute ("typeName") == oc::getInfo (t).name) type = t;
        if (type < 0) return false;
    }
    setSlotType (slot, type, true);
    for (int j = 1; j < kNumSlotParamIds; ++j)
        if (x->hasAttribute (kSlotParamIds[j])) setParamValue (param (slot, kSlotParamIds[j]), (float) x->getDoubleAttribute (kSlotParamIds[j]));
    const int ver = x->getIntAttribute ("formatVersion", 2);
    if (ver < kStateFormat) migrateSlot (slot, std::max (2, ver));
    const auto res = x->getStringAttribute ("res"), resB = x->getStringAttribute ("resB");
    if (type == oc::FxCabIR) setSlotPathB (slot, resB.isNotEmpty() ? resolveLibraryFile (File (resB)).getFullPathName() : String());
    if (oc::typeUsesResource (type) && res.isNotEmpty()) loadSlotFile (slot, resolveLibraryFile (File (res)));
    return true;
}

// ------------------------------------------------------------------ window size
// Settings shared by every OmniChain window on this computer.
// Saved straight away on each change (no save timer), and deliberately never destroyed: a plugin's global
// objects are torn down while Windows is closing the host process, and a timer there can deadlock the exit.
static PropertiesFile& globalSettings()
{
    static PropertiesFile* pf = []
    {
        PropertiesFile::Options o;
        o.applicationName = "OmniChain"; o.filenameSuffix = ".settings"; o.folderName = "OmniChain";
       #if JUCE_LINUX
        o.folderName = ".config/OmniChain";
       #endif
        o.osxLibrarySubFolder = "Application Support"; o.millisecondsBeforeSaving = 0;
        return new PropertiesFile (o);
    }();
    return *pf;
}

float OmniChainProcessor::getUiScale()
{
    const float def = (float) globalSettings().getDoubleValue ("uiScale", 1.0);
    return jlimit (0.6f, 2.5f, (float) (double) apvts.state.getProperty ("uiScale", def));
}

void OmniChainProcessor::setUiScale (float s)
{
    s = jlimit (0.6f, 2.5f, s);
    if (std::abs ((float) (double) apvts.state.getProperty ("uiScale", 0.0) - s) < 0.001f) return;
    apvts.state.setProperty ("uiScale", s, nullptr);
    globalSettings().setValue ("uiScale", s);
}

// stored as the room beyond the design size, so the app (taller, with its toolbar) and the plugin share a shape
Point<int> OmniChainProcessor::getUiLogicalSize (Point<int> design)
{
    const int dx = globalSettings().getIntValue ("uiExtraW", 0), dy = globalSettings().getIntValue ("uiExtraH", 0);
    const int x = (int) apvts.state.getProperty ("uiExtraW", dx), y = (int) apvts.state.getProperty ("uiExtraH", dy);
    return { design.x + jlimit (0, design.x * 2, x), design.y + jlimit (0, design.y * 2, y) };
}

void OmniChainProcessor::setUiLogicalSize (Point<int> design, Point<int> size)
{
    const int x = jmax (0, size.x - design.x), y = jmax (0, size.y - design.y);
    if (apvts.state.hasProperty ("uiExtraW") && (int) apvts.state.getProperty ("uiExtraW") == x && (int) apvts.state.getProperty ("uiExtraH") == y) return;
    apvts.state.setProperty ("uiExtraW", x, nullptr); apvts.state.setProperty ("uiExtraH", y, nullptr);
    globalSettings().setValue ("uiExtraW", x); globalSettings().setValue ("uiExtraH", y);
}

// ------------------------------------------------------------------ NAM size / imports
String OmniChainProcessor::getGlobalSetting (const String& key) { return globalSettings().getValue (key); }
void OmniChainProcessor::setGlobalSetting (const String& key, const String& value) { globalSettings().setValue (key, value); }

bool OmniChainProcessor::getNamLight() { return globalSettings().getBoolValue ("namLight", true); }

void OmniChainProcessor::setNamLight (bool on)
{
    if (on == getNamLight()) return;
    globalSettings().setValue ("namLight", on);
    reloadResourcesFromState();      // A2 captures switch between their Lite and Full sizes
}

// Copy downloaded captures / IRs (loose files or the .zip a website gives you) into your own models folder.
// Returns the files that were added; nothing is changed in the files themselves.
Array<File> OmniChainProcessor::importToneFiles (const Array<File>& files, bool nam)
{
    Array<File> added;
    const auto dest = getContentFolder (nam).getChildFile ("Imported");
    dest.createDirectory();
    auto wanted = [nam] (const String& name)
    {
        const auto ext = name.fromLastOccurrenceOf (".", false, false).toLowerCase();
        return nam ? ext == "nam" : (ext == "wav" || ext == "aif" || ext == "aiff" || ext == "flac");
    };
    auto unique = [] (File f) { int n = 2; const auto base = f.getFileNameWithoutExtension(); while (f.exists()) f = f.getSiblingFile (base + " (" + String (n++) + ")" + f.getFileExtension()); return f; };
    for (auto& f : files)
    {
        if (f.hasFileExtension ("zip"))
        {
            ZipFile zip (f);
            const auto sub = dest.getChildFile (File::createLegalFileName (f.getFileNameWithoutExtension()));
            for (int i = 0; i < zip.getNumEntries(); ++i)
            {
                const auto* e = zip.getEntry (i);
                if (e == nullptr || e->isSymbolicLink || ! wanted (e->filename) || e->filename.contains ("__MACOSX")) continue;
                std::unique_ptr<InputStream> in (zip.createStreamForEntry (i));
                if (in == nullptr) continue;
                sub.createDirectory();
                auto out = unique (sub.getChildFile (File::createLegalFileName (e->filename.replaceCharacter ('\\', '/').fromLastOccurrenceOf ("/", false, false))));
                FileOutputStream os (out);
                if (os.openedOk() && os.writeFromInputStream (*in, -1) > 0) { os.flush(); added.add (out); }
            }
        }
        else if (f.existsAsFile() && wanted (f.getFileName()))
        {
            if (f.isAChildOf (getContentFolder (nam))) { added.add (f); continue; }   // already in your folder
            auto out = unique (dest.getChildFile (f.getFileName()));
            if (f.copyFileTo (out)) added.add (out);
        }
    }
    return added;
}

// ------------------------------------------------------------------ downloads inbox (offline-first TONE3000 workflow)
// You download tones by hand in your browser; OmniChain notices new captures / IRs in your Downloads folder and
// offers to copy them into your own folders. After that everything works offline. Nothing is ever fetched.
File OmniChainProcessor::getInboxFolder()
{
    const File custom (globalSettings().getValue ("inboxFolder"));
    if (custom.isDirectory()) return custom;
    return File::getSpecialLocation (File::userHomeDirectory).getChildFile ("Downloads");
}

void OmniChainProcessor::setInboxFolder (const File& dir) { globalSettings().setValue ("inboxFolder", dir.getFullPathName()); }

static String inboxKey (const File& f) { return f.getFileName() + "|" + String (f.getSize()) + "|" + String (f.getLastModificationTime().toMilliseconds()); }

static bool isToneDownloadUncached (const File& f);
static bool isToneDownload (const File& f)
{
    static std::map<String, bool> cache;           // zips are only opened once (message thread)
    const auto key = inboxKey (f);
    auto it = cache.find (key);
    if (it != cache.end()) return it->second;
    const bool r = isToneDownloadUncached (f);
    if (cache.size() > 2000) cache.clear();
    cache[key] = r;
    return r;
}

static bool isToneDownloadUncached (const File& f)
{
    if (OmniChainProcessor::isNamFile (f)) return true;
    if (OmniChainProcessor::isIrFile (f)) return f.getSize() < 2 * 1024 * 1024;          // a short IR, not a song or a sample pack
    if (! f.hasFileExtension ("zip") || f.getSize() > 200 * 1024 * 1024) return false;
    ZipFile zip (f);
    for (int i = 0; i < zip.getNumEntries(); ++i)
        if (auto* e = zip.getEntry (i))
        {
            const auto n = e->filename.toLowerCase();
            if (n.contains ("__macosx")) continue;
            if (n.endsWith (".nam") || ((n.endsWith (".wav") || n.endsWith (".aif") || n.endsWith (".aiff") || n.endsWith (".flac")) && e->uncompressedSize < 2 * 1024 * 1024))
                return true;
        }
    return false;
}

Array<File> OmniChainProcessor::findNewDownloads()
{
    Array<File> found;
    const auto dir = getInboxFolder();
    if (! dir.isDirectory()) return found;
    auto& gs = globalSettings();
    // the first time, only look at the last two weeks of downloads
    if (! gs.containsKey ("inboxSince")) gs.setValue ("inboxSince", (Time::getCurrentTime() - RelativeTime::days (14)).toMilliseconds());
    const Time since (gs.getValue ("inboxSince").getLargeIntValue());
    StringArray seen; seen.addLines (gs.getValue ("inboxSeen"));
    for (auto& f : dir.findChildFiles (File::findFiles, false, "*.nam;*.zip;*.wav;*.aif;*.aiff;*.flac"))
        if (f.getLastModificationTime() > since && ! seen.contains (inboxKey (f)) && isToneDownload (f)) found.add (f);
    return found;
}

void OmniChainProcessor::markDownloadsSeen (const Array<File>& files)
{
    auto& gs = globalSettings();
    StringArray seen; seen.addLines (gs.getValue ("inboxSeen"));
    for (auto& f : files) seen.addIfNotAlreadyThere (inboxKey (f));
    while (seen.size() > 800) seen.remove (0);
    gs.setValue ("inboxSeen", seen.joinIntoString ("\n"));
}

// copy every capture and IR in these downloads into your folders (both kinds, so a mixed zip works)
Array<File> OmniChainProcessor::importDownloads (const Array<File>& files)
{
    auto added = importToneFiles (files, true);
    added.addArray (importToneFiles (files, false));
    markDownloadsSeen (files);
    return added;
}

AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new OmniChainProcessor(); }

// =====================================================================================
// Looper (v2.9)
float OmniChainProcessor::getLoopOpt (int slot, int k) const
{
    return isPositiveAndBelow (slot, oc::kNumSlots) && isPositiveAndBelow (k, (int) oc::loop::kNumOpts) ? loopOpts[slot][k] : 0.0f;
}

void OmniChainProcessor::setLoopOpt (int slot, int k, float v)
{
    if (! isPositiveAndBelow (slot, oc::kNumSlots) || ! isPositiveAndBelow (k, (int) oc::loop::kNumOpts)) return;
    loopOpts[slot][k] = v;
    engine.setSlotExt (slot, k, v);
}

void OmniChainProcessor::pushLoopOpts()
{
    for (int s = 0; s < oc::kNumSlots; ++s)
        for (int k = 0; k < oc::loop::kNumOpts; ++k) engine.setSlotExt (s, k, loopOpts[s][k]);
}

void OmniChainProcessor::loadLoopOpts (const ValueTree& st)
{
    for (int s = 0; s < oc::kNumSlots; ++s)
    {
        std::fill (std::begin (loopOpts[s]), std::end (loopOpts[s]), 0.0f);
        for (auto& kv : StringArray::fromTokens (st.getProperty ("loop" + String (s + 1)).toString(), " ", ""))
        {
            const int k = kv.upToFirstOccurrenceOf ("=", false, false).getIntValue();
            if (kv.containsChar ('=') && isPositiveAndBelow (k, (int) oc::loop::kNumOpts))
                loopOpts[s][k] = kv.fromFirstOccurrenceOf ("=", false, false).getFloatValue();
        }
    }
    pushLoopOpts();
}

int OmniChainProcessor::findLooperSlot() const
{
    for (int s = 0; s < oc::kNumSlots; ++s) if (getSlotType (s) == oc::FxLooper) return s;
    return -1;
}

void OmniChainProcessor::looperAction (int slot, const String& action)
{
    using namespace oc::loop;
    if (getSlotType (slot) != oc::FxLooper) return;
    const String act = action.upToFirstOccurrenceOf (".", false, false);
    const int given = action.containsChar ('.') ? action.fromFirstOccurrenceOf (".", false, false).getIntValue() - 1 : -1;
    const int tk = isPositiveAndBelow (given, (int) kTracks) ? given : -1;
    const int t = tk >= 0 ? tk : jlimit (0, kTracks - 1, (int) engine.getSlotStatusX (slot, StSelected));
    auto flip = [&] (int which) { setLoopOpt (slot, trackOpt (t, which), getLoopOpt (slot, trackOpt (t, which)) > 0.5f ? 0.0f : 1.0f); };
    if (act == "reverse") { flip (TReverse); return; }
    if (act == "mute")    { flip (TMute); return; }
    if (act == "oneshot") { flip (TOneShot); return; }
    if (act == "speed")   // normal -> half -> double -> normal
    {
        const int now = roundToInt (getLoopOpt (slot, trackOpt (t, TSpeed)));
        setLoopOpt (slot, trackOpt (t, TSpeed), now == 0 ? -1.0f : (now == -1 ? 1.0f : 0.0f));
        return;
    }
    static const std::map<String, int> codes {
        { "main", CmdMain }, { "play", CmdPlayStop }, { "stop", CmdStop }, { "rec", CmdRec }, { "dub", CmdDub },
        { "undo", CmdUndo }, { "redo", CmdRedo }, { "clear", CmdClear }, { "x2", CmdDouble }, { "half", CmdHalve },
        { "retrig", CmdRetrigger }, { "select", CmdSelect }, { "next", CmdNext }, { "prev", CmdPrev },
        { "stopall", CmdStopAll }, { "playall", CmdPlayAll }, { "toggleall", CmdAllToggle }, { "clearall", CmdClearAll } };
    const auto it = codes.find (act);
    if (it == codes.end()) return;
    if (it->second == CmdSelect && tk < 0) return;
    engine.sendCommand (slot, command (it->second, tk));
}

String OmniChainProcessor::describeLooperAction (const String& action)
{
    const String act = action.upToFirstOccurrenceOf (".", false, false);
    const int tk = action.containsChar ('.') ? action.fromFirstOccurrenceOf (".", false, false).getIntValue() : 0;
    static const std::map<String, String> names {
        { "main", "record / play / overdub" }, { "play", "play / stop" }, { "stop", "stop" }, { "rec", "record" }, { "dub", "overdub" },
        { "undo", "undo / redo" }, { "redo", "redo" }, { "clear", "clear" }, { "x2", "x2 (double the length)" }, { "half", "half the length" },
        { "retrig", "back to the start" }, { "reverse", "reverse on / off" }, { "mute", "mute on / off" }, { "speed", "speed (1x, 1/2, 2x)" },
        { "oneshot", "one-shot on / off" }, { "select", "select" }, { "next", "next track" }, { "prev", "previous track" },
        { "stopall", "stop all tracks" }, { "playall", "play all tracks" }, { "toggleall", "play / stop all tracks" }, { "clearall", "clear all tracks" } };
    const auto it = names.find (act);
    const String n = it != names.end() ? it->second : act;
    return tk > 0 ? "track " + String (tk) + " " + n : n;
}

File OmniChainProcessor::getLoopsFolder()
{
    return File::getSpecialLocation (File::userMusicDirectory).getChildFile ("OmniChain").getChildFile ("Loops");
}

bool OmniChainProcessor::exportLoopTrack (int slot, int track, const File& wav)
{
    using namespace oc::loop;
    if (getSlotType (slot) != oc::FxLooper || ! isPositiveAndBelow (track, (int) kTracks)) return false;
    const double sr = engine.getSampleRate();
    const float secs = engine.getSlotStatusX (slot, trackStatus (track, TsLen));
    if (sr <= 0.0 || secs <= 0.0f) return false;
    LoopJob j;
    j.x = std::make_unique<oc::AudioTransfer>();
    j.x->track = track;
    const size_t n = (size_t) std::ceil (secs * sr) + 64;
    j.x->ch[0].resize (n); j.x->ch[1].resize (n);
    j.slot = slot; j.file = wav; j.sampleRate = sr;
    j.posted = engine.postTransfer (slot, j.x.get());
    loopJobs.push_back (std::move (j));
    return true;
}

int OmniChainProcessor::exportAllLoops (int slot, const File& folder)
{
    using namespace oc::loop;
    folder.createDirectory();
    const String stamp = Time::getCurrentTime().formatted ("%Y-%m-%d %H%M%S");
    int n = 0;
    for (int t = 0; t < kTracks; ++t)
        if (engine.getSlotStatusX (slot, trackStatus (t, TsLen)) > 0.0f
            && exportLoopTrack (slot, t, folder.getChildFile ("Loop " + stamp + " track " + String (t + 1) + ".wav"))) ++n;
    return n;
}

bool OmniChainProcessor::importLoopTrack (int slot, int track, const File& audio, String& error)
{
    using namespace oc::loop;
    if (getSlotType (slot) != oc::FxLooper || ! isPositiveAndBelow (track, (int) kTracks)) { error = "No Looper in this slot"; return false; }
    const double sr = engine.getSampleRate();
    std::unique_ptr<AudioFormatReader> rd (formats.createReaderFor (audio));
    if (rd == nullptr || rd->sampleRate <= 0.0 || rd->lengthInSamples <= 0) { error = "Can't read this audio file"; return false; }
    if (sr <= 0.0) { error = "The audio isn't running"; return false; }
    const double maxSecs = jmax (1.0, (double) engine.getSlotStatusX (slot, StMemSeconds));
    const int n = (int) jmin ((int64) (maxSecs * rd->sampleRate), rd->lengthInSamples);
    AudioBuffer<float> buf (2, n);
    rd->read (&buf, 0, n, 0, true, true);
    if (rd->numChannels < 2) buf.copyFrom (1, 0, buf, 0, 0, n);
    LoopJob j;
    j.x = std::make_unique<oc::AudioTransfer>();
    j.x->track = track; j.x->import = true;
    const double ratio = rd->sampleRate / sr;
    const int outN = std::abs (ratio - 1.0) < 1.0e-9 ? n : (int) std::floor ((n - 1) / ratio);
    for (int c = 0; c < 2; ++c)
    {
        auto& v = j.x->ch[c];
        v.resize ((size_t) jmax (1, outN));
        if (outN == n) FloatVectorOperations::copy (v.data(), buf.getReadPointer (c), n);
        else { LagrangeInterpolator li; li.process (ratio, buf.getReadPointer (c), v.data(), outN); }
    }
    j.slot = slot; j.file = audio; j.sampleRate = sr;
    j.posted = engine.postTransfer (slot, j.x.get());
    loopJobs.push_back (std::move (j));
    return true;
}

void OmniChainProcessor::serviceLoopTransfers()
{
    for (auto it = loopJobs.begin(); it != loopJobs.end();)
    {
        auto& j = *it;
        if (! j.posted) { j.posted = engine.postTransfer (j.slot, j.x.get()); ++it; continue; }
        const int st = j.x->state.load (std::memory_order_acquire);
        if (st < 2) { ++it; continue; }
        const String name = j.file.getFileName();
        if (j.x->import)
            loopMessage = st == 2 ? oc_i18n::trf ("Loaded %1 into track %2", { name, String (j.x->track + 1) })
                                  : oc_i18n::trf ("Couldn't load %1", { name });
        else if (st == 2 && j.x->frames > 0)
        {
            bool ok = false;
            j.file.getParentDirectory().createDirectory();
            j.file.deleteFile();
            if (auto os = j.file.createOutputStream())
            {
                WavAudioFormat wav;
                std::unique_ptr<AudioFormatWriter> w (wav.createWriterFor (os.get(), j.sampleRate, 2, 24, {}, 0));
                if (w != nullptr)
                {
                    os.release();
                    const float* ch[2] = { j.x->ch[0].data(), j.x->ch[1].data() };
                    ok = w->writeFromFloatArrays (ch, 2, j.x->frames);
                }
            }
            loopMessage = ok ? oc_i18n::trf ("Saved track %1 as %2", { String (j.x->track + 1), name })
                             : oc_i18n::trf ("Couldn't save %1", { name });
            if (ok) lastLoopFile = j.file;
        }
        else loopMessage = oc_i18n::trf ("Track %1 has no loop to save", { String (j.x->track + 1) });
        ++loopMessageSerial;
        it = loopJobs.erase (it);
    }
}

// Standalone app: the first loop recorded with no grid sets the tempo (the nearest that makes it whole bars), and
// the beat clock starts its bar where the loop starts, so the metronome, delays and quantize all agree with it.
void OmniChainProcessor::tempoFromLoops()
{
    using namespace oc::loop;
    if (hostHasTempo.load (std::memory_order_relaxed)) return;
    for (int s = 0; s < oc::kNumSlots; ++s)
    {
        if (getSlotType (s) != oc::FxLooper || loopOpts[s][OptTempo] < 0.5f) { tempoLoopLen[s] = 0.0f; continue; }
        const int m = (int) engine.getSlotStatusX (s, StMaster);
        if (! isPositiveAndBelow (m, (int) kTracks)) { tempoLoopLen[s] = 0.0f; continue; }
        const int stt = (int) engine.getSlotStatusX (s, trackStatus (m, TsState));
        const float len = engine.getSlotStatusX (s, trackStatus (m, TsLen));
        if ((stt != Playing && stt != Overdubbing) || len < 0.5f || std::abs (len - tempoLoopLen[s]) < 1.0e-3f) continue;
        tempoLoopLen[s] = len;
        if (engine.getSlotStatusX (s, trackStatus (m, TsBeats)) > 0.0f) continue;   // already on the grid
        const double bpb = jmax (1.0, (double) engine.getSlotStatusX (s, StBeatsPerBar));
        double beats = 0.0;
        for (int bars = 1; bars <= 64 && beats == 0.0; bars *= 2) { const double bpm = 60.0 * bars * bpb / len; if (bpm >= 70.0 && bpm < 140.0) beats = bars * bpb; }
        for (int b = 1; b <= 256 && beats == 0.0; ++b) { const double bpm = 60.0 * b / len; if (bpm >= 70.0 && bpm < 140.0) beats = b; }
        if (beats <= 0.0) continue;
        hostlessBpm = (float) jlimit (30.0, 300.0, 60.0 * beats / len);
        beatResync.store (engine.getSlotStatusX (s, trackStatus (m, TsPos)) * beats);
        loopMessage = oc_i18n::trf ("Tempo set from the loop: %1 BPM", { String (hostlessBpm.load(), 1) });
        ++loopMessageSerial;
    }
}

// =====================================================================================
// Tone Match (v2.10)
void OmniChainProcessor::copyMatchProps (const ValueTree& from)
{
    for (int s = 0; s < oc::kNumSlots; ++s)
        for (const String k : { "match" + String (s + 1), "matchName" + String (s + 1) })
        {
            if (from.hasProperty (k)) apvts.state.setProperty (k, from.getProperty (k), nullptr);
            else apvts.state.removeProperty (k, nullptr);
        }
    pushAllToneMatch();
}

String OmniChainProcessor::encodeToneMatch (const ToneMatchData& d)
{
    auto row = [] (const float* v) { String s; for (int b = 0; b < oc::match::kBands; ++b) s << (b ? "," : "") << String (v[b], 2); return s; };
    String s;
    if (d.hasRef) s << "r=" << row (d.ref);
    if (d.hasMine) s << (s.isEmpty() ? "" : ";") << "m=" << row (d.mine);
    return s;
}

OmniChainProcessor::ToneMatchData OmniChainProcessor::decodeToneMatch (const String& s)
{
    ToneMatchData d;
    for (auto& part : StringArray::fromTokens (s, ";", ""))
    {
        const auto key = part.upToFirstOccurrenceOf ("=", false, false).trim();
        auto vals = StringArray::fromTokens (part.fromFirstOccurrenceOf ("=", false, false), ",", "");
        if (vals.size() != oc::match::kBands || (key != "r" && key != "m")) continue;
        float* dst = key == "r" ? d.ref : d.mine;
        bool ok = true;
        for (int b = 0; b < oc::match::kBands; ++b) { dst[b] = vals[b].getFloatValue(); ok &= std::isfinite (dst[b]); }
        if (! ok) continue;
        (key == "r" ? d.hasRef : d.hasMine) = true;
    }
    return d;
}

OmniChainProcessor::ToneMatchData OmniChainProcessor::getToneMatch (int slot) const
{
    if (! isPositiveAndBelow (slot, oc::kNumSlots)) return {};
    auto d = decodeToneMatch (apvts.state.getProperty ("match" + String (slot + 1)).toString());
    d.refName = apvts.state.getProperty ("matchName" + String (slot + 1)).toString();
    return d;
}

void OmniChainProcessor::setToneMatch (int slot, const ToneMatchData& d)
{
    if (! isPositiveAndBelow (slot, oc::kNumSlots)) return;
    const String k = "match" + String (slot + 1), kn = "matchName" + String (slot + 1);
    const auto enc = encodeToneMatch (d);
    if (enc.isEmpty()) apvts.state.removeProperty (k, nullptr); else apvts.state.setProperty (k, enc, nullptr);
    if (d.hasRef && d.refName.isNotEmpty()) apvts.state.setProperty (kn, d.refName, nullptr); else apvts.state.removeProperty (kn, nullptr);
    pushToneMatch (slot);
}

void OmniChainProcessor::pushToneMatch (int slot)
{
    using namespace oc::match;
    const auto d = getToneMatch (slot);
    for (int b = 0; b < kBands; ++b)
    {
        engine.setSlotExt (slot, ExtBase + ExtRef + b, d.ref[b]);
        engine.setSlotExt (slot, ExtBase + ExtMine + b, d.mine[b]);
    }
    engine.setSlotExt (slot, ExtBase + ExtHasRef, d.hasRef ? 1.0f : 0.0f);
    engine.setSlotExt (slot, ExtBase + ExtHasMine, d.hasMine ? 1.0f : 0.0f);
}

void OmniChainProcessor::toneMatchAction (int slot, const String& action)
{
    using namespace oc::match;
    if (! isPositiveAndBelow (slot, oc::kNumSlots) || getSlotType (slot) != oc::FxToneMatch) return;
    if (action == "learnmine") engine.sendCommand (slot, CmdLearnMine);
    else if (action == "learnref") engine.sendCommand (slot, CmdLearnRef);
    else if (action == "finish") engine.sendCommand (slot, CmdFinish);
    else if (action == "cancel") engine.sendCommand (slot, CmdCancel);
    else if (action == "clearref" || action == "clearmine" || action == "clear")
    {
        auto d = getToneMatch (slot);
        if (action != "clearmine") { d.hasRef = false; d.refName.clear(); }
        if (action != "clearref") d.hasMine = false;
        setToneMatch (slot, d);
    }
}

// a curve the effect finished learning: keep it in the state
void OmniChainProcessor::collectToneMatch()
{
    using namespace oc::match;
    for (int s = 0; s < oc::kNumSlots; ++s)
    {
        if (getSlotType (s) != oc::FxToneMatch) continue;
        const int serial = (int) engine.getSlotStatusX (s, StSerial);
        if (serial == 0 || serial == matchSerial[s]) { matchSerial[s] = serial; continue; }
        matchSerial[s] = serial;
        auto d = getToneMatch (s);
        const bool ref = (int) engine.getSlotStatusX (s, StTarget) == 2;
        float* dst = ref ? d.ref : d.mine;
        for (int b = 0; b < kBands; ++b) dst[b] = engine.getSlotStatusX (s, StLearned + b);
        if (ref) { d.hasRef = true; d.refName = "Your playing"; } else d.hasMine = true;
        setToneMatch (s, d);
    }
}

bool OmniChainProcessor::loadToneMatchReference (int slot, const File& audio, String& error)
{
    using namespace oc::match;
    if (! isPositiveAndBelow (slot, oc::kNumSlots)) { error = "No such slot"; return false; }
    std::unique_ptr<AudioFormatReader> rd (formats.createReaderFor (audio));
    if (rd == nullptr) { error = "Can't read this file (WAV, AIFF, FLAC, Ogg or MP3)"; return false; }
    Analyzer an;
    an.prepare (rd->sampleRate);
    an.gateDb = -50.0f;                                 // skip silence and fades, like the live learning skips quiet parts
    const int64 total = jmin (rd->lengthInSamples, (int64) (rd->sampleRate * 600.0));   // the first 10 minutes
    const int chunk = 32768;
    AudioBuffer<float> buf ((int) jmax (1u, rd->numChannels), chunk);
    std::vector<float> mono ((size_t) chunk);
    for (int64 pos = 0; pos < total; pos += chunk)
    {
        const int n = (int) jmin ((int64) chunk, total - pos);
        if (! rd->read (&buf, 0, n, pos, true, true)) break;
        const int nc = buf.getNumChannels();
        for (int i = 0; i < n; ++i)
        {
            float v = 0; for (int c = 0; c < nc; ++c) v += buf.getSample (c, i);
            mono[(size_t) i] = v / (float) nc;
        }
        an.push (mono.data(), n);
    }
    ToneMatchData d = getToneMatch (slot);
    if (an.frames() < 4 || ! an.curve (d.ref)) { error = "The file is silent or too short (play at least a second)"; return false; }
    d.hasRef = true;
    d.refName = audio.getFileNameWithoutExtension();
    setToneMatch (slot, d);
    return true;
}

// =====================================================================================
// Reamping (v2.10)
static std::unique_ptr<AudioBuffer<float>> readWholeFile (AudioFormatManager& fm, const File& f, double targetRate, double maxSeconds, double& fileRate, String& error)
{
    std::unique_ptr<AudioFormatReader> rd (fm.createReaderFor (f));
    if (rd == nullptr) { error = "Can't read this file (WAV, AIFF, FLAC, Ogg or MP3)"; return nullptr; }
    fileRate = rd->sampleRate;
    const int64 len = jmin (rd->lengthInSamples, (int64) (rd->sampleRate * maxSeconds));
    if (len < 16) { error = "The file is empty"; return nullptr; }
    const int nc = (int) jlimit (1u, 2u, rd->numChannels);
    AudioBuffer<float> raw (nc, (int) len);
    rd->read (&raw, 0, (int) len, 0, true, nc > 1);
    if (targetRate <= 0 || std::abs (targetRate - rd->sampleRate) < 0.5)
        return std::make_unique<AudioBuffer<float>> (std::move (raw));
    const double ratio = rd->sampleRate / targetRate;
    const int outLen = (int) ((double) len / ratio);
    auto out = std::make_unique<AudioBuffer<float>> (nc, outLen);
    for (int c = 0; c < nc; ++c)
    {
        LagrangeInterpolator li;
        li.process (ratio, raw.getReadPointer (c), out->getWritePointer (c), outLen);
    }
    return out;
}

bool OmniChainProcessor::startReamp (const File& di, String& error)
{
    stopReamp();
    double fr = 0;
    auto buf = readWholeFile (formats, di, getSampleRate(), 20.0 * 60.0, fr, error);
    if (buf == nullptr) return false;
    reampBuf = std::move (buf);
    reampPos = 0; reampEnded = false;
    const ScopedLock sl (reampLock);
    reampActive = reampBuf.get();
    return true;
}

void OmniChainProcessor::stopReamp()
{
    {
        const ScopedLock sl (reampLock);
        reampActive = nullptr;
    }
    reampBuf.reset();
    reampEnded = false;
}

double OmniChainProcessor::getReampSeconds() const { return getSampleRate() > 0 ? (double) reampPos.load() / getSampleRate() : 0.0; }
double OmniChainProcessor::getReampLength() const
{
    const ScopedLock sl (reampLock);
    auto* b = reampActive.load();
    return b != nullptr && getSampleRate() > 0 ? b->getNumSamples() / getSampleRate() : 0.0;
}

// Renders a DI file through a copy of the current sound, on its own thread, so playing goes on meanwhile.
struct OmniChainProcessor::Renderer : Thread
{
    Renderer() : Thread ("OmniChain reamp render") {}
    ~Renderer() override { stopThread (10000); }
    std::unique_ptr<OmniChainProcessor> clone;
    std::unique_ptr<AudioBuffer<float>> di;
    double rate = 48000.0;
    File out;
    std::atomic<float> progress { 0.0f };
    std::atomic<bool> finished { false };
    bool ok = false;
    String error;

    void run() override
    {
        constexpr int bs = 512;
        AudioBuffer<float> buf (2, bs); MidiBuffer midi;
        auto block = [&] (int from, int n)
        {
            buf.clear();
            for (int c = 0; c < 2; ++c)
                if (from >= 0) buf.copyFrom (c, 0, *di, jmin (c, di->getNumChannels() - 1), from, n);
            clone->processBlock (buf, midi);
        };
        // let the effects build and settle (crossfades, NAM warm-up)
        for (int b = 0; b < (int) (0.5 * rate / bs) && ! threadShouldExit(); ++b) { clone->engine.service(); block (-1, bs); }
        std::unique_ptr<AudioFormatWriter> w;
        if (auto st = out.createOutputStream())
        {
            std::unique_ptr<OutputStream> os (st.release());
            w.reset (WavAudioFormat().createWriterFor (os.get(), rate, 2, 24, {}, 0));
            if (w != nullptr) os.release();
        }
        if (w == nullptr) { error = "Can't write the file"; finished = true; return; }
        const int len = di->getNumSamples(), tail = (int) (2.0 * rate);
        for (int pos = 0; pos < len + tail && ! threadShouldExit(); pos += bs)
        {
            const int n = jmin (bs, len + tail - pos);
            if (n < bs) buf.setSize (2, n, true, false, true);
            if (pos < len) { const int m = jmin (n, len - pos); buf.clear(); for (int c = 0; c < 2; ++c) buf.copyFrom (c, 0, *di, jmin (c, di->getNumChannels() - 1), pos, m); clone->processBlock (buf, midi); }
            else { buf.clear(); clone->processBlock (buf, midi); }
            w->writeFromAudioSampleBuffer (buf, 0, n);
            if (((pos / bs) & 63) == 0) clone->engine.service();
            progress = (float) pos / (float) (len + tail);
        }
        ok = ! threadShouldExit();
        w.reset();
        if (! ok) out.deleteFile();
        progress = 1.0f;
        finished = true;
    }
};

float OmniChainProcessor::getRenderProgress() const { return renderer != nullptr ? renderer->progress.load() : 0.0f; }

bool OmniChainProcessor::startRender (const File& diFile, String& error)
{
    if (renderer != nullptr) { error = "A render is already running"; return false; }
    double fr = 0;
    auto buf = readWholeFile (formats, diFile, 0.0, 60.0 * 60.0, fr, error);
    if (buf == nullptr) return false;
    auto r = std::make_unique<Renderer>();
    r->rate = fr; r->di = std::move (buf);
    String base = diFile.getFileNameWithoutExtension();
    if (base.endsWithIgnoreCase (" DI")) base = base.dropLastCharacters (3);
    r->out = getRecordingsFolder().getNonexistentChildFile (base + " (" + currentPresetName.replaceCharacters ("\\/:*?\"<>|", "_________") + ")", ".wav");
    // a copy of the current sound: everything that's saved with a project
    MemoryBlock mb; getStateInformation (mb);
    r->clone = std::make_unique<OmniChainProcessor>();
    r->clone->setPlayConfigDetails (2, 2, fr, 512);
    r->clone->setNonRealtime (true);
    r->clone->prepareToPlay (fr, 512);
    r->clone->setStateInformation (mb.getData(), (int) mb.getSize());
    r->clone->metronomeOn = false; r->clone->tunerOn = false;
    r->clone->stopTimer();                                // its message-thread services aren't needed: the render thread does them
    renderer = std::move (r);
    renderer->startThread();
    return true;
}

void OmniChainProcessor::serviceRender()
{
    if (renderer == nullptr || ! renderer->finished.load()) return;
    renderer->stopThread (10000);
    if (renderer->ok) { lastRender = renderer->out; renderMessage = oc_i18n::trf ("Rendered %1", { renderer->out.getFileName() }); }
    else renderMessage = renderer->error.isNotEmpty() ? oc_i18n::tr (renderer->error) : oc_i18n::tr ("Render stopped");
    ++renderSerial;
    renderer.reset();
}

// ------------------------------------------------------------------ practice tools
StringArray OmniChainProcessor::drumStyleNames()
{
    return { "Rock", "Pop 16ths", "Funk", "Shuffle", "Metal", "Half-time", "Disco", "Reggae" };
}

StringArray OmniChainProcessor::timeSigNames()
{
    return { "4/4", "3/4", "2/4", "5/4", "6/4", "7/4", "6/8", "9/8", "12/8", "5/8", "7/8" };
}

int OmniChainProcessor::timeSigIndex() const
{
    const auto names = timeSigNames();
    return names.indexOf (String (timeSigNum.load()) + "/" + String (timeSigDen.load()));
}

void OmniChainProcessor::setTimeSig (int index)
{
    const auto names = timeSigNames();
    if (! isPositiveAndBelow (index, names.size())) return;
    timeSigNum = names[index].upToFirstOccurrenceOf ("/", false, false).getIntValue();
    timeSigDen = names[index].fromFirstOccurrenceOf ("/", false, false).getIntValue();
}

void OmniChainProcessor::mixPractice (AudioBuffer<float>& buffer, int n, int numOut, double blockBeat, const oc::Context& ctx, bool)
{
    if (const double sk = backingSeek.exchange (-1.0); sk >= 0.0 && backingRate > 0.0)
    {
        stretcher.seek (sk * backingRate);
        backingPos.store (sk * backingRate);
    }
    const bool dOn = drumsOn.load (std::memory_order_relaxed);
    const bool bOn = backingPlaying.load (std::memory_order_relaxed) && backingActive.load (std::memory_order_acquire) != nullptr;
    if (! dOn && ! bOn) return;
    const ScopedTryLock sl (backingLock);
    auto* bb = bOn && sl.isLocked() ? backingActive.load() : nullptr;
    const double beatsPerSample = ctx.bpm / (60.0 * ctx.sampleRate);
    const int style = drumStyle.load (std::memory_order_relaxed);
    const float dv = drumVol.load (std::memory_order_relaxed), bv = backingVol.load (std::memory_order_relaxed);
    const bool fills = drumFills.load (std::memory_order_relaxed), loop = backingLoop.load (std::memory_order_relaxed);
    const double speed = jlimit (0.5, 1.5, (double) backingSpeed.load (std::memory_order_relaxed));
    const double semis = jlimit (-12.0, 12.0, (double) backingSemis.load (std::memory_order_relaxed));
    double a = backingA.load() * backingRate, b = backingB.load() * backingRate;
    const bool ab = loop && b > a;
    if (! ab) { a = 0.0; b = 0.0; }
    for (int done = 0; done < n;)
    {
        const int m = jmin (n - done, diScratch.getNumSamples());
        diScratch.clear (0, 0, m); diScratch.clear (1, 0, m);
        float* pl = diScratch.getWritePointer (0); float* pr = diScratch.getWritePointer (1);
        if (dOn) drums.process (pl, pr, m, blockBeat + done * beatsPerSample, ctx.bpm, ctx.meterNum, ctx.meterDen, style, dv, fills);
        if (bb != nullptr)
        {
            const float* src[2] = { bb->getReadPointer (0), bb->getReadPointer (bb->getNumChannels() > 1 ? 1 : 0) };
            if (! stretcher.process (src, bb->getNumChannels(), bb->getNumSamples(), pl, pr, m, speed, semis, bv, loop, a, b))
            {
                stretcher.seek (0.0); backingPlaying = false; bb = nullptr;      // the end: back to the start, stopped
            }
            backingPos.store (stretcher.position(), std::memory_order_relaxed);
        }
        if (numOut > 1)
        {
            FloatVectorOperations::add (buffer.getWritePointer (0, done), pl, m);
            FloatVectorOperations::add (buffer.getWritePointer (1, done), pr, m);
        }
        else
        {
            float* o = buffer.getWritePointer (0, done);
            for (int i = 0; i < m; ++i) o[i] += 0.5f * (pl[i] + pr[i]);
        }
        done += m;
    }
}

bool OmniChainProcessor::loadBacking (const File& f, String& error)
{
    const double rate = getSampleRate() > 0 ? getSampleRate() : 48000.0;
    double fr = 0;
    auto buf = readWholeFile (formats, f, rate, 15.0 * 60.0, fr, error);
    if (buf == nullptr) return false;
    if (buf->getNumSamples() < (int) (rate * 0.5)) { error = "The file is too short"; return false; }
    std::vector<float> peaks;
    const int per = jmax (1, roundToInt (rate / 100.0));
    for (int i = 0; i < buf->getNumSamples(); i += per)
    {
        const int k = jmin (per, buf->getNumSamples() - i);
        float pk = 0.0f;
        for (int c = 0; c < buf->getNumChannels(); ++c) pk = jmax (pk, buf->getMagnitude (c, i, k));
        peaks.push_back (pk);
    }
    backingPlaying = false;
    {
        const ScopedLock sl (backingLock);
        backingActive = nullptr;
        backingBuf = std::move (buf);
        backingRate = rate;
        backingLen = backingBuf->getNumSamples() / rate;
        backingActive = backingBuf.get();
    }
    backingPeaks = std::move (peaks);
    backingFile = f;
    backingA = 0.0; backingB = 0.0;
    backingPos = 0.0;
    seekBacking (0.0);
    return true;
}

void OmniChainProcessor::unloadBacking()
{
    backingPlaying = false;
    {
        const ScopedLock sl (backingLock);
        backingActive = nullptr;
    }
    backingBuf.reset();
    backingPeaks.clear();
    backingFile = File();
    backingLen = 0.0; backingPos = 0.0;
}
