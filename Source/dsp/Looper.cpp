// OmniChain - Looper (v2.9): four stereo tracks sharing one memory pool, layered undo / redo, quantize to the beat,
// bar or first loop, tracks synced to the first loop, DAW transport follow, fades and tape stops, x2 / half,
// reverse and speed per track, one-shot, and loops saved / loaded as audio files (through AudioTransfer).
//
// Memory: one pool of 4096-frame pages, handed to the tracks as they need them. An overdub copies a page the first
// time it writes to it ("copy on write"); the old page is kept as that layer's undo. Undo and redo swap pages, so
// they are instant however long the loop is. When the pool is full, redo layers go first, then the oldest undo layers.
#include "Looper.h"
#include <cmath>
#include <cstring>
#include <algorithm>

namespace oc
{
using namespace loop;

namespace
{
enum PageState : uint8_t { PFree = 0, PLive, PUndo, PRedo };
struct PageMeta { uint8_t state = PFree; int8_t track = -1; int layer = 0; int idx = 0; float peak = 0.0f; };
enum When { WhenNow = 0, WhenClock, WhenMasterWrap, WhenOwnWrap };
enum StopHow { StopInstant = 0, StopFade, StopTape, StopAtEnd };
// what goes into the loop memory: never NaN / infinity, never absurdly loud (one bad sample would loop forever)
inline float safeSample (float x) { return std::fabs (x) <= 16.0f ? x : 0.0f; }   // NaN fails the test too
inline double posMod (double a, double m) { const double r = std::fmod (a, m); return r < 0.0 ? r + m : r; }
constexpr int CmdRecNow = 200;   // internal: the Mode knob turned to Record
}

struct LooperFx final : Effect
{
    struct Track
    {
        std::vector<int> table;                    // track page -> pool page
        int nPages = 0, len = 0, state = Empty;
        double pos = 0.0, speed = 1.0;             // speed: what playback runs at now (signed, glides when asked)
        int pending = PendNone, when = WhenNow, closeAfter = -1; int64_t pendAt = 0;
        int undo = 0, redo = 0, layer = 0, layerPages = 0;
        float fade = 1.0f, fadeTgt = 1.0f, fadeStep = 1.0f; bool stopAtSilence = false;
        float tape = 1.0f, tapeTgt = 1.0f, tapeStep = 0.0f; bool stopAtTapeEnd = false;
        float gL = 0.0f, gR = 0.0f, meter = 0.0f;
        double lenBeats = 0.0, anchor = 0.0; bool anchored = false;   // on the beat grid: locked to the DAW's bars
        int64_t anchorCycle = 0; bool synced = false;                // follows the first loop
        bool resume = false, busy = false;
        bool recGrid = false, recDaw = false; double recBeat = 0.0;
        int dubIdx = -1, accN = 0; float acc[2] = { 0.0f, 0.0f };
        int dblDone = -1;
    };

    std::unique_ptr<float[]> pool; int poolPages = 0;
    std::vector<PageMeta> meta; std::vector<int> freeList; int freeTop = 0;
    std::vector<float> pre[2]; int preW = 0, preLen = 1;      // the last 0.25 s of input: a late press on the grid still gets the downbeat
    Track tr[kTracks];
    int selected = 0, master = -1; int64_t masterCycles = 0; bool masterWrapped = false;
    int64_t clock = 0, lastPressAt = -1000000, pedalDownAt = -1, memFullUntil = 0, lastBins = -1000000;
    int lastMode = 0, lastPedal = 0, pressStartedDub = -1; bool holdUndoDone = false, holdClearDone = false;
    int cmdBuf[32] = {}; int nCmd = 0;
    EnvFollower env;
    float st[kNumStatus] = {};
    // settings / block values
    int sync = 0, quant = 0, transport = 0, afterRec = 0, dubMode = 0, startMode = 0, stopMode = 0, glide = 0, playMode = 0;
    float fadeSec = 2.0f, keep = 1.0f, level = 1.0f;
    double spb = 24000.0, bpb = 4.0, curBeat = 0.0, blkSpeed = 1.0, glideK = 1.0; float gainK = 1.0f;
    int barLen = 0; bool firstNote = false, dawPlaying = false, wasDaw = false;
    float trkGain[kTracks] = {}, trkPanL[kTracks] = {}, trkPanR[kTracks] = {}; double trkSpeed[kTracks] = {};   // per block

    // ------------------------------------------------------------------ setup
    void prepare (double s, int b) override
    {
        Effect::prepare (s, b);
        usesExt = true; statusX = st; statusXN = kNumStatus;
        const double bytesPerPage = double (kPage) * 2.0 * sizeof (float);
        poolPages = std::max (16, (int) std::min (kMemoryBytes / bytesPerPage, std::ceil (kMaxMinutes * 60.0 * sr / kPage)));
        pool.reset (new float[(size_t) poolPages * kPage * 2]);   // not cleared: a page is always written before it is read
       #ifdef OC_LOOPER_POISON
        std::fill (pool.get(), pool.get() + (size_t) poolPages * kPage * 2, 1000.0f);   // tests: unwritten audio stands out
       #endif
        meta.assign ((size_t) poolPages, PageMeta{});
        freeList.resize ((size_t) poolPages);
        for (int i = 0; i < poolPages; ++i) freeList[(size_t) i] = poolPages - 1 - i;
        freeTop = poolPages;
        for (auto& t : tr) { t = Track(); t.table.assign ((size_t) poolPages, 0); }
        preLen = std::max (16, int (0.25 * sr)); preW = 0;
        for (auto& p : pre) p.assign ((size_t) preLen, 0.0f);
        env.setup (0.5f, 50.0f, sr);
        master = -1; selected = 0; masterCycles = 0; clock = 0;
        std::fill (std::begin (st), std::end (st), 0.0f);
        publish();
    }
    void reset() override {}     // keep the loops when the slot is bypassed
    bool keepOnPrepare (double newSr, int newMaxBlock) override
    {
        if (pool == nullptr || std::fabs (newSr - sr) > 1.0e-6) return false;
        maxBlock = newMaxBlock;
        return true;
    }

