// Offline stress test for the OmniChain engine (native build, no JUCE)
#include "../Source/dsp/Engine.h"
#include "../Source/dsp/Convolver.h"
#include "../Source/dsp/NamEffect.h"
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

    std::printf ("\n%s (%d failures)\n", failures ? "FAILED" : "ALL OK", failures);
    return failures ? 1 : 0;
}
