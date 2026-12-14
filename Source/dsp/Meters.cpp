#include "Meters.h"
#include <cmath>
#include <algorithm>
#include <complex>

namespace oc::meter
{
namespace { constexpr double kPi = 3.14159265358979323846; }

double Loudness::Bq::tick (double x, int c)
{
    const double y = b0 * x + z1[c];
    z1[c] = b1 * x - a1 * y + z2[c];
    z2[c] = b2 * x - a2 * y;
    return y;
}

void Loudness::prepare (double sampleRate)
{
    sr = sampleRate > 0 ? sampleRate : 48000.0;
    // BS.1770 K-weighting at any rate (the published 48 kHz filters re-derived from their analogue prototypes)
    {
        const double f0 = 1681.974450955533, G = 3.999843853973347, Q = 0.7071752369554196;
        const double K = std::tan (kPi * f0 / sr), Vh = std::pow (10.0, G / 20.0), Vb = std::pow (Vh, 0.4996667741545416);
        const double a0 = 1.0 + K / Q + K * K;
        shelf.b0 = (Vh + Vb * K / Q + K * K) / a0; shelf.b1 = 2.0 * (K * K - Vh) / a0; shelf.b2 = (Vh - Vb * K / Q + K * K) / a0;
        shelf.a1 = 2.0 * (K * K - 1.0) / a0; shelf.a2 = (1.0 - K / Q + K * K) / a0;
    }
    {
        const double f0 = 38.13547087602444, Q = 0.5003270373238773;
        const double K = std::tan (kPi * f0 / sr), a0 = 1.0 + K / Q + K * K;
        hp.b0 = 1.0; hp.b1 = -2.0; hp.b2 = 1.0;
        hp.a1 = 2.0 * (K * K - 1.0) / a0; hp.a2 = (1.0 - K / Q + K * K) / a0;
    }
    blockLen = std::max (1, (int) std::lround (sr * 0.1));
    // true peak: 4 phases x 12 taps, Kaiser-ish (Hann) windowed sinc; at 176.4 kHz and up the samples are close enough
    oversample = sr < 150000.0;
    taps.assign (48, 0.0f);
    for (int i = 0; i < 48; ++i)
    {
        const double t = (i - 23.5) / 4.0;
        const double sinc = std::abs (t) < 1e-9 ? 1.0 : std::sin (kPi * t) / (kPi * t);
        const double w = 0.5 - 0.5 * std::cos (2.0 * kPi * (i + 0.5) / 48.0);
        taps[(size_t) i] = (float) (sinc * w);
    }
    reset();
}

void Loudness::reset()
{
    shelf.z1[0] = shelf.z1[1] = shelf.z2[0] = shelf.z2[1] = 0;
    hp.z1[0] = hp.z1[1] = hp.z2[0] = hp.z2[1] = 0;
    acc = 0; blockFill = 0; subW = 0; subCount = 0;
    std::fill (std::begin (sub), std::end (sub), 0.0);
    std::fill (std::begin (binE), std::end (binE), 0.0);
    std::fill (std::begin (binN), std::end (binN), 0u);
    mom = st = integ = tpMaxDb = momMax = -100.0f;
    for (auto& h : hist) std::fill (std::begin (h), std::end (h), 0.0f);
    histW = 0;
}

float Loudness::overs (float x, int c)
{
    float* h = hist[c];
    h[histW] = x;
    float pk = std::abs (x);
    if (! oversample) return pk;
    for (int ph = 0; ph < 4; ++ph)
    {
        double y = 0;
        for (int k = 0; k < 12; ++k) y += h[(histW - k + 12) % 12] * taps[(size_t) (k * 4 + ph)];
        pk = std::max (pk, (float) std::abs (y));
    }
    return pk;
}

void Loudness::process (const float* L, const float* R, int n)
{
    float tp = 0.0f;
    for (int i = 0; i < n; ++i)
    {
        const double l = hp.tick (shelf.tick (L[i], 0), 0), r = hp.tick (shelf.tick (R[i], 1), 1);
        acc += l * l + r * r;
        tp = std::max (tp, std::max (overs (L[i], 0), overs (R[i], 1)));
        histW = (histW + 1) % 12;
        if (++blockFill < blockLen) continue;
        // a 100 ms block: momentary = last 4, short-term = last 30, each 400 ms window is one gating block
        sub[subW] = acc / blockLen; subW = (subW + 1) % 30; subCount = std::min (subCount + 1, 30);
        acc = 0; blockFill = 0;
        auto lufs = [] (double e) { return e > 1e-12 ? (float) (-0.691 + 10.0 * std::log10 (e)) : -100.0f; };
        double m = 0, s = 0;
        for (int k = 0; k < 4; ++k) m += sub[(subW - 1 - k + 30) % 30];
        for (int k = 0; k < subCount; ++k) s += sub[(subW - 1 - k + 30) % 30];
        m /= 4.0; s /= std::max (1, subCount);
        mom = subCount >= 4 ? lufs (m) : -100.0f;
        st = subCount >= 30 ? lufs (s) : (subCount >= 4 ? lufs (s) : -100.0f);
        if (subCount >= 4)
        {
            momMax = std::max (momMax, mom);
            if (mom > -70.0f)
            {
                const int b = std::clamp ((int) ((mom + 70.0f) * 10.0f), 0, kBins - 1);
                binE[b] += m; ++binN[b];
            }
            // absolute gate -70 LUFS (by construction), then the relative gate 10 LU below that average
            double e = 0; uint64_t c = 0;
            for (int b = 0; b < kBins; ++b) { e += binE[b]; c += binN[b]; }
            if (c > 0)
            {
                const float gate = lufs (e / (double) c) - 10.0f;
                const int g0 = std::clamp ((int) std::floor ((gate + 70.0f) * 10.0f), 0, kBins - 1);
                double e2 = 0; uint64_t c2 = 0;
                for (int b = g0; b < kBins; ++b) { e2 += binE[b]; c2 += binN[b]; }
                integ = c2 > 0 ? lufs (e2 / (double) c2) : -100.0f;
            }
        }
    }
    if (tp > 0.0f) tpMaxDb = std::max (tpMaxDb, 20.0f * std::log10 (tp));
}

void Scope::push (const float* L, const float* R, int n)
{
    int p = w.load (std::memory_order_relaxed);
    for (int i = 0; i < n; ++i) { ring[(size_t) p] = 0.5f * (L[i] + R[i]); p = (p + 1) & (kSize - 1); }
    w.store (p, std::memory_order_release);
}

void Scope::copyLatest (float* dest, int n) const
{
    n = std::min (n, kSize);
    const int p = w.load (std::memory_order_acquire);
    for (int i = 0; i < n; ++i) dest[i] = ring[(size_t) ((p - n + i + kSize) & (kSize - 1))];
}

void spectrum (const float* x, int n, double sampleRate, float lo, float hi, float* outDb, int points)
{
    std::vector<std::complex<double>> a ((size_t) n);
    double wsum = 0;
    for (int i = 0; i < n; ++i)
    {
        const double w = 0.5 - 0.5 * std::cos (2.0 * kPi * i / n);
        a[(size_t) i] = x[i] * w; wsum += w;
    }
    // iterative radix-2 FFT
    for (int i = 1, j = 0; i < n; ++i)
    {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap (a[(size_t) i], a[(size_t) j]);
    }
    for (int len = 2; len <= n; len <<= 1)
    {
        const std::complex<double> wl (std::cos (-2.0 * kPi / len), std::sin (-2.0 * kPi / len));
        for (int i = 0; i < n; i += len)
        {
            std::complex<double> w (1.0, 0.0);
            for (int k = 0; k < len / 2; ++k)
            {
                const auto u = a[(size_t) (i + k)], v = a[(size_t) (i + k + len / 2)] * w;
                a[(size_t) (i + k)] = u + v; a[(size_t) (i + k + len / 2)] = u - v;
                w *= wl;
            }
        }
    }
    // a sine of amplitude A reads A (0 dBFS for a full-scale sine)
    const double norm = 2.0 / wsum, binHz = sampleRate / n;
    const double r = std::log (hi / lo);
    for (int p = 0; p < points; ++p)
    {
        const double f0 = lo * std::exp (r * p / points), f1 = lo * std::exp (r * (p + 1) / points);
        int b0 = (int) std::floor (f0 / binHz), b1 = (int) std::ceil (f1 / binHz);
        b0 = std::clamp (b0, 1, n / 2 - 1); b1 = std::clamp (b1, b0, n / 2 - 1);
        double m = 0;
        if (b1 - b0 <= 1)
        {
            // fewer bins than points down low: interpolate between neighbours
            const double fb = 0.5 * (f0 + f1) / binHz;
            const int k = std::clamp ((int) fb, 1, n / 2 - 2);
            const double t = fb - k;
            m = std::abs (a[(size_t) k]) * (1.0 - t) + std::abs (a[(size_t) k + 1]) * t;
        }
        else for (int b = b0; b <= b1; ++b) m = std::max (m, std::abs (a[(size_t) b]));
        outDb[p] = (float) (20.0 * std::log10 (std::max (1e-9, m * norm)));
    }
}
} // namespace oc::meter
