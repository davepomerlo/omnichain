#include "Engine.h"
#include <chrono>

namespace oc
{
Engine::~Engine()
{
    for (auto& s : slots)
    {
        delete s.active; s.active = nullptr;
        delete s.ready.exchange (nullptr);
    }
    while (rTail.load() != rHead.load()) { const int t = rTail.load(); delete retireBuf[t]; rTail.store ((t + 1) % kQ); }
}

int Engine::wantedType (int s) const
{
    if (refs[s].type == nullptr) return FxNone;
    const int t = (int) std::lround (refs[s].type->load (std::memory_order_relaxed));
    return (t < 0 || t >= NumEffectTypes) ? FxNone : t;
}

std::unique_ptr<Effect> Engine::build (int slot, int type)
{
    auto e = createEffect (type);
    if (typeUsesResource (type))
    {
        e->resource = slotRes[slot];
        e->resVer = slotResVer[slot].load();
    }
    e->prepare (sr, maxBlock);
    e->reset();
    return e;
}

void Engine::setSlotResource (int slot, std::shared_ptr<const Resource> r)
{
    std::lock_guard<std::mutex> lk (ctl);
    slotRes[slot] = std::move (r);
    slotResVer[slot].store (++resCounter, std::memory_order_release);
}

std::shared_ptr<const Resource> Engine::getSlotResource (int slot)
{
    std::lock_guard<std::mutex> lk (ctl);
    return slotRes[slot];
}

void Engine::prepare (double sampleRate, int maxBlockSize)
{
    std::lock_guard<std::mutex> lk (ctl);
    sr = sampleRate;
    maxBlock = std::max (16, maxBlockSize);
    wetL.assign ((size_t) maxBlock, 0.0f); wetR.assign ((size_t) maxBlock, 0.0f);
    dryL.assign ((size_t) maxBlock, 0.0f); dryR.assign ((size_t) maxBlock, 0.0f);
    for (auto* v : { &aL, &aR, &bL, &bR }) v->assign ((size_t) maxBlock, 0.0f);
    for (auto* g : { &gA, &gB, &pA, &pB }) g->setTime (20.0f, sr);
    gA.reset (rtGainA.load()); gB.reset (rtGainB.load()); pA.reset (rtPanA.load()); pB.reset (rtPanB.load());
    xoverNow = 0.0f;   // re-design the crossover for the new rate

    while (rTail.load() != rHead.load()) { const int t = rTail.load(); delete retireBuf[t]; rTail.store ((t + 1) % kQ); }
    mTail.store (mHead.load());

    for (int i = 0; i < kNumSlots; ++i)
    {
        auto& s = slots[(size_t) i];
        delete s.ready.exchange (nullptr);
        const int t = wantedType (i);
        // a Looper keeps its loops when the host only re-prepares (same sample rate, e.g. a new buffer size)
        if (s.active != nullptr && s.active->type == t && s.active->keepOnPrepare (sampleRate, maxBlock)) {}
        else
        {
            delete s.active; s.active = nullptr;
            auto e = build (i, t);
            s.activeResVer.store (e->resVer);
            s.active = e.release();
        }
        s.activeType.store (t);
        s.fade = 1.0f;
        const bool b = refs[i].bypass && refs[i].bypass->load() > 0.5f;
        s.byp = b ? 1.0f : 0.0f;
        s.wasIdle = true; s.snap = true;
        s.mix.setTime (20.0f, sr); s.mix.reset (refs[i].mix ? refs[i].mix->load() * 0.01f : 1.0f);
        s.lvl.setTime (20.0f, sr); s.lvl.reset (refs[i].level ? dbToGain (refs[i].level->load()) : 1.0f);
        s.kd.setTime (10.0f, sr);  s.kd.reset (refs[i].killDry && refs[i].killDry->load() > 0.5f ? 1.0f : 0.0f);
        const auto& info = getInfo (t);
        for (int k = 0; k < kParamsPerSlot; ++k)
            s.frozen[k] = info.params[k].name ? paramToReal (info.params[k], refs[i].p[k] ? refs[i].p[k]->load() : 0.0f) : 0.0f;
    }
    inG.setTime (20.0f, sr);  inG.reset (gIn ? dbToGain (gIn->load()) : 1.0f);
    outG.setTime (20.0f, sr); outG.reset (gOut ? dbToGain (gOut->load()) : 1.0f);
    gMixS.setTime (20.0f, sr); gMixS.reset (gMix ? gMix->load() * 0.01f : 1.0f);
}

void Engine::service()
{
    std::lock_guard<std::mutex> lk (ctl);
    if (sr <= 0.0) return;
    while (rTail.load (std::memory_order_acquire) != rHead.load (std::memory_order_acquire))
    {
        const int t = rTail.load();
        delete retireBuf[t]; retireBuf[t] = nullptr;
        rTail.store ((t + 1) % kQ, std::memory_order_release);
    }
    for (int i = 0; i < kNumSlots; ++i)
    {
        auto& s = slots[(size_t) i];
        const int want = wantedType (i);
        const uint32_t wantVer = wantedResVer (i, want);
        Effect* r = s.ready.load (std::memory_order_acquire);  // safe to inspect: only this thread deletes effects
        const bool inFlight = r != nullptr && r->type == want && r->resVer == wantVer;
        const bool activeOk = want == s.activeType.load (std::memory_order_acquire)
                           && wantVer == s.activeResVer.load (std::memory_order_acquire);
        if (! activeOk && ! inFlight)
            delete s.ready.exchange (build (i, want).release(), std::memory_order_acq_rel);
    }
}

void Engine::retire (Effect* e)
{
    if (e == nullptr) return;
    const int h = rHead.load (std::memory_order_relaxed);
    const int nh = (h + 1) % kQ;
    if (nh == rTail.load (std::memory_order_acquire)) return; // queue full: leak rather than free on audio thread
    retireBuf[h] = e;
    rHead.store (nh, std::memory_order_release);
}

void Engine::requestMove (int from, int to)
{
    if (from == to || from < 0 || to < 0 || from >= kNumSlots || to >= kNumSlots) return;
    const int h = mHead.load();
    const int nh = (h + 1) % 16;
    if (nh == mTail.load()) return;
    moveFrom[h] = from; moveTo[h] = to;
    {
        // control-side resources move immediately; the audio thread moves the live effects
        std::lock_guard<std::mutex> lk (ctl);
        auto rotate = [&] (auto& get, auto& set)
        {
            if (from < to) for (int i = from; i < to; ++i) { auto a = get (i); set (i, get (i + 1)); set (i + 1, a); }
            else           for (int i = from; i > to; --i) { auto a = get (i); set (i, get (i - 1)); set (i - 1, a); }
        };
        auto getR = [&] (int i) { return slotRes[i]; };
        auto setR = [&] (int i, std::shared_ptr<const Resource> v) { slotRes[i] = std::move (v); };
        auto getV = [&] (int i) { return slotResVer[i].load(); };
        auto setV = [&] (int i, uint32_t v) { slotResVer[i].store (v); };
        rotate (getR, setR);
        rotate (getV, setV);
    }
    mHead.store (nh, std::memory_order_release);
}

void Engine::swapRuntime (Slot& a, Slot& b)
{
    std::swap (a.active, b.active);
    const int ta = a.activeType.load(); a.activeType.store (b.activeType.load()); b.activeType.store (ta);
    const uint32_t va = a.activeResVer.load(); a.activeResVer.store (b.activeResVer.load()); b.activeResVer.store (va);
    std::swap (a.fade, b.fade); std::swap (a.byp, b.byp);
    std::swap (a.mix, b.mix); std::swap (a.lvl, b.lvl); std::swap (a.kd, b.kd);
    for (int k = 0; k < kParamsPerSlot; ++k) std::swap (a.frozen[k], b.frozen[k]);
    std::swap (a.wasIdle, b.wasIdle); std::swap (a.snap, b.snap);
    std::swap (a.tailLive, b.tailLive); std::swap (a.tailQuiet, b.tailQuiet);
    const float m = a.meter.load(); a.meter.store (b.meter.load()); b.meter.store (m);
    for (int k = 0; k < 4; ++k) { const float t = a.status[k].load(); a.status[k].store (b.status[k].load()); b.status[k].store (t); }
    for (int k = 0; k < kSlotStatusX; ++k) { const float t = a.statusX[k].load(); a.statusX[k].store (b.statusX[k].load()); b.statusX[k].store (t); }
}

void Engine::applyMove (int from, int to)
{
    if (from < to) for (int i = from; i < to; ++i) swapRuntime (slots[(size_t) i], slots[(size_t) i + 1]);
    else           for (int i = from; i > to; --i) swapRuntime (slots[(size_t) i], slots[(size_t) i - 1]);
}

void Engine::process (float* L, float* R, int numSamples, const Context& ctx)
{
    while (mTail.load (std::memory_order_acquire) != mHead.load (std::memory_order_acquire))
    {
        const int t = mTail.load();
        applyMove (moveFrom[t], moveTo[t]);
        mTail.store ((t + 1) % 16, std::memory_order_release);
    }
    if (maxBlock <= 0) return;
    Context c = ctx;
    int done = 0;
    anyMod = false;
    for (auto& m : mods) anyMod |= m.source.load (std::memory_order_relaxed) != ModOff;
    const int chunk = anyMod ? std::min (maxBlock, 64) : maxBlock;     // modulation updates per chunk: keep chunks short then
    while (done < numSamples)
    {
        const int n = std::min (chunk, numSamples - done);
        processChunk (L + done, R + done, n, c);
        c.ppq += double (n) * c.bpm / (60.0 * c.sampleRate);
        done += n;
    }
}

// one slot: its effect runs on L/R in place (the main chain, or path A / B of a parallel section)
// Modulators, once per chunk: each makes a value (LFO / random -1..1, envelope / steps 0..1) that is added to its
// target knobs (normalised, times depth). The knob you set stays the centre; nothing is written back to parameters.
void Engine::runModulators (int n, const Context& ctx)
{
    for (auto& row : modNow) for (auto& v : row) v = 0.0f;
    if (! anyMod)
    {
        if (modWasOn) { for (auto& row : modOffset) for (auto& v : row) v.store (0.0f, std::memory_order_relaxed); for (auto& v : modValue) v.store (0.0f, std::memory_order_relaxed); modWasOn = false; }
        return;
    }
    modWasOn = true;
    const double dt = double (n) / sr;
    for (int m = 0; m < kNumMods; ++m)
    {
        auto& set = mods[m]; auto& run = modRun[m];
        const int src = set.source.load (std::memory_order_relaxed);
        if (src == ModOff) { run.value = 0; modValue[m].store (0.0f, std::memory_order_relaxed); continue; }
        const int sync = set.sync.load (std::memory_order_relaxed);
        const bool synced = sync > 0 && sync <= kNumSync;
        const double cycleBeats = synced ? double (kSyncBeats[sync - 1]) * (src == ModSteps ? 8.0 : 1.0) : 0.0;
        const double hz = synced ? (ctx.bpm / 60.0) / cycleBeats
                                 : double (clampf (set.rateHz.load (std::memory_order_relaxed), 0.01f, 40.0f)) / (src == ModSteps ? 8.0 : 1.0);
        float v = 0.0f;
        if (src == ModEnvelope)
        {
            float pk = 0.0f;
            for (int i = 0; i < n; ++i) pk = std::max (pk, std::max (std::fabs (dryL[(size_t) i]), std::fabs (dryR[(size_t) i])));
            const float sens = clampf (set.sens.load (std::memory_order_relaxed), 0.0f, 1.0f);
            const float lvl = clampf ((gainToDb (pk) + 30.0f + 30.0f * sens) / 36.0f, 0.0f, 1.0f);   // sensitivity shifts the useful range
            const float ms = lvl > run.env ? set.attackMs.load (std::memory_order_relaxed) : set.releaseMs.load (std::memory_order_relaxed);
            run.env += (lvl - run.env) * (1.0f - std::exp (-float (dt) * 1000.0f / std::max (1.0f, ms)));
            v = run.env;
        }
        else
        {
            const double before = run.phase;
            if (synced && ctx.playing) run.phase = std::fmod (std::max (0.0, ctx.ppq) / cycleBeats, 1.0);   // locked to the song position
            else run.phase += dt * hz;
            const bool wrapped = run.phase >= 1.0 || run.phase < before;
            run.phase -= std::floor (run.phase);
            const float ph = (float) run.phase;
            modPhase[m].store (ph, std::memory_order_relaxed);
            if (src == ModLfo)
                switch (set.shape.load (std::memory_order_relaxed))
                {
                    case 1:  v = 4.0f * std::fabs (ph - 0.5f) - 1.0f; break;     // triangle
                    case 2:  v = ph < 0.5f ? 1.0f : -1.0f; break;                // square (the 4 ms knob glide rounds its edges)
                    case 3:  v = 2.0f * ph - 1.0f; break;                        // saw up
                    case 4:  v = 1.0f - 2.0f * ph; break;                        // saw down
                    default: v = fastSin2Pi (ph); break;                         // sine
                }
            else if (src == ModRandom)
            {
                if (wrapped) { run.rng ^= run.rng << 13; run.rng ^= run.rng >> 17; run.rng ^= run.rng << 5; run.target = float (run.rng >> 8) * (2.0f / 16777216.0f) - 1.0f; }
                run.held += (run.target - run.held) * (1.0f - std::exp (-float (dt * hz) * 6.0f));   // smoothed sample & hold
                v = run.held;
            }
            else
            {
                const int step = std::min (7, (int) (ph * 8.0f));
                run.held += (set.steps[step].load (std::memory_order_relaxed) - run.held) * (1.0f - std::exp (-float (dt) / 0.003f));
                v = run.held;
            }
        }
        run.value = v;
        modValue[m].store (v, std::memory_order_relaxed);
        for (int t = 0; t < kModTargets; ++t)
        {
            const int s = set.tSlot[t].load (std::memory_order_relaxed), k = set.tKnob[t].load (std::memory_order_relaxed);
            if (s >= 0 && s < kNumSlots && k >= 0 && k < kParamsPerSlot) modNow[s][k] += v * set.depth[t].load (std::memory_order_relaxed);
        }
    }
    for (int s = 0; s < kNumSlots; ++s) for (int k = 0; k < kParamsPerSlot; ++k) modOffset[s][k].store (modNow[s][k], std::memory_order_relaxed);
}

// louder than +36 dBFS: no effect does that on purpose
constexpr float kRunaway = 64.0f;

void Engine::processSlot (int si, float* L, float* R, int n, const Context& ctx)
{
    const float fadeStep = 1.0f / (0.006f * float (sr));
    const float bypStep  = 1.0f / (0.010f * float (sr));
    float* wl = wetL.data(); float* wr = wetR.data();
    auto& s = slots[(size_t) si];
    const auto& rf = refs[si];
    const int want = wantedType (si);

    // swap in a freshly built effect once the old one has faded out
    if (s.fade <= 0.0f || s.active == nullptr)
        if (Effect* r = s.ready.exchange (nullptr, std::memory_order_acq_rel))
        {
            retire (s.active);
            s.active = r;
            s.activeResVer.store (r->resVer, std::memory_order_release);
            s.activeType.store (r->type, std::memory_order_release);
            s.fade = 0.0f;
            s.wasIdle = false;
            s.snap = true;
        }

    Effect* fx = s.active;
    if (fx == nullptr)
    {
        s.cmdR.store (s.cmdW.load (std::memory_order_acquire), std::memory_order_release);   // nothing to act on them
        if (auto* x = s.xfer.load (std::memory_order_acquire)) { x->state.store (3, std::memory_order_release); s.xfer.store (nullptr, std::memory_order_release); }
        return;
    }
    const bool match = s.activeType.load (std::memory_order_relaxed) == want
                    && s.activeResVer.load (std::memory_order_relaxed) == wantedResVer (si, want);
    const float fadeTgt = match ? 1.0f : 0.0f;
    const bool bypassed = rf.bypass && rf.bypass->load (std::memory_order_relaxed) > 0.5f;
    const float bypTgt = bypassed ? 1.0f : 0.0f;
    s.mix.tgt = rf.mix ? clampf (rf.mix->load (std::memory_order_relaxed) * 0.01f, 0.0f, 1.0f) : 1.0f;
    s.lvl.tgt = rf.level ? dbToGain (rf.level->load (std::memory_order_relaxed)) : 1.0f;
    s.kd.tgt = rf.killDry && rf.killDry->load (std::memory_order_relaxed) > 0.5f ? 1.0f : 0.0f;

    if (fx->usesExt)
    {
        for (int k = 0; k < kSlotExt; ++k) s.extNow[k] = s.ext[k].load (std::memory_order_relaxed);
        fx->ext = s.extNow;
    }
    for (int r = s.cmdR.load (std::memory_order_relaxed); r != s.cmdW.load (std::memory_order_acquire); r = (r + 1) & (kCmdQ - 1))
    {
        fx->command (s.cmdQ[r].load (std::memory_order_relaxed));
        s.cmdR.store ((r + 1) & (kCmdQ - 1), std::memory_order_release);
    }
    if (auto* x = s.xfer.load (std::memory_order_acquire))
    {
        x->state.store (1, std::memory_order_relaxed);
        if (const int r = fx->transfer (*x); r != 0) { x->state.store (r > 0 ? 2 : 3, std::memory_order_release); s.xfer.store (nullptr, std::memory_order_release); }
    }
    for (int k = 0; k < 4; ++k) s.status[k].store (fx->status[k], std::memory_order_relaxed);
    if (fx->statusX != nullptr)
        for (int k = 0, nk = std::min (fx->statusXN, (int) kSlotStatusX); k < nk; ++k) s.statusX[k].store (fx->statusX[k], std::memory_order_relaxed);
    if (fx->type == FxNone) { s.fade = fadeTgt; s.byp = bypTgt; s.kd.reset (s.kd.tgt); s.meter.store (0.0f, std::memory_order_relaxed); return; }

    // trails: a wet-only effect keeps running on silence after bypass until its tail has died away.
    // Each slot follows the global setting or chooses trails / hard cut for itself.
    const int tailMode = rf.tailMode ? (int) std::lround (rf.tailMode->load (std::memory_order_relaxed)) : TailGlobal;
    const bool wantTrails = tailMode == TailTrails || (tailMode != TailCut && trails.load (std::memory_order_relaxed));
    const bool trailFx = fx->tails && wantTrails;
    if (! bypassed) { s.tailLive = true; s.tailQuiet = 0; }
    else if (! trailFx) s.tailLive = false;
    const bool idle = (s.fade <= 0.0f && fadeTgt <= 0.0f) || (s.byp >= 1.0f && bypassed && ! s.tailLive);
    if (idle) { s.wasIdle = true; s.kd.reset (s.kd.tgt); s.meter.store (0.0f, std::memory_order_relaxed); if (! match) s.fade = 0.0f; return; }
    if (s.wasIdle) { fx->reset(); s.wasIdle = false; s.snap = true; }

    const auto& info = getInfo (fx->type);
    if (match)
    {
        // continuous knobs glide to their target (~25 ms) so automation and knob moves don't zipper
        const float coef = 1.0f - std::exp (-float (n) / (0.025f * float (sr)));
        const float coefMod = 1.0f - std::exp (-float (n) / (0.004f * float (sr)));
        for (int k = 0; k < kParamsPerSlot; ++k)
        {
            const auto& pi = info.params[k];
            if (pi.name == nullptr || rf.p[k] == nullptr) continue;
            float norm = rf.p[k]->load (std::memory_order_relaxed);
            const bool modded = modNow[si][k] != 0.0f && pi.curve != Curve::Choice;
            if (modded) norm = clampf (norm + modNow[si][k], 0.0f, 1.0f);
            const float tgt = paramToReal (pi, norm);
            const bool glide = ! s.snap && pi.curve != Curve::Choice && pi.curve != Curve::Int;
            if (glide && std::fabs (tgt - s.frozen[k]) > 1.0e-4f * std::fabs (pi.max - pi.min))
                s.frozen[k] += (tgt - s.frozen[k]) * (modded ? coefMod : coef);   // modulated knobs follow faster
            else
                s.frozen[k] = tgt;
        }
        s.snap = false;
    }

    if (trailFx && (bypassed || s.byp > 0.0f))
    {
        // feed the effect a fading (then silent) input so its echoes / reverb carry on by themselves
        float b = s.byp;
        for (int i = 0; i < n; ++i)
        {
            b = b < bypTgt ? std::min (bypTgt, b + bypStep) : std::max (bypTgt, b - bypStep);
            wl[i] = L[i] * (1.0f - b); wr[i] = R[i] * (1.0f - b);
        }
    }
    else
    {
        std::memcpy (wl, L, sizeof (float) * (size_t) n);
        std::memcpy (wr, R, sizeof (float) * (size_t) n);
    }
    fx->process (wl, wr, n, s.frozen, ctx);

    // safety net: a misbehaving effect never reaches the speakers. Every sample is checked: a single bad one that got
    // through would poison the filters of every effect after it, and that noise wouldn't stop until the app restarts.
    bool bad = false;
    for (int i = 0; i < n; ++i)
    {
        const float a = wl[i], b = wr[i];
        if (! (std::fabs (a) <= kRunaway) || ! (std::fabs (b) <= kRunaway)) { bad = true; break; }   // also catches NaN
    }
    if (bad)
    {
        fx->reset();
        std::memcpy (wl, L, sizeof (float) * (size_t) n);
        std::memcpy (wr, R, sizeof (float) * (size_t) n);
        if (trailFx) { std::memset (wl, 0, sizeof (float) * (size_t) n); std::memset (wr, 0, sizeof (float) * (size_t) n); }
    }

    if (trailFx)
    {
        // wet-only effect: dry stays untouched as it is bypassed, the effect output keeps being added on top
        float pkW = 0.0f;
        for (int i = 0; i < n; ++i)
        {
            s.fade = s.fade < fadeTgt ? std::min (fadeTgt, s.fade + fadeStep) : std::max (fadeTgt, s.fade - fadeStep);
            s.byp  = s.byp  < bypTgt  ? std::min (bypTgt,  s.byp  + bypStep)  : std::max (bypTgt,  s.byp  - bypStep);
            const float mv = s.mix.next(), mx = mv * s.fade, a = 1.0f - s.byp;
            const float lv = s.lvl.next(), kd = s.kd.next();
            // kill dry: while the effect is on, none of the dry passes (Mix is then the effect level); bypassed, the dry comes back
            const float dry = 1.0f - a * s.fade * (mv + kd * (1.0f - mv));
            L[i] = L[i] * dry + mx * lv * wl[i];
            R[i] = R[i] * dry + mx * lv * wr[i];
            pkW = std::max (pkW, std::max (std::fabs (wl[i]), std::fabs (wr[i])));
        }
        if (bypassed && s.byp >= 1.0f)
        {
            s.tailQuiet = pkW < 3.0e-5f ? s.tailQuiet + n : 0;
            if (s.tailQuiet > int (0.3 * sr)) s.tailLive = false;
        }
    }
    else
        for (int i = 0; i < n; ++i)
        {
            s.fade = s.fade < fadeTgt ? std::min (fadeTgt, s.fade + fadeStep) : std::max (fadeTgt, s.fade - fadeStep);
            s.byp  = s.byp  < bypTgt  ? std::min (bypTgt,  s.byp  + bypStep)  : std::max (bypTgt,  s.byp  - bypStep);
            const float mv = s.mix.next(), on = s.fade * (1.0f - s.byp), m = mv * on;
            const float lv = s.lvl.next(), kd = s.kd.next();
            const float dry = 1.0f - on * (mv + kd * (1.0f - mv));
            L[i] = L[i] * dry + m * lv * wl[i];
            R[i] = R[i] * dry + m * lv * wr[i];
        }
    s.meter.store (fx->meter, std::memory_order_relaxed);
    for (int k = 0; k < 4; ++k) s.status[k].store (fx->status[k], std::memory_order_relaxed);
}

void Engine::processChunk (float* L, float* R, int n, const Context& ctx)
{
    // input gain + global dry copy
    inG.tgt = gIn ? dbToGain (gIn->load (std::memory_order_relaxed)) : 1.0f;
    float pk = 0.0f;
    for (int i = 0; i < n; ++i)
    {
        const float g = inG.next();
        L[i] *= g; R[i] *= g;
        dryL[(size_t) i] = L[i]; dryR[(size_t) i] = R[i];
        pk = std::max (pk, std::max (std::fabs (L[i]), std::fabs (R[i])));
    }
    if (pk > inPeak.load (std::memory_order_relaxed)) inPeak.store (pk, std::memory_order_relaxed);
    if (pk > meterInPeak.load (std::memory_order_relaxed)) meterInPeak.store (pk, std::memory_order_relaxed);
    if (pk >= 0.999f) inClips.fetch_add (1, std::memory_order_relaxed);
    runModulators (n, ctx);

    // serial chain, or: split into paths A and B for slots [split, merge), then merge back
    const int sp = rtSplit.load (std::memory_order_relaxed), mg = rtMerge.load (std::memory_order_relaxed);
    const uint32_t lanes = rtLanes.load (std::memory_order_relaxed);
    const bool par = sp >= 0 && mg > sp && mg <= kNumSlots;
    for (int si = 0; si < kNumSlots; ++si)
    {
        runningSlot.store (si, std::memory_order_relaxed);
        const auto t0 = std::chrono::steady_clock::now();
        struct CpuTimer { double& acc; std::chrono::steady_clock::time_point t; ~CpuTimer() { acc += (double) std::chrono::duration_cast<std::chrono::nanoseconds> (std::chrono::steady_clock::now() - t).count(); } }
            cpuTimer { cpuNs[si], t0 };
        if (par && si == sp)
        {
            const float xo = rtXover.load (std::memory_order_relaxed);
            if (xo > 0.0f)
            {
                const float f = clampf (xo, 20.0f, (float) sr * 0.45f);
                if (f != xoverNow)
                {
                    if (xoverNow <= 0.0f) for (auto* q : { &xLo1, &xLo2, &xHi1, &xHi2 }) q->reset();
                    xLo1.set (Biquad::LP, f, 0.70710678f, 0, sr); xLo2.set (Biquad::LP, f, 0.70710678f, 0, sr);
                    xHi1.set (Biquad::HP, f, 0.70710678f, 0, sr); xHi2.set (Biquad::HP, f, 0.70710678f, 0, sr);
                    xoverNow = f;
                }
                for (int i = 0; i < n; ++i)
                {
                    aL[(size_t) i] = xLo2.tick (xLo1.tick (L[i], 0), 0); aR[(size_t) i] = xLo2.tick (xLo1.tick (R[i], 1), 1);
                    bL[(size_t) i] = xHi2.tick (xHi1.tick (L[i], 0), 0); bR[(size_t) i] = xHi2.tick (xHi1.tick (R[i], 1), 1);
                }
            }
            else
            {
                xoverNow = 0.0f;
                std::memcpy (aL.data(), L, sizeof (float) * (size_t) n); std::memcpy (aR.data(), R, sizeof (float) * (size_t) n);
                std::memcpy (bL.data(), L, sizeof (float) * (size_t) n); std::memcpy (bR.data(), R, sizeof (float) * (size_t) n);
            }
        }
        if (par && si >= sp && si < mg)
        {
            if ((lanes >> si) & 1u) processSlot (si, bL.data(), bR.data(), n, ctx);
            else                    processSlot (si, aL.data(), aR.data(), n, ctx);
        }
        else processSlot (si, L, R, n, ctx);
        if (par && si == mg - 1)
        {
            // merge: level and balance per path (balance keeps unity in the centre)
            gA.tgt = rtGainA.load (std::memory_order_relaxed); gB.tgt = rtGainB.load (std::memory_order_relaxed);
            pA.tgt = rtPanA.load (std::memory_order_relaxed);  pB.tgt = rtPanB.load (std::memory_order_relaxed);
            for (int i = 0; i < n; ++i)
            {
                const float ga = gA.next(), gb = gB.next(), pa = pA.next(), pb = pB.next();
                const float al = ga * std::min (1.0f, 1.0f - pa), ar = ga * std::min (1.0f, 1.0f + pa);
                const float bl = gb * std::min (1.0f, 1.0f - pb), br = gb * std::min (1.0f, 1.0f + pb);
                L[i] = aL[(size_t) i] * al + bL[(size_t) i] * bl;
                R[i] = aR[(size_t) i] * ar + bR[(size_t) i] * br;
            }
        }
    }

    runningSlot.store (-1, std::memory_order_relaxed);

    // global mix + output gain
    gMixS.tgt = gMix ? clampf (gMix->load (std::memory_order_relaxed) * 0.01f, 0.0f, 1.0f) : 1.0f;
    outG.tgt = gOut ? dbToGain (gOut->load (std::memory_order_relaxed)) : 1.0f;
    pk = 0.0f;
    for (int i = 0; i < n; ++i)
    {
        const float m = gMixS.next(), g = outG.next();
        L[i] = (dryL[(size_t) i] + m * (L[i] - dryL[(size_t) i])) * g;
        R[i] = (dryR[(size_t) i] + m * (R[i] - dryR[(size_t) i])) * g;
        pk = std::max (pk, std::max (std::fabs (L[i]), std::fabs (R[i])));
    }
    if (pk > outPeak.load (std::memory_order_relaxed)) outPeak.store (pk, std::memory_order_relaxed);
    cpuSamples += n;
    if (cpuSamples >= (int) (0.3 * sr))
    {
        const double budgetNs = cpuSamples / sr * 1.0e9;
        for (int si = 0; si < kNumSlots; ++si) { slotCpu[si].store ((float) (cpuNs[si] / budgetNs), std::memory_order_relaxed); cpuNs[si] = 0.0; }
        cpuSamples = 0;
    }
}
} // namespace oc