    // ------------------------------------------------------------------ memory
    float* pg (int p) const { return pool.get() + (size_t) p * (size_t) (kPage * 2); }
    float* at (const Track& t, int f) const { return pg (t.table[(size_t) (f >> kPageBits)]) + (f & (kPage - 1)); }   // [0] left, [kPage] right
    void freePage (int p) { meta[(size_t) p] = PageMeta{}; freeList[(size_t) freeTop++] = p; }
    int allocPage (int ti, int idx)
    {
        if (freeTop == 0 && ! makeRoom()) { memFullUntil = clock + (int64_t) (3.0 * sr); return -1; }
        const int p = freeList[(size_t) --freeTop];
        meta[(size_t) p] = PageMeta { PLive, (int8_t) ti, 0, idx, 0.0f };
        return p;
    }
    // out of memory: redo layers go first, then the oldest undo layer of the track that has the most
    bool makeRoom()
    {
        bool any = false;
        for (int p = 0; p < poolPages; ++p) if (meta[(size_t) p].state == PRedo) { freePage (p); any = true; }
        for (auto& t : tr) t.redo = 0;
        if (any) return true;
        for (;;)
        {
            int best = -1;
            for (int i = 0; i < kTracks; ++i) if (tr[i].undo > 0 && (best < 0 || tr[i].undo > tr[best].undo)) best = i;
            if (best < 0) return false;
            if (dropOldestLayer (best) > 0) return true;
        }
    }
    int dropOldestLayer (int ti)
    {
        int freed = 0;
        for (int p = 0; p < poolPages; ++p)
        {
            auto& m = meta[(size_t) p];
            if (m.track != ti || m.state == PFree) continue;
            if (m.state == PUndo && m.layer == 1) { freePage (p); ++freed; continue; }
            if (m.layer >= 1) --m.layer;
        }
        auto& t = tr[ti];
        --t.undo;
        if (t.layer > 0) --t.layer;
        return freed;
    }
    bool ensurePage (Track& t, int ti, int pi)
    {
        while (t.nPages <= pi)
        {
            const int q = allocPage (ti, t.nPages);
            if (q < 0) return false;
            t.table[(size_t) t.nPages++] = q;
        }
        return true;
    }
    // the page for writing frame index pi in the current overdub layer (copied once per layer, the old one kept for undo)
    int cow (Track& t, int ti, int pi)
    {
        const int p = t.table[(size_t) pi];
        if (meta[(size_t) p].layer == t.layer) return p;
        const int q = allocPage (ti, pi);
        ++t.layerPages;
        if (q < 0) { meta[(size_t) p].layer = t.layer; return p; }      // no memory for undo: write in place
        if (meta[(size_t) p].layer == t.layer) { freePage (q); return p; }   // making room renumbered the layers
        std::memcpy (pg (q), pg (p), sizeof (float) * kPage * 2);
        meta[(size_t) q].layer = t.layer; meta[(size_t) q].peak = meta[(size_t) p].peak;
        meta[(size_t) p].state = PUndo; meta[(size_t) p].layer = t.layer;
        t.table[(size_t) pi] = q;
        return q;
    }
    void freeWhere (int ti, int state)   // state -1 = every page of the track
    {
        for (int p = 0; p < poolPages; ++p)
            if (meta[(size_t) p].track == ti && meta[(size_t) p].state != PFree && (state < 0 || meta[(size_t) p].state == state)) freePage (p);
    }
    void clearHistory (int ti)
    {
        freeWhere (ti, PUndo); freeWhere (ti, PRedo);
        for (int p = 0; p < poolPages; ++p) if (meta[(size_t) p].track == ti) meta[(size_t) p].layer = 0;
        tr[ti].undo = tr[ti].redo = tr[ti].layer = 0;
    }
    void freeTrack (int ti)
    {
        freeWhere (ti, -1);
        auto tbl = std::move (tr[ti].table);
        tr[ti] = Track();
        tr[ti].table = std::move (tbl);
        if (master == ti) pickMaster();
    }
    void pickMaster()
    {
        master = -1;
        for (int i = 0; i < kTracks; ++i)
            if (tr[i].len > 0 && tr[i].state != Recording && (master < 0 || tr[i].len > tr[master].len)) master = i;
        masterCycles = 0;
    }

    // ------------------------------------------------------------------ audio in the pages
    void put (Track& t, int f, float a, float b)
    {
        a = safeSample (a); b = safeSample (b);
        float* d = at (t, f); d[0] = a; d[kPage] = b;
        auto& m = meta[(size_t) t.table[(size_t) (f >> kPageBits)]];
        m.peak = std::max (m.peak, std::max (std::fabs (a), std::fabs (b)));
    }
    bool recSample (int ti, float a, float b)
    {
        auto& t = tr[ti];
        if ((t.len >> kPageBits) >= t.nPages && ! ensurePage (t, ti, t.len >> kPageBits)) return false;
        put (t, t.len, a, b); ++t.len;
        return true;
    }
    void readAt (const Track& t, double pos, float& a, float& b) const
    {
        int i0 = (int) pos; i0 = i0 < 0 ? 0 : (i0 >= t.len ? t.len - 1 : i0);
        const float fr = float (pos - (double) i0);
        const int i1 = i0 + 1 >= t.len ? 0 : i0 + 1;
        const float* p0 = at (t, i0); const float* p1 = at (t, i1);
        a = p0[0] + fr * (p1[0] - p0[0]);
        b = p0[kPage] + fr * (p1[kPage] - p0[kPage]);
    }
    void edgeFade (Track& t, bool start, bool end)
    {
        const int f = std::min (t.len / 4, int (0.004 * sr));
        for (int i = 0; i < f; ++i)
        {
            const float w = float (i) / float (f);
            if (start) { float* a = at (t, i); a[0] *= w; a[kPage] *= w; }
            if (end)   { float* z = at (t, t.len - 1 - i); z[0] *= w; z[kPage] *= w; }
        }
    }
    void writeDub (Track& t, int ti, int f, float a, float b)
    {
        const int p = cow (t, ti, f >> kPageBits);
        float* d = pg (p) + (f & (kPage - 1));
        if (dubMode == 1) { d[0] = safeSample (a); d[kPage] = safeSample (b); }
        else { d[0] = safeSample (d[0] * keep + a); d[kPage] = safeSample (d[kPage] * keep + b); }
        auto& m = meta[(size_t) p];
        m.peak = std::max (m.peak, std::max (std::fabs (d[0]), std::fabs (d[kPage])));
    }
    // overdub at any speed: input is averaged into each loop sample it passes (slower than 1x) or spread over the
    // samples it skips (faster), so half-speed dubs don't double up and double-speed dubs leave no gaps
    void dubSample (int ti, float a, float b)
    {
        auto& t = tr[ti];
        const int idx = std::min ((int) t.pos, t.len - 1);
        if (t.dubIdx >= 0 && idx != t.dubIdx && t.accN > 0)
        {
            const float ma = t.acc[0] / float (t.accN), mb = t.acc[1] / float (t.accN);
            writeDub (t, ti, t.dubIdx, ma, mb);
            const int dir = t.speed * t.tape >= 0.0 ? 1 : -1;
            int k = t.dubIdx;
            for (int guard = 0; guard < 8; ++guard)
            {
                k += dir; if (k >= t.len) k = 0; else if (k < 0) k = t.len - 1;
                if (k == idx) break;
                writeDub (t, ti, k, ma, mb);
            }
            t.accN = 0; t.acc[0] = t.acc[1] = 0.0f;
        }
        t.dubIdx = idx; t.acc[0] += a; t.acc[1] += b; ++t.accN;
    }
    void flushDub (int ti)
    {
        auto& t = tr[ti];
        if (t.dubIdx >= 0 && t.accN > 0 && t.dubIdx < t.len) writeDub (t, ti, t.dubIdx, t.acc[0] / float (t.accN), t.acc[1] / float (t.accN));
        t.dubIdx = -1; t.accN = 0; t.acc[0] = t.acc[1] = 0.0f;
    }

