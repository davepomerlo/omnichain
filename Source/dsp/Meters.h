// Pro metering (v2.10): loudness (EBU R128 / ITU-R BS.1770-4: momentary, short-term, integrated, true peak) and the
// spectrum analyser's maths. The audio thread feeds Loudness and a Scope ring; the meter view reads them.
#pragma once
#include <atomic>
#include <vector>
#include <cstdint>

namespace oc::meter
{
// K-weighted loudness of a stereo signal, with BS.1770 gating for the integrated value
class Loudness
{
public:
    void prepare (double sampleRate);
    void reset();                                       // starts a new integrated measurement (audio thread)
    void process (const float* L, const float* R, int n);
    // LUFS (-INFINITY .. ) and dBTP; -100 when there's nothing yet
    float momentary() const { return mom; }
    float shortTerm() const { return st; }
    float integrated() const { return integ; }
    float truePeakDb() const { return tpMaxDb; }
    float maxMomentary() const { return momMax; }
private:
    struct Bq { double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1[2] = {}, z2[2] = {}; double tick (double x, int c); };
    float overs (float x, int c);
    Bq shelf, hp;
    double sr = 48000.0, acc = 0.0;
    int blockLen = 4800, blockFill = 0;
    double sub[30] = {};                                // energy of the last 30 100 ms blocks
    int subW = 0, subCount = 0;
    static constexpr int kBins = 800;                   // -70 .. +10 LUFS in 0.1 LU steps
    double binE[kBins] = {}; uint32_t binN[kBins] = {};
    float mom = -100.0f, st = -100.0f, integ = -100.0f, tpMaxDb = -100.0f, momMax = -100.0f;
    float hist[2][12] = {};                             // true peak: 4x oversampling (48-tap windowed sinc)
    int histW = 0;
    std::vector<float> taps;
    bool oversample = true;
};

// The newest audio for the analyser: written by the audio thread, read (a little torn at worst) by the UI
class Scope
{
public:
    static constexpr int kSize = 16384;
    void push (const float* L, const float* R, int n);
    void copyLatest (float* dest, int n) const;         // n <= kSize
private:
    std::vector<float> ring = std::vector<float> ((size_t) kSize, 0.0f);
    std::atomic<int> w { 0 };
};

// Hann-windowed FFT of x (n = power of two) -> dB level at `points` log-spaced frequencies from lo to hi (Hz)
void spectrum (const float* x, int n, double sampleRate, float lo, float hi, float* outDb, int points);
} // namespace oc::meter
