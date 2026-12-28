// IR Reverb (v2.11): convolution with long impulse responses (halls, chambers, caves; up to 20 s), still zero latency.
// Kept apart from the Cab IR Loader on purpose: cabinets keep their own convolver, limits and level.
//
//   taps 0..127        run directly
//   taps 128..8191     128-sample partitions, as in the Cab IR Loader
//   taps 8192..        4096-sample partitions. A block's result is needed one whole block (4096 samples) after its
//                      input is complete, so the work is spread evenly over that time instead of landing in one buffer.
//
// Decay shortens the reverb without touching the IR: h(m) becomes h(m) * e^(-a m). As e^(-a m) = e^(-a n) * e^(a (n - m)),
// that equals growing the input inside each block, shrinking the output the same way and scaling each partition once.
#include "Effects.h"
#include "Convolver.h"

namespace oc
{
namespace
{
constexpr int kSmall = 128, kBig = 4096, kTicks = kBig / kSmall;

// One size of partitions: a stretch of the IR, the spectra of the last inputs, and the running sum.
struct Partitions
{
    int B = 0, K = 0, P = 0, first = 0, fdl = 0;      // first = the tap this stretch starts at
    Fft fft;
    std::vector<float> H[4], X[4], acc[4], re, im;    // left re, left im, right re, right im

    void setup (int block, int firstTap, int lastTap, const float* hL, const float* hR)
    {
        B = block; K = B + 1; first = firstTap;
        P = std::max (0, (lastTap - firstTap + B - 1) / B);
        fft.init (2 * B);
        for (auto& v : H) v.assign ((size_t) P * (size_t) K, 0.0f);
        for (auto& v : X) v.assign ((size_t) P * (size_t) K, 0.0f);
        for (auto& v : acc) v.assign ((size_t) K, 0.0f);
        re.assign ((size_t) (2 * B), 0.0f); im.assign ((size_t) (2 * B), 0.0f);
        for (int p = 0; p < P; ++p)
        {
            for (int i = 0; i < 2 * B; ++i)
            {
                const int tap = firstTap + p * B + i;
                const bool ok = i < B && tap < lastTap;
                re[(size_t) i] = ok ? hL[tap] : 0.0f; im[(size_t) i] = ok ? hR[tap] : 0.0f;
            }
            transform (H, p);
        }
        fdl = 0;
    }
    void reset() { for (auto& v : X) std::fill (v.begin(), v.end(), 0.0f); fdl = 0; }

    // partitions that are still audible with this much extra damping
    int active (float a) const { return a <= 0.0f ? P : std::min (P, (int) std::max (0.0f, (16.0f / a - float (first)) / float (B)) + 1); }