    // ------------------------------------------------------------------ helpers
    float opt (int k) const { return ext != nullptr && k >= 0 && k < kNumOpts ? ext[k] : 0.0f; }
    int optI (int k, int lo, int hi) const { return std::max (lo, std::min (hi, (int) std::lround (opt (k)))); }
    bool stopping (int ti) const { return tr[ti].stopAtSilence || tr[ti].stopAtTapeEnd; }
    bool running (int ti) const { return (tr[ti].state == Playing || tr[ti].state == Overdubbing) && ! stopping (ti); }
    bool anyRunning() const { for (int i = 0; i < kTracks; ++i) if (running (i)) return true; return false; }
    bool masterOkFor (int ti) const { return master >= 0 && master != ti && tr[master].len > 0 && running (master); }
    double targetSpeed (int ti) const
    {
        const int oct = optI (trackOpt (ti, TSpeed), -2, 1);
        return blkSpeed * std::ldexp (1.0, oct) * (optI (trackOpt (ti, TReverse), 0, 1) ? -1.0 : 1.0);
    }
    float tapeSec() const { return std::max (0.15f, std::min (4.0f, fadeSec * 0.5f)); }
    void setFade (Track& t, float from, float to, float seconds)
    {
        t.fade = from; t.fadeTgt = to; t.fadeStep = 1.0f / std::max (1.0f, seconds * float (sr));
    }

