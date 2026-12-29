// OmniChain - modular 8-slot effect chain engine (no JUCE dependency)
//
// Threading model
//  * Audio thread: process(). Never allocates, never locks.
//  * Control thread (message thread timer): service(). Builds effect objects for slots whose
//    Type parameter changed, hands them to the audio thread through an atomic pointer, and
//    deletes effects the audio thread has retired.
//  * prepare() is called while audio is stopped and builds everything synchronously.
#pragma once
#include "Effects.h"
#include <atomic>
#include <mutex>
#include <array>

namespace oc
{
constexpr int kNumSlots = 8;

struct SlotParamRefs
{
    std::atomic<float>* type = nullptr;    // choice index
    std::atomic<float>* bypass = nullptr;  // 0 / 1
    std::atomic<float>* mix = nullptr;     // 0..100 %
    std::atomic<float>* level = nullptr;   // dB
    std::atomic<float>* killDry = nullptr; // 0 / 1: no dry signal through this slot while it is on (Mix sets the effect level)
    std::atomic<float>* tailMode = nullptr; // choice: 0 follow the global trails setting, 1 trails (ring out), 2 hard cut
    std::atomic<float>* p[kParamsPerSlot] = {};  // normalised 0..1
};

class Engine
{
public:
    Engine() = default;
    ~Engine();

    void setSlotParams (int slot, const SlotParamRefs& r) { refs[slot] = r; }
    void setGlobalParams (std::atomic<float>* inDb, std::atomic<float>* outDb, std::atomic<float>* mixPct) { gIn = inDb; gOut = outDb; gMix = mixPct; }

    void prepare (double sampleRate, int maxBlockSize);
    void service();
    void process (float* L, float* R, int numSamples, const Context& ctx);

    // Move slot 'from' so it ends up at index 'to' (insert semantics). Call BEFORE the host
    // parameters are rewritten so effect state (delay tails etc.) travels with the slot.
    void requestMove (int from, int to);

    // File-based effects (Cab IR, NAM): control thread only. The slot's effect is rebuilt with the
    // new data off the audio thread and crossfaded in. Resources travel with the slot on moves.
    void setSlotResource (int slot, std::shared_ptr<const Resource> r);
    std::shared_ptr<const Resource> getSlotResource (int slot);

    // Momentary commands for the effect in a slot, delivered in order on the audio thread before its next block.
    // One sender thread (the message thread); up to 31 can wait.
    void sendCommand (int slot, int cmd)
    {
        if (slot < 0 || slot >= kNumSlots) return;
        auto& s = slots[(size_t) slot];
        const int w = s.cmdW.load (std::memory_order_relaxed), next = (w + 1) & (kCmdQ - 1);
        if (next == s.cmdR.load (std::memory_order_acquire)) return;     // full: drop
        s.cmdQ[w].store (cmd, std::memory_order_relaxed);
        s.cmdW.store (next, std::memory_order_release);
    }
    float getSlotStatus (int s, int k) const { return slots[(size_t) s].status[k].load (std::memory_order_relaxed); }
    // Per-slot settings that are not knobs (the Looper's), and the larger read-out an effect can publish for its own view
    static constexpr int kSlotExt = 128, kSlotStatusX = 256;
    void setSlotExt (int s, int k, float v) { if (s >= 0 && s < kNumSlots && k >= 0 && k < kSlotExt) slots[(size_t) s].ext[k].store (v, std::memory_order_relaxed); }
    float getSlotExt (int s, int k) const { return slots[(size_t) s].ext[k].load (std::memory_order_relaxed); }
    float getSlotStatusX (int s, int k) const { return k >= 0 && k < kSlotStatusX ? slots[(size_t) s].statusX[k].load (std::memory_order_relaxed) : 0.0f; }
    // Hand audio to / take audio from the effect in a slot (one at a time per slot). false if one is already waiting.
    // The caller keeps ownership; it must not free t until t->state is 2 or 3.
    bool postTransfer (int s, AudioTransfer* t)
    {
        if (s < 0 || s >= kNumSlots || t == nullptr) return false;
        AudioTransfer* none = nullptr;
        return slots[(size_t) s].xfer.compare_exchange_strong (none, t, std::memory_order_acq_rel);
    }
    float getSlotMeter (int s) const { return slots[(size_t) s].meter.load (std::memory_order_relaxed); }
    float takeInPeak()  { return inPeak.exchange (0.0f); }
    float takeOutPeak() { return outPeak.exchange (0.0f); }
    // Pro metering (v2.10): the level going into the chain (after Input) for the meter view, and each slot's share of
    // the audio thread: the time its effect takes / the time the audio lasts, averaged over about 0.3 s.
    float takeMeterInPeak() { return meterInPeak.exchange (0.0f); }
    int getInputClips() const { return inClips.load (std::memory_order_relaxed); }
    void resetInputClips() { inClips.store (0, std::memory_order_relaxed); }
    float getSlotCpu (int s) const { return s >= 0 && s < kNumSlots ? slotCpu[s].load (std::memory_order_relaxed) : 0.0f; }
    double getSampleRate() const { return sr; }
    int getRunningSlot() const { return runningSlot.load (std::memory_order_relaxed); }   // slot the audio thread is in, -1 = none (diagnosis)
    std::atomic<bool> trails { true };   // delays / reverbs ring out after bypass instead of being cut (slots set to "Global")
    enum TailMode { TailGlobal = 0, TailTrails, TailCut };

