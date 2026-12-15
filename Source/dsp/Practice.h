// Practice tools (v2.10): a drum machine that plays on OmniChain's beat clock, and a backing-track player that slows a
// song down or changes its key (WSOLA time-stretch) and repeats a section (A-B loop). Mixed into the app's output
// like the metronome: you hear them, the recorder doesn't.
#pragma once
#include <vector>
#include <cstdint>

namespace oc::practice
{
constexpr int kNumStyles = 8;   // Rock, Pop 16ths, Funk, Shuffle, Metal, Half-time, Disco, Reggae

class Drums
{
public:
    void prepare (double sampleRate);
    void reset();
    // adds the drums to L / R. beatPos = the beat clock at the block's first sample (beats), bpm, beats per bar.
    void process (float* L, float* R, int n, double beatPos, double bpm, double beatsPerBar, int style, float volume, bool fills);
    int hits = 0;                                   // for tests: how many hits started
private:
    struct Voice { int kind = -1; float t = 0, vel = 0, ph = 0; float lp = 0, hp = 0, bp1 = 0, bp2 = 0; uint32_t rng = 1; };
    void trigger (int kind, float vel);
    float render (Voice& v, float& pan);
    double sr = 48000.0;
    Voice voices[12];
    int64_t lastStep = INT64_MIN;
    uint32_t seed = 12345;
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