    // ------------------------------------------------------------------ actions
    int quantSource (int ti, int what) const
    {
        const auto& t = tr[ti];
        if (what == PendDub) return WhenNow;
        if (what == PendStop && stopMode == StopAtEnd) return WhenOwnWrap;
        const bool mOk = masterOkFor (ti);
        if (sync == 0 && mOk && (what == PendRec || (what == PendClose && t.synced))) return WhenMasterWrap;
        if (quant == 3) return mOk ? WhenMasterWrap : WhenNow;
        if (quant == 1 || quant == 2) return WhenClock;
        return WhenNow;
    }
    // act now, or at the next beat / bar / loop start. A press up to ~0.12 s late still counts as on time.
    void request (int ti, int what, int after = -1)
    {
        auto& t = tr[ti];
        t.closeAfter = after;
        const int src = quantSource (ti, what);
        if (src == WhenNow) { perform (ti, what, 0, false); return; }
        if (src == WhenOwnWrap) { t.pending = what; t.when = WhenOwnWrap; return; }
        if (src == WhenMasterWrap)
        {
            const auto& m = tr[master];
            const double sp = std::max (1.0e-3, std::fabs (m.speed * m.tape));
            const double since = (m.speed * m.tape >= 0.0 ? m.pos : m.len - m.pos) / sp;
            if (since <= std::min (0.12 * sr, 0.25 * m.len / sp)) { perform (ti, what, (int) since, false); return; }
            t.pending = what; t.when = WhenMasterWrap; return;
        }
        const double unit = quant == 1 ? 1.0 : std::max (1.0, bpb);
        const double ph = posMod (curBeat, unit), since = ph * spb, until = (unit - ph) * spb;
        if (since <= std::min (0.12 * sr, 0.25 * unit * spb)) { perform (ti, what, (int) since, true); return; }
        t.pending = what; t.when = WhenClock; t.pendAt = clock + (int64_t) std::llround (until);
    }
    void perform (int ti, int what, int late, bool grid)
    {
        auto& t = tr[ti];
        t.pending = PendNone;
        switch (what)
        {
            case PendRec:   startRec (ti, late, grid); break;
            case PendClose: closeLoop (ti, late, grid && t.recGrid, t.closeAfter); break;
            case PendPlay:  startPlay (ti, late); break;
            case PendStop:  stopNow (ti, stopMode == StopAtEnd ? StopInstant : stopMode); break;
            case PendDub:   startDub (ti); break;
            default: break;
        }
    }
    void arm (int ti)
    {
        auto& t = tr[ti];
        if (t.busy) return;
        if (t.state == Overdubbing) endDub (ti);
        t.state = Armed; t.pending = PendNone;
        if (! firstNote) request (ti, PendRec);
    }
    void startRec (int ti, int late, bool grid)
    {
        if (tr[ti].busy) return;
        freeTrack (ti);
        auto& t = tr[ti];
        if (playMode == 1) for (int j = 0; j < kTracks; ++j) if (j != ti && running (j)) stopNow (j, StopInstant);
        t.state = Recording;
        t.synced = sync == 0 && masterOkFor (ti);
        t.anchorCycle = masterCycles;
        t.recGrid = grid; t.recDaw = dawPlaying; t.recBeat = curBeat - double (late) / spb;
        // the audio since the downbeat is still in the pre-roll (the current sample is recorded by the track itself)
        late = std::min (late, preLen - 2);
        for (int i = late; i > 0; --i)
        {
            const int r = ((preW - 1 - i) % preLen + preLen) % preLen;
            if (! recSample (ti, pre[0][(size_t) r], pre[1][(size_t) r])) break;
        }
    }
    void closeLoop (int ti, int late, bool grid, int after)
    {
        auto& t = tr[ti];
        if (t.state != Recording) return;
        if (late > 0 && t.len - late > int (0.05 * sr)) t.len -= late; else late = 0;
        if (t.len < int (0.05 * sr)) { freeTrack (ti); return; }
        t.lenBeats = 0.0; t.anchored = false;
        if (t.synced && master >= 0 && master != ti && tr[master].len > 0)
        {
            // whole multiples of the first loop
            const auto& m = tr[master];
            const int k = std::max (1, (int) std::lround (double (t.len) / double (m.len)));
            const int want = (int) std::min<int64_t> ((int64_t) k * m.len, (int64_t) poolPages * kPage);
            while (t.len < want) if (! recSample (ti, 0.0f, 0.0f)) break;
            t.len = std::min (t.len, want);
            t.lenBeats = m.lenBeats * k;
        }
        else if (grid && spb > 1.0)
        {
            t.lenBeats = std::round (double (t.len) / spb);
            if (t.lenBeats < 1.0) t.lenBeats = 0.0;
            t.anchored = t.lenBeats > 0.0 && t.recDaw; t.anchor = t.recBeat;
        }
        edgeFade (t, true, true);
        t.undo = t.redo = t.layer = 0;
        if (master < 0 || tr[master].len == 0) { master = ti; masterCycles = 0; }
        t.pos = (double) late; t.pending = PendNone;
        t.fade = t.fadeTgt = 1.0f; t.tape = t.tapeTgt = 1.0f; t.stopAtSilence = t.stopAtTapeEnd = false;
        t.speed = targetSpeed (ti);
        if (t.speed < 0.0) t.pos = std::max (0.0, double (t.len) - 1.0 - late);
        t.state = Playing;
        const int a = after >= 0 ? after : afterRec;
        if (a == 1) startDub (ti);
        else if (a == 2) selected = (ti + 1) % kTracks;
    }
    double startPos (int ti) const
    {
        const auto& t = tr[ti];
        if (t.synced && masterOkFor (ti))
        {
            const auto& m = tr[master];
            const int64_t k = std::max (1, t.len / std::max (1, m.len));
            const int64_t c = ((masterCycles - t.anchorCycle) % k + k) % k;
            return posMod (double (c) * m.len + m.pos, (double) t.len);
        }
        if (t.anchored && dawPlaying && t.lenBeats > 0.0) return posMod (curBeat - t.anchor, t.lenBeats) / t.lenBeats * t.len;
        return 0.0;
    }
    void startPlay (int ti, int late)
    {
        auto& t = tr[ti];
        if (t.busy) return;
        if (t.state == Recording) { closeLoop (ti, 0, false, 0); return; }
        if (t.state == Armed) { t.pending = PendNone; t.state = t.len > 0 ? Stopped : Empty; }
        if (t.len <= 0) return;
        if (t.state == Playing || t.state == Overdubbing)
        {
            if (stopping (ti))   // play again while it fades / slows: come back
            {
                t.stopAtSilence = t.stopAtTapeEnd = false;
                t.fadeTgt = 1.0f; t.fadeStep = 1.0f / float (0.01 * sr);
                t.tapeTgt = 1.0f; t.tapeStep = 1.0f / (tapeSec() * float (sr));
            }
            t.pending = PendNone;
            return;
        }
        if (playMode == 1) for (int j = 0; j < kTracks; ++j) if (j != ti && running (j)) stopNow (j, StopInstant);
        t.speed = targetSpeed (ti);
        t.pos = startPos (ti);
        if (t.pos == 0.0 && t.speed < 0.0) t.pos = double (t.len) - 1.0;
        t.pos = posMod (t.pos + double (late) * t.speed, (double) t.len);
        t.state = Playing; t.pending = PendNone; t.resume = false;
        t.stopAtSilence = t.stopAtTapeEnd = false; t.tape = t.tapeTgt = 1.0f;
        if (startMode == 1) setFade (t, 0.0f, 1.0f, fadeSec);
        else setFade (t, 0.0f, 1.0f, 0.003f);
        if (startMode == 2) { t.tape = 0.0f; t.tapeTgt = 1.0f; t.tapeStep = 1.0f / (tapeSec() * float (sr)); }
    }
    void stopNow (int ti, int how)
    {
        auto& t = tr[ti];
        t.pending = PendNone;
        switch (t.state)
        {
            case Armed:     t.state = t.len > 0 ? Stopped : Empty; return;
            case Recording: closeLoop (ti, 0, false, 0); becomeStopped (ti); return;
            case Overdubbing: endDub (ti); break;
            case Playing:   break;
            default:        return;
        }
        if (how == StopFade)      { t.fadeTgt = 0.0f; t.fadeStep = 1.0f / (fadeSec * float (sr)); t.stopAtSilence = true; }
        else if (how == StopTape) { t.tapeTgt = 0.0f; t.tapeStep = 1.0f / (tapeSec() * float (sr)); t.stopAtTapeEnd = true; }
        else                      { t.fadeTgt = 0.0f; t.fadeStep = 1.0f / float (0.005 * sr); t.stopAtSilence = true; }
    }
    void requestStop (int ti)
    {
        auto& t = tr[ti];
        if (t.state == Armed || t.state == Recording) { stopNow (ti, StopInstant); return; }
        if (! running (ti)) { if (t.pending == PendPlay) t.pending = PendNone; return; }
        if (t.pending == PendStop) { t.pending = PendNone; stopNow (ti, StopInstant); return; }   // second press: now
        request (ti, PendStop);
    }
    void becomeStopped (int ti)
    {
        auto& t = tr[ti];
        if (t.state == Overdubbing) endDub (ti);
        t.state = t.len > 0 ? Stopped : Empty; t.pos = 0.0; t.pending = PendNone;
        t.fade = t.fadeTgt = 1.0f; t.tape = t.tapeTgt = 1.0f; t.stopAtSilence = t.stopAtTapeEnd = false;
        t.gL = t.gR = 0.0f;
    }
    void startDub (int ti)
    {
        auto& t = tr[ti];
        if (t.len <= 0 || t.busy) return;
        if (t.state == Stopped) startPlay (ti, 0);
        if (t.state != Playing) return;
        if (stopping (ti)) startPlay (ti, 0);
        freeWhere (ti, PRedo); t.redo = 0;
        t.layer = ++t.undo; t.layerPages = 0; t.dubIdx = -1; t.accN = 0;
        t.state = Overdubbing;
    }
    void endDub (int ti)
    {
        auto& t = tr[ti];
        if (t.state != Overdubbing) return;
        flushDub (ti);
        if (t.layerPages == 0 && t.undo > 0 && t.layer == t.undo) --t.undo;   // nothing was played: no empty undo step
        t.layer = 0;
        t.state = Playing;
    }
    bool undoLayer (int ti)
    {
        auto& t = tr[ti];
        if (t.state == Recording || t.state == Armed || t.busy) return false;
        if (t.state == Overdubbing) endDub (ti);
        if (t.undo <= 0) return false;
        const int L = t.undo;
        for (int p = 0; p < poolPages; ++p)
        {
            auto& m = meta[(size_t) p];
            if (m.track != ti || m.state != PUndo || m.layer != L) continue;
            const int cur = t.table[(size_t) m.idx];
            t.table[(size_t) m.idx] = p; m.state = PLive; m.layer = -1;
            meta[(size_t) cur].state = PRedo; meta[(size_t) cur].layer = L;
        }
        --t.undo; ++t.redo;
        return true;
    }
    bool redoLayer (int ti)
    {
        auto& t = tr[ti];
        if (t.state == Recording || t.state == Armed || t.busy || t.redo <= 0) return false;
        if (t.state == Overdubbing) endDub (ti);
        if (t.redo <= 0) return false;
        const int L = t.undo + 1;
        for (int p = 0; p < poolPages; ++p)
        {
            auto& m = meta[(size_t) p];
            if (m.track != ti || m.state != PRedo || m.layer != L) continue;
            const int cur = t.table[(size_t) m.idx];
            t.table[(size_t) m.idx] = p; m.state = PLive;
            meta[(size_t) cur].state = PUndo; meta[(size_t) cur].layer = L;
        }
        ++t.undo; --t.redo;
        return true;
    }
    // x2: the loop plays twice as long (copied in slices; a fresh undo history starts)
    void startDouble (int ti)
    {
        auto& t = tr[ti];
        if (t.len <= 0 || t.state == Recording || t.state == Armed || t.busy) return;
        if (t.state == Overdubbing) endDub (ti);
        if ((int64_t) t.len * 2 > (int64_t) poolPages * kPage) { memFullUntil = clock + (int64_t) (3.0 * sr); return; }
        clearHistory (ti);
        const int need = ((t.len * 2 - 1) >> kPageBits) + 1;
        while (need - t.nPages > freeTop && makeRoom()) {}
        if (need - t.nPages > freeTop || ! ensurePage (t, ti, need - 1)) { memFullUntil = clock + (int64_t) (3.0 * sr); return; }
        t.busy = true; t.dblDone = 0;
    }
    void halve (int ti)
    {
        auto& t = tr[ti];
        if (t.len < int (0.1 * sr) || t.state == Recording || t.state == Armed || t.busy) return;
        if (t.state == Overdubbing) endDub (ti);
        t.len /= 2; t.lenBeats *= 0.5;
        if (t.lenBeats < 1.0) { t.lenBeats = 0.0; t.anchored = false; }
        t.pos = posMod (t.pos, (double) t.len);
        const int keepPages = ((t.len - 1) >> kPageBits) + 1;
        for (int p = 0; p < poolPages; ++p)
            if (meta[(size_t) p].track == ti && meta[(size_t) p].state != PFree && meta[(size_t) p].idx >= keepPages) freePage (p);
        t.nPages = keepPages;
        edgeFade (t, false, true);
    }
    void runJobs (int n)
    {
        for (int ti = 0; ti < kTracks; ++ti)
        {
            auto& t = tr[ti];
            if (t.dblDone < 0) continue;
            const int end = std::min (t.len, t.dblDone + std::max (8192, n * 64));
            for (int f = t.dblDone; f < end; ++f) { const float* s = at (t, f); put (t, f + t.len, s[0], s[kPage]); }
            t.dblDone = end;
            if (end >= t.len) { t.len *= 2; t.lenBeats *= 2.0; t.dblDone = -1; t.busy = false; }
        }
    }
    void press (int ti, bool footswitch)
    {
        if (footswitch)
        {
            // a second press within 0.45 s stops everything (like most looper pedals)
            if (clock - lastPressAt < (int64_t) (0.45 * sr) && anyRunning())
            {
                for (int j = 0; j < kTracks; ++j) requestStop (j);
                lastPressAt = -1000000; return;
            }
            lastPressAt = clock;
        }
        auto& t = tr[ti];
        if (t.busy) return;
        switch (t.state)
        {
            case Empty:       arm (ti); break;
            case Armed:       if (t.pending == PendRec) { t.pending = PendNone; t.state = t.len > 0 ? Stopped : Empty; } else startRec (ti, 0, false); break;
            case Recording:   if (t.pending == PendClose) closeLoop (ti, 0, false, t.closeAfter); else request (ti, PendClose); break;
            case Playing:     if (stopping (ti)) startPlay (ti, 0); else if (t.pending == PendStop) t.pending = PendNone; else startDub (ti); break;
            case Overdubbing: endDub (ti); break;
            case Stopped:     if (t.pending == PendPlay) t.pending = PendNone; else request (ti, PendPlay); break;
            default: break;
        }
    }
    void playCmd (int ti)
    {
        auto& t = tr[ti];
        if (t.state == Recording) { if (t.pending == PendClose) closeLoop (ti, 0, false, 0); else request (ti, PendClose, 0); return; }
        if (t.state == Stopped) { if (t.pending == PendPlay) t.pending = PendNone; else request (ti, PendPlay); return; }
        startPlay (ti, 0);
    }
    void runCommand (int c)
    {
        const int code = c & 0xff, tb = (c >> 8) & 0xff;
        const int ti = tb == 0 ? selected : std::min (kTracks - 1, tb - 1);
        auto& t = tr[ti];
        if (tb != 0 && (code == CmdMain || code == CmdPress || code == CmdRec || code == CmdDub)) selected = ti;   // a track's own button selects it
        switch (code)
        {
            case CmdPress:    press (ti, true); break;
            case CmdMain:     press (ti, false); break;
            case CmdStop:     requestStop (ti); break;
            case CmdPlay:     playCmd (ti); break;
            case CmdPlayStop: if (running (ti) || t.state == Recording || t.state == Armed) requestStop (ti); else playCmd (ti); break;
            case CmdUndo:     if (! undoLayer (ti)) redoLayer (ti); break;
            case CmdRedo:     redoLayer (ti); break;
            case CmdClear:    freeTrack (ti); break;
            case CmdRec:      if (t.state == Recording) request (ti, PendClose, 0);
                              else if (t.state == Armed) startRec (ti, 0, false);
                              else if (t.state == Empty || t.state == Stopped) arm (ti);
                              break;
            case CmdRecNow:   if (t.state != Recording) startRec (ti, 0, false); break;
            case CmdDub:      if (t.state == Recording) request (ti, PendClose, 1);
                              else if (t.state == Overdubbing) endDub (ti);
                              else if (t.len > 0) startDub (ti);
                              break;
            case CmdDouble:   startDouble (ti); break;
            case CmdHalve:    halve (ti); break;
            case CmdStopAll:  for (int j = 0; j < kTracks; ++j) requestStop (j); break;
            case CmdPlayAll:  if (playMode == 1) playCmd (selected);
                              else for (int j = 0; j < kTracks; ++j) if (tr[j].state == Stopped && tr[j].pending != PendPlay) request (j, PendPlay);
                              break;
            case CmdAllToggle: runCommand (anyRunning() ? CmdStopAll : CmdPlayAll); break;
            case CmdClearAll: for (int j = 0; j < kTracks; ++j) freeTrack (j); master = -1; masterCycles = 0; break;
            case CmdRetrigger: if (running (ti)) { t.pos = t.speed < 0.0 ? double (t.len) - 1.0 : 0.0; setFade (t, 0.0f, 1.0f, 0.003f); } break;
            case CmdSelect:   selected = ti; break;
            case CmdNext:     selected = (selected + 1) % kTracks; break;
            case CmdPrev:     selected = (selected + kTracks - 1) % kTracks; break;
            case CmdHoldUndo: if (! undoLayer (ti)) redoLayer (ti); break;
            default: break;
        }
    }
    void command (int c) override { if (nCmd < 32) cmdBuf[nCmd++] = c; }   // run at the next block's first sample

