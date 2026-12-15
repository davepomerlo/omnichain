// Tone Match (v2.10): see ToneMatch.h. A 30-band third-octave graphic EQ whose band gains are solved so that the
// combined response hits the matching curve at every band centre (overlapping bands are corrected for).
#include "Effects.h"
#include "DspCommon.h"
#include "ToneMatch.h"

namespace oc
{
using namespace match;

namespace
{
constexpr float kQ = 4.32f;                      // a third-octave graphic EQ band
constexpr float kProbeDb = 6.0f;

// magnitude in dB of a biquad at frequency f
float biquadDb (const Biquad& q, float f, double sr)
{
    const double w = 6.283185307179586 * f / sr;
    const double c1 = std::cos (w), s1 = std::sin (w), c2 = std::cos (2 * w), s2 = std::sin (2 * w);
    const double nr = q.b0 + q.b1 * c1 + q.b2 * c2, ni = -(q.b1 * s1 + q.b2 * s2);
    const double dr = 1.0 + q.a1 * c1 + q.a2 * c2, di = -(q.a1 * s1 + q.a2 * s2);
    return (float) (10.0 * std::log10 ((nr * nr + ni * ni) / (dr * dr + di * di) + 1.0e-30));
}
} // namespace

struct ToneMatchFx final : Effect
{
    Biquad band[kBands];
    float gain[kBands] = {};                     // dB actually set on each band
    float shown[kBands] = {}, want[kBands] = {}; // the curve heard now (smoothed) and the one asked for
    float inter[kBands][kBands] = {};            // response of band j at the centre of band i, per dB of gain
    bool usable[kBands] = {};
    Analyzer learner, live;
    std::vector<float> mono;
    Smooth outG;
    int learning = 0, serial = 0;
    float st[kNumStatus] = {};
    float liveDb[kBands] = {};

    ToneMatchFx() { usesExt = true; statusX = st; statusXN = kNumStatus; }

