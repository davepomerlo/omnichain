// Practice tools (v2.10): a drum machine that plays on OmniChain's beat clock, and a backing-track player that slows a
// song down or changes its key (WSOLA time-stretch) and repeats a section (A-B loop). Mixed into the app's output
// like the metronome: you hear them, the recorder doesn't.
#pragma once
#include <vector>
#include <cstdint>

namespace oc::practice
{
constexpr int kNumStyles = 8;   // Rock, Pop 16ths, Funk, Shuffle, Metal, Half-time, Disco, Reggae

// A time signature split into the groups a drummer feels: one group per quarter note in x/4 (and x/2), groups of three
// or two eighth notes in x/8 (6/8 = 3+3, 7/8 = 2+2+3, 5/8 = 3+2). Positions are in quarter notes like the beat clock.
struct Meter
{
    static constexpr int kMaxGroups = 32;
    int num = 4, den = 4, groups = 4;
    double barQ = 4.0;                      // bar length in quarter notes
    double start[kMaxGroups] {}, len[kMaxGroups] {};
    bool triple[kMaxGroups] {};             // three eighth notes (a dotted quarter)
    static Meter make (int numerator, int denominator);
    int groupAt (double inBar) const;       // the group a position in the bar (quarter notes) falls in
};

class Drums
{
public:
    void prepare (double sampleRate);
    void reset();
    // adds the drums to L / R. beatPos = the beat clock at the block's first sample (quarter notes), bpm,
    // the time signature (numerator / denominator)
    void process (float* L, float* R, int n, double beatPos, double bpm, int num, int den, int style, float volume, bool fills);
    int hits = 0;                                   // for tests: how many hits started
    int hitsOf[9] {};                               // for tests: hits per drum (kick, snare, hat, open hat, crash, 3 toms, unused)
    enum Kind { Kick, Snare, Hat, OpenHat, Crash, TomHi, TomMid, TomFloor };
private:
    struct Svf
    {
        float a1 = 0, a2 = 0, a3 = 0, k = 1, ic1 = 0, ic2 = 0, lp = 0, bp = 0, hp = 0;
        void set (double hz, double q, double sr);
        void tick (float x);
    };
    struct Voice
    {
        int kind = -1; float t = 0, vel = 0, ph = 0, ph2 = 0, tune = 1; uint32_t rng = 1;
        float sq[6] {};
        Svf f1, f2, f3;
    };
    void trigger (int kind, float vel);
    float render (Voice& v, float& pan);
    void room (float& l, float& r);
    double sr = 48000.0;
    Voice voices[16];
    int64_t lastKey = INT64_MIN;
    uint32_t seed = 12345;
    Meter meter = Meter::make (4, 4);
    // a small stereo room (4-line feedback delay network) so the kit sounds like it's in a space
    std::vector<float> rbuf[4];
    int rlen[4] {}, rpos = 0;
    float rlp[4] {}, rhpState = 0, rhpA = 0, rdampA = 0;
};

// Plays a buffer at a speed (0.5 .. 1.5) and a pitch shift (semitones) independently, with an optional A-B loop.
class Stretcher
{
public:
    void prepare (double sampleRate);
    void reset (double position = 0.0);
    // src: the track (1 or 2 channels, `len` frames). Adds `gain` * the track to L / R; returns false at the end (no loop)
    bool process (const float* const* src, int channels, int len, float* L, float* R, int n,
                  double speed, double semitones, float gain, bool loop, double loopA, double loopB);
    double position() const { return pos; }
    void seek (double p) { pos = p; jumped = true; }
private:
    struct Grain { double start = 0; int age = 0; bool on = false; };
    double read (const float* s, int len, double i) const;
    double pos = 0;                                 // where in the track the next grain starts (frames)
    double sr = 48000.0;
    int win = 2880, hop = 1440, search = 576, outCount = 0;
    Grain g[2];
    int next = 0;
    bool jumped = true;
    std::vector<float> wtab;
};
} // namespace oc::practice
