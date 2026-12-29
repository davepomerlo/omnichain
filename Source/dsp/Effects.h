// OmniChain - effect catalogue, parameter metadata and effect base class
#pragma once
#include "DspCommon.h"
#include <string>
#include <memory>
#include <vector>
#include <atomic>

namespace oc
{
constexpr int kParamsPerSlot = 8;   // 6 until v1.5; knobs 7 and 8 added in v2.0

struct Context
{
    double sampleRate = 48000.0;
    double bpm = 120.0;
    double ppq = 0.0;          // quarter-note position at start of block
    bool playing = false;
    double beatPos = 0.0;      // quarter notes: the DAW's position while it plays, else a free-running clock (looper quantize, metronome)
    double beatsPerBar = 4.0;  // in quarter notes (6/8 = 3)
    int meterNum = 4, meterDen = 4;   // the time signature itself (the DAW's, else the app's own setting)
    int quality = 1;           // 0 Eco (half the usual oversampling), 1 High (usual), 2 Ultra (4x the usual)
};
// stages of oversampling for an effect whose usual rate is 2^base, at the given quality
inline int osStages (int base, int quality, int maxStages = 4)
{
    const int st = quality <= 0 ? (base > 0 ? base - 1 : 0) : (quality >= 2 ? base + 2 : base);
    return st < maxStages ? st : maxStages;
}

enum class Curve { Lin, Log, Sq, Int, Choice };

struct ParamInfo
{
    const char* name = nullptr;      // nullptr -> unused knob
    float min = 0, max = 1, def = 0;
    Curve curve = Curve::Lin;
    const char* unit = "";
    const char* const* choices = nullptr;
    int numChoices = 0;
};

enum Category { CatNone, CatDynamics, CatDrive, CatFilter, CatMod, CatPitch, CatTime, CatCreative, CatUtility, NumCategories };

// NOTE: order is grouped by category; this is also the order of the host "Type" choice parameter.
enum EffectType
{
    FxNone = 0,
    // Dynamics
    FxGate, FxCompressor, FxTransient, FxLimiter, FxSwell,
    // Drive
    FxOverdrive, FxDistortion, FxAmp, FxTape,
    // Filter / EQ
    FxEq, FxAutoWah, FxLadder, FxTalk,
    // Modulation
    FxChorus, FxFlanger, FxPhaser, FxTremolo, FxVibe, FxRotary, FxRingMod,
    // Pitch
    FxOctaver, FxPitch,
    // Time / Space
    FxDelay, FxReverb, FxSpring,
    // Creative / Lo-fi
    FxCrusher, FxGlitch, FxGranular,
    // Utility
    FxImager,
    // Added in 1.1 (appended so saved projects keep their effect numbers)
    FxCabIR, FxNam,
    // Added in 1.2
    FxWah, FxFreeze, FxStepFilter, FxArp, FxStrings, FxSpiral, FxGhostVerb, FxFeedback,
    // Added in 1.3
    FxTapEnsemble, FxSynth, FxBarber, FxRadio, FxOrbit, FxMelt, FxChaos,
    // Added in 2.0
    FxComp76, FxOpto, FxBusComp, FxPedalComp, FxVariMu, FxMultiband,
    FxLooper, FxFreqShift, FxWavefolder, FxUnison, FxBells, FxVinyl, FxUnderwater, FxExciter, FxDoubler, FxAcoustic,
    // Added in 2.1
    FxPrism, FxDream, FxMicroverse,
    // Added in 2.8
    FxHeavy, FxBoost,
    // Added in 2.9
    FxBassPre,
    // Added in 2.10
    FxToneMatch, FxMicRoom, FxHarmony, FxCapo,
    // Added in 2.11
    FxIrReverb,
    NumEffectTypes
};

struct EffectInfo
{
    EffectType type;
    const char* name;
    const char* shortName;
    Category category;
    float defaultMix;                 // 0..1
    const char* blurb;
    ParamInfo params[kParamsPerSlot];
};

const EffectInfo& getInfo (int type);
const char* categoryName (Category c);
uint32_t categoryColour (Category c);   // 0xRRGGBB

float paramToReal (const ParamInfo& p, float norm);
float paramToNorm (const ParamInfo& p, float real);
std::string formatParam (const ParamInfo& p, float real);
// Typed values: "375", "375 ms", "1.5 s", "6k", "-3 dB", "40%", or a choice name ("Tape", "1/8D"). false if not understood.
bool parseParam (const ParamInfo& p, const std::string& text, float& real);
inline std::string formatParamNorm (int type, int idx, float norm)
{
    const auto& p = getInfo (type).params[idx];
    if (p.name == nullptr) return "-";
    return formatParam (p, paramToReal (p, norm));
}

// Tempo-sync division helper (beats per division)
extern const char* const kSyncNames[];
extern const float kSyncBeats[];
constexpr int kNumSync = 12;

// Data loaded from a file (impulse response, NAM model). Immutable once built, shared between instances.
struct Resource
{
    virtual ~Resource() = default;
    std::string name;            // file name for display
    double sampleRate = 0.0;     // native rate of the IR / model (0 = unknown)
    std::string detail;          // short description for the UI (NAM: size class and measured CPU)
    float cpuPct = 0.0f;         // NAM: measured share of one CPU core
};

// Audio copied in or out of an effect on the audio thread, a slice per block (Looper: save / load a track as a file).
// The control thread owns it and frees it only once state is 2 (done) or 3 (failed).
struct AudioTransfer
{
    int track = 0;
    bool import = false;
    std::vector<float> ch[2];       // export: sized by the caller (the most it will take); import: the audio
    int frames = 0, done = 0;       // export: set by the effect
    std::atomic<int> state { 0 };   // 0 waiting, 1 running, 2 done, 3 failed
};

struct IrResource final : Resource
{
    std::vector<float> ch[2];    // ch[1] empty for mono IRs
    // optional second IR to blend with (Cab IR Loader "B"): empty when not used
    std::vector<float> chB[2];
    double sampleRateB = 0.0;
    std::string nameB;
};

inline bool typeUsesResource (int t) { return t == FxCabIR || t == FxNam || t == FxIrReverb; }
constexpr double kMaxCabIrSeconds = 2.0, kMaxIrReverbSeconds = 120.0;   // how much of an IR file is read

class Effect
{
public:
    virtual ~Effect() = default;
    int type = FxNone;
    double sr = 48000.0;
    int maxBlock = 512;
    float meter = 0.0f;               // 0..1 activity / gain reduction for the UI
    bool tails = false;               // output is wet-only and rings on: the engine can let it decay after bypass (trails)
    float status[4] = {};             // effect-specific read-outs for custom UIs (e.g. looper state / length / position)
    std::shared_ptr<const Resource> resource;   // set before prepare() for file-based effects
    uint32_t resVer = 0;