    // x: the last 2 * B inputs, oldest first
    void push (const float* xl, const float* xr, float a)
    {
        if (P == 0) return;
        fdl = fdl + 1 == P ? 0 : fdl + 1;
        const float step = std::exp (a); float g = std::exp (-a * float (B));
        for (int i = 0; i < 2 * B; ++i) { re[(size_t) i] = xl[i] * g; im[(size_t) i] = xr[i] * g; g *= step; }
        transform (X, fdl);
        for (auto& v : acc) std::fill (v.begin(), v.end(), 0.0f);
    }
    void multiply (int from, int to, float a)
    {
        for (int p = from; p < to; ++p)
        {
            int xi = fdl - p; if (xi < 0) xi += P;
            const float g = std::exp (-a * float (first + p * B));
            for (int c = 0; c < 4; c += 2)
            {
                const float* xr = &X[c][(size_t) xi * (size_t) K]; const float* xim = &X[c + 1][(size_t) xi * (size_t) K];
                const float* hr = &H[c][(size_t) p * (size_t) K];  const float* him = &H[c + 1][(size_t) p * (size_t) K];
                float* ar = acc[c].data(); float* ai = acc[c + 1].data();
                for (int k = 0; k < K; ++k)
                {
                    ar[k] += g * (xr[k] * hr[k] - xim[k] * him[k]);
                    ai[k] += g * (xr[k] * him[k] + xim[k] * hr[k]);
                }
            }
        }
    }
    void finish (float* outL, float* outR, float a)
    {
        if (P == 0) return;
        const int N = 2 * B;
        for (int k = 0; k < K; ++k) { re[(size_t) k] = acc[0][(size_t) k] - acc[3][(size_t) k]; im[(size_t) k] = acc[1][(size_t) k] + acc[2][(size_t) k]; }
        for (int k = 1; k < B; ++k)
        {
            re[(size_t) (N - k)] = acc[0][(size_t) k] + acc[3][(size_t) k];
            im[(size_t) (N - k)] = acc[2][(size_t) k] - acc[1][(size_t) k];
        }
        fft.run (re.data(), im.data(), true);
        const float step = std::exp (-a); float g = 1.0f / float (N);
        for (int i = 0; i < B; ++i) { outL[i] = re[(size_t) (B + i)] * g; outR[i] = im[(size_t) (B + i)] * g; g *= step; }
    }

private:
    // the spectra of two real signals from one complex FFT of re = left, im = right
    void transform (std::vector<float>* dst, int slot)
    {
        fft.run (re.data(), im.data(), false);
        const int N = 2 * B; const size_t o = (size_t) slot * (size_t) K;
        for (int k = 0; k < K; ++k)
        {
            const size_t a = (size_t) k, m = (size_t) ((N - k) & (N - 1));
            dst[0][o + a] = 0.5f * (re[a] + re[m]); dst[1][o + a] = 0.5f * (im[a] - im[m]);
            dst[2][o + a] = 0.5f * (im[a] + im[m]); dst[3][o + a] = -0.5f * (re[a] - re[m]);
        }
    }
};

class LongConvolver
{
public:
    void setup (const float* hL, const float* hR, int len)
    {
        for (int c = 0; c < 2; ++c)
        {
            const float* h = c ? hR : hL;
            for (int i = 0; i < kSmall; ++i) head[c][i] = i < len ? h[i] : 0.0f;
            in[c].assign ((size_t) (2 * kBig), 0.0f); job[c].assign ((size_t) (2 * kBig), 0.0f);
            smallOut[c].assign ((size_t) kSmall, 0.0f); bigOut[c].assign ((size_t) kBig, 0.0f); bigNext[c].assign ((size_t) kBig, 0.0f);
        }
        small.setup (kSmall, kSmall, std::min (len, 2 * kBig), hL, hR);
        big.setup (kBig, 2 * kBig, len, hL, hR);
        dampHead (0.0f);
        reset();
    }
    void reset()
    {
        small.reset(); big.reset();
        for (int c = 0; c < 2; ++c)
            for (auto* v : { &in[c], &smallOut[c], &bigOut[c], &bigNext[c] }) std::fill (v->begin(), v->end(), 0.0f);
        pos = 0; bigParts = 0; bigA = 0.0f; jobLive = false;
    }

    // a: extra damping in nepers per sample (0 = the IR as recorded)
    void process (float* L, float* R, int n, float a)
    {
        if (a != headA) dampHead (a);
        float* io[2] = { L, R };
        int done = 0;
        while (done < n)
        {
            const int m = std::min (n - done, kSmall - pos % kSmall), sp = pos % kSmall;
            for (int c = 0; c < 2; ++c)
            {
                float* x = io[c] + done; float* now = in[c].data() + kBig + pos;
                std::copy (x, x + m, now);
                for (int i = 0; i < m; ++i)
                {
                    const float* newest = now + i - (kSmall - 1);
                    float y = 0.0f;
                    for (int j = 0; j < kSmall; ++j) y += damped[c][j] * newest[j];
                    x[i] = y + smallOut[c][(size_t) (sp + i)] + bigOut[c][(size_t) (pos + i)];
                }
            }
            pos += m; done += m;
            if (pos % kSmall == 0) tick (a);
        }
    }

private:
    void dampHead (float a)
    {
        headA = a;
        for (int c = 0; c < 2; ++c) for (int m = 0; m < kSmall; ++m) damped[c][kSmall - 1 - m] = head[c][m] * std::exp (-a * float (m));
    }
    // every 128 samples: the small partitions, and one share of the big ones
    void tick (float a)
    {
        const int from = kBig + pos - 2 * kSmall;
        small.push (in[0].data() + from, in[1].data() + from, a);
        small.multiply (0, small.active (a), a);
        small.finish (smallOut[0].data(), smallOut[1].data(), a);

        const int t = pos / kSmall;                              // 1..kTicks
        if (big.P > 0 && jobLive && t < kTicks)
        {
            // tick 1: transform the input; then the partitions in equal shares; last: transform back
            if (t == 1) { bigA = a; bigParts = big.active (a); big.push (job[0].data(), job[1].data(), bigA); }
            else if (t < kTicks - 1) big.multiply (bigParts * (t - 2) / (kTicks - 3), bigParts * (t - 1) / (kTicks - 3), bigA);
            else big.finish (bigNext[0].data(), bigNext[1].data(), bigA);
        }
        if (t == kTicks)
        {
            for (int c = 0; c < 2; ++c)
            {
                if (big.P > 0) { std::swap (bigOut[c], bigNext[c]); std::copy (in[c].begin(), in[c].end(), job[c].begin()); }
                std::copy (in[c].begin() + kBig, in[c].end(), in[c].begin());
            }
            jobLive = true; pos = 0;
        }
    }

