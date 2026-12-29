// Offline stress test for the OmniChain engine (native build, no JUCE)
#include "../Source/dsp/Engine.h"
#include "../Source/dsp/Convolver.h"
#include "../Source/dsp/NamEffect.h"
#include "../Source/dsp/Looper.h"
#include "../Source/dsp/ToneMatch.h"
#include "../Source/dsp/Practice.h"
#include "../Source/dsp/Meters.h"
#include <functional>
#include <array>
#include "json.hpp"
#include <filesystem>
#include <fstream>
#include <chrono>
#include <cstdio>
#include <xmmintrin.h>
#include <pmmintrin.h>

using namespace oc;

struct Params
{
    std::atomic<float> type[kNumSlots], byp[kNumSlots], mix[kNumSlots], lvl[kNumSlots], p[kNumSlots][kParamsPerSlot];
    std::atomic<float> in { 0 }, out { 0 }, gmix { 100 };
};

static void signal (float* L, float* R, int n, int64_t& t, Rng& rng, double sr)
{
    for (int i = 0; i < n; ++i, ++t)
    {
        const double ts = double (t) / sr;
        // plucked-ish guitar: decaying 110Hz saw-ish + noise bursts, retriggered every 0.5s
        const double ph = std::fmod (ts, 0.5);
        const float env = float (std::exp (-ph * 6.0));
        float x = env * 0.5f * float (std::sin (k2Pi * 110.0 * ts) + 0.5 * std::sin (k2Pi * 220.0 * ts) + 0.25 * std::sin (k2Pi * 330.7 * ts));
        x += rng.bi() * 0.02f * env;
        L[i] = x; R[i] = x * 0.9f + rng.bi() * 0.005f;
    }
}

