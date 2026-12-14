// Tone Match (v2.10): measures the average spectrum of a reference (a song, a recording, or your own sound with
// another preset) and of your own sound, and runs a 30-band third-octave EQ that turns one into the other.
// The spectrum analyser here is shared by the effect (learning from the live input) and the processor (files).
#pragma once
#include <cmath>
#include <vector>
#include <algorithm>

namespace oc::match
{
constexpr int kBands = 30;                       // third-octave centres 25 Hz .. 20 kHz
inline float bandHz (int b) { return 1000.0f * std::pow (2.0f, float (b - 16) / 3.0f); }

// The slot's settings (Engine ext), offset so they never overlap the Looper's
enum Ext { ExtBase = 64, ExtRef = 0, ExtMine = kBands, ExtHasRef = 2 * kBands, ExtHasMine, kNumExt };
// Commands from the UI
enum Cmd { CmdLearnMine = 1, CmdLearnRef, CmdFinish, CmdCancel };
// Read-outs (Engine statusX)
enum Status { StLearning = 0 /* 0 idle, 1 mine, 2 reference */, StSeconds, StSerial, StTarget, StInput, StActive,
              StLearned = 8, StCorr = StLearned + kBands, StLive = StCorr + kBands, kNumStatus = StLive + kBands };
constexpr float kLearnSeconds = 12.0f;           // of playing (quiet parts are skipped)
constexpr float kNoBand = -200.0f;               // a band above Nyquist: not measured

// Average power spectrum in third-octave bands, frames of ~85 ms with 50 % overlap, quiet frames skipped.
class Analyzer
{
public:
    float gateDb = -60.0f;                       // frames quieter than this (RMS, dBFS) are skipped

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        n = 1; while (n < sampleRate * 0.085) n <<= 1;   // 4096 at 44.1 / 48 kHz
        hop = n / 2;
        win.resize ((size_t) n); buf.assign ((size_t) n, 0.0f); re.resize ((size_t) n); im.resize ((size_t) n);
        for (int i = 0; i < n; ++i) win[(size_t) i] = 0.5f - 0.5f * std::cos (6.28318530718f * float (i) / float (n));
        float wsq = 0; for (float w : win) wsq += w * w;
        winNorm = 1.0f / wsq;
        cosT.resize ((size_t) n / 2); sinT.resize ((size_t) n / 2);
        for (int i = 0; i < n / 2; ++i) { cosT[(size_t) i] = (float) std::cos (6.283185307179586 * i / n); sinT[(size_t) i] = (float) -std::sin (6.283185307179586 * i / n); }
        for (int b = 0; b <= kBands; ++b)
        {
            const float edge = 1000.0f * std::pow (2.0f, (float (b) - 16.5f) / 3.0f);
            edges[b] = std::max (1, (int) std::lround (edge * float (n) / float (sr)));
        }
        reset();
    }
    void reset() { fill = 0; nFrames = 0; std::fill (sum, sum + kBands, 0.0); std::fill (last, last + kBands, kNoBand); }