    // Modulators: LFO / envelope follower / 8-step sequencer / random, each moving up to two knobs anywhere in the chain.
    static constexpr int kNumMods = 4, kModTargets = 2;
    enum ModSource { ModOff = 0, ModLfo, ModEnvelope, ModSteps, ModRandom };
    struct ModSettings
    {
        std::atomic<int> source { ModOff }, shape { 0 }, sync { 0 };       // shape: sine, triangle, square, saw up, saw down; sync 0 = Hz
        std::atomic<float> rateHz { 1.0f }, attackMs { 10.0f }, releaseMs { 250.0f }, sens { 0.5f };
        std::atomic<float> steps[8] {};
        std::atomic<int> tSlot[kModTargets] { { -1 }, { -1 } }, tKnob[kModTargets] { { 0 }, { 0 } };
        std::atomic<float> depth[kModTargets] { { 0.0f }, { 0.0f } };    // -1..1 of the knob's range
    };
    ModSettings mods[kNumMods];
    float getModValue (int m) const { return modValue[m].load (std::memory_order_relaxed); }        // for the UI
    float getModPhase (int m) const { return modPhase[m].load (std::memory_order_relaxed); }
    float getModOffset (int s, int k) const { return modOffset[s][k].load (std::memory_order_relaxed); }

    // Parallel routing: slots [split, merge) run in two paths (bit per slot in 'lanes': 0 = A, 1 = B) that are
    // merged with a level (linear gain) and balance (-1..1) each. split < 0 = one serial chain.
    // xoverHz > 0 splits by frequency instead: path A gets the lows, path B the highs (Linkwitz-Riley, 24 dB/octave;
    // the two halves are in phase, so with both paths empty and at unity they add back to a flat response).
    void setRouting (int split, int merge, uint32_t lanes, float gainA, float gainB, float panA, float panB, float xoverHz = 0.0f)
    {
        rtLanes.store (lanes); rtGainA.store (gainA); rtGainB.store (gainB); rtPanA.store (panA); rtPanB.store (panB);
        rtXover.store (xoverHz);
        rtMerge.store (merge); rtSplit.store (split);
    }

private:
    static constexpr int kCmdQ = 32;
    struct Slot
    {
        Effect* active = nullptr;
        std::atomic<Effect*> ready { nullptr };
        std::atomic<int> activeType { 0 };
        std::atomic<uint32_t> activeResVer { 0 };
        float fade = 0.0f, byp = 1.0f;
        Smooth mix, lvl, kd;                 // kd: kill dry, 0..1 (glides so switching it doesn't click)
        float frozen[kParamsPerSlot] = {};
        bool wasIdle = true, snap = true;
        bool tailLive = false; int tailQuiet = 0;   // trails: still ringing after bypass?
        std::atomic<float> meter { 0.0f };
        std::atomic<int> cmdQ[kCmdQ] {};
        std::atomic<int> cmdW { 0 }, cmdR { 0 };
        std::atomic<float> status[4] {};
        std::atomic<float> ext[kSlotExt] {};
        float extNow[kSlotExt] = {};
        std::atomic<float> statusX[kSlotStatusX] {};
        std::atomic<AudioTransfer*> xfer { nullptr };
    };