    float head[2][kSmall] = {}, damped[2][kSmall] = {}, headA = 0.0f, bigA = 0.0f;
    std::vector<float> in[2], job[2], smallOut[2], bigOut[2], bigNext[2];   // in: the previous and the current 4096 samples
    Partitions small, big;
    int pos = 0, bigParts = 0;
    bool jobLive = false;
};

// Windowed-sinc resampling: a reverb tail is all high-frequency detail, which straight lines between samples would dull.
std::vector<float> resample (const std::vector<float>& x, int inLen, double ratio)
{
    inLen = std::min (inLen, (int) x.size());
    if (std::fabs (ratio - 1.0) < 1.0e-9) return { x.begin(), x.begin() + inLen };
    const double cut = std::min (1.0, ratio) * 0.97, half = 24.0 / cut;
    constexpr int kRes = 512;                                    // kernel table steps per input sample
    std::vector<float> tab ((size_t) (half * kRes) + 2, 0.0f);
    for (size_t i = 0; i < tab.size(); ++i)
    {
        const double d = double (i) / kRes, u = d / half;
        if (u >= 1.0) continue;
        const double w = 0.42 + 0.5 * std::cos (kPi * u) + 0.08 * std::cos (2.0 * kPi * u), z = kPi * cut * d;
        tab[i] = float (cut * w * (z < 1.0e-9 ? 1.0 : std::sin (z) / z));
    }
    std::vector<float> y ((size_t) std::max (1.0, std::floor (inLen * ratio)));
    for (size_t n = 0; n < y.size(); ++n)
    {
        const double c = double (n) / ratio;
        const int a = std::max (0, (int) std::ceil (c - half)), b = std::min (inLen - 1, (int) std::floor (c + half));
        float s = 0.0f;
        for (int i = a; i <= b; ++i)
        {
            const float p = (float) (std::fabs (c - i) * kRes); const size_t k = (size_t) p;
            if (k + 1 < tab.size()) s += x[(size_t) i] * (tab[k] + (p - float (k)) * (tab[k + 1] - tab[k]));
        }
        y[n] = s;
    }
    return y;
}
} // namespace

struct IrReverbFx final : Effect
{
    LongConvolver conv; DelayLine pre[2]; Smooth preLen; Biquad lc, hc;
    bool loaded = false, snap = true; double t60 = 1.0;
    float lastLc = -1, lastHc = -1;
    IrReverbFx() { tails = true; }