int main (int argc, char** argv)
{
    _mm_setcsr (_mm_getcsr() | 0x8040); // FTZ + DAZ
    const double sr = 48000.0; const int bs = 256;
    int failures = 0;

    // ---------- 1. per-effect stability + CPU ----------
    std::printf ("%-20s %10s %10s %12s\n", "effect", "peak", "rms", "ns/sample");
    for (int type = 1; type < NumEffectTypes; ++type)
    {
        double worstNs = 0; float worstPeak = 0; double rmsAcc = 0; long cnt = 0;
        for (int trial = 0; trial < 6; ++trial)
        {
            Params P; Engine eng; Rng rng (uint32_t (type * 977 + trial * 13 + 1));
            for (int s = 0; s < kNumSlots; ++s)
            {
                P.type[s] = s == 0 ? float (type) : 0.0f; P.byp[s] = 0; P.mix[s] = 100; P.lvl[s] = 0;
                const auto& info = getInfo (s == 0 ? type : 0);
                for (int k = 0; k < kParamsPerSlot; ++k)
                {
                    float nv = info.params[k].name ? paramToNorm (info.params[k], info.params[k].def) : 0.0f;
                    if (trial > 0) nv = rng.uni();            // random settings
                    if (trial == 5) nv = (k % 2) ? 1.0f : 0.0f;  // extremes
                    P.p[s][k] = nv;
                }
                SlotParamRefs r; r.type = &P.type[s]; r.bypass = &P.byp[s]; r.mix = &P.mix[s]; r.level = &P.lvl[s];
                for (int k = 0; k < kParamsPerSlot; ++k) r.p[k] = &P.p[s][k];
                eng.setSlotParams (s, r);
            }
            eng.setGlobalParams (&P.in, &P.out, &P.gmix);
            eng.prepare (sr, bs);
            std::vector<float> L (bs), R (bs); int64_t t = 0;
            Context ctx; ctx.sampleRate = sr; ctx.bpm = 128; ctx.playing = (trial % 2) == 0;
            const int blocks = int (sr * 4 / bs);
            auto t0 = std::chrono::high_resolution_clock::now();
            float peak = 0;
            for (int b = 0; b < blocks; ++b)
            {
                signal (L.data(), R.data(), bs, t, rng, sr);
                eng.process (L.data(), R.data(), bs, ctx);
                ctx.ppq += bs * ctx.bpm / 60.0 / sr;
                for (int i = 0; i < bs; ++i)
                {
                    if (! std::isfinite (L[i]) || ! std::isfinite (R[i])) { std::printf ("  NaN in %s trial %d\n", getInfo (type).name, trial); ++failures; b = blocks; break; }
                    peak = std::max (peak, std::max (std::fabs (L[i]), std::fabs (R[i])));
                    rmsAcc += L[i] * L[i]; ++cnt;
                }
            }
            auto t1 = std::chrono::high_resolution_clock::now();
            const double ns = std::chrono::duration<double, std::nano> (t1 - t0).count() / double (blocks * bs);
            worstNs = std::max (worstNs, ns);
            worstPeak = std::max (worstPeak, peak);
        }
        std::printf ("%-20s %10.3f %10.4f %12.1f%s\n", getInfo (type).name, worstPeak, std::sqrt (rmsAcc / std::max (1L, cnt)), worstNs,
                     worstPeak > 8.0f ? "   <-- LOUD" : "");
        if (worstPeak > 32.0f) ++failures;
    }

    // ---------- 2. full chain + type switching + moves (threaded like a host) ----------
    {
        Params P; Engine eng; Rng rng (99);
        const int chain[kNumSlots] = { FxGate, FxCompressor, FxOverdrive, FxAmp, FxChorus, FxDelay, FxReverb, FxLimiter };
        for (int s = 0; s < kNumSlots; ++s)
        {
            P.type[s] = float (chain[s]); P.byp[s] = 0; P.mix[s] = getInfo (chain[s]).defaultMix * 100; P.lvl[s] = 0;
            for (int k = 0; k < kParamsPerSlot; ++k) { const auto& pi = getInfo (chain[s]).params[k]; P.p[s][k] = pi.name ? paramToNorm (pi, pi.def) : 0; }
            SlotParamRefs r; r.type = &P.type[s]; r.bypass = &P.byp[s]; r.mix = &P.mix[s]; r.level = &P.lvl[s];
            for (int k = 0; k < kParamsPerSlot; ++k) r.p[k] = &P.p[s][k];
            eng.setSlotParams (s, r);
        }
        eng.setGlobalParams (&P.in, &P.out, &P.gmix);
        eng.prepare (sr, bs);
        std::vector<float> L (bs), R (bs); int64_t t = 0; Context ctx; ctx.sampleRate = sr;
        float maxJump = 0, prev = 0, peak = 0; double ns = 0; int blocks = int (sr * 20 / bs);
        for (int b = 0; b < blocks; ++b)
        {
            if (b % 40 == 0) // control thread work every ~200ms of audio
            {
                const int s = int (rng.next() % kNumSlots);
                const int action = int (rng.next() % 5);
                if (action == 4)        // random parallel routing (or back to serial)
                {
                    const int sp = int (rng.next() % 9) - 1, mg = sp < 0 ? -1 : sp + 1 + int (rng.next() % (unsigned) (kNumSlots - sp));
                    eng.setRouting (sp, mg, rng.next(), rng.uni(), rng.uni(), rng.bi(), rng.bi());
                }
                if (action == 4) {}
                else if (action == 0) P.type[s] = float (1 + rng.next() % (NumEffectTypes - 1));
                else if (action == 1) P.byp[s] = P.byp[s] > 0.5f ? 0.0f : 1.0f;
                else if (action == 2)
                {
                    const int to = int (rng.next() % kNumSlots);
                    eng.requestMove (s, to);
                    // rotate params like the plugin does
                    auto rot = [&] (std::atomic<float>* arr) { std::vector<float> v; for (int i = 0; i < kNumSlots; ++i) v.push_back (arr[i]); float x = v[(size_t) s]; v.erase (v.begin() + s); v.insert (v.begin() + to, x); for (int i = 0; i < kNumSlots; ++i) arr[i] = v[(size_t) i]; };
                    rot (P.type); rot (P.byp); rot (P.mix); rot (P.lvl);
                    for (int k = 0; k < kParamsPerSlot; ++k) { std::atomic<float> tmp[kNumSlots]; for (int i = 0; i < kNumSlots; ++i) tmp[i] = P.p[i][k].load(); rot (tmp); for (int i = 0; i < kNumSlots; ++i) P.p[i][k] = tmp[i].load(); }
                }
                else for (int k = 0; k < kParamsPerSlot; ++k) P.p[s][k] = rng.uni();
            }
            if (b % 4 == 0) eng.service();
            signal (L.data(), R.data(), bs, t, rng, sr);
            auto t0 = std::chrono::high_resolution_clock::now();
            eng.process (L.data(), R.data(), bs, ctx);
            ns += std::chrono::duration<double, std::nano> (std::chrono::high_resolution_clock::now() - t0).count();
            for (int i = 0; i < bs; ++i)
            {
                if (! std::isfinite (L[i])) { std::printf ("NaN in chain test\n"); ++failures; break; }
                peak = std::max (peak, std::fabs (L[i]));
                maxJump = std::max (maxJump, std::fabs (L[i] - prev)); prev = L[i];
            }
        }
        std::printf ("\nchain test: peak %.2f, max sample jump %.3f, %.1f ns/sample for 8 slots (%.2f%% of one core @48k)\n",
                     peak, maxJump, ns / (blocks * bs), ns / (blocks * bs) * 48000.0 / 1e9 * 100.0);
    }

    // ---------- 3. convolver exactness vs direct convolution ----------
    {
        Rng rng (5);
        for (int len : { 1, 100, 128, 129, 1000, 4100 })
        {
            std::vector<float> hL ((size_t) len), hR ((size_t) len);
            for (int i = 0; i < len; ++i) { hL[(size_t) i] = rng.bi() * std::exp (-i / 300.0f); hR[(size_t) i] = rng.bi() * std::exp (-i / 200.0f); }
            PartitionedConvolver pc; pc.setup (hL.data(), hR.data(), len);
            const int total = 20000;
            std::vector<float> xL (total), xR (total), yL (total), yR (total);
            for (int i = 0; i < total; ++i) { xL[(size_t) i] = rng.bi(); xR[(size_t) i] = rng.bi(); }
            yL = xL; yR = xR;
            int pos = 0; const int sizes[] = { 1, 7, 128, 300, 64, 513 }; int si = 0;
            while (pos < total) { const int n = std::min (sizes[si++ % 6], total - pos); pc.process (&yL[(size_t) pos], &yR[(size_t) pos], n); pos += n; }
            double maxErr = 0;
            for (int t = 0; t < total; t += 37)
            {
                double dl = 0, dr = 0;
                for (int m = 0; m < len && m <= t; ++m) { dl += (double) hL[(size_t) m] * xL[(size_t) (t - m)]; dr += (double) hR[(size_t) m] * xR[(size_t) (t - m)]; }
                maxErr = std::max (maxErr, std::max (std::fabs (dl - yL[(size_t) t]), std::fabs (dr - yR[(size_t) t])));
            }
            std::printf ("convolver len %5d: max error vs direct %.2e %s\n", len, maxErr, maxErr < 1e-3 ? "ok" : "BAD");
            if (maxErr >= 1e-3) ++failures;
        }
    }

    // ---------- 4. Cab IR + NAM in the chain, hot-swapping files, moving slots ----------
    {
        Params P; Engine eng; Rng rng (7);
        const int chain[kNumSlots] = { FxNam, FxCabIR, FxDelay, FxNone, FxNone, FxNone, FxNone, FxNone };
        for (int s = 0; s < kNumSlots; ++s)
        {
            P.type[s] = float (chain[s]); P.byp[s] = 0; P.mix[s] = getInfo (chain[s]).defaultMix * 100; P.lvl[s] = 0;
            for (int k = 0; k < kParamsPerSlot; ++k) { const auto& pi = getInfo (chain[s]).params[k]; P.p[s][k] = pi.name ? paramToNorm (pi, pi.def) : 0; }
            SlotParamRefs r; r.type = &P.type[s]; r.bypass = &P.byp[s]; r.mix = &P.mix[s]; r.level = &P.lvl[s];
            for (int k = 0; k < kParamsPerSlot; ++k) r.p[k] = &P.p[s][k];
            eng.setSlotParams (s, r);
        }
        eng.setGlobalParams (&P.in, &P.out, &P.gmix);
        auto makeIr = [&] (int len, float decay)
        {
            auto ir = std::make_shared<IrResource>(); ir->sampleRate = 44100; ir->name = "test.wav";
            ir->ch[0].resize ((size_t) len);
            for (int i = 0; i < len; ++i) ir->ch[0][(size_t) i] = rng.bi() * std::exp (-i / decay);
            return std::shared_ptr<const Resource> (ir);
        };
        std::vector<std::shared_ptr<const Resource>> nams;
        for (int a = 1; a < argc; ++a)
        {
            auto res = loadNamFile (argv[a]);
            std::printf ("load %s: %s\n", argv[a], res.resource ? "ok" : res.error.c_str());
            if (res.resource) nams.push_back (res.resource);
        }
        if (! nams.empty()) eng.setSlotResource (0, nams[0]);
        eng.setSlotResource (1, makeIr (9000, 800));
        eng.prepare (sr, bs);
        std::vector<float> L (bs), R (bs); int64_t t = 0; Context ctx; ctx.sampleRate = sr;
        float peak = 0; double ns = 0; const int blocks = int (sr * 12 / bs);
        for (int b = 0; b < blocks; ++b)
        {
            if (b % 60 == 0 && b > 0)
            {
                const int act = int (rng.next() % 3);
                if (act == 0) eng.setSlotResource (1, makeIr (1000 + int (rng.next() % 40000), 300 + rng.uni() * 3000));
                else if (act == 1 && ! nams.empty()) eng.setSlotResource (0, nams[rng.next() % nams.size()]);
                else
                {
                    eng.requestMove (0, 1);
                    const float t0 = P.type[0], t1 = P.type[1]; P.type[0] = t1; P.type[1] = t0;
                    for (int k = 0; k < kParamsPerSlot; ++k) { const float a = P.p[0][k], c = P.p[1][k]; P.p[0][k] = c; P.p[1][k] = a; }
                }
            }
            if (b % 4 == 0) eng.service();
            signal (L.data(), R.data(), bs, t, rng, sr);
            auto t0 = std::chrono::high_resolution_clock::now();
            eng.process (L.data(), R.data(), bs, ctx);
            ns += std::chrono::duration<double, std::nano> (std::chrono::high_resolution_clock::now() - t0).count();
            for (int i = 0; i < bs; ++i)
            {
                if (! std::isfinite (L[i]) || ! std::isfinite (R[i])) { std::printf ("NaN in IR/NAM chain\n"); ++failures; b = blocks; break; }
                peak = std::max (peak, std::fabs (L[i]));
            }
        }
        std::printf ("IR/NAM chain: peak %.2f, %.1f ns/sample (%.2f%% of one core @48k), %zu NAM models\n",
                     peak, ns / (blocks * bs), ns / (blocks * bs) * 48000.0 / 1e9 * 100.0, nams.size());
        if (peak < 0.01f || peak > 16.0f) { std::printf ("IR/NAM chain level out of range\n"); ++failures; }
    }

    // ---------- 4b. NAM A2 (Architecture 2): Full + Lite in one file, single-size files, damaged files ----------
    {
        std::string a2;
        for (int a = 1; a < argc; ++a) { const std::string s = argv[a]; if (s.size() >= 6 && s.substr (s.size() - 6) == "A2.nam") a2 = s; }
        if (a2.empty()) std::printf ("A2: no A2.nam given, skipped\n");
        else
        {
            const auto tmp = std::filesystem::temp_directory_path() / "omnichain_a2_test";
            std::filesystem::create_directories (tmp);
            auto write = [&] (const nlohmann::json& j, const char* name) { const auto p = tmp / name; std::ofstream (p) << j.dump(); return p.string(); };
            // play a loaded capture through a NAM slot and return its peak (-1 = NaN / inf)
            auto play = [&] (std::shared_ptr<const Resource> r)
            {
                Params P; Engine eng; Rng rng (99);
                for (int s = 0; s < kNumSlots; ++s)
                {
                    P.type[s] = s == 0 ? float (FxNam) : 0.0f; P.byp[s] = 0; P.mix[s] = 100; P.lvl[s] = 0;
                    for (int k = 0; k < kParamsPerSlot; ++k) { const auto& pi = getInfo ((int) P.type[s].load()).params[k]; P.p[s][k] = pi.name ? paramToNorm (pi, pi.def) : 0; }
                    SlotParamRefs ref; ref.type = &P.type[s]; ref.bypass = &P.byp[s]; ref.mix = &P.mix[s]; ref.level = &P.lvl[s];
                    for (int k = 0; k < kParamsPerSlot; ++k) ref.p[k] = &P.p[s][k];
                    eng.setSlotParams (s, ref);
                }
                eng.setGlobalParams (&P.in, &P.out, &P.gmix);
                eng.setSlotResource (0, r);
                eng.prepare (sr, bs); eng.service();
                std::vector<float> L (bs), R (bs); int64_t t = 0; Context ctx; ctx.sampleRate = sr; float pk = 0;
                for (int b = 0; b < int (sr * 2 / bs); ++b)
                {
                    if (b % 4 == 0) eng.service();
                    signal (L.data(), R.data(), bs, t, rng, sr);
                    eng.process (L.data(), R.data(), bs, ctx);
                    for (int i = 0; i < bs; ++i) { if (! std::isfinite (L[i])) return -1.0f; pk = std::max (pk, std::fabs (L[i])); }
                }
                return pk;
            };
            auto expect = [&] (const std::string& path, bool light, const char* detail, const char* what)
            {
                auto res = loadNamFile (path, light);
                const bool ok = res.resource && res.resource->detail.rfind (detail, 0) == 0;
                const float pk = res.resource ? play (res.resource) : 0.0f;
                std::printf ("A2 %-34s %s  detail \"%s\"  %.1f%% CPU  peak %.2f\n", what, ok && pk > 0.01f && pk < 16.0f ? "ok  " : "FAIL",
                             res.resource ? res.resource->detail.c_str() : res.error.c_str(), res.resource ? res.resource->cpuPct : 0.0f, pk);
                if (! ok || pk <= 0.01f || pk >= 16.0f) ++failures;
            };
            auto refuse = [&] (const std::string& path, const char* what)
            {
                auto res = loadNamFile (path, false);
                std::printf ("A2 %-34s %s  \"%s\"\n", what, res.resource ? "FAIL (loaded)" : "ok  ", res.error.c_str());
                if (res.resource) ++failures;
            };
            expect (a2, true, "A2 Lite", "two-size file, Lite (default)");
            expect (a2, false, "A2 Full", "two-size file, Full");
            nlohmann::json j; { std::ifstream f (a2); j = nlohmann::json::parse (f); }
            auto& subs = j.at ("config").at ("submodels");
            auto lite = subs.at (0).at ("model"), full = subs.at (1).at ("model");
            if (j.contains ("metadata")) { lite["metadata"] = j["metadata"]; full["metadata"] = j["metadata"]; }
            if (j.contains ("sample_rate")) { lite["sample_rate"] = j["sample_rate"]; full["sample_rate"] = j["sample_rate"]; }
            expect (write (full, "full.nam"), false, "A2 Full", "single-size file, Full");
            expect (write (lite, "lite.nam"), true, "A2 Lite", "single-size file, Lite");
            // damaged files must be refused, never read past the end of their weights
            auto cut = full; cut["weights"].erase (cut["weights"].begin() + 5000, cut["weights"].end());
            refuse (write (cut, "cut_full.nam"), "single-size file, weights cut");
            auto cutC = j; auto& w = cutC["config"]["submodels"][1]["model"]["weights"]; w.erase (w.begin() + 3000, w.end());
            refuse (write (cutC, "cut_container.nam"), "two-size file, Full weights cut");
            auto cutL = j; auto& wl = cutL["config"]["submodels"][0]["model"]["weights"]; wl.erase (wl.begin() + 200, wl.end());
            refuse (write (cutL, "cut_lite.nam"), "two-size file, Lite weights cut");
            auto bigK = full; bigK["config"]["layers"][0]["kernel_sizes"][3] = 100000;
            refuse (write (bigK, "big_kernel.nam"), "absurd kernel size");
            auto noSubs = j; noSubs["config"]["submodels"] = nlohmann::json::array();
            refuse (write (noSubs, "no_subs.nam"), "container without models");
            std::filesystem::remove_all (tmp);
        }
    }

    // ---------- 5. modulators: shapes, sync, envelope, steps, random; random targets across a full chain ----------
    {
        auto setup = [&] (Params& P, Engine& eng, const int* chain)
        {
            for (int s = 0; s < kNumSlots; ++s)
            {
                P.type[s] = float (chain[s]); P.byp[s] = 0; P.mix[s] = 100; P.lvl[s] = 0;
                for (int k = 0; k < kParamsPerSlot; ++k) { const auto& pi = getInfo (chain[s]).params[k]; P.p[s][k] = pi.name ? paramToNorm (pi, pi.def) : 0; }
                SlotParamRefs r; r.type = &P.type[s]; r.bypass = &P.byp[s]; r.mix = &P.mix[s]; r.level = &P.lvl[s];
                for (int k = 0; k < kParamsPerSlot; ++k) r.p[k] = &P.p[s][k];
                eng.setSlotParams (s, r);
            }
            eng.setGlobalParams (&P.in, &P.out, &P.gmix);
            eng.prepare (sr, bs);
        };
        // (a) a 2 Hz sine LFO at depth 0.5 swings the offset of its target between about -0.5 and +0.5, twice a second
        {
            Params P; Engine eng; const int chain[kNumSlots] = { FxLadder, 0, 0, 0, 0, 0, 0, 0 };
            setup (P, eng, chain);
            auto& m = eng.mods[0];
            m.source = Engine::ModLfo; m.shape = 0; m.rateHz = 2.0f; m.tSlot[0] = 0; m.tKnob[0] = 0; m.depth[0] = 0.5f;
            std::vector<float> L (bs), R (bs); Context ctx; ctx.sampleRate = sr;
            float lo = 1, hi = -1; int crossings = 0; float prev = 0;
            for (int b = 0; b < int (sr / bs); ++b)
            {
                for (int i = 0; i < bs; ++i) L[i] = R[i] = 0.1f * std::sin (0.05f * float (b * bs + i));
                eng.process (L.data(), R.data(), bs, ctx);
                const float o = eng.getModOffset (0, 0);
                lo = std::min (lo, o); hi = std::max (hi, o);
                if (prev < 0 && o >= 0) ++crossings;
                prev = o;
                for (int i = 0; i < bs; ++i) if (! std::isfinite (L[i])) { ++failures; break; }
            }
            const bool ok = lo < -0.45f && hi > 0.45f && crossings >= 1 && crossings <= 2 && eng.getModOffset (0, 1) == 0.0f;
            std::printf ("mod LFO: offset %.3f..%.3f, %d upward crossings in 1 s %s\n", lo, hi, crossings, ok ? "OK" : "<-- FAIL");
            if (! ok) ++failures;
            // switching it off clears the offsets
            m.source = Engine::ModOff;
            eng.process (L.data(), R.data(), bs, ctx);
            if (eng.getModOffset (0, 0) != 0.0f) { std::printf ("mod off: offset not cleared <-- FAIL\n"); ++failures; }
        }
        // (b) synced: a 1/4 LFO saw is locked to the song position; steps follow the bar
        {
            Params P; Engine eng; const int chain[kNumSlots] = { FxEq, 0, 0, 0, 0, 0, 0, 0 };
            setup (P, eng, chain);
            auto& m = eng.mods[1];
            m.source = Engine::ModLfo; m.shape = 3; m.sync = 4; m.tSlot[0] = 0; m.tKnob[0] = 2; m.depth[0] = 1.0f;     // sync 4 = "1/4"
            auto& st = eng.mods[2];
            st.source = Engine::ModSteps; st.sync = 7;   // 1/8 steps: a cycle of 8 is one bar of 4/4
            for (int k = 0; k < 8; ++k) st.steps[k] = float (k) / 7.0f;
            std::vector<float> L (bs, 0.0f), R (bs, 0.0f); Context ctx; ctx.sampleRate = sr; ctx.bpm = 120; ctx.playing = true;
            ctx.ppq = 10.25;   // a quarter of the way through a beat -> the saw is at -0.5
            eng.process (L.data(), R.data(), 64, ctx);
            const float saw = eng.getModValue (1);
            // let the step glide settle at a known position: beat 1.5 of bar -> 1/8 step 3
            ctx.ppq = 41.5;
            for (int r = 0; r < 20; ++r) eng.process (L.data(), R.data(), 64, ctx);
            const float step = eng.getModValue (2);
            const bool ok = std::fabs (saw - (-0.5f)) < 0.01f && std::fabs (step - 3.0f / 7.0f) < 0.02f;
            std::printf ("mod sync: saw at ppq 10.25 = %.3f (want -0.5), step at ppq 41.5 = %.3f (want %.3f) %s\n", saw, step, 3.0f / 7.0f, ok ? "OK" : "<-- FAIL");
            if (! ok) ++failures;
        }
        // (c) envelope follower: rises with playing, falls in silence
        {
            Params P; Engine eng; const int chain[kNumSlots] = { FxAutoWah, 0, 0, 0, 0, 0, 0, 0 };
            setup (P, eng, chain);
            auto& m = eng.mods[3];
            m.source = Engine::ModEnvelope; m.attackMs = 5; m.releaseMs = 100; m.sens = 0.5f; m.tSlot[0] = 0; m.tKnob[0] = 0; m.depth[0] = 1.0f;
            std::vector<float> L (bs), R (bs); Context ctx; ctx.sampleRate = sr;
            float loud = 0, quiet = 1;
            for (int b = 0; b < int (sr * 0.5 / bs); ++b)
            {
                for (int i = 0; i < bs; ++i) L[i] = R[i] = 0.5f * std::sin (0.06f * float (b * bs + i));
                eng.process (L.data(), R.data(), bs, ctx);
            }
            loud = eng.getModValue (3);
            for (int b = 0; b < int (sr * 1.0 / bs); ++b) { std::fill (L.begin(), L.end(), 0.0f); std::fill (R.begin(), R.end(), 0.0f); eng.process (L.data(), R.data(), bs, ctx); }
            quiet = eng.getModValue (3);
            const bool ok = loud > 0.7f && quiet < 0.02f;
            std::printf ("mod envelope: playing %.3f, silence %.3f %s\n", loud, quiet, ok ? "OK" : "<-- FAIL");
            if (! ok) ++failures;
        }
        // (d) random everything: all four modulators on random knobs of a full chain, deep, fast; must stay finite and sane
        {
            Rng rng (4242);
            float worst = 0;
            for (int trial = 0; trial < 8; ++trial)
            {
                Params P; Engine eng; int chain[kNumSlots];
                for (int s = 0; s < kNumSlots; ++s) chain[s] = 1 + int (rng.uni() * float (NumEffectTypes - 2));
                for (int s = 0; s < kNumSlots; ++s) if (chain[s] == FxNam || chain[s] == FxCabIR) chain[s] = FxChorus;
                setup (P, eng, chain);
                for (int mi = 0; mi < Engine::kNumMods; ++mi)
                {
                    auto& m = eng.mods[mi];
                    m.source = 1 + int (rng.uni() * 3.99f); m.shape = int (rng.uni() * 4.99f); m.sync = rng.uni() < 0.5f ? 0 : 1 + int (rng.uni() * 11.99f);
                    m.rateHz = 0.1f + rng.uni() * 20.0f; m.attackMs = 1 + rng.uni() * 50; m.releaseMs = 10 + rng.uni() * 500; m.sens = rng.uni();
                    for (int k = 0; k < 8; ++k) m.steps[k] = rng.uni();
                    for (int t = 0; t < Engine::kModTargets; ++t) { m.tSlot[t] = int (rng.uni() * 7.99f); m.tKnob[t] = int (rng.uni() * 7.99f); m.depth[t] = rng.bi(); }
                }
                std::vector<float> L (bs), R (bs); int64_t t = 0; Context ctx; ctx.sampleRate = sr; ctx.bpm = 140; ctx.playing = trial % 2 == 0;
                for (int b = 0; b < int (sr * 3 / bs); ++b)
                {
                    signal (L.data(), R.data(), bs, t, rng, sr);
                    eng.process (L.data(), R.data(), bs, ctx);
                    ctx.ppq += bs * ctx.bpm / 60.0 / sr;
                    for (int i = 0; i < bs; ++i)
                    {
                        if (! std::isfinite (L[i]) || ! std::isfinite (R[i])) { std::printf ("  NaN with modulation, trial %d\n", trial); ++failures; b = 1 << 30; break; }
                        worst = std::max (worst, std::max (std::fabs (L[i]), std::fabs (R[i])));
                    }
                }
            }
            std::printf ("mod random chains: peak %.2f %s\n", worst, worst < 32.0f ? "OK" : "<-- FAIL");
            if (worst >= 32.0f) ++failures;
        }
    }


    // ---------- 6. Looper: tracks, layers, quantize, sync, DAW transport, x2 / half, transfers, memory full ----------
    {
        using namespace oc::loop;
        int lf = 0;
        auto check = [&] (bool ok, const char* what) { std::printf ("  looper %-58s %s\n", what, ok ? "OK" : "<-- FAIL"); if (! ok) ++lf; };
        struct Rig
        {
            std::unique_ptr<Effect> fx; float v[kParamsPerSlot] = { 0, 100, 100, 1, 0, 0, 0, 0 }; float ext[64] = {};
            Context ctx; double sr; int bs; int64_t t = 0; std::vector<float> L, R;
            Rig (double s, int b) : sr (s), bs (b), L ((size_t) b), R ((size_t) b)
            { fx = createEffect (FxLooper); fx->prepare (sr, bs); fx->ext = ext; ctx.sampleRate = sr; ctx.bpm = 120; }
            // runs whole blocks; returns the output of the last block in L / R; in(t) gives the input
            double run (double seconds, const std::function<float (int64_t)>& in, bool advanceBeats = true, double* outRms = nullptr)
            {
                const int blocks = std::max (1, (int) std::lround (seconds * sr / bs));
                double acc = 0; long cnt = 0;
                for (int b = 0; b < blocks; ++b)
                {
                    for (int i = 0; i < bs; ++i) { const float x = in (t + i); L[(size_t) i] = x; R[(size_t) i] = x; }
                    fx->process (L.data(), R.data(), bs, v, ctx);
                    for (int i = 0; i < bs; ++i) { acc += L[(size_t) i] * L[(size_t) i]; ++cnt; }
                    t += bs;
                    if (advanceBeats) ctx.beatPos += bs * ctx.bpm / 60.0 / sr;
                }
                if (outRms) *outRms = std::sqrt (acc / std::max (1L, cnt));
                return double (blocks) * bs / sr;
            }
            float st (int k) const { return fx->statusX[k]; }
            float ts (int tr, int k) const { return fx->statusX[trackStatus (tr, k)]; }
            void cmd (int code, int tr = -1) { fx->command (command (code, tr)); }
        };
        auto sine = [] (double hz, float amp, double sr) { return [=] (int64_t t) { return amp * (float) std::sin (k2Pi * hz * double (t) / sr); }; };
        auto silence = [] (int64_t) { return 0.0f; };
        const int lbs = 128;

        // a. record / close / play back; memory size
        {
            Rig r (sr, lbs);
            check (r.st (StMemSeconds) > 400.0f, "pool holds over 6.5 minutes at 48 kHz");
            r.cmd (CmdMain); r.run (1.0, sine (220, 0.3f, sr));
            check ((int) r.ts (0, TsState) == Recording, "records on the first press");
            r.cmd (CmdMain); r.run (0.01, silence);
            check ((int) r.ts (0, TsState) == Playing && std::fabs (r.ts (0, TsLen) - 1.0f) < 0.01f, "closes into Play, 1.0 s long");
            double rms = 0; r.run (1.0, silence, true, &rms);
            check (std::fabs (rms - 0.3 / std::sqrt (2.0)) < 0.02, "plays the take back at its level");
        }
        // b. layers: three overdubs, undo twice, redo once, a new dub clears redo
        {
            Rig r (sr, lbs);
            r.cmd (CmdMain); r.run (1.0, sine (110, 0.2f, sr)); r.cmd (CmdMain); r.run (0.01, silence);
            const double len = r.ts (0, TsLen);
            double base = 0; r.run (len, silence, true, &base);
            const double hz[3] = { 330, 550, 770 };
            double after[3] = {};
            for (int k = 0; k < 3; ++k)
            {
                r.cmd (CmdMain); r.run (len, sine (hz[k], 0.2f, sr)); r.cmd (CmdMain);
                r.run (len, silence, true, &after[k]);
            }
            check ((int) r.ts (0, TsUndo) == 3 && after[2] > after[1] && after[1] > after[0] && after[0] > base, "three overdubs make three layers");
            r.cmd (CmdUndo); r.cmd (CmdUndo); double u = 0; r.run (len, silence, true, &u);
            check ((int) r.ts (0, TsUndo) == 1 && (int) r.ts (0, TsRedo) == 2 && std::fabs (u - after[0]) < 0.01, "undo twice: back to the first overdub");
            r.cmd (CmdRedo); double rd = 0; r.run (len, silence, true, &rd);
            check ((int) r.ts (0, TsUndo) == 2 && (int) r.ts (0, TsRedo) == 1 && std::fabs (rd - after[1]) < 0.01, "redo: second overdub is back");
            r.cmd (CmdMain); r.run (0.3, sine (990, 0.2f, sr)); r.cmd (CmdMain); r.run (0.01, silence);
            check ((int) r.ts (0, TsUndo) == 3 && (int) r.ts (0, TsRedo) == 0, "a new overdub replaces the redo steps");
            r.cmd (CmdMain); r.cmd (CmdMain); r.run (0.01, silence);
            check ((int) r.ts (0, TsUndo) == 3, "an overdub with nothing in it is no undo step");
            for (int k = 0; k < 3; ++k) r.cmd (CmdUndo);
            double b2 = 0; r.run (len, silence, true, &b2);
            check ((int) r.ts (0, TsUndo) == 0 && std::fabs (b2 - base) < 0.01, "undo all the way back to the first take");
        }
        // b2. a bad input sample (NaN / infinity / huge) is not kept in the loop, and dubs never run away
        {
            Rig r (sr, lbs);
            auto nasty = [&] (int64_t t) { if (t % 4999 == 17) return std::numeric_limits<float>::quiet_NaN(); if (t % 7919 == 5) return 1.0e30f; return 0.3f * (float) std::sin (k2Pi * 220.0 * double (t) / sr); };
            r.cmd (CmdMain); r.run (1.0, nasty); r.cmd (CmdMain); r.run (0.01, silence);
            for (int k = 0; k < 4; ++k) { r.cmd (CmdMain); r.run (1.0, nasty); r.cmd (CmdMain); r.run (0.01, silence); }
            bool fin = true; float pk = 0;
            for (int k = 0; k < (int) (1.0 * sr / lbs); ++k)
            {
                r.run ((double) lbs / sr, silence);
                for (int i = 0; i < lbs; ++i) { fin &= std::isfinite (r.L[(size_t) i]) && std::isfinite (r.R[(size_t) i]); pk = std::max (pk, std::fabs (r.L[(size_t) i])); }
            }
            std::printf ("  looper   after bad input and 4 dubs: peak %.2f\n", pk);
            check (fin && pk < 3.0f, "bad input samples never stay in the loop");
        }
        // c. quantize to the bar (120 bpm, 4/4: a bar is 2 s), late presses forgiven
        {
            Rig r (sr, lbs); r.ext[OptQuant] = 2;
            r.run (0.25, silence);                                         // beat 0.5
            r.cmd (CmdMain); r.run (0.05, silence);
            check ((int) r.ts (0, TsState) == Armed && (int) r.ts (0, TsPending) == PendRec && r.ts (0, TsWait) > 1.5f, "waits for the next bar");
            r.run (1.75, sine (220, 0.3f, sr));                             // into bar 2 (beat 4)
            check ((int) r.ts (0, TsState) == Recording, "starts on the bar");
            r.run (2.45, sine (220, 0.3f, sr));                             // beat ~9.0: close waits for beat 12
            r.cmd (CmdMain); r.run (0.05, sine (220, 0.3f, sr));
            check ((int) r.ts (0, TsPending) == PendClose, "close waits for the bar line");
            r.run (2.0, silence);
            check ((int) r.ts (0, TsState) == Playing && std::fabs (r.ts (0, TsLen) - 4.0f) < 1.0e-4f && (int) r.ts (0, TsBeats) == 8, "loop is exactly two bars");
            // forgiven: a press 25 ms after the bar line counts as on it
            Rig q (sr, lbs); q.ext[OptQuant] = 2;
            q.ctx.beatPos = 3.99; q.cmd (CmdMain); q.run (2.03, sine (220, 0.3f, sr));   // starts on beat 4, now ~8.05
            q.cmd (CmdMain); q.run (0.01, silence);
            check ((int) q.ts (0, TsState) == Playing && std::fabs (q.ts (0, TsLen) - 2.0f) < 1.0e-4f, "a slightly late press closes on the bar it missed");
        }
        // d. tracks 2-4 follow the first loop: start on its downbeat, whole multiples of its length
        {
            Rig r (sr, lbs);
            r.cmd (CmdMain); r.run (0.8, sine (220, 0.3f, sr)); r.cmd (CmdMain); r.run (0.3, silence);
            const int mlen = (int) std::lround (r.ts (0, TsLen) * sr);
            r.cmd (CmdSelect, 1); r.cmd (CmdMain); r.run (0.05, silence);
            check ((int) r.st (StSelected) == 1 && (int) r.ts (1, TsState) == Armed && (int) r.ts (1, TsPending) == PendRec, "track 2 waits for the first loop's downbeat");
            r.run (0.6, sine (330, 0.3f, sr));
            check ((int) r.ts (1, TsState) == Recording && ((int) r.ts (1, TsFlags) & FlagSynced) != 0, "track 2 records, synced");
            r.run (0.8 * 2.3, sine (330, 0.3f, sr));
            r.cmd (CmdMain); r.run (1.0, silence);
            const int len2 = (int) std::lround (r.ts (1, TsLen) * sr);
            check ((int) r.ts (1, TsState) == Playing && std::abs (len2 - 3 * mlen) <= 1, "track 2 is exactly three first-loops long");
            // both play in step: master at its downbeat <=> track 2 at a multiple
            r.run (0.37, silence);
            const double p0 = r.ts (0, TsPos), p1 = r.ts (1, TsPos);
            const double ph1 = std::fmod (p1 * 3.0, 1.0);
            check (std::fabs (ph1 - p0) < 0.01 || std::fabs (std::fabs (ph1 - p0) - 1.0) < 0.01, "track 2 stays in step with track 1");
            // stop and play track 2: it comes back in step
            r.cmd (CmdStop, 1); r.run (0.2, silence); r.cmd (CmdPlay, 1); r.run (0.33, silence);
            const double q0 = r.ts (0, TsPos), q1 = std::fmod (r.ts (1, TsPos) * 3.0, 1.0);
            check ((int) r.ts (1, TsState) == Playing && (std::fabs (q1 - q0) < 0.01 || std::fabs (std::fabs (q1 - q0) - 1.0) < 0.01), "restarted track 2 rejoins in step");
            // single mode: playing one track stops the others
            r.ext[OptPlayMode] = 1; r.cmd (CmdStop, 1); r.run (0.1, silence);
            r.cmd (CmdPlay, 1); r.run (0.2, silence);
            check ((int) r.ts (0, TsState) == Stopped && (int) r.ts (1, TsState) == Playing, "single mode: one track at a time");
            r.cmd (CmdStopAll); r.run (0.1, silence);
            check ((int) r.ts (0, TsState) == Stopped && (int) r.ts (1, TsState) == Stopped, "stop all");
            r.cmd (CmdClearAll); r.run (0.01, silence);
            check ((int) r.ts (0, TsState) == Empty && (int) r.ts (1, TsState) == Empty && (int) r.st (StMaster) == -1, "clear all");
        }
        // e. x2 and half, speed, reverse, one-shot, stop modes
        {
            Rig r (sr, lbs);
            r.cmd (CmdMain); r.run (1.0, sine (220, 0.3f, sr)); r.cmd (CmdMain); r.run (0.05, silence);
            const float l0 = r.ts (0, TsLen);
            r.cmd (CmdDouble); r.run (0.3, silence);
            check (std::fabs (r.ts (0, TsLen) - 2.0f * l0) < 1.0e-4f, "x2 doubles the loop");
            r.cmd (CmdHalve); r.cmd (CmdHalve); r.run (0.05, silence);
            check (std::fabs (r.ts (0, TsLen) - 0.5f * l0) < 1.0e-3f, "half, twice");
            r.ext[trackOpt (0, TSpeed)] = -1; r.cmd (CmdRetrigger); r.run (0.1, silence);
            const float a = r.ts (0, TsPos); r.run (0.1, silence); const float b = r.ts (0, TsPos);
            check (std::fabs ((b - a) - 0.1f) < 0.01f, "half speed runs at half the rate");
            r.ext[trackOpt (0, TSpeed)] = 0; r.ext[trackOpt (0, TReverse)] = 1; r.run (0.05, silence);
            const float c = r.ts (0, TsPos); r.run (0.1, silence); const float d = r.ts (0, TsPos);
            check (std::fmod (c - d + 1.0f, 1.0f) > 0.15f && std::fmod (c - d + 1.0f, 1.0f) < 0.25f, "reverse runs backwards");
            r.ext[trackOpt (0, TReverse)] = 0; r.ext[trackOpt (0, TOneShot)] = 1; r.run (0.6, silence);
            check ((int) r.ts (0, TsState) == Stopped, "one-shot stops at the end");
            r.ext[trackOpt (0, TOneShot)] = 0;
            r.ext[OptStopMode] = 1; r.ext[OptFadeSec] = 0.5f; r.cmd (CmdPlay); r.run (0.2, silence); r.cmd (CmdStop); r.run (0.3, silence);
            check ((int) r.ts (0, TsState) == Playing && ((int) r.ts (0, TsFlags) & FlagStopping) != 0, "fade out takes its time");
            r.run (0.3, silence);
            check ((int) r.ts (0, TsState) == Stopped, "then stops");
            r.ext[OptStopMode] = 2; r.cmd (CmdPlay); r.run (0.1, silence); r.cmd (CmdStop); r.run (0.4, silence);
            check ((int) r.ts (0, TsState) == Stopped, "tape stop");
            r.ext[OptStopMode] = 3; r.ext[OptStartMode] = 2; r.cmd (CmdPlay); r.run (0.1, silence); r.cmd (CmdStop); r.run (0.1, silence);
            check ((int) r.ts (0, TsState) == Playing && (int) r.ts (0, TsPending) == PendStop, "stop at the loop's end waits");
            r.run (0.6, silence);
            check ((int) r.ts (0, TsState) == Stopped, "and stops there");
        }
        // f. save / load a track as audio (transfers)
        {
            Rig r (sr, lbs);
            r.cmd (CmdMain); r.run (0.5, sine (440, 0.25f, sr)); r.cmd (CmdMain); r.run (0.01, silence);
            AudioTransfer ex; ex.track = 0; ex.ch[0].resize (48000); ex.ch[1].resize (48000);
            int res = 0; for (int k = 0; k < 100 && res == 0; ++k) res = r.fx->transfer (ex);
            bool same = res == 1 && ex.frames == (int) std::lround (r.ts (0, TsLen) * sr);
            for (int f = 400; f < ex.frames - 400 && same; f += 97) same = std::fabs (ex.ch[0][(size_t) f] - 0.25f * (float) std::sin (k2Pi * 440.0 * f / sr)) < 1.0e-4f;
            check (same, "export gives the take back sample for sample");
            AudioTransfer im; im.track = 2; im.import = true; im.ch[0] = ex.ch[0]; im.ch[1] = ex.ch[1]; im.ch[0].resize ((size_t) ex.frames); im.ch[1].resize ((size_t) ex.frames);
            res = 0; for (int k = 0; k < 100 && res == 0; ++k) res = r.fx->transfer (im);
            r.run (0.01, silence);
            check (res == 1 && (int) r.ts (2, TsState) == Stopped && std::fabs (r.ts (2, TsLen) - r.ts (0, TsLen)) < 1.0e-4f, "import fills track 3 (stopped)");
            AudioTransfer bad; bad.track = 3; bad.ch[0].resize (10); bad.ch[1].resize (10);
            check (r.fx->transfer (bad) == -1, "exporting an empty track fails cleanly");
        }
        // g. DAW transport: stop with it, start again in the right place after a jump
        {
            Rig r (sr, lbs); r.ext[OptTransport] = 1; r.ext[OptQuant] = 2; r.ctx.playing = true;
            r.cmd (CmdMain); r.run (0.05, silence);                          // beat 0.1: forgiven -> starts at beat 0
            r.run (1.9, sine (220, 0.3f, sr)); r.cmd (CmdMain); r.run (0.2, silence);   // closes on beat 4
            check ((int) r.ts (0, TsState) == Playing && std::fabs (r.ts (0, TsLen) - 2.0f) < 0.01f && ((int) r.ts (0, TsFlags) & FlagLocked) != 0, "a bar recorded with the DAW playing is locked to it");
            r.ctx.playing = false; r.run (0.1, silence, false);
            check ((int) r.ts (0, TsState) == Stopped, "stops with the DAW");
            r.ctx.beatPos = 33.0; r.ctx.playing = true; r.run (0.01, silence);
            check ((int) r.ts (0, TsState) == Playing && std::fabs (r.ts (0, TsPos) - 0.25f) < 0.02f, "starts again where the DAW's bar says (beat 1 of 4)");
            r.ctx.beatPos = 42.0; r.run (0.01, silence);
            check (std::fabs (r.ts (0, TsPos) - 0.5f) < 0.02f, "follows a jump in the DAW");
        }
        // h. footswitch: hold 1 s undoes the last layer (not the overdub the press itself began)
        {
            Rig r (sr, lbs);
            auto pedal = [&] (bool down) { r.v[6] = down ? 1.0f : 0.0f; };
            pedal (true); r.run (0.05, silence); pedal (false); r.run (1.0, sine (220, 0.3f, sr));
            pedal (true); r.run (0.05, silence); pedal (false); r.run (0.6, silence);   // closed
            pedal (true); r.run (0.05, silence); pedal (false); r.run (1.0, sine (330, 0.3f, sr));   // dub
            pedal (true); r.run (0.05, silence); pedal (false); r.run (0.6, silence);   // end dub
            check ((int) r.ts (0, TsUndo) == 1, "pedal: record, close, overdub");
            pedal (true); r.run (1.3, silence); pedal (false); r.run (0.1, silence);
            check ((int) r.ts (0, TsUndo) == 0 && (int) r.ts (0, TsRedo) == 1 && (int) r.ts (0, TsState) == Playing, "hold 1 s: the overdub is undone");
            pedal (true); r.run (0.05, silence); pedal (false); r.run (0.1, silence);
            pedal (true); r.run (0.05, silence); pedal (false); r.run (0.3, silence);
            check ((int) r.ts (0, TsState) == Stopped || (int) r.ts (0, TsFlags) & FlagStopping, "double tap stops");
            pedal (true); r.run (3.3, silence); pedal (false); r.run (0.05, silence);
            check ((int) r.ts (0, TsState) == Empty, "hold 3 s clears the track");
        }
        // i. memory full: recording closes itself, overdubs and x2 keep working without undo, nothing breaks
        {
            Rig r (44100.0, 512);
            const double total = r.st (StMemSeconds);
            r.cmd (CmdMain); r.run (total + 2.0, sine (100, 0.2f, 44100.0));
            std::printf ("  (memory %.1f s, loop %.1f s, used %.4f, state %d)\n", total, r.ts (0, TsLen), r.st (StMemUsed), (int) r.ts (0, TsState));
            check ((int) r.ts (0, TsState) == Playing && r.ts (0, TsLen) > total - 0.2f && r.st (StMemUsed) > 0.999f, "recording stops when the memory is full");
            r.cmd (CmdMain); r.run (2.0, sine (300, 0.2f, 44100.0)); r.cmd (CmdMain); r.cmd (CmdDouble); r.cmd (CmdSelect, 1); r.cmd (CmdMain);
            double rms = 0; r.run (1.0, silence, true, &rms);
            std::printf ("  (rms %.3f, track 2 state %d)\n", rms, (int) r.ts (1, TsState));
            check (std::isfinite (rms) && rms > 0.05 && (int) r.ts (1, TsState) != Recording, "overdub, x2 and another track at full memory are safe");
            r.cmd (CmdClear, 0); r.run (0.1, silence);
            check (r.st (StMemUsed) < 0.01f, "clearing gives the memory back");
        }
        // j. through the engine: commands keep their order, settings and read-outs reach the UI
        {
            Params P; Engine eng;
            for (int s = 0; s < kNumSlots; ++s)
            {
                P.type[s] = s == 0 ? float (FxLooper) : 0.0f; P.byp[s] = 0; P.mix[s] = 100; P.lvl[s] = 0;
                const auto& info = getInfo (s == 0 ? FxLooper : 0);
                for (int k = 0; k < kParamsPerSlot; ++k) P.p[s][k] = info.params[k].name ? paramToNorm (info.params[k], info.params[k].def) : 0.0f;
                SlotParamRefs rf; rf.type = &P.type[s]; rf.bypass = &P.byp[s]; rf.mix = &P.mix[s]; rf.level = &P.lvl[s];
                for (int k = 0; k < kParamsPerSlot; ++k) rf.p[k] = &P.p[s][k];
                eng.setSlotParams (s, rf);
            }
            eng.setGlobalParams (&P.in, &P.out, &P.gmix);
            eng.prepare (sr, 256);
            std::vector<float> L (256, 0.1f), R (256, 0.1f); Context ctx; ctx.sampleRate = sr;
            eng.sendCommand (0, command (CmdSelect, 2)); eng.sendCommand (0, command (CmdMain)); eng.setSlotExt (0, OptStopMode, 1.0f);
            for (int b = 0; b < 200; ++b) { std::fill (L.begin(), L.end(), 0.1f); std::fill (R.begin(), R.end(), 0.1f); eng.process (L.data(), R.data(), 256, ctx); }
            check ((int) eng.getSlotStatusX (0, StSelected) == 2 && (int) eng.getSlotStatusX (0, trackStatus (2, TsState)) == Recording && (int) eng.getSlotStatus (0, 0) == Recording,
                   "engine: commands in order, read-outs for the UI");
            AudioTransfer x; x.track = 2; x.ch[0].resize (sr * 2); x.ch[1].resize (sr * 2);
            eng.sendCommand (0, command (CmdMain));
            for (int b = 0; b < 4; ++b) eng.process (L.data(), R.data(), 256, ctx);
            const bool posted = eng.postTransfer (0, &x);
            for (int b = 0; b < 50 && x.state.load() < 2; ++b) eng.process (L.data(), R.data(), 256, ctx);
            check (posted && x.state.load() == 2 && x.frames > 0, "engine: transfer finishes on the audio thread");
        }
        std::printf ("looper: %s\n", lf ? "FAILED" : "all OK");
        failures += lf;
    }

    // ---------- 7. Tone Match: analyser, learning, the EQ lands on the reference ----------
    {
        using namespace oc::match;
        int mf = 0;
        auto check = [&] (bool ok, const char* what) { std::printf ("  match %-59s %s\n", what, ok ? "OK" : "<-- FAIL"); if (! ok) ++mf; };
        const int mbs = 256;
        // a. the analyser puts a sine in its band
        {
            Analyzer an; an.prepare (sr);
            std::vector<float> x (48000);
            for (size_t i = 0; i < x.size(); ++i) x[i] = 0.3f * (float) std::sin (k2Pi * 1000.0 * double (i) / sr);
            an.push (x.data(), (int) x.size());
            float c[kBands]; an.curve (c);
            check (std::max_element (c, c + kBands) - c == 16 && c[16] - c[13] > 30.0f && c[16] - c[19] > 30.0f, "analyser: a 1 kHz sine lands in the 1 kHz band");
            Analyzer q; q.prepare (sr);
            std::vector<float> z (48000, 0.0f);
            q.push (z.data(), (int) z.size());
            check (q.frames() == 0, "analyser: silence is skipped");
        }
        struct MRig
        {
            std::unique_ptr<Effect> fx; float v[kParamsPerSlot] = { 100, 0, 30, 16000, 24, 0, 0, 0 }; float ext[128] = {};
            Context ctx; Rng rng; std::vector<float> L, R; int bs;
            explicit MRig (double sr, int b) : L ((size_t) b), R ((size_t) b), bs (b)
            { fx = createEffect (FxToneMatch); fx->prepare (sr, b); fx->ext = ext; ctx.sampleRate = sr; }
            // white noise through an optional filter, for some seconds; out = analyser of the output
            void run (double seconds, double sr, Biquad* f1, Biquad* f2, Analyzer* out = nullptr, float amp = 0.1f)
            {
                const int blocks = (int) (seconds * sr / bs);
                for (int b = 0; b < blocks; ++b)
                {
                    for (int i = 0; i < bs; ++i)
                    {
                        float x = amp * rng.bi();
                        if (f1) x = f1->tick (x, 0);
                        if (f2) x = f2->tick (x, 0);
                        L[(size_t) i] = R[(size_t) i] = x;
                    }
                    fx->process (L.data(), R.data(), bs, v, ctx);
                    if (out) out->push (L.data(), bs);
                }
            }
            float st (int k) const { return fx->statusX[k]; }
        };
        // b. learn a reference (noise through a "tone": +8 dB at 2 kHz, -6 dB low shelf), then plain noise as my tone
        {
            MRig r (sr, mbs);
            Biquad pk, sh; pk.set (Biquad::Peak, 2000.0f, 1.0f, 8.0f, sr); sh.set (Biquad::LowShelf, 200.0f, 0.7f, -6.0f, sr);
            r.fx->command (CmdLearnRef);
            r.run (1.0, sr, &pk, &sh);
            check ((int) r.st (StLearning) == 2 && r.st (StSeconds) > 0.5f, "learning the reference counts the seconds played");
            r.run (13.0, sr, &pk, &sh);
            check ((int) r.st (StLearning) == 0 && (int) r.st (StSerial) == 1 && (int) r.st (StTarget) == 2, "learning stops by itself after about 12 s");
            for (int b = 0; b < kBands; ++b) r.ext[ExtBase + ExtRef + b] = r.st (StLearned + b);
            r.fx->command (CmdLearnMine);
            r.run (4.0, sr, nullptr, nullptr);
            r.run (4.0, sr, nullptr, nullptr, nullptr, 0.0f);          // silence doesn't count
            check ((int) r.st (StLearning) == 1 && r.st (StSeconds) < 4.6f, "quiet parts are not learned");
            r.run (6.0, sr, nullptr, nullptr);                           // about 10 s played in all
            r.fx->command (CmdFinish);
            r.run (0.1, sr, nullptr, nullptr);
            check ((int) r.st (StSerial) == 2 && (int) r.st (StTarget) == 1, "Finish ends learning early");
            for (int b = 0; b < kBands; ++b) r.ext[ExtBase + ExtMine + b] = r.st (StLearned + b);
            // no curve is used until both exist
            r.ext[ExtBase + ExtHasRef] = 1;
            r.run (0.5, sr, nullptr, nullptr);
            check (r.st (StActive) < 0.5f, "nothing changes with only a reference");
            r.ext[ExtBase + ExtHasMine] = 1;
            r.run (1.0, sr, nullptr, nullptr);
            Analyzer outA, refA; outA.prepare (sr); refA.prepare (sr);
            r.run (16.0, sr, nullptr, nullptr, &outA);
            {
                // what the reference really is, measured the same way
                Rng g2; std::vector<float> x ((size_t) sr * 16);
                Biquad pk2 = pk, sh2 = sh; pk2.reset(); sh2.reset();
                for (auto& y : x) y = sh2.tick (pk2.tick (0.1f * g2.bi(), 0), 0);
                refA.push (x.data(), (int) x.size());
            }
            float o[kBands], rf[kBands]; outA.curve (o); refA.curve (rf);
            double mo = 0, mr = 0; int n = 0;
            for (int b = 0; b < kBands; ++b) if (bandHz (b) >= 40.0f && bandHz (b) <= 12000.0f) { mo += o[b]; mr += rf[b]; ++n; }
            float worst = 0.0f;
            for (int b = 0; b < kBands; ++b) if (bandHz (b) >= 40.0f && bandHz (b) <= 12000.0f) worst = std::max (worst, std::abs ((o[b] - float (mo / n)) - (rf[b] - float (mr / n))));
            std::printf ("  match   worst band error after matching: %.2f dB\n", worst);
            check (worst < 1.5f, "the matched sound lands within 1.5 dB of the reference");
            check (r.st (StActive) > 0.5f && r.st (StCorr + 19) > 5.0f, "the curve shows a boost near 2 kHz");
            // Amount 0 = untouched
            r.v[0] = 0;
            r.run (1.0, sr, nullptr, nullptr);
            std::vector<float> in (mbs);
            for (int i = 0; i < mbs; ++i) { in[(size_t) i] = 0.1f * r.rng.bi(); r.L[(size_t) i] = r.R[(size_t) i] = in[(size_t) i]; }
            r.fx->process (r.L.data(), r.R.data(), mbs, r.v, r.ctx);
            bool same = true; for (int i = 0; i < mbs; ++i) same &= r.L[(size_t) i] == in[(size_t) i];
            check (same, "Amount 0 leaves the sound untouched");
            r.v[5] = 6.0f;
            r.run (0.5, sr, nullptr, nullptr);
            for (int i = 0; i < mbs; ++i) r.L[(size_t) i] = r.R[(size_t) i] = 0.1f;
            r.fx->process (r.L.data(), r.R.data(), mbs, r.v, r.ctx);
            check (std::abs (r.L[mbs - 1] - 0.1f * 1.99526f) < 1.0e-3f, "Output +6 dB doubles the level");
            r.fx->command (CmdLearnMine); r.run (0.5, sr, nullptr, nullptr); r.fx->command (CmdCancel); r.run (0.1, sr, nullptr, nullptr);
            check ((int) r.st (StLearning) == 0 && (int) r.st (StSerial) == 2, "Cancel learns nothing");
        }
        // c. at 44.1 and 96 kHz too; nothing blows up with extreme curves
        for (double rate : { 44100.0, 96000.0 })
        {
            MRig r (rate, 512);
            for (int b = 0; b < kBands; ++b) { r.ext[ExtBase + ExtRef + b] = (b % 2) ? 40.0f : -40.0f; r.ext[ExtBase + ExtMine + b] = 0.0f; }
            r.ext[ExtBase + ExtHasRef] = r.ext[ExtBase + ExtHasMine] = 1;
            r.v[2] = 20; r.v[3] = 20000; r.v[4] = 24;
            Analyzer a; a.prepare (rate);
            r.run (2.0, rate, nullptr, nullptr, &a);
            bool fin = true; for (int i = 0; i < 512; ++i) fin &= std::isfinite (r.L[(size_t) i]) && std::abs (r.L[(size_t) i]) < 100.0f;
            check (fin, rate < 50000 ? "44.1 kHz: a wild curve stays stable" : "96 kHz: a wild curve stays stable");
        }
        // d. through the engine: settings in the high ext range, read-outs back
        {
            Engine eng; Params P;
            for (int s = 0; s < kNumSlots; ++s)
            {
                P.type[s] = s == 0 ? float (FxToneMatch) : 0.0f; P.byp[s] = 0; P.mix[s] = 100; P.lvl[s] = 0;
                const auto& info = getInfo (s == 0 ? FxToneMatch : 0);
                for (int k = 0; k < kParamsPerSlot; ++k) P.p[s][k] = info.params[k].name ? paramToNorm (info.params[k], info.params[k].def) : 0.0f;
                SlotParamRefs rf; rf.type = &P.type[s]; rf.bypass = &P.byp[s]; rf.mix = &P.mix[s]; rf.level = &P.lvl[s];
                for (int k = 0; k < kParamsPerSlot; ++k) rf.p[k] = &P.p[s][k];
                eng.setSlotParams (s, rf);
            }
            eng.setGlobalParams (&P.in, &P.out, &P.gmix);
            eng.prepare (sr, 256);
            for (int b = 0; b < kBands; ++b) { eng.setSlotExt (0, ExtBase + ExtRef + b, b == 20 ? 6.0f : 0.0f); eng.setSlotExt (0, ExtBase + ExtMine + b, 0.0f); }
            eng.setSlotExt (0, ExtBase + ExtHasRef, 1); eng.setSlotExt (0, ExtBase + ExtHasMine, 1);
            std::vector<float> L (256), R (256); Context ctx; ctx.sampleRate = sr; Rng g;
            for (int b = 0; b < 100; ++b) { for (int i = 0; i < 256; ++i) L[(size_t) i] = R[(size_t) i] = 0.1f * g.bi(); eng.process (L.data(), R.data(), 256, ctx); }
            check (eng.getSlotStatusX (0, StActive) > 0.5f && eng.getSlotStatusX (0, StCorr + 20) > 3.0f, "engine: curves in, the EQ and its read-outs out");
        }
        std::printf ("tone match: %s\n", mf ? "FAILED" : "all OK");
        failures += mf;
    }

    // ---------- 8. Mic & Room: mic types, position, distance, blend, room ----------
    {
        using namespace oc::match;
        int rf = 0;
        auto check = [&] (bool ok, const char* what) { std::printf ("  mic %-61s %s\n", what, ok ? "OK" : "<-- FAIL"); if (! ok) ++rf; };
        // noise through the effect with these knobs; returns the band spectrum (dB) of the output
        auto measure = [&] (std::array<float, 8> v, double rate, float* out, float* rmsOut = nullptr)
        {
            auto fx = createEffect (FxMicRoom); fx->prepare (rate, 256);
            Analyzer a; a.prepare (rate); Rng g; std::vector<float> L (256), R (256); Context ctx; ctx.sampleRate = rate;
            double acc = 0; long cnt = 0;
            for (int b = 0; b < (int) (4.0 * rate / 256); ++b)
            {
                for (int i = 0; i < 256; ++i) L[(size_t) i] = R[(size_t) i] = 0.1f * g.bi();
                fx->process (L.data(), R.data(), 256, v.data(), ctx);
                if (b > 20) { a.push (L.data(), 256); for (float x : L) { acc += x * x; ++cnt; } }
            }
            a.curve (out);
            if (rmsOut) *rmsOut = (float) std::sqrt (acc / cnt);
        };
        auto bandsDb = [] (const float* c, float lo, float hi) { double p = 0; for (int b = 0; b < kBands; ++b) if (bandHz (b) >= lo && bandHz (b) <= hi) p += std::pow (10.0, c[b] / 10.0); return 10.0 * std::log10 (p + 1e-30); };
        float a[kBands], b2[kBands]; float r1 = 0;
        measure ({ 0, 0, 3, 0, 60, 50, 0, 40 }, sr, a, &r1);
        measure ({ 0, 100, 3, 0, 60, 50, 0, 40 }, sr, b2);
        std::printf ("  mic   above 4 kHz: cap %.1f dB, edge %.1f dB\n", bandsDb (a, 4000, 16000), bandsDb (b2, 4000, 16000));
        check (bandsDb (a, 4000, 16000) - bandsDb (b2, 4000, 16000) > 8.0, "the edge of the speaker is darker than the cap");
        {
            // the guitar range (200 Hz - 3 kHz) keeps about its level
            Analyzer in; in.prepare (sr); Rng g; std::vector<float> x ((size_t) sr * 4); for (auto& y : x) y = 0.1f * g.bi(); in.push (x.data(), (int) x.size());
            float ci[kBands]; in.curve (ci);
            const double d = bandsDb (a, 200, 3000) - bandsDb (ci, 200, 3000);
            std::printf ("  mic   level change 200 Hz - 3 kHz: %+.1f dB (whole band %+.1f dB)\n", d, 20.0 * std::log10 (r1 / 0.1));
            check (std::abs (d) < 3.0, "about the same level as the input in the guitar range");
        }
        measure ({ 0, 30, 1, 0, 60, 50, 0, 40 }, sr, a);
        measure ({ 0, 30, 30, 0, 60, 50, 0, 40 }, sr, b2);
        check (bandsDb (a, 60, 200) - bandsDb (b2, 60, 200) > 3.0, "close up has more bass (proximity effect)");
        measure ({ 3, 30, 3, 0, 60, 50, 0, 40 }, sr, a);
        measure ({ 2, 30, 3, 0, 60, 50, 0, 40 }, sr, b2);
        check (bandsDb (b2, 5000, 16000) - bandsDb (a, 5000, 16000) > 4.0, "a ribbon is darker than a condenser");
        // a second mic that's the same as the first changes nothing; blend moves between two different ones
        measure ({ 0, 30, 3, 0, 60, 100, 0, 40 }, sr, a);
        measure ({ 0, 30, 3, 1, 30, 100, 0, 40 }, sr, b2);
        float worst = 0; for (int k = 3; k < 28; ++k) worst = std::max (worst, std::abs (a[k] - b2[k]));
        check (worst < 0.2f, "Mic 2 = Mic 1 at the same spot sounds the same");
        measure ({ 0, 30, 3, 4, 30, 100, 0, 40 }, sr, b2);
        check (bandsDb (a, 5000, 16000) - bandsDb (b2, 5000, 16000) > 4.0, "Blend 100% is all Mic 2 (a ribbon)");
        // the room: an impulse rings on only when Room is up
        for (int on = 0; on < 2; ++on)
        {
            auto fx = createEffect (FxMicRoom); fx->prepare (sr, 256);
            std::array<float, 8> v { 0, 30, 3, 0, 60, 50, on ? 80.0f : 0.0f, 60 };
            std::vector<float> L (256), R (256); Context ctx; ctx.sampleRate = sr; double late = 0;
            for (int b = 0; b < (int) (0.6 * sr / 256); ++b)
            {
                std::fill (L.begin(), L.end(), 0.0f); std::fill (R.begin(), R.end(), 0.0f);
                if (b == 0) L[0] = R[0] = 1.0f;
                fx->process (L.data(), R.data(), 256, v.data(), ctx);
                if (b * 256 > sr * 0.12) for (float x : L) late += x * x;
            }
            const double lateDb = 10 * std::log10 (late + 1e-30);
            std::printf ("  mic   energy after 120 ms with Room %s: %.1f dB\n", on ? "80%" : "0", lateDb);
            check (on ? lateDb > -40.0 : lateDb < -100.0, on ? "Room adds reflections and a tail" : "Room 0 adds nothing");
        }
        for (double rate : { 44100.0, 96000.0, 192000.0 })
        {
            float c[kBands], rr = 0;
            measure ({ 3, 100, 30, 2, 0, 50, 100, 100 }, rate, c, &rr);
            check (std::isfinite (rr) && rr < 1.0f, rate < 50000 ? "44.1 kHz: stable at the extremes" : rate < 100000 ? "96 kHz: stable at the extremes" : "192 kHz: stable at the extremes");
        }
        std::printf ("mic & room: %s\n", rf ? "FAILED" : "all OK");
        failures += rf;
    }

    // ---------- 9. Smart pitch: in-key harmonies, capo / whammy ----------
    {
        int pf = 0;
        auto check = [&] (bool ok, const char* what) { std::printf ("  pitch %-59s %s\n", what, ok ? "OK" : "<-- FAIL"); if (! ok) ++pf; };
        // plays a sine through the effect and returns the output's frequency (rising zero crossings over the last second)
        auto freqOut = [&] (int type, std::array<float, 8> v, double hz, double rate = 48000.0) -> double
        {
            auto fx = createEffect (type); fx->prepare (rate, 256);
            std::vector<float> L (256), R (256); Context ctx; ctx.sampleRate = rate; int64_t t = 0;
            const int blocks = (int) (2.0 * rate / 256); int cross = 0; double first = -1, last = -1; float prev = 0;
            for (int b = 0; b < blocks; ++b)
            {
                for (int i = 0; i < 256; ++i, ++t) L[(size_t) i] = R[(size_t) i] = 0.3f * (float) std::sin (k2Pi * hz * double (t) / rate);
                fx->process (L.data(), R.data(), 256, v.data(), ctx);
                for (int i = 0; i < 256; ++i)
                {
                    const double ts = double (t - 256 + i) / rate;
                    if (ts > 1.0 && prev <= 0.0f && L[(size_t) i] > 0.0f) { if (first < 0) first = ts; last = ts; ++cross; }
                    prev = L[(size_t) i];
                }
            }
            return cross > 1 ? (cross - 1) / (last - first) : 0.0;
        };
        auto near = [] (double got, double want) { return std::abs (1200.0 * std::log2 (got / want)) < 25.0; };   // within 25 cents
        const double A3 = 220.0, Cs4 = 277.18, E4 = 329.63, B3 = 246.94, Ds4 = 311.13;
        // Smart Harmony in E major, a 3rd up, no dry
        const std::array<float, 8> eMaj3 { 4, 0, 7, 0, 100, 0, 0, 0 };
        double f = freqOut (FxHarmony, eMaj3, A3);  std::printf ("  pitch   E major, 3rd above A: %.1f Hz (want C# %.1f)\n", f, Cs4);
        check (near (f, Cs4), "E major: a 3rd above A is C# (major 3rd)");
        f = freqOut (FxHarmony, eMaj3, Cs4);        std::printf ("  pitch   E major, 3rd above C#: %.1f Hz (want E %.1f)\n", f, E4);
        check (near (f, E4), "E major: a 3rd above C# is E (minor 3rd)");
        f = freqOut (FxHarmony, eMaj3, B3);
        check (near (f, Ds4), "E major: a 3rd above B is D#");
        f = freqOut (FxHarmony, { 9, 1, 9, 0, 100, 0, 0, 0 }, A3);       // A minor, a 5th up from A: E
        check (near (f, E4), "A minor: a 5th above A is E");
        f = freqOut (FxHarmony, { 9, 6, 11, 0, 100, 0, 0, 0 }, A3);      // A minor pentatonic, octave up
        check (near (f, 440.0), "an octave up is an octave up in a pentatonic scale too");
        f = freqOut (FxHarmony, { 4, 0, 7, 0, 100, 0, 0, 0 }, A3, 96000.0);
        check (near (f, Cs4), "96 kHz: same harmony");
        f = freqOut (FxHarmony, { 4, 0, 0, 0, 100, 100, 100, 0 }, A3);   // voices off, dry only
        check (near (f, A3), "with both voices off only the dry plays");
        // Capo / Whammy
        f = freqOut (FxCapo, { -2, 0, 0, 0, 50, 50, 20000, 0 }, A3);
        check (near (f, 196.0), "Capo -2: A becomes G");
        f = freqOut (FxCapo, { 12, 0, 1, 100, 0, 50, 20000, 0 }, A3);
        check (near (f, 440.0), "Whammy, pedal toe down: up an octave");
        {
            auto fx = createEffect (FxCapo); fx->prepare (sr, 256);
            std::array<float, 8> v { 12, 0, 1, 0, 0, 50, 20000, 0 };
            std::vector<float> L (256), R (256), in (256); Context ctx; ctx.sampleRate = sr; Rng g; bool same = true;
            for (int b = 0; b < 40; ++b)
            {
                for (int i = 0; i < 256; ++i) in[(size_t) i] = L[(size_t) i] = R[(size_t) i] = 0.2f * g.bi();
                fx->process (L.data(), R.data(), 256, v.data(), ctx);
                if (b > 4) for (int i = 0; i < 256; ++i) same &= L[(size_t) i] == in[(size_t) i];
            }
            check (same, "Whammy, pedal heel down: the sound is untouched");
        }
        std::printf ("smart pitch: %s\n", pf ? "FAILED" : "all OK");
        failures += pf;
    }

    // ---------- 10. Practice tools: drum machine on the beat clock, slow-down / transpose player with A-B loop ----------
    {
        using namespace oc::practice;
        int qf = 0;
        auto check = [&] (bool ok, const char* what) { std::printf ("  practice %-56s %s\n", what, ok ? "OK" : "<-- FAIL"); if (! ok) ++qf; };
        {
            Drums d; d.prepare (sr);
            std::vector<float> L (256), R (256); double beat = 0; const double bpm = 120; bool firstHit = false, fin = true; float pk = 0;
            for (int b = 0; b < (int) (8.0 * sr / 256); ++b)        // 4 bars at 120 BPM
            {
                std::fill (L.begin(), L.end(), 0.0f); std::fill (R.begin(), R.end(), 0.0f);
                d.process (L.data(), R.data(), 256, beat, bpm, 4, 4, 0, 1.0f, false);
                if (b == 0) firstHit = d.hits >= 2 && std::abs (L[3]) > 0.0f;
                for (int i = 0; i < 256; ++i) { fin &= std::isfinite (L[(size_t) i]); pk = std::max (pk, std::abs (L[(size_t) i])); }
                beat += 256 * bpm / 60.0 / sr;
            }
            // Rock: per bar 3 kicks, 2 snares, 8 hats = 13 hits; 4 bars
            std::printf ("  practice   rock, 4 bars: %d hits, peak %.2f\n", d.hits, pk);
            check (firstHit && d.hits == 4 * 13, "Rock: every hit of 4 bars, starting on the first sample");
            check (fin && pk > 0.1f && pk < 1.5f, "drums are a sensible level");
            Drums f; f.prepare (sr); beat = 0;
            for (int b = 0; b < (int) (8.0 * sr / 256); ++b) { f.process (L.data(), R.data(), 256, beat, bpm, 4, 4, 0, 1.0f, true); beat += 256 * bpm / 60.0 / sr; }
            check (f.hits > d.hits, "fills add a roll every 4th bar");
            Drums s3; s3.prepare (sr); beat = 0;
            for (int b = 0; b < (int) (2.0 * sr / 256); ++b) { s3.process (L.data(), R.data(), 256, beat, bpm, 4, 4, 3, 1.0f, false); beat += 256 * bpm / 60.0 / sr; }
            check (s3.hits == 2 + 2 + 8, "Shuffle runs on triplets");
            // time signatures: count the hits of 2 bars of Rock in each
            auto bars = [&] (int num, int den, int style, bool fl, int nBars, Drums& dd)
            {
                dd.prepare (sr); double bt = 0; const auto m = Meter::make (num, den);
                const double secs = nBars * m.barQ * 60.0 / bpm;
                for (int b = 0; b < (int) (secs * sr / 256); ++b)
                {
                    std::fill (L.begin(), L.end(), 0.0f); std::fill (R.begin(), R.end(), 0.0f);
                    dd.process (L.data(), R.data(), 256, bt, bpm, num, den, style, 1.0f, fl); bt += 256 * bpm / 60.0 / sr;
                }
            };
            Drums t34; bars (3, 4, 0, false, 2, t34);
            std::printf ("  practice   3/4: kick %d snare %d hat %d\n", t34.hitsOf[0], t34.hitsOf[1], t34.hitsOf[2]);
            check (t34.hitsOf[0] == 2 * 1 && t34.hitsOf[1] == 2 * 2 && t34.hitsOf[2] == 2 * 6, "3/4: kick on 1, snare on 2 and 3, six eighth hats");
            Drums t68; bars (6, 8, 0, false, 2, t68);
            std::printf ("  practice   6/8: kick %d snare %d hat %d\n", t68.hitsOf[0], t68.hitsOf[1], t68.hitsOf[2]);
            check (t68.hitsOf[0] == 2 && t68.hitsOf[1] == 2 && t68.hitsOf[2] == 2 * 6, "6/8: kick on 1, snare on 4, every eighth on the hats");
            Drums t78; bars (7, 8, 0, false, 2, t78);
            const auto m78 = Meter::make (7, 8);
            check (m78.groups == 3 && ! m78.triple[0] && m78.triple[2] && std::abs (m78.barQ - 3.5) < 1e-9, "7/8 is felt 2+2+3 and lasts 3.5 quarter notes");
            check (t78.hitsOf[1] == 2 * 2, "7/8: two snares a bar");
            const auto m54 = Meter::make (5, 4), m128 = Meter::make (12, 8), m58 = Meter::make (5, 8);
            check (m54.groups == 5 && m128.groups == 4 && m128.triple[3] && m58.groups == 2 && m58.triple[0] && ! m58.triple[1], "5/4, 12/8 and 5/8 groupings");
            Drums tf; bars (5, 4, 0, true, 4, tf);
            check (tf.hitsOf[5] == 1 && tf.hitsOf[6] == 1 && tf.hitsOf[7] == 1, "the fill rolls round the toms (5/4)");
            // sound: the kick's energy is low, the hi-hat's high, and nothing clips or goes silent
            {
                // render one bar of Rock and look at the first 40 ms (kick + hat) vs a hat-only moment (the 2nd 8th)
                Drums dd; dd.prepare (sr); std::vector<float> l ((size_t) (sr * 2.0), 0.0f), r (l.size(), 0.0f);
                dd.process (l.data(), r.data(), (int) l.size(), 0.0, bpm, 4, 4, 0, 1.0f, false);
                auto bandEnergy = [&] (int from, int len, double lo, double hi)
                {
                    double e = 0; const int bins = 64;
                    for (int k = 0; k < bins; ++k)
                    {
                        const double f = lo + (hi - lo) * (k + 0.5) / bins; double re = 0, im = 0;
                        for (int i = 0; i < len; ++i) { const double w = 0.5 - 0.5 * std::cos (k2Pi * i / len); re += l[(size_t) (from + i)] * w * std::cos (k2Pi * f * i / sr); im += l[(size_t) (from + i)] * w * std::sin (k2Pi * f * i / sr); }
                        e += re * re + im * im;
                    }
                    return e;
                };
                const int w = (int) (0.04 * sr), hat2 = (int) (0.25 * sr);
                const double kLow = bandEnergy (0, w, 40, 120), kMid = bandEnergy (0, w, 1000, 3000);
                // the hat on the 2nd eighth brings highs that weren't there just before it, and little else
                const double hHigh = bandEnergy (hat2, w / 2, 7000, 14000), hLow = bandEnergy (hat2 - w / 2 - 200, w / 2, 7000, 14000);
                std::printf ("  practice   kick low/mid %.1f dB, highs at the hat vs before it %.1f dB\n", 10 * std::log10 (kLow / kMid), 10 * std::log10 (hHigh / (hLow + 1e-30)));
                check (kLow > 10.0 * kMid, "the kick is mostly low end");
                check (hHigh > 10.0 * hLow, "the hi-hat brings the highs");
                float pk = 0; bool fin = true; double tail = 0;
                for (size_t i = 0; i < l.size(); ++i) { fin &= std::isfinite (l[i]) && std::isfinite (r[i]); pk = std::max (pk, std::max (std::abs (l[i]), std::abs (r[i]))); }
                for (size_t i = l.size() - 2000; i < l.size(); ++i) tail += std::abs (l[i] - r[i]);
                check (fin && pk < 1.0f, "the kit never clips at full volume");
                check (tail > 0.0, "the kit is in stereo (panned drums and a room)");
            }
        }
        {
            // a 2 s 220 Hz tone as the "song"
            const int len = (int) (2.0 * sr);
            std::vector<float> tr ((size_t) len);
            for (int i = 0; i < len; ++i) tr[(size_t) i] = 0.4f * (float) std::sin (k2Pi * 220.0 * i / sr);
            const float* src[1] = { tr.data() };
            auto play = [&] (double speed, double semis, double seconds, bool loop, double A, double B, std::vector<float>& out, Stretcher& st)
            {
                out.assign ((size_t) (seconds * sr), 0.0f); std::vector<float> r (out.size(), 0.0f); bool live = true; int done = 0;
                while (done < (int) out.size() && live)
                {
                    const int n = std::min (256, (int) out.size() - done);
                    live = st.process (src, 1, len, out.data() + done, r.data() + done, n, speed, semis, 1.0f, loop, A, B);
                    done += n;
                }
                return done;
            };
            auto freq = [&] (const std::vector<float>& x, int from, int to)
            {
                int c = 0; int first = -1, last = -1;
                for (int i = from + 1; i < to; ++i) if (x[(size_t) i - 1] <= 0 && x[(size_t) i] > 0) { if (first < 0) first = i; last = i; ++c; }
                return c > 1 ? (c - 1) * sr / (last - first) : 0.0;
            };
            Stretcher st; st.prepare (sr);
            std::vector<float> out;
            play (1.0, 0.0, 1.5, false, 0, 0, out, st);
            float err = 0; for (int i = (int) (0.1 * sr); i < (int) (1.4 * sr); ++i) err = std::max (err, std::abs (out[(size_t) i] - tr[(size_t) i]));
            check (err < 1.0e-3f, "speed 100%: the track plays back unchanged");
            st.reset(); const int done = play (0.5, 0.0, 6.0, false, 0, 0, out, st);
            const double f = freq (out, (int) (0.5 * sr), (int) (3.0 * sr));
            std::printf ("  practice   half speed: %.2f s for a 2 s track, %.1f Hz\n", done / sr, f);
            check (std::abs (done / sr - 4.0) < 0.15 && std::abs (f - 220.0) < 2.0, "half speed: twice as long, same pitch");
            st.reset(); play (1.0, 12.0, 1.5, false, 0, 0, out, st);
            check (std::abs (freq (out, (int) (0.2 * sr), (int) (1.4 * sr)) - 440.0) < 4.0, "+12 semitones at full speed: an octave up");
            st.reset (0.5 * sr); play (1.0, 0.0, 3.0, true, 0.5 * sr, 1.0 * sr, out, st);
            check (st.position() >= 0.5 * sr && st.position() <= 1.0 * sr + 2000, "the A-B loop keeps playing between A and B");
            st.reset(); const int d2 = play (1.25, -2.0, 4.0, false, 0, 0, out, st);
            check (std::abs (d2 / sr - 1.6) < 0.15 && std::abs (freq (out, (int) (0.2 * sr), (int) (1.4 * sr)) - 196.0) < 3.0, "125% and -2 semitones together");
        }
        std::printf ("practice: %s\n", qf ? "FAILED" : "all OK");
        failures += qf;
    }

    // ---------- 11. Pro metering: BS.1770 loudness (EBU Tech 3341 cases), true peak, the analyser ----------
    {
        using namespace oc::meter;
        int qf = 0;
        auto check = [&] (bool ok, const char* what) { std::printf ("  meters %-58s %s\n", what, ok ? "OK" : "<-- FAIL"); if (! ok) ++qf; };
        for (const double sr : { 44100.0, 48000.0, 96000.0 })
        {
            Loudness ld; ld.prepare (sr);
            // stereo 1 kHz sine at -23 dBFS reads -23 LUFS (Tech 3341 case 1)
            std::vector<float> l ((size_t) (sr * 20)), r;
            auto sine = [&] (double db, int from, int to) { const double a = std::pow (10.0, db / 20.0); for (int i = from; i < to; ++i) l[(size_t) i] = (float) (a * std::sin (2.0 * 3.14159265358979 * 1000.0 * i / sr)); };
            sine (-23.0, 0, (int) (sr * 20)); r = l;
            for (int i = 0; i < (int) l.size(); i += 512) ld.process (l.data() + i, r.data() + i, std::min (512, (int) l.size() - i));
            std::printf ("  meters   %.0f Hz: -23 dBFS sine: M %.2f  S %.2f  I %.2f LUFS, TP %.2f dBTP\n", sr, ld.momentary(), ld.shortTerm(), ld.integrated(), ld.truePeakDb());
            check (std::abs (ld.momentary() + 23.0f) < 0.1f && std::abs (ld.shortTerm() + 23.0f) < 0.1f && std::abs (ld.integrated() + 23.0f) < 0.1f,
                   "a -23 dBFS stereo sine reads -23 LUFS");
            // -72 / -36 / -23 / -36 / -72 dBFS for 10 / 10 / 60 / 10 / 10 s: the gates leave the quiet parts out (case 4: -23 +/- 0.1)
            ld.reset();
            l.assign ((size_t) (sr * 100), 0.0f);
            sine (-72.0, 0, (int) (sr * 10)); sine (-36.0, (int) (sr * 10), (int) (sr * 20)); sine (-23.0, (int) (sr * 20), (int) (sr * 80));
            sine (-36.0, (int) (sr * 80), (int) (sr * 90)); sine (-72.0, (int) (sr * 90), (int) (sr * 100)); r = l;
            for (int i = 0; i < (int) l.size(); i += 480) ld.process (l.data() + i, r.data() + i, std::min (480, (int) l.size() - i));
            std::printf ("  meters   gated: integrated %.2f LUFS\n", ld.integrated());
            check (std::abs (ld.integrated() + 23.0f) < 0.1f, "gating: -72 / -36 / -23 / -36 / -72 reads -23 LUFS integrated");
        }
        {
            // true peak: a sine at fs/4, 45 degrees off the samples: sample peak -3 dB, true peak 0 dB
            const double sr = 48000.0;
            Loudness ld; ld.prepare (sr);
            std::vector<float> l (48000);
            float sp = 0;
            for (int i = 0; i < 48000; ++i) { l[(size_t) i] = (float) std::sin (3.14159265358979 * 0.5 * i + 3.14159265358979 * 0.25); sp = std::max (sp, std::abs (l[(size_t) i])); }
            ld.process (l.data(), l.data(), 48000);
            std::printf ("  meters   fs/4 sine: sample peak %.2f dB, true peak %.2f dBTP\n", 20 * std::log10 (sp), ld.truePeakDb());
            check (std::abs (ld.truePeakDb()) < 0.4f && 20 * std::log10 (sp) < -2.9f, "true peak finds the peak between samples");
        }
        {
            // the analyser: a 1 kHz sine at -6 dBFS reads -6 dB at 1 kHz, the rest far below
            const double sr = 48000.0; const int n = 8192, pts = 240;
            std::vector<float> x (n), out (pts);
            for (int i = 0; i < n; ++i) x[(size_t) i] = (float) (0.5 * std::sin (2.0 * 3.14159265358979 * 1000.0 * i / sr));
            spectrum (x.data(), n, sr, 20.0f, 20000.0f, out.data(), pts);
            float pk = -200; int at = 0; float far = -200;
            for (int p = 0; p < pts; ++p)
            {
                const double f = 20.0 * std::pow (1000.0, (p + 0.5) / pts);
                if (out[(size_t) p] > pk) { pk = out[(size_t) p]; at = p; }
                if (f < 500.0 || f > 2000.0) far = std::max (far, out[(size_t) p]);
            }
            const double fat = 20.0 * std::pow (1000.0, (at + 0.5) / pts);
            std::printf ("  meters   analyser: peak %.2f dB at %.0f Hz, elsewhere below %.1f dB\n", pk, fat, far);
            check (std::abs (pk + 6.02f) < 1.0f && std::abs (fat - 1000.0) < 40.0 && far < -60.0f, "the analyser shows a sine's level and frequency");
            Scope sc; std::vector<float> a (1000), b (1000), got (600);
            for (int i = 0; i < 1000; ++i) { a[(size_t) i] = (float) i; b[(size_t) i] = (float) i; }
            for (int k = 0; k < 20; ++k) sc.push (a.data(), b.data(), 1000);
            sc.copyLatest (got.data(), 600);
            check (got[0] == 400.0f && got[599] == 999.0f, "the scope ring returns the newest audio in order");
        }
        std::printf ("meters: %s\n", qf ? "FAILED" : "all OK");
        failures += qf;
    }

    // ---------- IR Reverb: long IRs exact against direct convolution, Decay, limits, CPU; cab IRs as they were ----------
    {
        int vf = 0;
        auto check = [&] (bool ok, const char* what) { std::printf ("  ir reverb %-55s %s\n", what, ok ? "OK" : "<-- FAIL"); if (! ok) ++vf; };
        auto noiseIr = [] (double rate, int len, double t60, bool stereo, uint32_t seed)
        {
            Rng rng (seed); auto ir = std::make_shared<IrResource>(); ir->sampleRate = rate; ir->name = "hall.wav";
            for (int c = 0; c < (stereo ? 2 : 1); ++c)
            {
                ir->ch[c].resize ((size_t) len);
                for (int i = 0; i < len; ++i) ir->ch[c][(size_t) i] = rng.bi() * float (std::exp (-6.9078 * i / (t60 * rate)));
            }
            return ir;
        };
        // sparse clicks in, so the direct sum over a long IR stays quick
        auto worstError = [&] (int type, const IrResource& ir, const float* v, double slope, int usedLen)
        {
            auto fx = createEffect (type); fx->resource = std::make_shared<IrResource> (ir); fx->prepare (sr, 700);
            const int len = (int) ir.ch[0].size(), total = std::min (len, 420000) + 30000;
            std::vector<float> x[2]; Rng rng (31);
            for (auto& c : x) c.assign ((size_t) total, 0.0f);
            std::vector<int> at;
            for (int i = 3; i < total; i += 1 + int (rng.uni() * 9000)) { at.push_back (i); x[0][(size_t) i] = rng.bi(); x[1][(size_t) i] = rng.bi(); }
            auto y0 = x[0], y1 = x[1]; Context ctx; ctx.sampleRate = sr;
            const int sizes[] = { 1, 7, 128, 300, 64, 513, 700 }; int si = 0;
            for (int pos = 0; pos < total;) { const int n = std::min (sizes[si++ % 7], total - pos); fx->process (&y0[(size_t) pos], &y1[(size_t) pos], n, v, ctx); pos += n; }
            double e[2] = {}; for (int c = 0; c < 2; ++c) for (float h : ir.ch[c]) e[c] += double (h) * h;
            const double g = 0.5 / std::sqrt (std::max (e[0], e[1]));
            double worst = 0;
            for (int t = 0; t < total; t += 11)
                for (int c = 0; c < 2; ++c)
                {
                    const auto& h = ir.ch[c == 1 && ! ir.ch[1].empty() ? 1 : 0];
                    double want = 0;
                    for (int a : at) { const int m = t - a; if (m >= 0 && m < usedLen) want += double (x[c][(size_t) a]) * h[(size_t) m] * std::exp (-slope * m); }
                    worst = std::max (worst, std::fabs (want * g - (c ? y1 : y0)[(size_t) t]));
                }
            return worst;
        };
        const float open[kParamsPerSlot] = { 100, 0, 20, 20000, 100, 0 };
        for (int len : { 1, 100, 129, 8192, 8193, 12289, 60000, 131072, 131073, 480000 })
        {
            const double e = worstError (FxIrReverb, *noiseIr (sr, len, len / sr, true, 11), open, 0.0, len);
            std::printf ("  ir reverb, %6d samples: max error vs direct %.1e\n", len, e);
            check (e < 1.0e-6, "exact convolution");
        }
        {
            // Decay 50 %: the same IR with its T60 halved (the effect measures that T60 itself, so allow it 2 % off)
            const float half[kParamsPerSlot] = { 50, 0, 20, 20000, 100, 0 };
            const auto ir = noiseIr (sr, int (sr * 3), 2.0, true, 12);
            double best = 1;
            for (double k = 0.98; k <= 1.0201; k += 0.0005) best = std::min (best, worstError (FxIrReverb, *ir, half, 6.9078 / (2.0 * sr) * k, int (sr * 3)));
            std::printf ("  ir reverb, Decay 50 %%: max error vs a damped IR %.1e\n", best);
            check (best < 5.0e-6, "Decay shortens the tail evenly");
        }
        {
            // 130 s file: 2 minutes are used, and a 44.1 kHz file keeps its length and pitch at 48 kHz
            auto fx = createEffect (FxIrReverb); auto ir = std::make_shared<IrResource>(); ir->sampleRate = 44100;
            ir->ch[0].assign (44100 * 130, 0.0f); ir->ch[0][0] = 1.0f; ir->ch[0][44100 * 97] = 0.5f; ir->ch[0][44100 * 125] = 0.5f;
            fx->resource = ir; fx->prepare (sr, bs);
            std::vector<float> L (bs), R (bs); Context ctx; ctx.sampleRate = sr; float pk = 0, late = 0; int at = 0;
            for (int pos = 0; pos < int (sr * 128); pos += bs)
            {
                for (int i = 0; i < bs; ++i) L[(size_t) i] = R[(size_t) i] = pos + i == 0 ? 1.0f : 0.0f;
                fx->process (L.data(), R.data(), bs, open, ctx);
                for (int i = 0; i < bs; ++i)
                {
                    const float a = std::fabs (L[(size_t) i]);
                    if (pos + i > 1000 && pos + i < int (sr * 120) && a > pk) { pk = a; at = pos + i; }
                    if (pos + i > int (sr * 120)) late = std::max (late, a);
                }
            }
            std::printf ("  ir reverb, 44.1 kHz file: the echo at 97 s arrives at %.4f s\n", at / sr);
            check (std::abs (at - int (sr * 97)) <= 1 && late < 1.0e-4f, "2 minutes at most, timing kept when resampling");
        }
        {
            // no IR loaded: the sound passes; with one, bypass lets the tail ring on
            float L[64], R[64]; for (int i = 0; i < 64; ++i) L[i] = R[i] = 0.1f * float (i % 5);
            auto fx = createEffect (FxIrReverb); fx->prepare (sr, 64); Context ctx; ctx.sampleRate = sr;
            fx->process (L, R, 64, open, ctx);
            check (L[3] == 0.1f * 3.0f && typeHasTails (FxIrReverb), "no IR: sound passes; counts as an effect with a tail");
        }
        {
            // silence, reset, then the same input again: identical (reset leaves nothing behind)
            auto fx = createEffect (FxIrReverb); fx->resource = noiseIr (sr, int (sr * 6), 5.0, true, 16); fx->prepare (sr, 512);
            Context ctx; ctx.sampleRate = sr; std::vector<float> first; bool same = true;
            for (int pass = 0; pass < 2; ++pass)
            {
                Rng rng (8); fx->reset(); size_t k = 0;
                for (int b = 0; b < int (sr * 9 / 512); ++b)
                {
                    float L[512], R[512]; for (int i = 0; i < 512; ++i) { L[i] = rng.bi(); R[i] = rng.bi(); }
                    fx->process (L, R, 512, open, ctx);
                    for (int i = 0; i < 512; ++i, ++k) { if (pass == 0) first.push_back (L[i]); else same &= first[k] == L[i]; }
                }
            }
            check (same, "reset leaves nothing behind");
        }
        {
            // a very short IR with the strongest Decay cut, then opened up again: finite, and back to the exact sound
            auto fx = createEffect (FxIrReverb); auto ir = noiseIr (sr, int (sr * 5), 0.25, true, 17); fx->resource = ir; fx->prepare (sr, 512);
            auto ref = createEffect (FxIrReverb); ref->resource = ir; ref->prepare (sr, 512);
            Context ctx; ctx.sampleRate = sr; Rng rng (9); float v[kParamsPerSlot]; std::copy (open, open + kParamsPerSlot, v); double diff = 0; bool fin = true;
            for (int b = 0; b < int (sr * 14 / 512); ++b)
            {
                v[0] = b < int (sr * 5 / 512) ? 10.0f : 100.0f;
                float L[512], R[512], a[512], c[512]; for (int i = 0; i < 512; ++i) { L[i] = a[i] = rng.bi(); R[i] = c[i] = rng.bi(); }
                fx->process (L, R, 512, v, ctx); ref->process (a, c, 512, open, ctx);
                for (int i = 0; i < 512; ++i) { fin &= std::isfinite (L[i]); if (b > int (sr * 13 / 512)) diff = std::max (diff, (double) std::fabs (L[i] - a[i])); }
            }
            std::printf ("  ir reverb, Decay 10 %% and back: difference %.1e\n", diff);
            check (fin && diff < 1.0e-5, "Decay at its lowest is safe");
        }
        for (double secs : { 17.0, 110.0 })
        {
            // CPU, and the most expensive single buffer
            auto fx = createEffect (FxIrReverb); fx->resource = noiseIr (sr, int (sr * secs), secs * 0.8, true, 14); fx->prepare (sr, 128);
            float L[128], R[128]; Context ctx; ctx.sampleRate = sr; Rng rng (3); std::vector<double> ns;
            for (int b = 0; b < int (sr * (secs + 5.0) / 128); ++b)
            {
                for (int i = 0; i < 128; ++i) { L[i] = rng.bi() * 0.2f; R[i] = rng.bi() * 0.2f; }
                const auto t0 = std::chrono::high_resolution_clock::now();
                fx->process (L, R, 128, open, ctx);
                if (b > int (sr * secs / 128)) ns.push_back (std::chrono::duration<double, std::nano> (std::chrono::high_resolution_clock::now() - t0).count());
            }
            double sum = 0; for (double x : ns) sum += x;
            std::sort (ns.begin(), ns.end());
            const double room = 128 / sr * 1e9;
            const auto r0 = std::chrono::high_resolution_clock::now(); fx->reset();
            const double rs = std::chrono::duration<double, std::micro> (std::chrono::high_resolution_clock::now() - r0).count();
            std::printf ("  ir reverb, %.0f s IR: %.2f%% of one core, slowest 1%% of 128-sample buffers use %.1f%%, reset %.0f us\n", secs, sum / double (ns.size()) / room * 100.0, ns[ns.size() * 99 / 100] / room * 100.0, rs);
            check (sum / double (ns.size()) / room < 0.25, "a long IR is light on the CPU");
        }
        {
            // the Cab IR Loader is untouched: exact, and Length still ends at 1 s
            const float cab[kParamsPerSlot] = { 20, 20000, 1000, 0, 50, 1 };
            const auto ir = noiseIr (sr, int (sr * 1.5), 1.0, true, 15);
            const double e = worstError (FxCabIR, *ir, cab, 0.0, int (sr) / 128 * 128 + 128);
            const auto& len = getInfo (FxCabIR).params[2];
            std::printf ("  cab ir, 1.5 s file: max error vs direct %.1e\n", e);
            check (e < 2.0e-5 && len.min == 10.0f && len.max == 1000.0f && len.def == 250.0f, "cab IRs: same sound, same limits");
        }
        std::printf ("ir reverb: %s\n", vf ? "FAILED" : "all OK");
        failures += vf;
    }

    std::printf ("\n%s (%d failures)\n", failures ? "FAILED" : "ALL OK", failures);
    return failures ? 1 : 0;
}
