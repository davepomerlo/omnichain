// Mic & Room (v2.10): virtual microphones on the cabinet, for after a Cab IR, a NAM full rig or Amp + Cab.
// Each mic has a type (its frequency response), a position on the speaker (centre of the cone is bright, the edge
// darker) and a shared distance (close = proximity bass, far = a floor bounce and less top). A second mic can be
// blended in, and a room mic adds early reflections and a short diffuse tail.
#include "Effects.h"
#include "DspCommon.h"

namespace oc
{
namespace
{
constexpr int kMicBq = 8;
constexpr float kTaps[6] = { 7.1f, 11.3f, 16.9f, 23.7f, 31.3f, 41.9f };
constexpr float kTapGain[6] = { 0.62f, 0.5f, 0.42f, 0.33f, 0.27f, 0.21f };
constexpr float kCombMs[4] = { 29.7f, 37.1f, 41.1f, 43.7f };
}

struct MicRoomFx final : Effect
{
    struct Mic
    {
        Biquad q[kMicBq];
        float last[3] = { -1, -1, -1 };          // type, position, distance it was designed for
        int n = 0;
        // designs the mic's filters: type 0 Dynamic 57, 1 Dynamic 421, 2 Condenser 414, 3 Ribbon 121
        void design (int type, float pos, float distCm, double sr)
        {
            n = 0;
            auto add = [&] (Biquad::Type t, float f, float qq, float g) { if (n < kMicBq) q[n++].set (t, std::min (f, float (sr) * 0.45f), qq, g, sr); };
            switch (type)
            {
                case 0: add (Biquad::HP, 90, 0.7f, 0); add (Biquad::Peak, 5500, 1.0f, 5.0f); add (Biquad::Peak, 200, 0.8f, -1.5f); add (Biquad::LP, 13500, 0.7f, 0); break;
                case 1: add (Biquad::HP, 60, 0.7f, 0); add (Biquad::Peak, 4500, 0.9f, 3.5f); add (Biquad::Peak, 350, 1.0f, -2.0f); add (Biquad::LP, 15000, 0.7f, 0); break;
                case 2: add (Biquad::HP, 30, 0.7f, 0); add (Biquad::HighShelf, 9000, 0.7f, 2.5f); add (Biquad::Peak, 3000, 0.7f, 1.0f); add (Biquad::LP, 20000, 0.7f, 0); break;
                default: add (Biquad::HP, 35, 0.7f, 0); add (Biquad::LowShelf, 180, 0.7f, 2.5f); add (Biquad::HighShelf, 5000, 0.6f, -5.0f); add (Biquad::LP, 9000, 0.6f, 0); break;
            }
            const float p = clampf (pos, 0.0f, 1.0f);
            add (Biquad::HighShelf, 2200, 0.6f, -14.0f * std::pow (p, 1.3f));     // off the cap: the top falls away
            add (Biquad::Peak, 1100, 0.9f, 2.5f * p);                                // ... and the cone's mids come forward
            const float dn = clampf (std::log (std::max (distCm, 1.0f)) / std::log (30.0f), 0.0f, 1.0f);
            const float prox = (type == 2 ? 0.6f : 1.0f) * ((1.0f - dn) * 6.0f - 1.0f);
            add (Biquad::LowShelf, 160, 0.7f, prox);                                 // proximity effect
            add (Biquad::HighShelf, 8000, 0.7f, -3.0f * dn);                         // air loss with distance
        }
        inline float tick (float x, int c) { for (int i = 0; i < n; ++i) x = q[i].tick (x, c); return x; }
        void reset() { for (auto& b : q) b.reset(); }
    };
    struct Comb
    {
        DelayLine d; float fb = 0.7f, damp = 0.3f, z = 0; int len = 1;
        inline float tick (float x) { const float y = d.at (len - 1); z = y + damp * (z - y); d.push (x + z * fb); return y; }
    };
    struct Ap
    {
        DelayLine d; int len = 1;
        inline float tick (float x) { const float y = d.at (len - 1); const float v = x + 0.5f * y; d.push (v); return y - 0.5f * v; }
    };

    Mic mic[2];
    DelayLine floorD[2], erD[2];
    Comb comb[2][4]; Ap ap[2][2];
    OnePole roomLP[2], roomHP[2];
    Smooth blend, room, reflG, reflT, outTrim;
    float last[8] = { -1, -1, -1, -1, -1, -1, -1, -1 };
    float tapS[2][6] = {};
    bool roomWasOn = false;