    void prepare (double s, int b) override
    {
        Effect::prepare (s, b);
        loaded = false; lastLc = lastHc = -1;
        for (auto& p : pre) p.init (int (0.21 * sr));
        preLen.setTime (60.0f, sr);
        auto ir = std::dynamic_pointer_cast<const IrResource> (resource);
        if (ir == nullptr || ir->ch[0].empty()) return;
        const double srcRate = ir->sampleRate > 0 ? ir->sampleRate : sr;
        // leave out silence at the end of the file: it would only cost CPU
        float pk = 0.0f;
        for (auto& c : ir->ch) for (float x : c) pk = std::max (pk, std::fabs (x));
        int len = 0;
        for (auto& c : ir->ch) for (int i = (int) c.size(); i > len; --i) if (std::fabs (c[(size_t) i - 1]) > 1.0e-5f * pk) { len = i; break; }
        const int most = (int) (kMaxIrReverbSeconds * srcRate);
        const bool cut = len > most;
        len = std::min (len, most);
        if (len <= 0) return;
        std::vector<float> h[2] = { resample (ir->ch[0], len, sr / srcRate), {} };
        h[1] = ir->ch[1].empty() ? h[0] : resample (ir->ch[1], len, sr / srcRate);
        const int n = (int) std::min (h[0].size(), h[1].size());
        if (cut) for (int i = 0, f = int (0.5 * sr); i < std::min (f, n); ++i) for (auto& c : h) c[(size_t) (n - 1 - i)] *= float (i) / float (f);
        // same energy for every IR, so stepping through files keeps the level
        double e[2] = {};
        for (int c = 0; c < 2; ++c) for (int i = 0; i < n; ++i) e[c] += double (h[c][(size_t) i]) * h[c][(size_t) i];
        if (std::max (e[0], e[1]) <= 1.0e-12) return;
        const float g = float (0.5 / std::sqrt (std::max (e[0], e[1])));
        for (auto& c : h) for (auto& x : c) x *= g;
        // its own decay time (from -5 to -25 dB), so Decay is a share of that
        const double tot = e[0] + e[1]; double left = 0; int i5 = 0, i25 = 0;
        for (int i = n; --i >= 0;)
        {
            left += double (h[0][(size_t) i]) * h[0][(size_t) i] / (double (g) * g) + double (h[1][(size_t) i]) * h[1][(size_t) i] / (double (g) * g);
            if (i25 == 0 && left >= tot * 0.0031623) i25 = i;
            if (left >= tot * 0.31623) { i5 = i; break; }
        }
        t60 = std::max (0.05, 3.0 * double (i25 - i5) / sr);
        conv.setup (h[0].data(), h[1].data(), n);
        loaded = true;
        reset();
    }
    void reset() override
    {
        if (loaded) conv.reset();
        for (auto& p : pre) p.clear();
        lc.reset(); hc.reset(); snap = true;
    }
    void process (float* L, float* R, int n, const float* v, const Context&) override
    {
        if (! loaded) { meter = 0; return; }
        const float share = clampf (v[0] * 0.01f, 0.1f, 1.0f);
        preLen.tgt = v[1] * 0.001f * float (sr);
        if (snap) { preLen.reset (preLen.tgt); snap = false; }
        if (v[2] != lastLc) { lastLc = v[2]; lc.set (Biquad::HP, v[2], 0.707f, 0, sr); }
        if (v[3] != lastHc) { lastHc = v[3]; hc.set (Biquad::LP, std::min (v[3], float (sr) * 0.45f), 0.707f, 0, sr); }
        const bool useLc = v[2] > 20.5f, useHc = v[3] < 19600.0f;
        for (int i = 0; i < n; ++i)
        {
            const float d = preLen.next();
            pre[0].push (L[i]); pre[1].push (R[i]);
            if (d > 0.01f) { L[i] = pre[0].read (d); R[i] = pre[1].read (d); }
        }
        // full decay: the IR untouched. Shorter: add the slope that takes its T60 down to that share.
        const float a = share > 0.999f ? 0.0f : float (6.9078 / (t60 * sr) * (1.0 / share - 1.0));
        conv.process (L, R, n, a);
        const float g = dbToGain (v[5]), w = v[4] * 0.01f;
        float pk = 0.0f;
        for (int i = 0; i < n; ++i)
        {
            float l = L[i], r = R[i];
            if (useLc) { l = lc.tick (l, 0); r = lc.tick (r, 1); }
            if (useHc) { l = hc.tick (l, 0); r = hc.tick (r, 1); }
            const float m = 0.5f * (l + r), s = 0.5f * (l - r) * w;
            L[i] = (m + s) * g; R[i] = (m - s) * g;
            pk = std::max (pk, std::max (std::fabs (L[i]), std::fabs (R[i])));
        }
        meter = std::min (1.0f, pk * 2.0f);
    }
};

std::unique_ptr<Effect> createIrReverb() { return std::make_unique<IrReverbFx>(); }
} // namespace oc