    // ------------------------------------------------------------------ one sample of one track
    void wrapped (int ti)
    {
        auto& t = tr[ti];
        if (ti == master) { masterWrapped = true; ++masterCycles; }
        if (t.pending != PendNone && t.when == WhenOwnWrap) { const int p = t.pending; t.pending = PendNone; perform (ti, p, 0, false); }
        if (t.state == Playing && ! stopping (ti) && optI (trackOpt (ti, TOneShot), 0, 1)) becomeStopped (ti);
    }
    void stepTrack (int ti, float inL, float inR, float& oL, float& oR)
    {
        auto& t = tr[ti];
        if (t.state == Recording)
        {
            if (! recSample (ti, inL, inR)) { closeLoop (ti, 0, false, 0); return; }   // memory full
            if (barLen > 0 && ! t.synced && t.len >= barLen) closeLoop (ti, 0, t.recGrid, -1);
            return;
        }
        if ((t.state != Playing && t.state != Overdubbing) || t.len <= 0 || (t.busy && t.dblDone < 0)) return;
        const double tgt = trkSpeed[ti];
        t.speed = glide ? t.speed + (tgt - t.speed) * glideK : tgt;
        if (t.tape != t.tapeTgt)
        {
            t.tape = t.tape < t.tapeTgt ? std::min (t.tapeTgt, t.tape + t.tapeStep) : std::max (t.tapeTgt, t.tape - t.tapeStep);
            if (t.tape == t.tapeTgt && t.stopAtTapeEnd) { becomeStopped (ti); return; }
        }
        if (t.fade != t.fadeTgt)
        {
            t.fade = t.fade < t.fadeTgt ? std::min (t.fadeTgt, t.fade + t.fadeStep) : std::max (t.fadeTgt, t.fade - t.fadeStep);
            if (t.fade <= 0.0f && t.stopAtSilence) { becomeStopped (ti); return; }
        }
        float a, b; readAt (t, t.pos, a, b);
        const bool replacing = t.state == Overdubbing && dubMode == 1;
        if (t.state == Overdubbing) dubSample (ti, inL, inR);
        const float lv = replacing ? 0.0f : trkGain[ti];
        const float tl = lv * trkPanL[ti], tr2 = lv * trkPanR[ti];
        t.gL += (tl - t.gL) * gainK; t.gR += (tr2 - t.gR) * gainK;
        const float tapeGain = std::min (1.0f, t.tape * 8.0f);   // the last moment of a tape stop fades out
        const float yl = a * t.gL * t.fade * tapeGain, yr = b * t.gR * t.fade * tapeGain;
        oL += yl; oR += yr;
        t.meter = std::max (t.meter, std::max (std::fabs (yl), std::fabs (yr)));
        t.pos += t.speed * t.tape;
        if (t.pos >= t.len)  { t.pos -= t.len; if (t.pos >= t.len) t.pos = 0.0; wrapped (ti); }
        else if (t.pos < 0.0) { t.pos += t.len; if (t.pos < 0.0) t.pos = 0.0; wrapped (ti); }
    }

