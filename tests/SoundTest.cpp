// OmniChain - sound regression tests (no JUCE). Measures every effect at its default settings and fails if a
// change makes things worse than the recorded limits:
//   * aliasing of drive / amp / dynamics effects (inharmonic energy for a 3.5 kHz sine, Blackman-Harris FFT)
//   * zero latency of effects that must not delay the sound (dynamics, drive, filter / EQ, utility)
//   * EQ flat at 0 dB, level sanity for every effect, and bit-exact dry at Mix 0 / bypass in the engine
// Run with --print to see the measured table (used to set the limits).
#include "../Source/dsp/Engine.h"
#include "../Source/dsp/Effects.h"
#include "../Source/dsp/DspCommon.h"
#include "../Source/dsp/Tuner.h"
#include <cmath>
#include <complex>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>
#include <xmmintrin.h>
#include <pmmintrin.h>

using namespace oc;

static int failures = 0;
static void check (bool ok, const std::string& what) { if (! ok) { std::printf ("  FAIL: %s\n", what.c_str()); ++failures; } }

static void fft (std::vector<std::complex<double>>& a)
{
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i) { size_t bit = n >> 1; for (; j & bit; bit >>= 1) j ^= bit; j ^= bit; if (i < j) std::swap (a[i], a[j]); }
    for (size_t len = 2; len <= n; len <<= 1)
    {
        const double ang = -2.0 * M_PI / (double) len;
        const std::complex<double> wl (std::cos (ang), std::sin (ang));
        for (size_t i = 0; i < n; i += len)
        {
            std::complex<double> w (1.0);
            for (size_t k = 0; k < len / 2; ++k) { auto u = a[i + k], v = a[i + k + len / 2] * w; a[i + k] = u + v; a[i + k + len / 2] = u - v; w *= wl; }
        }
    }
}

static std::vector<float> defaults (int type)
{
    std::vector<float> v (kParamsPerSlot, 0.0f);
    for (int k = 0; k < kParamsPerSlot; ++k) { const auto& p = getInfo (type).params[k]; v[(size_t) k] = p.name ? p.def : 0.0f; }
    return v;
}