    void processChunk (float* L, float* R, int n, const Context& ctx);
    void processSlot (int si, float* L, float* R, int n, const Context& ctx);
    void runModulators (int n, const Context& ctx);
    struct ModRun { double phase = 0; float env = 0, value = 0, held = 0, target = 0; uint32_t rng = 0x1234567u; int lastStep = -1; };
    ModRun modRun[kNumMods];
    float modNow[kNumSlots][kParamsPerSlot] = {};
    std::atomic<float> modOffset[kNumSlots][kParamsPerSlot] {};
    std::atomic<float> modValue[kNumMods] {}, modPhase[kNumMods] {};
    bool anyMod = false, modWasOn = false;
    std::atomic<int> rtSplit { -1 }, rtMerge { -1 };
    std::atomic<uint32_t> rtLanes { 0 };
    std::atomic<float> rtGainA { 0.7071f }, rtGainB { 0.7071f }, rtPanA { 0.0f }, rtPanB { 0.0f }, rtXover { 0.0f };
    Biquad xLo1, xLo2, xHi1, xHi2; float xoverNow = 0.0f;   // frequency split (audio thread)
    std::vector<float> aL, aR, bL, bR;
    Smooth gA, gB, pA, pB;
    void retire (Effect* e);
    void applyMove (int from, int to);
    static void swapRuntime (Slot& a, Slot& b);
    int wantedType (int s) const;
    uint32_t wantedResVer (int s, int type) const { return typeUsesResource (type) ? slotResVer[s].load (std::memory_order_acquire) : 0u; }
    std::unique_ptr<Effect> build (int slot, int type);   // control thread

    std::array<Slot, kNumSlots> slots;
    SlotParamRefs refs[kNumSlots];
    std::atomic<float>* gIn = nullptr; std::atomic<float>* gOut = nullptr; std::atomic<float>* gMix = nullptr;
    Smooth inG, outG, gMixS;

    static constexpr int kQ = 64;
    Effect* retireBuf[kQ] = {};
    std::atomic<int> rHead { 0 }, rTail { 0 };   // audio writes head, control reads tail

    int moveFrom[16] = {}, moveTo[16] = {};
    std::atomic<int> mHead { 0 }, mTail { 0 };   // control writes head, audio reads tail

    std::shared_ptr<const Resource> slotRes[kNumSlots];   // control thread (under ctl)
    std::atomic<uint32_t> slotResVer[kNumSlots] {};
    uint32_t resCounter = 0;

    std::mutex ctl;
    double sr = 0.0;
    int maxBlock = 0;
    std::vector<float> wetL, wetR, dryL, dryR;
    std::atomic<float> inPeak { 0.0f }, outPeak { 0.0f }, meterInPeak { 0.0f };
    std::atomic<int> inClips { 0 };
    std::atomic<int> runningSlot { -1 };
    std::atomic<float> slotCpu[kNumSlots] {};
    double cpuNs[kNumSlots] = {};
    int cpuSamples = 0;
};
} // namespace oc