    // ------------------------------------------------------------------ transfers (save / load a track as audio)
    int transfer (AudioTransfer& x) override
    {
        if (x.track < 0 || x.track >= kTracks || pool == nullptr) return -1;
        auto& t = tr[x.track];
        const int chunk = std::max (16384, maxBlock * 64);
        if (! x.import)
        {
            if (x.done == 0)
            {
                if (t.len <= 0 || t.state == Recording || t.busy) return -1;
                x.frames = (int) std::min<size_t> ((size_t) t.len, std::min (x.ch[0].size(), x.ch[1].size()));
            }
            x.frames = std::min (x.frames, t.len);
            const int end = std::min (x.frames, x.done + chunk);
            for (int f = x.done; f < end; ++f) { const float* s = at (t, f); x.ch[0][(size_t) f] = s[0]; x.ch[1][(size_t) f] = s[kPage]; }
            x.done = std::max (x.done, end);
            return x.done >= x.frames ? 1 : 0;
        }
        if (x.done == 0)
        {
            if (t.state == Recording || t.busy) return -1;
            freeTrack (x.track);
            tr[x.track].busy = true;
            x.frames = (int) std::min<size_t> (x.ch[0].size(), x.ch[1].size());
        }
        auto& u = tr[x.track];
        const int end = std::min (x.frames, x.done + chunk);
        bool full = false;
        for (int f = x.done; f < end && ! full; ++f) full = ! recSample (x.track, x.ch[0][(size_t) f], x.ch[1][(size_t) f]);
        x.done = full ? x.frames : end;
        if (x.done < x.frames) return 0;
        u.busy = false;
        if (u.len < 64) { freeTrack (x.track); return -1; }
        edgeFade (u, true, true);
        u.state = Stopped; u.pos = 0.0;
        if (master < 0) { master = x.track; masterCycles = 0; }
        lastBins = -1000000; publish();
        return 1;
    }