int main (int argc, char** argv)
{
    _mm_setcsr (_mm_getcsr() | 0x8040);
    const bool print = argc > 1 && std::strcmp (argv[1], "--print") == 0;
    const double sr = 48000.0; const int bs = 256;
    Context ctx; ctx.sampleRate = sr; ctx.bpm = 120;

    // ------------------------------------------------------------------ aliasing
    // Limits = measured value + 3 dB headroom (dB of inharmonic energy relative to the harmonics). Lower is cleaner.
    const std::map<std::string, double> aliasLimit = {
#include "SoundLimits.inc"
    };
    std::printf ("%-22s %10s %10s %10s\n", "effect", "Eco dB", "High dB", "Ultra dB");
    auto aliasing = [&] (int type, int quality)
    {
        const auto& info = getInfo (type);
        Context c2 = ctx; c2.quality = quality;
        auto fx = createEffect (type); fx->prepare (sr, bs);
        auto v = defaults (type);
        for (int k = 0; k < kParamsPerSlot; ++k)                       // wow, flutter and hiss aren't aliasing: switch them off here
            if (const char* n = info.params[k].name) for (const char* off : { "Wow", "Flutter", "Hiss", "Age" }) if (std::strcmp (n, off) == 0) v[(size_t) k] = 0.0f;
        const int N = 32768, settle = 24000;
        std::vector<float> out; out.reserve ((size_t) (N + settle + bs));
        const double f0 = 3517.0; double ph = 0;
        while ((int) out.size() < N + settle)
        {
            float L[bs], R[bs];
            for (int i = 0; i < bs; ++i) { ph += f0 / sr; L[i] = R[i] = 0.5f * (float) std::sin (2.0 * M_PI * ph); }
            fx->process (L, R, bs, v.data(), c2);
            for (int i = 0; i < bs; ++i) out.push_back (L[i]);
        }
        std::vector<std::complex<double>> a ((size_t) N);
        for (int i = 0; i < N; ++i)
        {
            const double w = 0.35875 - 0.48829 * std::cos (2 * M_PI * i / N) + 0.14128 * std::cos (4 * M_PI * i / N) - 0.01168 * std::cos (6 * M_PI * i / N);
            a[(size_t) i] = out[(size_t) (settle + i)] * w;
        }
        fft (a);
        double harm = 0, other = 0;
        const double binHz = sr / N;
        for (int b = 8; b < N / 2; ++b)
        {
            const double f = b * binHz, e = std::norm (a[(size_t) b]);
            const double k = std::round (f / f0);
            if (k >= 1 && std::abs (f - k * f0) < 6 * binHz) harm += e; else other += e;
        }
        return 10.0 * std::log10 ((other + 1e-30) / (harm + 1e-30));
    };
    for (int type = 1; type < NumEffectTypes; ++type)
    {
        const auto& info = getInfo (type);
        if (! (info.category == CatDrive || info.category == CatDynamics) || typeUsesResource (type)) continue;
        const double eco = aliasing (type, 0), high = aliasing (type, 1), ultra = aliasing (type, 2);
        std::printf ("%-22s %10.1f %10.1f %10.1f\n", info.name, eco, high, ultra);
        if (print) continue;
        auto it = aliasLimit.find (info.name);
        if (it != aliasLimit.end()) check (high <= it->second, std::string (info.name) + " aliasing " + std::to_string (high) + " dB > limit " + std::to_string (it->second));
        else check (false, std::string ("no aliasing limit recorded for ") + info.name);
        if (high > -60.0) check (ultra <= high + 1.0, std::string (info.name) + " Ultra quality is worse than High");
    }
    if (print) { std::printf ("\n(--print: limits not checked)\n"); return 0; }

    // ------------------------------------------------------------------ zero latency
    std::printf ("\nlatency (samples to the first clear response to a click)\n");
    for (int type = 1; type < NumEffectTypes; ++type)
    {
        const auto& info = getInfo (type);
        const bool mustBeInstant = info.category == CatDynamics || info.category == CatDrive || info.category == CatFilter || info.category == CatUtility;
        if (! mustBeInstant || typeUsesResource (type) || type == FxLooper || type == FxSwell || type == FxGate || type == FxTape) continue;   // swell/gate/looper start silent by design; tape wow needs a short delay line (documented)
        auto fx = createEffect (type); fx->prepare (sr, bs);
        auto v = defaults (type);
        float L[bs] = {}, R[bs] = {};
        for (int pre = 0; pre < 40; ++pre) { std::memset (L, 0, sizeof L); std::memset (R, 0, sizeof R); fx->process (L, R, bs, v.data(), ctx); }   // settle
        std::memset (L, 0, sizeof L); std::memset (R, 0, sizeof R);
        L[0] = R[0] = 0.5f;
        fx->process (L, R, bs, v.data(), ctx);
        float pk = 0; int at = -1;
        for (int i = 0; i < bs; ++i) if (std::fabs (L[i]) > pk) { pk = std::fabs (L[i]); at = i; }
        int first = -1;
        for (int i = 0; i < bs && first < 0; ++i) if (std::fabs (L[i]) > 0.25f * pk) first = i;
        std::printf ("  %-22s first %3d  peak at %3d\n", info.name, first, at);
        check (pk > 1e-4f, std::string (info.name) + " passes a click");
        check (first >= 0 && first <= 8, std::string (info.name) + " adds latency (" + std::to_string (first) + " samples)");
    }

    // ------------------------------------------------------------------ EQ flat at 0 dB
    {
        auto fx = createEffect (FxEq); fx->prepare (sr, bs);
        auto v = defaults (FxEq);
        bool allZero = true;
        for (int k = 0; k < kParamsPerSlot; ++k) { const auto& p = getInfo (FxEq).params[k]; if (p.name && std::string (p.unit ? p.unit : "") == "dB" && std::fabs (v[(size_t) k]) > 1e-6f) allZero = false; }
        const int N = 8192; std::vector<std::complex<double>> a ((size_t) N);
        for (int pos = 0; pos < N; pos += bs)
        {
            float L[bs] = {}, R[bs] = {};
            if (pos == 0) L[0] = R[0] = 1.0f;
            fx->process (L, R, bs, v.data(), ctx);
            for (int i = 0; i < bs; ++i) a[(size_t) (pos + i)] = L[i];
        }
        fft (a);
        double worst = 0;
        for (int b = (int) (30.0 / (sr / N)); b < (int) (16000.0 / (sr / N)); ++b) worst = std::max (worst, std::fabs (20.0 * std::log10 (std::abs (a[(size_t) b]) + 1e-12)));
        std::printf ("\nEQ at its defaults (%s): worst deviation %.3f dB (30 Hz - 16 kHz)\n", allZero ? "all gains 0 dB" : "gains not 0", worst);
        if (allZero) check (worst < 0.25, "EQ is flat at 0 dB");
    }

    // ------------------------------------------------------------------ level sanity
    {
        std::printf ("\nlevel change at defaults (guitar-like noise in)\n");
        Rng rng (9);
        for (int type = 1; type < NumEffectTypes; ++type)
        {
            if (typeUsesResource (type) || type == FxLooper) continue;
            const auto& info = getInfo (type);
            auto fx = createEffect (type); fx->prepare (sr, bs);
            auto v = defaults (type);
            OnePole lp; lp.setHz (2500.0f, sr);
            double ein = 0, eout = 0;
            for (int pos = 0; pos < (int) (sr * 1.5); pos += bs)
            {
                float L[bs], R[bs], in[bs];
                for (int i = 0; i < bs; ++i) { const float burst = ((pos + i) / 6000) % 2 ? 1.0f : 0.3f; in[i] = L[i] = R[i] = lp.lp (rng.bi()) * 0.6f * burst; }
                fx->process (L, R, bs, v.data(), ctx);
                const float mix = info.defaultMix;
                if (pos > (int) (sr * 0.5)) for (int i = 0; i < bs; ++i) { const float y = in[i] + mix * (L[i] - in[i]); ein += in[i] * in[i]; eout += y * y; }
            }
            const double db = 10.0 * std::log10 ((eout + 1e-20) / (ein + 1e-20));
            if (db < -20.0 || db > 15.0) std::printf ("  %-22s %+6.1f dB\n", info.name, db);
            check (std::isfinite (db) && db > -40.0 && db < 20.0, std::string (info.name) + " level " + std::to_string (db) + " dB out of range");
        }
        std::printf ("  (only effects beyond -20 / +15 dB are listed)\n");
    }

    // ------------------------------------------------------------------ engine: Mix 0 and bypass are bit-exact dry
    {
        Engine eng;
        std::atomic<float> type { (float) FxDistortion }, byp { 0 }, mix { 0 }, lvl { 0 }, p[kParamsPerSlot], gin { 0 }, gout { 0 }, gmix { 100 };
        for (int k = 0; k < kParamsPerSlot; ++k) { const auto& pi = getInfo (FxDistortion).params[k]; p[k] = pi.name ? paramToNorm (pi, pi.def) : 0.0f; }
        SlotParamRefs r; r.type = &type; r.bypass = &byp; r.mix = &mix; r.level = &lvl; for (int k = 0; k < kParamsPerSlot; ++k) r.p[k] = &p[k];
        eng.setSlotParams (0, r); eng.setGlobalParams (&gin, &gout, &gmix); eng.prepare (sr, bs);
        for (int i = 0; i < 10; ++i) eng.service();
        auto run = [&] (float& diff)
        {
            diff = 0; double ph = 0;
            for (int blk = 0; blk < 200; ++blk)
            {
                float L[bs], R[bs], in[bs];
                for (int i = 0; i < bs; ++i) { ph += 220.0 / sr; in[i] = L[i] = R[i] = 0.4f * (float) std::sin (2 * M_PI * ph); }
                eng.process (L, R, bs, ctx);
                if (blk > 100) for (int i = 0; i < bs; ++i) diff = std::max (diff, std::fabs (L[i] - in[i]));
            }
        };
        float d0, d1;
        run (d0);
        mix = 100; byp = 1; run (d1);
        std::printf ("\nengine: Mix 0 differs from dry by %g, bypass by %g\n", d0, d1);
        check (d0 == 0.0f, "Mix 0 is bit-exact dry");
        check (d1 == 0.0f, "bypass is bit-exact dry");
    }

    // ------------------------------------------------------------------ parallel routing
    {
        Engine eng;
        std::atomic<float> type[kNumSlots], byp[kNumSlots], mix[kNumSlots], lvl[kNumSlots], p[kNumSlots][kParamsPerSlot], gin { 0 }, gout { 0 }, gmix { 100 };
        for (int s = 0; s < kNumSlots; ++s)
        {
            type[s] = 0; byp[s] = 0; mix[s] = 100; lvl[s] = 0;
            for (int k = 0; k < kParamsPerSlot; ++k) p[s][k] = 0.5f;
            SlotParamRefs r; r.type = &type[s]; r.bypass = &byp[s]; r.mix = &mix[s]; r.level = &lvl[s]; for (int k = 0; k < kParamsPerSlot; ++k) r.p[k] = &p[s][k];
            eng.setSlotParams (s, r);
        }
        eng.setGlobalParams (&gin, &gout, &gmix); eng.prepare (sr, bs);
        auto run = [&] (float& dl, float& dr, float& changedL)
        {
            for (int i = 0; i < 10; ++i) eng.service();
            dl = dr = changedL = 0; double ph = 0;
            for (int blk = 0; blk < 200; ++blk)
            {
                if (blk % 8 == 0) eng.service();
                float L[bs], R[bs], in[bs];
                for (int i = 0; i < bs; ++i) { ph += 220.0 / sr; in[i] = L[i] = R[i] = 0.4f * (float) std::sin (2 * M_PI * ph); }
                eng.process (L, R, bs, ctx);
                if (blk > 100) for (int i = 0; i < bs; ++i) { dl = std::max (dl, std::fabs (L[i] - in[i])); dr = std::max (dr, std::fabs (R[i] - in[i])); changedL = std::max (changedL, std::fabs (L[i] - in[i])); }
            }
        };
        // empty paths summed at half level each = the dry signal
        eng.setRouting (0, 4, 0b1100u, 0.5f, 0.5f, 0.0f, 0.0f);
        float dl, dr, ch;
        run (dl, dr, ch);
        std::printf ("\nparallel, empty paths at 0.5 + 0.5: max difference L %g, R %g\n", dl, dr);
        check (dl < 1e-6f && dr < 1e-6f, "empty parallel paths sum back to the dry signal");
        // a ring modulator in path A panned hard left, path B (empty) hard right
        type[0] = (float) FxRingMod;
        for (int k = 0; k < kParamsPerSlot; ++k) { const auto& pi = getInfo (FxRingMod).params[k]; p[0][k] = pi.name ? paramToNorm (pi, pi.def) : 0.0f; }
        eng.setRouting (0, 2, 0b10u, 1.0f, 1.0f, -1.0f, 1.0f);
        run (dl, dr, ch);
        std::printf ("path A (ring mod) hard left, path B (dry) hard right: left changed by %.3f, right differs from dry by %g\n", ch, dr);
        check (ch > 0.05f && dr < 1e-6f, "paths A and B reach their own sides");
        // split by frequency: empty paths at unity add back to a flat response; path A alone carries only the lows
        type[0] = 0;
        auto level = [&] (double f) -> double
        {
            for (int i = 0; i < 10; ++i) eng.service();
            double ph = 0, ein = 0, eout = 0;
            for (int blk = 0; blk < 300; ++blk)
            {
                float L[bs], R[bs], in[bs];
                for (int i = 0; i < bs; ++i) { ph += f / sr; in[i] = L[i] = R[i] = 0.4f * (float) std::sin (2 * M_PI * ph); }
                eng.process (L, R, bs, ctx);
                if (blk > 150) for (int i = 0; i < bs; ++i) { ein += in[i] * in[i]; eout += L[i] * L[i]; }
            }
            return 10.0 * std::log10 (eout / ein);
        };
        eng.setRouting (0, 4, 0b1100u, 1.0f, 1.0f, 0.0f, 0.0f, 200.0f);
        double worstFlat = 0;
        for (double f : { 31.0, 60.0, 150.0, 200.0, 260.0, 1000.0, 8000.0 }) worstFlat = std::max (worstFlat, std::fabs (level (f)));
        eng.setRouting (0, 4, 0b1100u, 1.0f, 0.0f, 0.0f, 0.0f, 200.0f);
        const double lowsA = level (41.0), highsA = level (2000.0);
        std::printf ("crossover at 200 Hz: empty paths sum within %.3f dB; path A alone: 41 Hz %+.1f dB, 2 kHz %+.1f dB\n", worstFlat, lowsA, highsA);
        check (worstFlat < 0.1, "crossover paths add back to a flat response");
        check (std::fabs (lowsA) < 0.5 && highsA < -40.0, "crossover path A carries the lows only");
        // back to serial: the ring mod is in the chain again on both sides
        type[0] = (float) FxRingMod;
        eng.setRouting (-1, -1, 0u, 0.7071f, 0.7071f, 0.0f, 0.0f);
        run (dl, dr, ch);
        check (dl > 0.05f && dr > 0.05f, "serial again after parallel");
    }

    // ------------------------------------------------------------------ tuner: bass low B to guitar high E, every sample rate
    {
        std::printf ("\ntuner (bass-like tone: weak fundamental, strong 2nd harmonic)\n");
        const double notes[] = { 30.868, 41.203, 55.0, 98.0, 329.63, 1318.5 };
        for (double rate : { 44100.0, 48000.0, 88200.0, 96000.0, 192000.0 })
            for (double f : notes)
            {
                const int n = YinTuner::samplesNeeded (rate);
                std::vector<float> x ((size_t) n);
                const double amps[] = { 0.5, 1.0, 0.6, 0.4, 0.25, 0.15, 0.1, 0.05 };
                for (int i = 0; i < n; ++i)
                {
                    double y = 0;
                    for (int h = 1; h <= 8; ++h) if (f * h < rate * 0.45) y += amps[h - 1] * std::sin (2 * M_PI * f * h * i / rate + h);
                    x[(size_t) i] = (float) (0.15 * y);
                }
                YinTuner t;
                const auto r = t.detect (x.data(), n, rate);
                const double cents = r.hz > 0 ? 1200.0 * std::log2 (r.hz / f) : 9999.0;
                if (std::fabs (cents) > 0.5) std::printf ("  %6.0f Hz: %8.3f Hz read as %8.3f Hz (%+.2f cents)\n", rate, f, r.hz, cents);
                check (std::fabs (cents) < 1.0, "tuner reads " + std::to_string (f) + " Hz at " + std::to_string ((int) rate) + " Hz");
            }
        std::printf ("  (only readings more than 0.5 cents out are listed)\n");
    }

    // ------------------------------------------------------------------ Boost / Drive "Bass Drive": the lows stay clean and full
    {
        auto lowLevel = [&] (int mode, double f, float drive)
        {
            auto fx = createEffect (FxBoost); fx->prepare (sr, bs);
            auto v = defaults (FxBoost); v[6] = (float) mode; v[0] = drive;
            double ph = 0, re = 0, im = 0; int cnt = 0;
            for (int pos = 0; pos < (int) sr; pos += bs)
            {
                float L[bs], R[bs];
                for (int i = 0; i < bs; ++i) { ph += f / sr; L[i] = R[i] = 0.1f * (float) std::sin (2 * M_PI * ph); }
                fx->process (L, R, bs, v.data(), ctx);
                if (pos >= (int) (sr * 0.5)) for (int i = 0; i < bs; ++i) { const double a = 2 * M_PI * f * (pos + i) / sr; re += L[i] * std::cos (a); im += L[i] * std::sin (a); ++cnt; }
            }
            return 20.0 * std::log10 (2.0 * std::sqrt (re * re + im * im) / cnt / 0.1);
        };
        for (float d : { 0.0f, 40.0f, 100.0f })
        {
            const double e = lowLevel (9, 41.2, d), b = lowLevel (9, 30.9, d);
            std::printf ("\nBass Drive at Drive %.0f: low E %+.1f dB, low B %+.1f dB (re input)\n", d, e, b);
            check (std::fabs (e) < 1.5 && std::fabs (b) < 1.5, "Bass Drive keeps low E and low B at their level");
        }
    }

    // ------------------------------------------------------------------ Guitar Synth follows a bass down to low B, and back up
    {
        auto fx = createEffect (FxSynth); fx->prepare (sr, bs);
        auto v = defaults (FxSynth); v[0] = 3; v[1] = 2; v[4] = 0; v[5] = 1;     // Sub Sine at pitch, no glide, fast attack
        std::printf ("\nGuitar Synth tracking (bass-like notes):\n");
        double ph = 0;
        for (double f : { 30.868, 41.203, 55.0, 196.0, 30.868, 329.63, 41.203, 82.41, 659.26, 110.0 })
        {
            std::vector<float> out;
            for (int pos = 0; pos < (int) (sr * 1.2); pos += bs)
            {
                float L[bs], R[bs];
                for (int i = 0; i < bs; ++i)
                {
                    const float pluck = std::min (1.0f, (pos + i) / 48.0f) * std::exp (-(pos + i) / (float) (0.8 * sr));   // each note is a new pick
                    ph += f / sr;
                    const double y = 0.5 * std::sin (2 * M_PI * ph) + 1.0 * std::sin (4 * M_PI * ph + 1) + 0.5 * std::sin (6 * M_PI * ph + 2) + 0.25 * std::sin (8 * M_PI * ph + 3);
                    L[i] = R[i] = (float) (0.15 * y) * pluck;
                }
                fx->process (L, R, bs, v.data(), ctx);
                if (pos > (int) (sr * 0.4) && pos < (int) (sr * 0.9)) out.insert (out.end(), L, L + bs);
            }
            int first = -1, last = -1, crossings = 0;
            for (size_t i = 1; i < out.size(); ++i) if (out[i - 1] < 0 && out[i] >= 0) { if (first < 0) first = (int) i; last = (int) i; ++crossings; }
            const double got = crossings > 1 ? sr * (crossings - 1) / (last - first) : 0.0;
            const double cents = got > 0 ? 1200.0 * std::log2 (got / f) : 9999.0;
            std::printf ("  %7.2f Hz -> %7.2f Hz (%+.1f cents)\n", f, got, cents);
            check (std::fabs (cents) < 15.0, "Guitar Synth tracks " + std::to_string (f) + " Hz");
        }
    }

    std::printf ("\n%s (%d failures)\n", failures ? "FAILED" : "ALL SOUND TESTS OK", failures);
    return failures ? 1 : 0;
}