    void prepare (double s, int b) override
    {
        Effect::prepare (s, b);
        learner.prepare (sr); live.prepare (sr);
        live.gateDb = -300.0f;
        mono.assign ((size_t) std::max (1, b), 0.0f);
        outG.setTime (30.0f, sr);
        for (int j = 0; j < kBands; ++j)
        {
            usable[j] = bandHz (j) < float (sr) * 0.42f;
            Biquad q; q.set (Biquad::Peak, bandHz (j), kQ, kProbeDb, sr);
            for (int i = 0; i < kBands; ++i) inter[i][j] = biquadDb (q, bandHz (i), sr) / kProbeDb;
        }
        std::fill (st, st + kNumStatus, 0.0f);
        std::fill (liveDb, liveDb + kBands, kNoBand);
        learning = 0;
        reset();
    }
    void reset() override
    {
        for (auto& q : band) q.reset();
        std::fill (gain, gain + kBands, 0.0f);
        std::fill (shown, shown + kBands, 0.0f);
        for (int j = 0; j < kBands; ++j) band[j].set (Biquad::Peak, bandHz (j), kQ, 0.0f, sr);
        outG.reset (-1.0f);
    }
    void command (int c) override
    {
        if (c == CmdLearnMine || c == CmdLearnRef) { learning = c == CmdLearnMine ? 1 : 2; learner.reset(); }
        else if (c == CmdFinish) finish();
        else if (c == CmdCancel) learning = 0;
    }
    void finish()
    {
        if (learning == 0) return;
        float cv[kBands];
        if (learner.frames() >= 4 && learner.curve (cv))
        {
            std::copy (cv, cv + kBands, st + StLearned);
            st[StTarget] = (float) learning;
            st[StSerial] = (float) ++serial;
        }
        learning = 0;
    }
    // band gains so that the summed response (in dB) lands on the curve at each band centre
    void design()
    {
        float g[kBands];
        for (int j = 0; j < kBands; ++j) g[j] = usable[j] ? shown[j] : 0.0f;
        for (int it = 0; it < 12; ++it)
            for (int i = 0; i < kBands; ++i)
            {
                if (! usable[i]) continue;
                float r = 0; for (int j = 0; j < kBands; ++j) r += inter[i][j] * g[j];
                g[i] += 0.8f * (shown[i] - r);
            }
        for (int j = 0; j < kBands; ++j)
        {
            const float gj = usable[j] ? std::clamp (g[j], -30.0f, 30.0f) : 0.0f;
            if (std::abs (gj - gain[j]) > 1.0e-3f) { gain[j] = gj; band[j].set (Biquad::Peak, bandHz (j), kQ, gj, sr); }
        }
    }
    void process (float* L, float* R, int n, const float* v, const Context&) override
    {
        // 1. what the curve should be
        const bool hasRef = ext != nullptr && ext[ExtBase + ExtHasRef] > 0.5f, hasMine = ext != nullptr && ext[ExtBase + ExtHasMine] > 0.5f;
        if (hasRef && hasMine)
            correction (ext + ExtBase + ExtRef, ext + ExtBase + ExtMine, clampf (v[2], 20.0f, 500.0f), clampf (v[3], 2000.0f, 20000.0f),
                        clampf (v[1] * 0.01f, 0.0f, 1.0f), clampf (v[4], 1.0f, 24.0f), clampf (v[0] * 0.01f, 0.0f, 1.0f), sr, want);
        else
            std::fill (want, want + kBands, 0.0f);
        // 2. glide towards it (about 60 ms), so turning Amount or learning again never clicks
        const float a = 1.0f - std::exp (-float (n) / (0.06f * float (sr)));
        float moved = 0.0f;
        for (int b = 0; b < kBands; ++b) { const float d = want[b] - shown[b]; shown[b] += std::abs (d) < 0.01f ? d : d * a; moved = std::max (moved, std::abs (d)); }
        if (moved > 0.0f) design();

        // 3. learn from the input (before the EQ)
        for (int done = 0; done < n;)
        {
            const int k = std::min (n - done, (int) mono.size());
            for (int i = 0; i < k; ++i) mono[(size_t) i] = 0.5f * (L[done + i] + R[done + i]);
            if (learning != 0) learner.push (mono.data(), k);
            done += k;
        }
        if (learning != 0 && learner.secondsCounted() >= kLearnSeconds) finish();

        // 4. the EQ
        outG.tgt = dbToGain (clampf (v[5], -24.0f, 24.0f));
        if (outG.cur < 0.0f) outG.reset (outG.tgt);
        int active[kBands], na = 0;
        for (int b = 0; b < kBands; ++b) if (usable[b] && std::abs (gain[b]) > 0.02f) active[na++] = b;
        for (int i = 0; i < n; ++i)
        {
            float l = L[i], r = R[i];
            for (int j = 0; j < na; ++j) { auto& q = band[active[j]]; l = q.tick (l, 0); r = q.tick (r, 1); }
            const float g = outG.next();
            L[i] = l * g; R[i] = r * g;
        }

        // 5. read-outs: the output's spectrum for the display
        for (int done = 0; done < n;)
        {
            const int k = std::min (n - done, (int) mono.size());
            for (int i = 0; i < k; ++i) mono[(size_t) i] = 0.5f * (L[done + i] + R[done + i]);
            if (live.push (mono.data(), k) > 0)
                for (int b = 0; b < kBands; ++b)
                {
                    const float x = live.lastFrame()[b];
                    liveDb[b] = liveDb[b] < -150.0f ? x : (x > liveDb[b] ? 0.5f * (x + liveDb[b]) : liveDb[b] * 0.85f + x * 0.15f);
                }
            done += k;
        }
        float pk = 0.0f;
        for (int i = 0; i < n; ++i) pk = std::max (pk, std::max (std::abs (L[i]), std::abs (R[i])));
        st[StLearning] = (float) learning;
        st[StSeconds] = learner.secondsCounted();
        st[StInput] = 20.0f * std::log10 (pk + 1.0e-9f);
        st[StActive] = hasRef && hasMine ? 1.0f : 0.0f;
        for (int b = 0; b < kBands; ++b) { st[StCorr + b] = shown[b]; st[StLive + b] = liveDb[b]; }
        meter = learning != 0 ? std::min (1.0f, learner.secondsCounted() / kLearnSeconds) : 0.0f;
    }
};

std::unique_ptr<Effect> createToneMatch() { return std::make_unique<ToneMatchFx>(); }
} // namespace oc