    // ------------------------------------------------------------------ the block
    void process (float* L, float* R, int n, const float* v, const Context& ctx) override
    {
        static const float bars[5] = { 0, 1, 2, 4, 8 };
        sync = optI (OptSync, 0, 1); quant = optI (OptQuant, 0, 3); transport = optI (OptTransport, 0, 1);
        afterRec = optI (OptAfterRec, 0, 2); dubMode = optI (OptDubMode, 0, 1); startMode = optI (OptStartMode, 0, 2);
        stopMode = optI (OptStopMode, 0, 3); glide = optI (OptGlide, 0, 1); playMode = optI (OptPlayMode, 0, 1);
        fadeSec = opt (OptFadeSec) > 0.0f ? clampf (opt (OptFadeSec), 0.05f, 20.0f) : 2.0f;
        bpb = ctx.beatsPerBar > 0.5 ? ctx.beatsPerBar : 4.0;
        spb = 60.0 / std::max (20.0, ctx.bpm) * sr;
        dawPlaying = ctx.playing;
        level = v[1] * 0.01f; keep = v[2] * 0.01f;
        blkSpeed = ((int) v[3] == 0 ? 0.5 : ((int) v[3] == 2 ? 2.0 : 1.0)) * ((int) v[4] == 1 ? -1.0 : 1.0);
        barLen = (int) std::min<double> ((double) poolPages * kPage, bars[std::max (0, std::min (4, (int) v[5]))] * bpb * spb);
        firstNote = (int) v[7] == 1;
        glideK = 1.0 - std::exp (-1.0 / (0.12 * sr));
        gainK = 1.0f - std::exp (-1.0f / (0.005f * float (sr)));
        curBeat = ctx.beatPos;
        for (int ti = 0; ti < kTracks; ++ti)
        {
            trkGain[ti] = dbToGain (clampf (opt (trackOpt (ti, TLevel)), -60.0f, 12.0f)) * level * (optI (trackOpt (ti, TMute), 0, 1) ? 0.0f : 1.0f);
            const float pan = clampf (opt (trackOpt (ti, TPan)), -1.0f, 1.0f);
            trkPanL[ti] = std::min (1.0f, 1.0f - pan); trkPanR[ti] = std::min (1.0f, 1.0f + pan);
            trkSpeed[ti] = targetSpeed (ti);
        }

        // Mode knob (automation / old presets) acts on the selected track when it changes
        const int mode = (int) v[0];
        if (mode != lastMode)
        {
            command (mode == 0 ? CmdStop : mode == 1 ? CmdRecNow : mode == 2 ? CmdPlay : CmdDub);
            lastMode = mode;
        }
        // Footswitch knob (link it to a MIDI pedal): each Up->Down is a press. Held 1 s: undo; held 3 s: clear the track.
        const int pedal = (int) v[6];
        if (pedal != lastPedal)
        {
            if (pedal == 1)
            {
                pedalDownAt = clock; holdUndoDone = holdClearDone = false;
                const auto& s = tr[selected];
                pressStartedDub = s.state == Playing && ! stopping (selected) && s.pending != PendStop ? selected : -1;
                command (CmdPress);
            }
            else pedalDownAt = -1;
            lastPedal = pedal;
        }
        if (pedalDownAt >= 0 && nCmd == 0)
        {
            const int64_t held = clock - pedalDownAt;
            if (! holdUndoDone && held > (int64_t) sr)
            {
                holdUndoDone = true;
                if (pressStartedDub == selected && tr[selected].state == Overdubbing)   // the press began an overdub: drop it, then undo the layer before
                {
                    const int before = tr[selected].undo;
                    endDub (selected);
                    if (tr[selected].undo == before && undoLayer (selected)) { freeWhere (selected, PRedo); tr[selected].redo = 0; }
                }
                undoLayer (selected);
            }
            if (! holdClearDone && held > (int64_t) (3.0 * sr)) { holdClearDone = true; freeTrack (selected); }
        }

        // the DAW's transport: stop with it, start again with it
        if (transport)
        {
            if (dawPlaying && ! wasDaw)
                for (int ti = 0; ti < kTracks; ++ti)
                {
                    auto& t = tr[ti];
                    if (t.lenBeats > 0.0 && ! t.anchored && ! t.synced) { t.anchored = true; t.anchor = curBeat - (t.state == Stopped ? 0.0 : t.pos / std::max (1, t.len) * t.lenBeats); }
                    if (t.resume && t.state == Stopped) startPlay (ti, 0);
                    t.resume = false;
                }
            if (! dawPlaying && wasDaw)
                for (int ti = 0; ti < kTracks; ++ti)
                    if (running (ti) || tr[ti].state == Recording) { if (tr[ti].state == Recording) closeLoop (ti, 0, false, 0); stopNow (ti, StopInstant); tr[ti].resume = true; }
            if (dawPlaying) lockToDaw();
        }
        wasDaw = dawPlaying;
        for (int ti = 0; ti < kTracks; ++ti)   // waiting for a first loop that has stopped meanwhile: act now
            if (tr[ti].pending != PendNone && tr[ti].when == WhenMasterWrap && ! masterOkFor (ti)) { const int p = tr[ti].pending; perform (ti, p, 0, false); }
        runJobs (n);
        const float meterDecay = std::exp (-float (n) / (0.15f * float (sr)));
        for (auto& t : tr) t.meter *= meterDecay;

        for (int i = 0; i < n; ++i, ++clock)
        {
            const float inL = L[i], inR = R[i];
            pre[0][(size_t) preW] = inL; pre[1][(size_t) preW] = inR;
            if (++preW >= preLen) preW = 0;
            curBeat = ctx.beatPos + double (i) / spb;
            if (i == 0 && nCmd > 0) { const int k = nCmd; nCmd = 0; for (int c = 0; c < k; ++c) runCommand (cmdBuf[c]); }
            const float e = env.tick (std::max (std::fabs (inL), std::fabs (inR)));
            for (int ti = 0; ti < kTracks; ++ti)
            {
                auto& t = tr[ti];
                if (t.state == Armed && t.pending == PendNone && (! firstNote || e > 0.012f)) request (ti, PendRec);
                if (t.pending != PendNone && t.when == WhenClock && clock >= t.pendAt) { const int p = t.pending; perform (ti, p, (int) (clock - t.pendAt), true); }
            }
            masterWrapped = false;
            float oL = 0.0f, oR = 0.0f;
            const int m0 = master;
            if (m0 >= 0) stepTrack (m0, inL, inR, oL, oR);
            if (masterWrapped)
                for (int ti = 0; ti < kTracks; ++ti)
                    if (ti != m0 && tr[ti].pending != PendNone && tr[ti].when == WhenMasterWrap) { const int p = tr[ti].pending; perform (ti, p, 0, false); }
            for (int ti = 0; ti < kTracks; ++ti) if (ti != m0) stepTrack (ti, inL, inR, oL, oR);
            L[i] = inL + oL; R[i] = inR + oR;
        }
        if (nCmd > 0) { const int k = nCmd; nCmd = 0; for (int c = 0; c < k; ++c) runCommand (cmdBuf[c]); }   // n == 0
        publish();
    }