    void prepare (double s, int b) override
    {
        Effect::prepare (s, b);
        for (int c = 0; c < 2; ++c)
        {
            floorD[c].init ((int) (sr * 0.004) + 4);
            erD[c].init ((int) (sr * 0.1) + 4);
            for (auto& k : comb[c]) k.d.init ((int) (sr * 0.06) + 4);
            for (auto& a : ap[c]) a.d.init ((int) (sr * 0.008) + 4);
            roomLP[c].setHz (6500.0f, sr); roomHP[c].setHz (120.0f, sr);
        }
        for (auto* sm : { &blend, &room, &reflG, &reflT, &outTrim }) sm->setTime (40.0f, sr);
        for (auto& x : last) x = -1;
        for (auto& m : mic) for (auto& l : m.last) l = -1;
        reset();
    }
    void reset() override
    {
        for (auto& m : mic) m.reset();
        for (int c = 0; c < 2; ++c)
        {
            floorD[c].clear(); erD[c].clear(); roomLP[c].reset(); roomHP[c].reset();
            for (auto& k : comb[c]) { k.d.clear(); k.z = 0; }
            for (auto& a : ap[c]) a.d.clear();
        }
        for (auto* sm : { &blend, &room, &reflG, &reflT, &outTrim }) sm->reset (-1.0f);
    }
    void process (float* L, float* R, int n, const float* v, const Context&) override
    {
        const int type1 = std::clamp ((int) v[0], 0, 3), type2 = std::clamp ((int) v[3], 0, 4) - 1;   // -1 = no second mic
        const float dist = clampf (v[2], 1.0f, 30.0f);
        const float pos[2] = { clampf (v[1] * 0.01f, 0.0f, 1.0f), clampf (v[4] * 0.01f, 0.0f, 1.0f) };
        const int types[2] = { type1, std::max (0, type2) };
        for (int m = 0; m < 2; ++m)
            if (mic[m].last[0] != (float) types[m] || mic[m].last[1] != pos[m] || mic[m].last[2] != dist)
            {
                mic[m].design (types[m], pos[m], dist, sr);
                mic[m].last[0] = (float) types[m]; mic[m].last[1] = pos[m]; mic[m].last[2] = dist;
            }
        const float size = clampf (v[7] * 0.01f, 0.0f, 1.0f);
        if (size != last[7])
        {
            const float rt = 0.25f + 0.9f * size;                                  // seconds
            for (int c = 0; c < 2; ++c)
            {
                for (int k = 0; k < 4; ++k)
                {
                    auto& cb = comb[c][k];
                    const float ms = kCombMs[k] * (0.4f + 0.8f * size) * (c ? 1.031f : 1.0f);
                    cb.len = std::clamp ((int) (ms * 0.001f * float (sr)), 1, cb.d.size() - 2);
                    cb.fb = std::pow (10.0f, -3.0f * ms * 0.001f / rt);
                    cb.damp = 0.35f;
                }
                ap[c][0].len = std::clamp ((int) ((c ? 5.3f : 5.0f) * 0.001f * float (sr)), 1, ap[c][0].d.size() - 2);
                ap[c][1].len = std::clamp ((int) ((c ? 1.9f : 1.7f) * 0.001f * float (sr)), 1, ap[c][1].d.size() - 2);
                for (int t = 0; t < 6; ++t) tapS[c][t] = (kTaps[t] * (0.5f + 1.5f * size) + (c ? 1.7f * float (t % 3) : 0.0f)) * 0.001f * float (sr);
            }
        }
        for (int k = 0; k < 8; ++k) last[k] = v[k];
        const float dn = clampf (std::log (dist) / std::log (30.0f), 0.0f, 1.0f);
        blend.tgt = type2 < 0 ? 0.0f : clampf (v[5] * 0.01f, 0.0f, 1.0f);
        room.tgt = clampf (v[6] * 0.01f, 0.0f, 1.0f);
        reflG.tgt = 0.12f + 0.33f * dn;
        reflT.tgt = (0.15f + 1.6f * dn) * 0.001f * float (sr);
        outTrim.tgt = 1.0f / (1.0f + 0.5f * reflG.tgt);
        for (auto* sm : { &blend, &room, &reflG, &reflT, &outTrim }) if (sm->cur < 0.0f) sm->reset (sm->tgt);

        const bool roomOn = room.tgt > 0.0f || room.cur > 0.0f;
        if (roomOn && ! roomWasOn)
            for (int c = 0; c < 2; ++c) for (auto& k : comb[c]) { k.d.clear(); k.z = 0; }
        roomWasOn = roomOn;
        float* ch[2] = { L, R };
        for (int i = 0; i < n; ++i)
        {
            const float bl = blend.next(), rm = room.next(), rg = reflG.next(), rt = reflT.next(), tr = outTrim.next();
            const bool two = type2 >= 0 || bl > 0.0f;
            float roomIn[2];
            for (int c = 0; c < 2; ++c)
            {
                const float x = ch[c][i];
                floorD[c].push (x);
                const float xr = x + rg * floorD[c].read (rt);                     // the floor bounce
                float y = mic[0].tick (xr, c);
                if (two) y = y * (1.0f - bl) + mic[1].tick (xr, c) * bl;
                y *= tr;
                ch[c][i] = y;
                roomIn[c] = roomHP[c].hp (roomLP[c].lp (x));
            }
            for (int c = 0; c < 2; ++c) erD[c].push (roomIn[c]);
            if (rm > 0.0f || room.tgt > 0.0f)
            {
                for (int c = 0; c < 2; ++c)
                {
                    float er = 0.0f;
                    for (int t = 0; t < 6; ++t) er += kTapGain[t] * erD[c].read (tapS[c][t]) * ((t & 1) ? -1.0f : 1.0f);
                    float tail = 0.0f;
                    const float tin = erD[c].read (tapS[c][2]) * 0.3f;
                    for (auto& cb : comb[c]) tail += cb.tick (tin);
                    tail = ap[c][1].tick (ap[c][0].tick (tail * 0.5f));
                    ch[c][i] += rm * 0.7f * (er * 0.6f + tail);
                }
            }
        }
    }
};

std::unique_ptr<Effect> createMicRoom() { return std::make_unique<MicRoomFx>(); }
} // namespace oc
