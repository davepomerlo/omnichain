// OmniChain - effect catalogue table and parameter value mapping
#include "Effects.h"
#include <cstdio>
#include <cstdlib>
#include <cctype>
#include <cmath>

namespace oc
{
#define CH(arr) arr, int (sizeof (arr) / sizeof (arr[0]))
#define P(n, mn, mx, d, c, u) ParamInfo { n, mn, mx, d, Curve::c, u, nullptr, 0 }
#define C(n, arr, d) ParamInfo { n, 0.0f, float (sizeof (arr) / sizeof (arr[0]) - 1), d, Curve::Choice, "", CH (arr) }
#define NONE ParamInfo {}

const char* const kSyncNames[] = { "1/1", "1/2", "1/2D", "1/4", "1/4D", "1/4T", "1/8", "1/8D", "1/8T", "1/16", "1/16T", "1/32" };
const float kSyncBeats[]       = { 4.0f, 2.0f, 3.0f, 1.0f, 1.5f, 2.0f / 3.0f, 0.5f, 0.75f, 1.0f / 3.0f, 0.25f, 1.0f / 6.0f, 0.125f };

static const char* const kOffAuto[]    = { "Off", "Auto" };
static const char* const kLimModes[]   = { "Limit", "Clip", "Limit+Clip" };
static const char* const kDistModes[]  = { "Rat", "Muff", "Fuzz Face", "Octave Fuzz", "DS Hard Clip", "HM Chainsaw" };
// Amp + Cab cabinets. v2.9 added the three bass cabinets at the end (older states are re-mapped in migrateSlot)
static const char* const kCabs[]       = { "Off", "1x12 Open", "2x12 Brit", "4x12 Modern", "4x10 Tweed", "8x10 Bass", "1x15 Bass", "4x10 Bass + Horn" };
static const char* const kWahModes[]   = { "Low Pass", "Band Pass", "High Pass", "Band Down" };
static const char* const kLadderModes[]= { "LP 24", "LP 12", "Band", "High" };
static const char* const kFlangeSync[] = { "Free", "4 Bars", "2 Bars", "1 Bar", "1/2", "1/4" };
static const char* const kStages[]     = { "2", "4", "6", "8", "12" };
static const char* const kTremSync[]   = { "Free", "1/2", "1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32" };
static const char* const kVibeModes[]  = { "Chorus", "Vibrato" };
static const char* const kRotSpeed[]   = { "Slow", "Fast", "Brake" };
static const char* const kRingShapes[] = { "Sine", "Triangle", "Square" };
static const char* const kDelaySync[]  = { "Off", "1/1", "1/2", "1/2D", "1/4", "1/4D", "1/4T", "1/8", "1/8D", "1/8T", "1/16", "1/16T", "1/32" };
// append-only: saved projects store the index
static const char* const kDelayModes[] = { "Digital", "Analog", "Tape", "Ping-Pong", "Reverse", "Digital Mod", "Dynamic", "Crystal",
                                           "Shimmer", "Lo-Fi", "Warm", "Multi-Head", "Echo + Verb", "Warp", "Glitch" };
static const char* const kGlitchDiv[]  = { "1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32" };
static const char* const kWahMode[]    = { "Pedal", "Auto", "LFO", "Sync 1/4", "Sync 1/8", "Sync 1/16" };
static const char* const kWahModel[]   = { "Cry Baby", "Vox", "Wide", "Bass" };
static const char* const kFreezeMode[] = { "Auto", "Hold", "Off" };
static const char* const kStepPat[]    = { "Rise", "Fall", "Zigzag", "Jump", "Random", "Trance Gate", "Offbeat Gate", "Euclid 5/8" };
static const char* const kArpPat[]     = { "Octaves", "Major", "Minor", "Fifths", "Cascade", "Random" };
static const char* const kOct3[]       = { "-1 oct", "0", "+1 oct" };
static const char* const kKeys[]       = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
static const char* const kStrChord[]   = { "Octaves", "Major", "Minor", "Sus4", "Power", "Maj7", "Drone" };
static const char* const kStrOct[]     = { "Low", "Mid", "High" };
static const char* const kSpiralSync[] = { "Off", "1/2", "1/4", "1/8D", "1/8", "1/16" };
static const char* const kSpiralInt[]  = { "Oct Down", "5th Down", "Detune", "5th Up", "Oct Up", "Up + Down" };
static const char* const kFbHarm[]     = { "Unison", "Octave", "Oct + 5th", "2 Octaves" };
static const char* const kSynthWave[]  = { "Saw", "Square", "Organ", "Sub Sine" };
static const char* const kSynthOct[]   = { "-2 oct", "-1 oct", "0", "+1 oct" };
static const char* const kBarberMode[] = { "Flange Up", "Flange Down", "Phase Up", "Phase Down" };
static const char* const kRadioBand[]  = { "AM Radio", "Telephone", "Walkie-Talkie", "Gramophone" };
static const char* const kOrbitPath[]  = { "Clockwise", "Counter-CW", "Pendulum" };
static const char* const kOdVoice[]    = { "Screamer", "Transparent", "Blues", "Treble Boost" };
static const char* const kAmpVoice[]   = { "Brit Classic", "US Clean", "Tweed", "Modern Gain", "Bass Amp" };
static const char* const kTapeSpeed[]  = { "7.5 ips", "15 ips", "30 ips" };
static const char* const k76Ratio[]    = { "4:1", "8:1", "12:1", "20:1", "All In" };
static const char* const kOptoMode[]   = { "Compress", "Limit" };
static const char* const kBusRatio[]   = { "2:1", "4:1", "10:1" };
static const char* const kBusAtk[]     = { "0.1 ms", "0.3 ms", "1 ms", "3 ms", "10 ms", "30 ms" };
static const char* const kBusRel[]     = { "0.1 s", "0.3 s", "0.6 s", "1.2 s", "Auto" };
static const char* const kMuRec[]      = { "0.2 s", "0.4 s", "0.8 s", "2 s", "Auto" };
static const char* const kLoopMode[]   = { "Stop", "Record", "Play", "Overdub" };
static const char* const kLoopSpeed[]  = { "Half", "Normal", "Double" };
static const char* const kLoopDir[]    = { "Forward", "Reverse" };
static const char* const kLoopBars[]   = { "Free", "1 bar", "2 bars", "4 bars", "8 bars" };
static const char* const kBellMat[]    = { "Church Bell", "Glass", "Gamelan", "Tubular", "Harmonic" };
static const char* const kRpm[]        = { "33 rpm", "45 rpm", "78 rpm" };
static const char* const kDblVoices[]  = { "2 takes", "4 takes" };
static const char* const kBodies[]     = { "Dreadnought", "Jumbo", "Parlor", "Nylon" };
static const char* const kPedalUD[]    = { "Up", "Down" };
static const char* const kRecStart[]   = { "Instantly", "On first note" };
static const char* const kPrismMode[]  = { "Smooth", "Semitones", "5ths & Octaves", "Swoop" };
static const char* const kPrismSec[]   = { "Off", "-1 oct", "-5th", "-4th", "+min 3rd", "+maj 3rd", "+4th", "+5th", "+1 oct", "+2 oct", "Detune" };
static const char* const kDreamWet[]   = { "Reverb", "Delay", "Slip" };
static const char* const kDreamLoop[]  = { "Off", "Env", "Tape", "Stretch" };
static const char* const kCapture[]    = { "Listen", "Hold" };
static const char* const kMicroAlgo[]  = { "Mosaic", "Glide", "Haze", "Tunnel", "Strum", "Blocks", "Interrupt", "Arp", "Pattern", "Warp" };
static const char* const kVariation[]  = { "A", "B", "C", "D" };
static const char* const kMicroTime[]  = { "1 bar", "1/2", "1/4", "1/8", "1/8T", "1/16" };
static const char* const kOffOn[]      = { "Off", "On" };
static const char* const kHeavyModes[] = { "Crunch", "Lead", "Modern", "Thrash", "Sludge", "Razor" };
static const char* const kBoostModes[] = { "Clean Boost", "Mid Boost", "Treble Boost", "Fat Boost", "Warm Drive", "Mid Drive", "Crunch", "Hot Drive", "Stacked", "Bass Drive" };
static const char* const kBassCabs[]   = { "Off", "8x10", "1x15", "4x10 + Horn" };
static const char* const kMics[]       = { "Dynamic 57", "Dynamic 421", "Condenser 414", "Ribbon 121" };
static const char* const kScaleNames[] = { "Major", "Minor", "Dorian", "Mixolydian", "Harmonic Minor", "Major Pentatonic", "Minor Pentatonic" };
static const char* const kHarmVoices[] = { "Off", "Octave down", "6th down", "5th down", "4th down", "3rd down", "Unison", "3rd up", "4th up", "5th up", "6th up", "Octave up" };
static const char* const kCapoModes[]  = { "Capo / Tuning", "Whammy", "Harmony" };
static const char* const kMics2[]      = { "Off", "Dynamic 57", "Dynamic 421", "Condenser 414", "Ribbon 121" };
static const char* const kGrainPitch[] = { "Unison", "Oct Up", "Oct Down", "Oct Random", "Fifths", "Detune" };

static const EffectInfo kInfos[NumEffectTypes] =
{
    { FxNone, "Empty", "---", CatNone, 1.0f, "Empty slot - pick an effect.", { NONE, NONE, NONE, NONE, NONE, NONE } },

    { FxGate, "Noise Gate", "GATE", CatDynamics, 1.0f, "Hysteresis gate with hold - kills hum between notes.",
      { P ("Threshold", -80, 0, -50, Lin, "dB"), P ("Attack", 0.1f, 50, 1, Log, "ms"), P ("Hold", 0, 500, 50, Sq, "ms"),
        P ("Release", 5, 1000, 100, Log, "ms"), P ("Range", -80, 0, -80, Lin, "dB"), P ("Hysteresis", 0, 12, 4, Lin, "dB"),
        P ("SC Low Cut", 20, 400, 20, Log, "Hz<") } },
    { FxCompressor, "Compressor", "COMP", CatDynamics, 1.0f, "Clean VCA to opto-style glue; Character adds program release + warmth. Lower Mix for parallel compression.",
      { P ("Threshold", -60, 0, -18, Lin, "dB"), P ("Ratio", 1, 20, 4, Log, ":1"), P ("Attack", 0.05f, 100, 5, Log, "ms"),
        P ("Release", 10, 1500, 120, Log, "ms"), P ("Makeup", 0, 24, 0, Lin, "dB"), P ("Character", 0, 100, 30, Lin, "%"),
        P ("SC Low Cut", 20, 400, 20, Log, "Hz<") } },
    { FxTransient, "Transient Shaper", "TRANS", CatDynamics, 1.0f, "Level-independent attack / sustain designer.",
      { P ("Attack", -100, 100, 0, Lin, "%"), P ("Sustain", -100, 100, 0, Lin, "%"), P ("Speed", 1, 100, 15, Log, "ms"),
        P ("Clip", 0, 100, 0, Lin, "%"), NONE, NONE } },
    { FxLimiter, "Limiter / Clipper", "LIMIT", CatDynamics, 1.0f, "Zero-lookahead brickwall limiter and soft clipper.",
      { P ("Drive", 0, 24, 0, Lin, "dB"), P ("Ceiling", -24, 0, -0.3f, Lin, "dB"), P ("Release", 1, 500, 50, Log, "ms"),
        P ("Softness", 0, 100, 50, Lin, "%"), C ("Mode", kLimModes, 2), NONE } },
    { FxSwell, "Slow Swell", "SWELL", CatDynamics, 1.0f, "Auto volume swell on every new note (violin / Slow Gear style).",
      { P ("Threshold", -70, -10, -45, Lin, "dB"), P ("Rise", 10, 3000, 400, Log, "ms"), P ("Curve", 0, 100, 50, Lin, "%"),
        P ("Retrigger", 3, 24, 9, Lin, "dB"), NONE, NONE } },

    { FxOverdrive, "Overdrive", "OD", CatDrive, 1.0f, "Mid-hump screamer with clean blend for transparent drive.",
      { P ("Drive", 0, 100, 50, Lin, "%"), P ("Tone", 0, 100, 50, Lin, "%"), P ("Tight", 50, 1000, 720, Log, "Hz"),
        P ("Clean", 0, 100, 0, Lin, "%"), P ("Asym", 0, 100, 20, Lin, "%"), P ("Output", -24, 12, -10, Lin, "dB"),
        C ("Voice", kOdVoice, 0) } },
    { FxDistortion, "Distortion / Fuzz", "DIST", CatDrive, 1.0f, "Six voicings from Rat to HM chainsaw, 8x oversampled. Bias = dying-battery sputter.",
      { P ("Gain", 0, 100, 60, Lin, "%"), P ("Tone", 0, 100, 50, Lin, "%"), C ("Mode", kDistModes, 0),
        P ("Bias", 0, 100, 0, Lin, "%"), P ("Mids", -12, 12, 0, Lin, "dB"), P ("Output", -30, 6, -17, Lin, "dB") } },
    { FxAmp, "Amp + Cab", "AMP", CatDrive, 1.0f, "Five amp voicings, 4x oversampled tube stages, sagging power amp, built-in cab.",
      { P ("Gain", 0, 100, 40, Lin, "%"), P ("Bass", 0, 10, 5, Lin, ""), P ("Mid", 0, 10, 5, Lin, ""),
        P ("Treble", 0, 10, 5, Lin, ""), P ("Presence", 0, 10, 5, Lin, ""), C ("Cab", kCabs, 2),
        P ("Master", 0, 10, 5, Lin, ""), C ("Voicing", kAmpVoice, 0) } },
    { FxTape, "Tape Machine", "TAPE", CatDrive, 1.0f, "Saturation, head bump, wow, flutter, hiss and worn-tape dropouts.",
      { P ("Drive", 0, 24, 6, Lin, "dB"), P ("Wow", 0, 100, 20, Lin, "%"), P ("Flutter", 0, 100, 15, Lin, "%"),
        P ("Hiss", 0, 100, 0, Lin, "%"), P ("Tone", 0, 100, 50, Lin, "%"), P ("Age", 0, 100, 0, Lin, "%"),
        C ("Speed", kTapeSpeed, 1) } },

    { FxEq, "EQ", "EQ", CatFilter, 1.0f, "Low cut, low shelf, sweepable mid, high shelf, high cut.",
      { P ("Low Cut", 20, 1000, 20, Log, "Hz<"), P ("Low", -15, 15, 0, Lin, "dB"), P ("Mid Freq", 200, 8000, 1000, Log, "Hz"),
        P ("Mid", -15, 15, 0, Lin, "dB"), P ("High", -15, 15, 0, Lin, "dB"), P ("High Cut", 1000, 20000, 20000, Log, "Hz>"),
        P ("Mid Q", 0.3f, 6, 0.9f, Log, "Q"), P ("Output", -12, 12, 0, Lin, "dB") } },
    { FxAutoWah, "Envelope Filter", "WAH", CatFilter, 1.0f, "Pick-sensitive auto-wah (Mu-Tron style).",
      { P ("Sensitivity", 0, 100, 60, Lin, "%"), P ("Low Freq", 100, 2000, 300, Log, "Hz"), P ("Range", 0, 5, 3, Lin, "oct"),
        P ("Resonance", 0.5f, 15, 4, Log, "Q"), P ("Release", 10, 500, 80, Log, "ms"), C ("Mode", kWahModes, 1) } },
    { FxLadder, "Ladder Filter", "LADDER", CatFilter, 1.0f, "Saturating 4-pole ladder filter with LFO.",
      { P ("Cutoff", 40, 18000, 2000, Log, "Hz"), P ("Resonance", 0, 100, 30, Lin, "%"), P ("Drive", 0, 24, 0, Lin, "dB"),
        C ("Mode", kLadderModes, 0), P ("LFO Rate", 0.05f, 20, 1, Log, "Hz"), P ("LFO Depth", 0, 4, 0, Lin, "oct") } },
    { FxTalk, "Talk Box", "TALK", CatFilter, 1.0f, "Formant vowel filter - morph A-E-I-O-U by knob, LFO or picking dynamics.",
      { P ("Vowel", 0, 4, 0, Lin, "vowel"), P ("LFO Rate", 0.05f, 10, 0.5f, Log, "Hz"), P ("LFO Depth", 0, 100, 0, Lin, "%"),
        P ("Envelope", 0, 100, 0, Lin, "%"), P ("Resonance", 0, 100, 50, Lin, "%"), P ("Shift", -12, 12, 0, Lin, "st") } },

    { FxChorus, "Chorus", "CHORUS", CatMod, 0.5f, "Lush 1-4 voice stereo chorus.",
      { P ("Rate", 0.05f, 8, 0.6f, Log, "Hz"), P ("Depth", 0, 100, 50, Lin, "%"), P ("Delay", 2, 30, 9, Log, "ms"),
        P ("Voices", 1, 4, 2, Int, ""), P ("Spread", 0, 100, 70, Lin, "%"), P ("Tone", 1000, 20000, 12000, Log, "Hz") } },
    { FxFlanger, "Flanger", "FLANGE", CatMod, 1.0f, "Jet flanger with +/- feedback and tempo-synced sweeps.",
      { P ("Rate", 0.02f, 5, 0.25f, Log, "Hz"), P ("Depth", 0, 100, 70, Lin, "%"), P ("Manual", 0.1f, 10, 1.5f, Log, "ms"),
        P ("Feedback", -95, 95, 50, Lin, "%"), P ("Spread", 0, 100, 50, Lin, "%"), C ("Sync", kFlangeSync, 0) } },
    { FxPhaser, "Phaser", "PHASE", CatMod, 1.0f, "2 to 12 stage phaser with feedback.",
      { P ("Rate", 0.02f, 8, 0.4f, Log, "Hz"), P ("Depth", 0, 100, 80, Lin, "%"), C ("Stages", kStages, 1),
        P ("Feedback", 0, 95, 40, Lin, "%"), P ("Center", 100, 4000, 700, Log, "Hz"), P ("Spread", 0, 100, 30, Lin, "%") } },
    { FxTremolo, "Tremolo / Pan", "TREM", CatMod, 1.0f, "Sine-to-square tremolo, auto-pan and harmonic (brownface) mode, tempo-syncable.",
      { P ("Rate", 0.1f, 20, 5, Log, "Hz"), P ("Depth", 0, 100, 60, Lin, "%"), P ("Shape", 0, 100, 0, Lin, "%"),
        P ("Stereo", 0, 100, 0, Lin, "%"), C ("Sync", kTremSync, 0), P ("Harmonic", 0, 100, 0, Lin, "%") } },
    { FxVibe, "Uni-Vibe", "VIBE", CatMod, 1.0f, "Lamp-driven staggered phaser - the Machine Gun sound.",
      { P ("Speed", 0.1f, 12, 2, Log, "Hz"), P ("Intensity", 0, 100, 75, Lin, "%"), C ("Mode", kVibeModes, 0),
        P ("Throb", 0, 100, 30, Lin, "%"), P ("Width", 0, 100, 30, Lin, "%"), NONE } },
    { FxRotary, "Rotary Speaker", "ROTARY", CatMod, 1.0f, "Horn + drum rotary cabinet with realistic spin-up / spin-down.",
      { C ("Speed", kRotSpeed, 0), P ("Accel", 0.2f, 5, 1.2f, Log, "s"), P ("Balance", 0, 100, 50, Lin, "%"),
        P ("Drive", 0, 100, 20, Lin, "%"), P ("Width", 0, 100, 80, Lin, "%"), P ("Depth", 0, 100, 70, Lin, "%") } },
    { FxRingMod, "Ring Modulator", "RING", CatMod, 1.0f, "Ring mod with carrier LFO - bells, robots, chaos.",
      { P ("Freq", 1, 5000, 440, Log, "Hz"), C ("Shape", kRingShapes, 0), P ("LFO Rate", 0.05f, 20, 0.5f, Log, "Hz"),
        P ("LFO Depth", 0, 100, 0, Lin, "%"), P ("Tone", 500, 20000, 12000, Log, "Hz"), NONE } },

    { FxOctaver, "Octaver", "OCTAVE", CatPitch, 1.0f, "Analog-style -1/-2 octave tracker plus octave-up fuzz.",
      { P ("Sub 1", 0, 100, 70, Lin, "%"), P ("Sub 2", 0, 100, 0, Lin, "%"), P ("Up", 0, 100, 0, Lin, "%"),
        P ("Dry", 0, 100, 70, Lin, "%"), P ("Tone", 100, 5000, 1200, Log, "Hz"), P ("Tracking", 0, 100, 50, Lin, "%") } },
    { FxPitch, "Pitch Shifter", "PITCH", CatPitch, 0.5f, "Two-voice harmonizer / whammy. Feedback = endless spiral.",
      { P ("Shift", -24, 24, 12, Int, "st"), P ("Fine", -100, 100, 0, Lin, "ct"), P ("Voice 2", -24, 24, -12, Int, "st"),
        P ("V2 Level", 0, 100, 0, Lin, "%"), P ("Window", 10, 100, 40, Log, "ms"), P ("Feedback", 0, 90, 0, Lin, "%") } },

    { FxDelay, "Delay", "DELAY", CatTime, 0.35f, "15 pedal-style echo types up to 10 s. Tap tempo, hold Twist to run away.",
      { P ("Time", 1, 10000, 375, Log, "ms"), C ("Sync", kDelaySync, 0), P ("Feedback", 0, 110, 35, Lin, "%"),
        P ("Tone", 500, 20000, 6000, Log, "Hz"), C ("Type", kDelayModes, 0), P ("Color", 0, 100, 15, Lin, "%"),
        P ("Ducking", 0, 100, 0, Lin, "%"), P ("Spread", 0, 100, 0, Lin, "%") } },
    { FxReverb, "Reverb", "VERB", CatTime, 0.3f, "8-line modulated FDN - room to infinite hall, with octave shimmer.",
      { P ("Size", 0, 100, 50, Lin, "%"), P ("Decay", 0.2f, 20, 2.5f, Log, "s"), P ("Damping", 0, 100, 40, Lin, "%"),
        P ("Predelay", 0, 200, 10, Sq, "ms"), P ("Mod", 0, 100, 30, Lin, "%"), P ("Shimmer", 0, 100, 0, Lin, "%"),
        P ("Low Cut", 20, 600, 20, Log, "Hz<"), P ("Width", 0, 150, 100, Lin, "%") } },
    { FxSpring, "Spring Reverb", "SPRING", CatTime, 0.35f, "Dispersive spring tank - surf drip and boing.",
      { P ("Decay", 0.5f, 6, 2, Log, "s"), P ("Tone", 1000, 8000, 3500, Log, "Hz"), P ("Boing", 0, 100, 60, Lin, "%"),
        P ("Length", 20, 80, 40, Lin, "ms"), P ("Drip", 0, 100, 40, Lin, "%"), NONE } },

    { FxCrusher, "Bitcrusher", "CRUSH", CatCreative, 1.0f, "Bit depth and sample-rate reduction with clock jitter.",
      { P ("Bits", 1, 16, 8, Lin, "bit"), P ("Rate", 200, 48000, 12000, Log, "Hz"), P ("Drive", 0, 24, 0, Lin, "dB"),
        P ("Jitter", 0, 100, 0, Lin, "%"), P ("Tone", 500, 20000, 20000, Log, "Hz"), NONE } },
    { FxGlitch, "Glitch Grid", "GLITCH", CatCreative, 1.0f, "Tempo-locked random stutter, reverse and tape-stop machine.",
      { C ("Division", kGlitchDiv, 3), P ("Chance", 0, 100, 40, Lin, "%"), P ("Repeat", 0, 100, 60, Lin, "%"),
        P ("Reverse", 0, 100, 25, Lin, "%"), P ("Tape Stop", 0, 100, 20, Lin, "%"), P ("Gate", 10, 100, 100, Lin, "%") } },
    { FxGranular, "Granular Cloud", "GRAIN", CatCreative, 0.5f, "Scatters pitched / reversed grains of your playing into a cloud.",
      { P ("Density", 1, 50, 12, Log, "/s"), P ("Size", 20, 500, 120, Log, "ms"), P ("Spray", 0, 100, 40, Lin, "%"),
        C ("Pitch", kGrainPitch, 0), P ("Reverse", 0, 100, 20, Lin, "%"), P ("Feedback", 0, 90, 30, Lin, "%") } },

    { FxImager, "Stereo Imager", "IMAGE", CatUtility, 1.0f, "Mid/side width, mono-bass, Haas widening and pan.",
      { P ("Width", 0, 200, 100, Lin, "%"), P ("Mono Bass", 20, 500, 20, Log, "Hz<"), P ("Haas", 0, 30, 0, Lin, "ms"),
        P ("Pan", -100, 100, 0, Lin, "pan"), NONE, NONE } },

    { FxCabIR, "Cab IR Loader", "CAB IR", CatDrive, 1.0f, "Load any cabinet impulse response (.wav), or blend two - zero-latency convolution.",
      { P ("Low Cut", 20, 500, 70, Log, "Hz<"), P ("High Cut", 2000, 20000, 20000, Log, "Hz>"), P ("Length", 10, 1000, 250, Log, "ms"),
        P ("Output", -24, 24, 0, Lin, "dB"), P ("A / B", 0, 100, 50, Lin, "%"), C ("Align B", kOffAuto, 1) } },
    { FxNam, "NAM Capture", "NAM", CatDrive, 1.0f, "Neural Amp Modeler: real amps and pedals captured by AI (.nam files).",
      { P ("Input", -24, 24, 0, Lin, "dB"), P ("Output", -24, 24, 0, Lin, "dB"), P ("Bass", -12, 12, 0, Lin, "dB"),
        P ("Mid", -12, 12, 0, Lin, "dB"), P ("Treble", -12, 12, 0, Lin, "dB"), C ("Normalize", kOffOn, 1),
        P ("Gate", -80, -20, -80, Lin, "dB") } },

    { FxWah, "Wah Pedal", "WAH", CatFilter, 1.0f, "Rock the Pedal knob with an expression pedal, or let it sweep by itself.",
      { P ("Pedal", 0, 100, 50, Lin, "%"), C ("Mode", kWahMode, 0), C ("Model", kWahModel, 0),
        P ("Resonance", 0, 100, 50, Lin, "%"), P ("Speed", 0.1f, 10, 2, Log, "Hz"), P ("Sensitivity", 0, 100, 60, Lin, "%") } },
    { FxFreeze, "Freeze Pad", "FREEZE", CatCreative, 1.0f, "Captures your notes and sustains them forever as an ambient pad under your playing.",
      { C ("Mode", kFreezeMode, 0), P ("Blend", 0, 100, 60, Lin, "%"), P ("Capture", 80, 600, 250, Log, "ms"),
        P ("Fade", 0.05f, 8, 1.5f, Log, "s"), P ("Shimmer", 0, 100, 0, Lin, "%"), P ("Tone", 500, 16000, 6000, Log, "Hz") } },
    { FxStepFilter, "Step Filter", "STEP", CatFilter, 1.0f, "Tempo-synced 16-step filter and trance-gate sequencer.",
      { C ("Division", kGlitchDiv, 3), C ("Pattern", kStepPat, 0), P ("Base", 80, 4000, 300, Log, "Hz"),
        P ("Range", 0, 6, 3.5f, Lin, "oct"), P ("Resonance", 0, 100, 55, Lin, "%"), P ("Glide", 0, 100, 25, Lin, "%") } },
    { FxArp, "Harmonic Arp", "ARP", CatPitch, 0.5f, "Arpeggiates your playing through musical intervals in time with the song.",
      { C ("Division", kGlitchDiv, 3), C ("Pattern", kArpPat, 1), C ("Octave", kOct3, 1),
        P ("Glide", 0, 100, 10, Lin, "%"), P ("Window", 15, 80, 35, Log, "ms"), P ("Feedback", 0, 80, 0, Lin, "%") } },
    { FxStrings, "Sympathetic Strings", "STRINGS", CatCreative, 0.4f, "Six virtual strings tuned to a chord ring along with whatever you play.",
      { C ("Key", kKeys, 4), C ("Chord", kStrChord, 1), P ("Decay", 0.2f, 10, 3, Log, "s"),
        P ("Brightness", 0, 100, 55, Lin, "%"), P ("Spread", 0, 100, 60, Lin, "%"), C ("Octave", kStrOct, 1) } },
    { FxSpiral, "Spiral Delay", "SPIRAL", CatTime, 0.4f, "Every repeat climbs or falls in pitch - endless staircases of echoes.",
      { P ("Time", 20, 1500, 320, Log, "ms"), C ("Sync", kSpiralSync, 0), C ("Interval", kSpiralInt, 4),
        P ("Feedback", 0, 95, 55, Lin, "%"), P ("Tone", 800, 16000, 7000, Log, "Hz"), P ("Spin", 0, 100, 50, Lin, "%") } },
    { FxGhostVerb, "Ghost Verb", "GHOST", CatTime, 0.5f, "A reverb that hides while you play and blooms the moment you stop.",
      { P ("Size", 0, 100, 70, Lin, "%"), P ("Decay", 0.5f, 20, 5, Log, "s"), P ("Duck", 0, 100, 80, Lin, "%"),
        P ("Recovery", 30, 3000, 400, Log, "ms"), P ("Swell", 0, 100, 40, Lin, "%"), P ("Shimmer", 0, 100, 0, Lin, "%") } },
    { FxFeedback, "Amp Feedback", "FEEDBK", CatCreative, 1.0f, "Held notes bloom into singing harmonic feedback, like standing in front of a loud amp.",
      { C ("Harmonic", kFbHarm, 1), P ("Bloom", 0.2f, 6, 1.5f, Log, "s"), P ("Amount", 0, 100, 60, Lin, "%"),
        P ("Threshold", -60, -10, -40, Lin, "dB"), P ("Tone", 500, 8000, 2500, Log, "Hz"), P ("Wobble", 0, 100, 25, Lin, "%") } },

    { FxTapEnsemble, "Tap Ensemble", "TAPS", CatMod, 0.4f, "Up to 8 panned mono delay taps: huge, warble-free chorus (Holdsworth style).",
      { P ("Taps", 2, 8, 8, Int, ""), P ("Start", 5, 40, 15, Lin, "ms"), P ("Spacing", 1, 15, 5, Lin, "ms"),
        P ("Spread", 0, 100, 100, Lin, "%"), P ("Mod", 0, 100, 10, Lin, "%"), P ("Tone", 1000, 20000, 9000, Log, "Hz") } },
    { FxSynth, "Guitar Synth", "SYNTH", CatPitch, 0.5f, "Tracks the note you play and drives a synth voice - play single notes.",
      { C ("Wave", kSynthWave, 0), C ("Octave", kSynthOct, 2), P ("Cutoff", 200, 12000, 2500, Log, "Hz"),
        P ("Env Amount", 0, 100, 50, Lin, "%"), P ("Glide", 0, 300, 20, Sq, "ms"), P ("Attack", 1, 800, 5, Log, "ms") } },
    { FxBarber, "Barber Pole", "BARBER", CatMod, 1.0f, "An endlessly rising (or falling) flanger / phaser - the Shepard-tone illusion.",
      { C ("Mode", kBarberMode, 2), P ("Rate", 0.02f, 2, 0.15f, Log, "Hz"), P ("Range", 1, 12, 6, Lin, "ms"),
        P ("Feedback", 0, 90, 50, Lin, "%"), P ("Stereo", 0, 100, 50, Lin, "%"), NONE } },
    { FxRadio, "Radio Tuner", "RADIO", CatCreative, 1.0f, "Old radio, phone or gramophone - drift off-station for static and whistles.",
      { C ("Band", kRadioBand, 0), P ("Detune", 0, 100, 15, Lin, "%"), P ("Static", 0, 100, 30, Lin, "%"),
        P ("Scan", 0, 100, 20, Lin, "%"), P ("Drive", 0, 100, 30, Lin, "%"), NONE } },
    { FxOrbit, "Orbit", "ORBIT", CatMod, 1.0f, "Your sound circles around your head with Doppler shift and head shadow.",
      { P ("Speed", 0.02f, 5, 0.4f, Log, "Hz"), C ("Path", kOrbitPath, 0), P ("Doppler", 0, 100, 50, Lin, "%"),
        P ("Shadow", 0, 100, 50, Lin, "%"), P ("Width", 0, 100, 80, Lin, "%"), NONE } },
    { FxMelt, "Melt", "MELT", CatPitch, 1.0f, "Every note sags in pitch and darkens, like a tape left in the sun.",
      { P ("Sag", 0, 12, 2, Lin, "st"), P ("Time", 0.1f, 6, 1.5f, Log, "s"), P ("Wobble", 0, 100, 30, Lin, "%"),
        P ("Dark", 0, 100, 40, Lin, "%"), P ("Retrigger", 3, 24, 9, Lin, "dB"), NONE } },
    { FxChaos, "Chaos Echo", "CHAOS", CatTime, 0.4f, "Four echoes steered by a chaotic attractor - never the same twice.",
      { P ("Time", 50, 1500, 400, Log, "ms"), P ("Chaos", 0, 100, 40, Lin, "%"), P ("Speed", 0.05f, 5, 0.5f, Log, "Hz"),
        P ("Feedback", 0, 95, 55, Lin, "%"), P ("Tone", 800, 16000, 5000, Log, "Hz"), P ("Spread", 0, 100, 80, Lin, "%") } },
    { FxComp76, "FET Compressor (76)", "FET 76", CatDynamics, 1.0f, "Fast, punchy, coloured. Turn Input up to compress harder; All In = the famous smash.",
      { P ("Input", 0, 40, 14, Lin, "dB"), P ("Output", -30, 10, -1, Lin, "dB"), P ("Attack", 0.02f, 0.8f, 0.1f, Log, "ms"),
        P ("Release", 50, 1100, 250, Log, "ms"), C ("Ratio", k76Ratio, 0), NONE } },
    { FxOpto, "Opto Leveler (2A)", "OPTO", CatDynamics, 1.0f, "Slow, smooth optical levelling that remembers how hard it was hit.",
      { P ("Peak Reduction", 0, 100, 40, Lin, "%"), P ("Gain", -10, 24, 5, Lin, "dB"), C ("Mode", kOptoMode, 0),
        P ("Emphasis", 0, 100, 0, Lin, "%"), NONE, NONE } },
    { FxBusComp, "Bus Compressor (G)", "BUS", CatDynamics, 1.0f, "Console-style glue for a mix, drum bus or the whole chain.",
      { P ("Threshold", -40, 0, -16, Lin, "dB"), C ("Ratio", kBusRatio, 1), C ("Attack", kBusAtk, 4),
        C ("Release", kBusRel, 1), P ("Makeup", 0, 20, 0, Lin, "dB"), P ("SC Low Cut", 20, 300, 20, Log, "Hz<") } },
    { FxPedalComp, "Pedal Compressor", "SQUEEZE", CatDynamics, 1.0f, "Stompbox squeeze: endless sustain for clean picking and country snap.",
      { P ("Sustain", 0, 100, 50, Lin, "%"), P ("Level", -20, 12, 0, Lin, "dB"), P ("Attack", 0, 100, 50, Lin, "%"),
        P ("Tone", -100, 100, 0, Lin, "%"), P ("Clean Blend", 0, 100, 0, Lin, "%"), NONE } },
    { FxVariMu, "Tube Vari-Mu", "VARI-MU", CatDynamics, 1.0f, "Tube compressor whose ratio rises the harder you push. Thick and gentle.",
      { P ("Input", 0, 24, 6, Lin, "dB"), P ("Threshold", -30, 0, -14, Lin, "dB"), C ("Recovery", kMuRec, 2),
        P ("Output", -20, 10, 1, Lin, "dB"), P ("Warmth", 0, 100, 30, Lin, "%"), NONE } },
    { FxMultiband, "Multiband Compressor", "MULTI", CatDynamics, 1.0f, "Three bands compressed separately: tame boomy lows or harsh highs alone.",
      { P ("Low Split", 60, 800, 180, Log, "Hz"), P ("High Split", 1000, 10000, 3000, Log, "Hz"), P ("Low Thresh", -50, 0, -24, Lin, "dB"),
        P ("Mid Thresh", -50, 0, -22, Lin, "dB"), P ("High Thresh", -50, 0, -24, Lin, "dB"), P ("Ratio", 1, 10, 3, Log, ":1"),
        P ("Speed", 0, 100, 50, Lin, "%"), P ("Makeup", 0, 18, 3, Lin, "dB") } },
    { FxLooper, "Looper", "LOOP", CatUtility, 1.0f, "Four tracks, about 9 minutes, layered undo, quantize and sync. Press Open for every setting.",
      { C ("Mode", kLoopMode, 0), P ("Level", 0, 100, 100, Lin, "%"), P ("Keep", 0, 100, 100, Lin, "%"),
        C ("Speed", kLoopSpeed, 1), C ("Direction", kLoopDir, 0), C ("Length", kLoopBars, 0),
        C ("Footswitch", kPedalUD, 0), C ("Start", kRecStart, 0) } },
    { FxFreqShift, "Frequency Shifter", "F-SHIFT", CatMod, 1.0f, "Shifts every frequency by the same Hz: metallic, detuned, spiralling with feedback.",
      { P ("Shift", -1000, 1000, 40, Lin, "Hz"), P ("Fine", -10, 10, 0, Lin, "Hz"), P ("Feedback", 0, 90, 0, Lin, "%"),
        P ("FB Delay", 1, 300, 20, Log, "ms"), P ("Stereo", 0, 100, 0, Lin, "%"), P ("Tone", 1000, 20000, 20000, Log, "Hz>") } },
    { FxWavefolder, "Wavefolder", "FOLD", CatDrive, 1.0f, "Synth-style folding distortion: glassy, hollow and wild, 4x oversampled.",
      { P ("Fold", 0, 100, 40, Lin, "%"), P ("Bias", -100, 100, 0, Lin, "%"), P ("Shape", 0, 100, 50, Lin, "%"),
        P ("Tone", 500, 20000, 8000, Log, "Hz"), P ("Output", -24, 12, -13, Lin, "dB"), NONE } },
    { FxUnison, "Hyper Unison", "UNISON", CatPitch, 0.6f, "Up to seven detuned copies spread wide: one guitar becomes a section.",
      { P ("Voices", 2, 7, 5, Int, ""), P ("Detune", 1, 60, 18, Lin, "ct"), P ("Spread", 0, 100, 100, Lin, "%"),
        P ("Octave Up", 0, 100, 0, Lin, "%"), P ("Sub", 0, 100, 0, Lin, "%"), P ("Tone", 1000, 20000, 12000, Log, "Hz") } },
    { FxBells, "Glass Bells", "BELLS", CatCreative, 0.4f, "Your pick attack strikes a set of tuned bells, glass or gamelan bars.",
      { C ("Key", kKeys, 9), C ("Octave", kStrOct, 1), C ("Material", kBellMat, 0),
        P ("Decay", 0.2f, 8, 2.5f, Log, "s"), P ("Brightness", 0, 100, 60, Lin, "%"), P ("Spread", 0, 100, 70, Lin, "%") } },
    { FxVinyl, "Vinyl", "VINYL", CatCreative, 1.0f, "Crackle, dust pops, warped-record wow, rumble and a worn groove.",
      { P ("Crackle", 0, 100, 30, Lin, "%"), P ("Warp", 0, 100, 25, Lin, "%"), P ("Age", 0, 100, 40, Lin, "%"),
        P ("Rumble", 0, 100, 15, Lin, "%"), P ("Wear", 0, 100, 20, Lin, "%"), C ("Speed", kRpm, 0) } },
    { FxUnderwater, "Underwater", "SUBMERGE", CatCreative, 1.0f, "Sinks your sound beneath the surface: muffled, swaying, with bubbles.",
      { P ("Depth", 0, 100, 60, Lin, "%"), P ("Current", 0, 100, 40, Lin, "%"), P ("Bubbles", 0, 100, 30, Lin, "%"),
        P ("Resonance", 0, 100, 40, Lin, "%"), NONE, NONE } },
    { FxExciter, "Exciter", "EXCITE", CatUtility, 1.0f, "Adds new harmonics above Freq for air and presence, plus a low-end enhancer.",
      { P ("Freq", 1000, 10000, 3500, Log, "Hz"), P ("Drive", 0, 100, 50, Lin, "%"), P ("Even / Odd", 0, 100, 50, Lin, "%"),
        P ("Amount", 0, 100, 35, Lin, "%"), P ("Low Freq", 40, 200, 80, Log, "Hz"), P ("Low Amount", 0, 100, 0, Lin, "%") } },
    { FxDoubler, "Doubler", "DOUBLE", CatMod, 0.5f, "Sounds like you recorded the part two or four times and panned the takes.",
      { C ("Takes", kDblVoices, 0), P ("Delay", 5, 60, 22, Log, "ms"), P ("Detune", 0, 30, 8, Lin, "ct"),
        P ("Humanize", 0, 100, 40, Lin, "%"), P ("Width", 0, 100, 100, Lin, "%"), P ("Tone", 1000, 20000, 10000, Log, "Hz") } },
    { FxAcoustic, "Acoustic Simulator", "ACOUSTIC", CatFilter, 1.0f, "Makes an electric guitar sound closer to an acoustic. Best with a clean neck pickup.",
      { C ("Body", kBodies, 0), P ("Body Amount", 0, 100, 60, Lin, "%"), P ("Sparkle", 0, 100, 50, Lin, "%"),
        P ("Scoop", 0, 100, 50, Lin, "%"), P ("Attack", 0, 100, 30, Lin, "%"), P ("Output", -12, 12, 0, Lin, "dB") } },
    { FxPrism, "Prism Shifter", "PRISM", CatPitch, 1.0f, "Polyphonic pitch shifting; Magic feeds it back into itself for cascading tones (Rainbow Machine-inspired).",
      { P ("Pitch", -12, 12, 12, Lin, "st"), C ("Mode", kPrismMode, 1), C ("Second Voice", kPrismSec, 0), P ("Primary", 0, 100, 70, Lin, "%"),
        P ("Secondary", 0, 100, 50, Lin, "%"), P ("Magic", 0, 120, 25, Lin, "%"), P ("Tracking", 0, 100, 50, Lin, "%"), P ("Tone", 500, 20000, 9000, Log, "Hz") } },
    { FxDream, "Dream Loop", "DREAM", CatTime, 0.5f, "Reverb/delay/slip channel plus an always-listening micro-looper and a lo-fi clock (MOOD MKII-inspired).",
      { C ("Wet", kDreamWet, 0), P ("Time", 0, 100, 50, Lin, "%"), P ("Modify", 0, 100, 40, Lin, "%"), C ("Loop", kDreamLoop, 2),
        P ("Length", 0.25f, 8, 2, Log, "s"), P ("Loop Modify", 0, 100, 64, Lin, "%"), P ("Clock", 0, 100, 100, Lin, "%"), C ("Capture", kCapture, 0) } },
    { FxMicroverse, "Microverse", "MICRO", CatCreative, 0.5f, "Ten tempo-locked granular, glitch and multi-delay algorithms, four variations each (Microcosm-inspired).",
      { C ("Algorithm", kMicroAlgo, 0), C ("Variation", kVariation, 0), C ("Time", kMicroTime, 3), P ("Activity", 0, 100, 50, Lin, "%"),
        P ("Shape", 0, 100, 40, Lin, "%"), P ("Repeats", 0, 95, 35, Lin, "%"), P ("Filter", -100, 100, 0, Lin, "%"), P ("Space", 0, 100, 30, Lin, "%") } },

    { FxHeavy, "Heavy Distortion", "HEAVY", CatDrive, 1.0f, "Three cascaded gain stages, 8x oversampled: six high-gain modes, sweepable mids, Tight and a built-in noise gate.",
      { P ("Gain", 0, 100, 60, Lin, "%"), P ("Bass", -12, 12, 0, Lin, "dB"), P ("Mid", -12, 12, 0, Lin, "dB"),
        P ("Mid Freq", 200, 3000, 700, Log, "Hz"), P ("Treble", -12, 12, 0, Lin, "dB"), P ("Tight", 0, 100, 50, Lin, "%"),
        C ("Mode", kHeavyModes, 2), P ("Gate", 0, 100, 35, Lin, "%") } },
    { FxBoost, "Boost / Drive", "BOOST", CatDrive, 1.0f, "Ten modes from clean, mid, treble and fat boosts to warm, mid, crunch, hot, stacked and bass-friendly drives.",
      { P ("Drive", 0, 100, 40, Lin, "%"), P ("Bass", -12, 12, 0, Lin, "dB"), P ("Mid", -12, 12, 0, Lin, "dB"),
        P ("Treble", -12, 12, 0, Lin, "dB"), P ("Level", -24, 6, 0, Lin, "dB"), P ("Blend", 0, 100, 0, Lin, "%"),
        C ("Mode", kBoostModes, 5), P ("Tight", 0, 100, 50, Lin, "%") } },
    { FxBassPre, "Bass Preamp", "BASS PRE", CatDrive, 1.0f, "Bass drive and DI: the lows below Low Keep stay clean, Blend mixes in grit above them, then a 4-band bass EQ and a bass cab.",
      { P ("Drive", 0, 100, 35, Lin, "%"), P ("Blend", 0, 100, 60, Lin, "%"), P ("Bass", -15, 15, 0, Lin, "dB"),
        P ("Low Mid", -15, 15, 0, Lin, "dB"), P ("High Mid", -15, 15, 0, Lin, "dB"), P ("Treble", -15, 15, 0, Lin, "dB"),
        P ("Low Keep", 30, 500, 150, Log, "Hz"), C ("Cab", kBassCabs, 1) } },
    { FxToneMatch, "Tone Match", "MATCH", CatFilter, 1.0f, "Makes your sound match a song or recording: load a reference, play for a few seconds, and a 30-band EQ does the rest.",
      { P ("Amount", 0, 100, 100, Lin, "%"), P ("Smooth", 0, 100, 40, Lin, "%"), P ("Low", 20, 500, 60, Log, "Hz"),
        P ("High", 2000, 20000, 12000, Log, "Hz"), P ("Max", 3, 24, 12, Lin, "dB"), P ("Output", -12, 12, 0, Lin, "dB") } },
    { FxMicRoom, "Mic & Room", "MIC", CatDrive, 1.0f, "Virtual microphones on the cabinet: move them on the speaker, blend two, add a room mic. Put it after a cab.",
      { C ("Mic", kMics, 0), P ("Position", 0, 100, 25, Lin, "%"), P ("Distance", 1, 30, 3, Log, "cm"), C ("Mic 2", kMics2, 0),
        P ("Position 2", 0, 100, 60, Lin, "%"), P ("Blend", 0, 100, 50, Lin, "%"), P ("Room", 0, 100, 0, Lin, "%"), P ("Size", 0, 100, 40, Lin, "%") } },
    { FxHarmony, "Smart Harmony", "HARMONY", CatPitch, 1.0f, "One or two harmonies that stay in key: set the key and scale, pick the intervals, and every note gets the right one.",
      { C ("Key", kKeys, 4), C ("Scale", kScaleNames, 0), C ("Voice 1", kHarmVoices, 7), C ("Voice 2", kHarmVoices, 0),
        P ("Voice 1 Level", 0, 100, 70, Lin, "%"), P ("Voice 2 Level", 0, 100, 60, Lin, "%"), P ("Dry", 0, 100, 100, Lin, "%"), P ("Humanize", 0, 100, 30, Lin, "%") } },
    { FxCapo, "Capo / Whammy", "CAPO", CatPitch, 1.0f, "Shifts everything you play, chords too: a virtual capo or down-tuning, a whammy pedal (map Pedal to an expression pedal), or a harmony.",
      { P ("Shift", -24, 24, -1, Int, "st"), P ("Fine", -50, 50, 0, Lin, "ct"), C ("Mode", kCapoModes, 0), P ("Pedal", 0, 100, 0, Lin, "%"),
        P ("Dry", 0, 100, 50, Lin, "%"), P ("Tracking", 0, 100, 50, Lin, "%"), P ("Tone", 500, 20000, 20000, Log, "Hz") } },
    { FxIrReverb, "IR Reverb", "IR VERB", CatTime, 0.3f, "Real spaces from impulse responses (.wav) up to 20 seconds long: halls, chambers, caves, plates.",
      { P ("Decay", 10, 100, 100, Lin, "%"), P ("Predelay", 0, 200, 0, Sq, "ms"), P ("Low Cut", 20, 600, 60, Log, "Hz<"),
        P ("High Cut", 1000, 20000, 20000, Log, "Hz>"), P ("Width", 0, 150, 100, Lin, "%"), P ("Output", -24, 24, 0, Lin, "dB") } },
};

const EffectInfo& getInfo (int type)
{
    if (type < 0 || type >= NumEffectTypes) type = 0;
    return kInfos[type];
}

const char* categoryName (Category c)
{
    static const char* names[] = { "", "Dynamics", "Drive & Amp", "Filter & EQ", "Modulation", "Pitch", "Time & Space", "Creative & Lo-Fi", "Utility" };
    return names[c < NumCategories ? c : 0];
}

uint32_t categoryColour (Category c)
{
    static const uint32_t cols[] = { 0x5a6070, 0x4fc3f7, 0xff7043, 0xffca28, 0xab47bc, 0x66bb6a, 0x26c6da, 0xec407a, 0x90a4ae };
    return cols[c < NumCategories ? c : 0];
}

float paramToReal (const ParamInfo& p, float n)
{
    n = clampf (n, 0.0f, 1.0f);
    switch (p.curve)
    {
        case Curve::Lin:    return p.min + (p.max - p.min) * n;
        case Curve::Log:    return p.min * std::pow (p.max / p.min, n);
        case Curve::Sq:     return p.min + (p.max - p.min) * n * n;
        case Curve::Int:
        case Curve::Choice: return std::round (p.min + (p.max - p.min) * n);
    }
    return p.min;
}

float paramToNorm (const ParamInfo& p, float r)
{
    if (p.max == p.min) return 0.0f;
    r = clampf (r, std::min (p.min, p.max), std::max (p.min, p.max));
    switch (p.curve)
    {
        case Curve::Lin:
        case Curve::Int:
        case Curve::Choice: return (r - p.min) / (p.max - p.min);
        case Curve::Log:    return std::log (r / p.min) / std::log (p.max / p.min);
        case Curve::Sq:     return std::sqrt ((r - p.min) / (p.max - p.min));
    }
    return 0.0f;
}

static std::string lowerTrim (const std::string& t)
{
    std::string s;
    for (char c : t) if (! std::isspace ((unsigned char) c)) s += (char) std::tolower ((unsigned char) c);
    return s;
}

bool parseParam (const ParamInfo& p, const std::string& text, float& real)
{
    const std::string s = lowerTrim (text);
    if (s.empty() || p.name == nullptr) return false;
    if (p.curve == Curve::Choice)
    {
        // exact name, then a name that starts with what was typed, then the position in the list (1 = first)
        for (int pass = 0; pass < 2; ++pass)
            for (int i = 0; i < p.numChoices; ++i)
            {
                const std::string c = lowerTrim (p.choices[i]);
                if (pass == 0 ? c == s : c.rfind (s, 0) == 0) { real = (float) i; return true; }
            }
        char* end = nullptr;
        const long n = std::strtol (s.c_str(), &end, 10);
        if (end != s.c_str() && *end == 0 && n >= 1 && n <= p.numChoices) { real = float (n - 1); return true; }
        return false;
    }
    const std::string u = p.unit ? p.unit : "";
    if ((u == "Hz<" || u == "Hz>") && s == "off") { real = u == "Hz<" ? p.min : p.max; return true; }
    char* end = nullptr;
    double v = std::strtod (s.c_str(), &end);
    if (end == s.c_str() || ! std::isfinite (v)) return false;
    const std::string suf (end);
    const bool isMs = u == "ms", isS = u == "s", isHz = u.rfind ("Hz", 0) == 0;
    if (suf.empty() || suf == "%" || suf == "db" || suf == "st" || suf == "ct" || suf == "x" || suf == "bit" || suf == lowerTrim (u)) {}
    else if (isMs && (suf == "s" || suf == "sec")) v *= 1000.0;
    else if (isS && suf == "ms") v /= 1000.0;
    else if (isHz && (suf == "k" || suf == "khz")) v *= 1000.0;
    else if (isHz && suf == "hz") {}
    else return false;
    real = clampf ((float) v, std::min (p.min, p.max), std::max (p.min, p.max));
    if (p.curve == Curve::Int) real = std::round (real);
    return true;
}

std::string formatParam (const ParamInfo& p, float v)
{
    char b[64];
    const std::string u = p.unit ? p.unit : "";
    if (p.curve == Curve::Choice)
    {
        const int i = (int) clampf (v, 0.0f, float (p.numChoices - 1));
        return p.choices ? p.choices[i] : std::to_string (i);
    }
    if (u == "Hz" || u == "Hz<" || u == "Hz>")
    {
        if (u == "Hz<" && v <= p.min * 1.02f) return "Off";
        if (u == "Hz>" && v >= p.max * 0.98f) return "Off";
        if (v >= 1000.0f) std::snprintf (b, sizeof (b), "%.2f kHz", v / 1000.0f);
        else if (v >= 100.0f) std::snprintf (b, sizeof (b), "%.0f Hz", v);
        else if (v >= 10.0f) std::snprintf (b, sizeof (b), "%.1f Hz", v);
        else std::snprintf (b, sizeof (b), "%.2f Hz", v);
        return b;
    }
    if (u == "ms")
    {
        if (v >= 1000.0f) std::snprintf (b, sizeof (b), "%.2f s", v / 1000.0f);
        else if (v >= 100.0f) std::snprintf (b, sizeof (b), "%.0f ms", v);
        else if (v >= 10.0f) std::snprintf (b, sizeof (b), "%.1f ms", v);
        else std::snprintf (b, sizeof (b), "%.2f ms", v);
        return b;
    }
    if (u == "pan")
    {
        if (std::fabs (v) < 1.0f) return "C";
        std::snprintf (b, sizeof (b), "%s%.0f", v < 0 ? "L" : "R", std::fabs (v));
        return b;
    }
    if (u == "vowel")
    {
        static const char* vw[] = { "A", "E", "I", "O", "U" };
        const int i = (int) std::floor (clampf (v, 0, 3.999f));
        const float f = v - float (i);
        if (f < 0.12f) return vw[i];
        if (f > 0.88f) return vw[std::min (i + 1, 4)];
        std::snprintf (b, sizeof (b), "%s>%s", vw[i], vw[i + 1]);
        return b;
    }
    if (p.curve == Curve::Int) { std::snprintf (b, sizeof (b), "%+d %s", (int) v, u.c_str()); if (u.empty()) std::snprintf (b, sizeof (b), "%d", (int) v); return b; }
    if (u == "%")   { std::snprintf (b, sizeof (b), "%.0f%%", v); return b; }
    if (u == "dB")  { std::snprintf (b, sizeof (b), "%+.1f dB", v); return b; }
    if (u == "s")   { std::snprintf (b, sizeof (b), "%.2f s", v); return b; }
    if (u == ":1")  { std::snprintf (b, sizeof (b), "%.1f:1", v); return b; }
    if (u == "st")  { std::snprintf (b, sizeof (b), "%+.1f st", v); return b; }
    if (u == "Q")   { std::snprintf (b, sizeof (b), "Q %.2f", v); return b; }
    if (u == "ct")  { std::snprintf (b, sizeof (b), "%+.0f ct", v); return b; }
    if (u.empty())  { std::snprintf (b, sizeof (b), "%.1f", v); return b; }
    std::snprintf (b, sizeof (b), "%.2f %s", v, u.c_str());
    return b;
}
} // namespace oc