    // keep loops recorded on the beat grid where the DAW's bars say they should be (after a jump or a loop in the DAW)
    void lockToDaw()
    {
        const double tol = std::max (256.0, 0.006 * sr);
        auto fix = [&] (int ti, double expect)
        {
            auto& t = tr[ti];
            const double half = 0.5 * t.len;
            const double diff = posMod (t.pos - expect + half, (double) t.len) - half;
            if (std::fabs (diff) <= tol) return;
            if (t.state == Overdubbing) flushDub (ti);
            t.pos = posMod (expect, (double) t.len);
            setFade (t, 0.0f, 1.0f, 0.003f);
        };
        auto steady = [&] (int ti) { const auto& t = tr[ti]; return running (ti) && t.tape == 1.0f && std::fabs (t.speed - 1.0) < 1.0e-9 && std::fabs (targetSpeed (ti) - 1.0) < 1.0e-9; };
        if (master >= 0 && steady (master))
        {
            auto& m = tr[master];
            if (m.anchored && m.lenBeats > 0.0 && std::fabs (m.lenBeats * spb - m.len) < 0.005 * m.len)
            {
                const double rel = curBeat - m.anchor;
                const double expect = posMod (rel, m.lenBeats) / m.lenBeats * m.len;
                const double half = 0.5 * m.len;
                if (std::fabs (posMod (m.pos - expect + half, (double) m.len) - half) > tol) masterCycles = (int64_t) std::floor (rel / m.lenBeats);
                fix (master, expect);
            }
        }
        for (int ti = 0; ti < kTracks; ++ti)
        {
            if (ti == master || ! steady (ti)) continue;
            auto& t = tr[ti];
            if (t.synced && masterOkFor (ti) && steady (master)) fix (ti, startPos (ti));
            else if (! t.synced && t.anchored && t.lenBeats > 0.0 && std::fabs (t.lenBeats * spb - t.len) < 0.005 * t.len)
                fix (ti, posMod (curBeat - t.anchor, t.lenBeats) / t.lenBeats * t.len);
        }
    }

    void publish()
    {
        st[StSelected] = (float) selected;
        st[StMemUsed] = 1.0f - float (freeTop) / float (std::max (1, poolPages));
        st[StMemFull] = clock < memFullUntil ? 1.0f : 0.0f;
        st[StMaster] = (float) master;
        st[StMemSeconds] = float (double (poolPages) * kPage / sr);
        st[StBeatsPerBar] = (float) bpb;
        const bool bins = clock - lastBins > (int64_t) (0.04 * sr);
        if (bins) lastBins = clock;
        bool anyRec = false, anyPlay = false;
        for (int ti = 0; ti < kTracks; ++ti)
        {
            const auto& t = tr[ti];
            float* s = st + StTrack0 + ti * kTrackStatus;
            s[TsState] = (float) t.state;
            s[TsLen] = float (t.len / sr);
            if (t.state == Recording)
                s[TsPos] = t.synced && master >= 0 && tr[master].len > 0 ? float (tr[master].pos / tr[master].len)
                         : (barLen > 0 ? float (t.len) / float (barLen) : 0.0f);
            else s[TsPos] = t.len > 0 ? float (t.pos / t.len) : 0.0f;
            s[TsUndo] = (float) t.undo; s[TsRedo] = (float) t.redo;
            s[TsPending] = (float) t.pending;
            double wait = 0.0;
            if (t.pending != PendNone)
            {
                if (t.when == WhenClock) wait = double (t.pendAt - clock) / sr;
                else if (t.when == WhenMasterWrap && master >= 0)
                {
                    const auto& m = tr[master]; const double sp = std::max (1.0e-3, std::fabs (m.speed * m.tape));
                    wait = (m.speed >= 0.0 ? m.len - m.pos : m.pos) / sp / sr;
                }
                else if (t.when == WhenOwnWrap) { const double sp = std::max (1.0e-3, std::fabs (t.speed * t.tape)); wait = (t.speed >= 0.0 ? t.len - t.pos : t.pos) / sp / sr; }
            }
            s[TsWait] = (float) std::max (0.0, wait);
            s[TsMeter] = t.meter;
            s[TsBeats] = (float) t.lenBeats;
            s[TsFlags] = float ((t.synced ? FlagSynced : 0) | (t.anchored ? FlagLocked : 0) | (stopping (ti) ? FlagStopping : 0)
                              | (t.busy ? FlagBusy : 0) | (t.state == Overdubbing && dubMode == 1 ? FlagReplace : 0));
            if (bins)
            {
                float* bn = st + StBins + ti * kBins;
                const int np = t.len > 0 ? ((t.len - 1) >> kPageBits) + 1 : 0;
                for (int b = 0; b < kBins; ++b)
                {
                    float pk = 0.0f;
                    if (np > 0)
                    {
                        const int p0 = b * np / kBins, p1 = std::max (p0 + 1, (b + 1) * np / kBins);
                        for (int pi = p0; pi < p1 && pi < t.nPages; ++pi) pk = std::max (pk, meta[(size_t) t.table[(size_t) pi]].peak);
                    }
                    bn[b] = pk;
                }
            }
            anyRec = anyRec || t.state == Recording || t.state == Overdubbing;
            anyPlay = anyPlay || t.state == Playing;
        }
        // the slot card and older code read the selected track here
        const auto& s = tr[selected];
        status[0] = (float) s.state;
        status[1] = float (s.len / sr);
        status[2] = st[StTrack0 + selected * kTrackStatus + TsPos];
        status[3] = (s.undo > 0 || s.redo > 0 ? 1.0f : 0.0f) + (s.undo == 0 && s.redo > 0 ? 2.0f : 0.0f);
        meter = anyRec ? 1.0f : (anyPlay ? 0.5f : 0.0f);
    }
};

std::unique_ptr<Effect> createLooper() { return std::make_unique<LooperFx>(); }
} // namespace oc