    virtual void prepare (double sampleRate, int maxBlockSize) { sr = sampleRate; maxBlock = maxBlockSize; }
    virtual void reset() {}
    virtual void command (int) {}     // momentary actions from the UI (looper buttons etc.), called on the audio thread
    // Looper: settings that are not knobs (set per slot by the processor), and a larger read-out for its own view
    const float* ext = nullptr;       // the slot's settings for this block (only when usesExt)
    bool usesExt = false;
    const float* statusX = nullptr; int statusXN = 0;
    virtual int transfer (AudioTransfer&) { return -1; }   // 0 = more to do, 1 = done, -1 = failed
    // asked when the engine is prepared again: true = keep this object (and what it holds) instead of building a new one
    virtual bool keepOnPrepare (double /*newSampleRate*/, int /*newMaxBlock*/) { return false; }
    // v = real-valued parameters for this block (already mapped from normalised)
    virtual void process (float* L, float* R, int n, const float* v, const Context& ctx) = 0;
};

std::unique_ptr<Effect> createEffect (int type);
bool typeHasTails (int type);                // wet-only effect that can ring out after bypass (delays, reverbs)
std::unique_ptr<Effect> createNamEffect();   // NamEffect.cpp
std::unique_ptr<Effect> createLooper();      // Looper.cpp
std::unique_ptr<Effect> createToneMatch();   // ToneMatch.cpp
std::unique_ptr<Effect> createMicRoom();     // MicRoom.cpp
std::unique_ptr<Effect> createIrReverb();    // IrReverb.cpp
std::unique_ptr<Effect> createHarmony();     // SmartPitch.cpp
std::unique_ptr<Effect> createCapo();        // SmartPitch.cpp
} // namespace oc