    // mono samples in; returns how many frames were counted in this call
    int push (const float* x, int count)
    {
        int counted = 0;
        for (int i = 0; i < count; ++i)
        {
            buf[(size_t) fill++] = x[i];
            if (fill == n) { counted += frame() ? 1 : 0; std::copy (buf.begin() + hop, buf.end(), buf.begin()); fill = n - hop; }
        }
        return counted;
    }
    int frames() const { return nFrames; }
    float secondsCounted() const { return float (nFrames) * float (hop) / float (sr); }
    // the average spectrum in dB per band (kNoBand above Nyquist); false until a frame was counted
    bool curve (float* outDb) const
    {
        if (nFrames == 0) return false;
        for (int b = 0; b < kBands; ++b) outDb[b] = valid (b) ? 10.0f * std::log10 (float (sum[b] / nFrames) + 1.0e-20f) : kNoBand;
        return true;
    }
    // the most recent frame (loud or quiet), for a live display
    const float* lastFrame() const { return last; }
    bool valid (int b) const { return edges[b] < n / 2 && bandHz (b) < float (sr) * 0.45f; }

private:
    bool frame()
    {
        double e = 0;
        for (int i = 0; i < n; ++i) { re[(size_t) i] = buf[(size_t) i] * win[(size_t) i]; im[(size_t) i] = 0.0f; e += double (buf[(size_t) i]) * buf[(size_t) i]; }
        const float rmsDb = 10.0f * std::log10 (float (e / n) + 1.0e-20f);
        fft();
        const bool loud = rmsDb > gateDb;
        for (int b = 0; b < kBands; ++b)
        {
            if (! valid (b)) { last[b] = kNoBand; continue; }
            double p = 0; int cnt = 0;
            const int k0 = edges[b], k1 = std::max (edges[b] + 1, edges[b + 1]);
            for (int k = k0; k < k1 && k < n / 2; ++k) { p += double (re[(size_t) k]) * re[(size_t) k] + double (im[(size_t) k]) * im[(size_t) k]; ++cnt; }
            // power density per bin, so narrow low bands and wide high bands compare like a pink-noise analyser
            p = p * winNorm * 2.0 / std::max (1, cnt) * (k1 - k0);
            last[b] = 10.0f * std::log10 (float (p) + 1.0e-20f);
            if (loud) sum[b] += p;
        }
        if (loud) ++nFrames;
        return loud;
    }
    void fft()
    {
        for (int i = 1, j = 0; i < n; ++i)
        {
            int bit = n >> 1;
            for (; j & bit; bit >>= 1) j ^= bit;
            j ^= bit;
            if (i < j) { std::swap (re[(size_t) i], re[(size_t) j]); std::swap (im[(size_t) i], im[(size_t) j]); }
        }
        for (int len = 2; len <= n; len <<= 1)
        {
            const int half = len / 2, step = n / len;
            for (int i = 0; i < n; i += len)
                for (int k = 0; k < half; ++k)
                {
                    const float wr = cosT[(size_t) (k * step)], wi = sinT[(size_t) (k * step)];
                    float& ar = re[(size_t) (i + k)]; float& ai = im[(size_t) (i + k)];
                    float& br = re[(size_t) (i + k + half)]; float& bi = im[(size_t) (i + k + half)];
                    const float tr = br * wr - bi * wi, ti = br * wi + bi * wr;
                    br = ar - tr; bi = ai - ti; ar += tr; ai += ti;
                }
        }
    }
    double sr = 48000.0;
    int n = 4096, hop = 2048, fill = 0, nFrames = 0;
    std::vector<float> win, buf, re, im, cosT, sinT;
    float winNorm = 1.0f;
    int edges[kBands + 1] = {};
    double sum[kBands] = {};
    float last[kBands] = {};
};

// The EQ curve (dB per band) that turns `mine` into `ref`: compared only between lowHz and highHz, with the overall
// level difference taken out (Output sets the level), smoothed across neighbouring bands, limited to +-maxDb and scaled.
inline void correction (const float* ref, const float* mine, float lowHz, float highHz, float smooth, float maxDb,
                        float amount, double sr, float* out)
{
    float d[kBands]; bool use[kBands];
    double mean = 0; int cnt = 0;
    for (int b = 0; b < kBands; ++b)
    {
        const float f = bandHz (b);
        use[b] = ref[b] > kNoBand + 1 && mine[b] > kNoBand + 1 && f >= lowHz * 0.9f && f <= highHz * 1.1f && f < float (sr) * 0.45f;
        d[b] = use[b] ? ref[b] - mine[b] : 0.0f;
        if (use[b]) { mean += d[b]; ++cnt; }
    }
    if (cnt == 0) { std::fill (out, out + kBands, 0.0f); return; }
    mean /= cnt;
    for (int b = 0; b < kBands; ++b) d[b] = use[b] ? d[b] - float (mean) : 0.0f;
    const float sigma = smooth * 1.5f;           // bands (third octaves): 0 = none, 1 = about an octave wide
    for (int b = 0; b < kBands; ++b)
    {
        float v = d[b];
        if (sigma > 0.05f && use[b])
        {
            double s = 0, w = 0;
            for (int k = 0; k < kBands; ++k)
                if (use[k]) { const double g = std::exp (-0.5 * (k - b) * (k - b) / (sigma * sigma)); s += g * d[k]; w += g; }
            v = float (s / w);
        }
        out[b] = use[b] ? std::clamp (v, -maxDb, maxDb) * amount : 0.0f;
    }
}
} // namespace oc::match
