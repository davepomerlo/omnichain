// Smart pitch (v2.10):
//  * Smart Harmony: one or two harmony voices that follow the key. It hears the note you play, finds it in the chosen
//    key and scale, and shifts each voice by the scale's own interval (a 3rd above C in C major is E, above D it's F).
//  * Capo / Whammy: shifts everything you play (chords too): a virtual capo or down-tuning, a whammy pedal that sweeps
//    to the interval, or a dry + shifted blend.
#include "Effects.h"
#include "DspCommon.h"

namespace oc
{
namespace
{
// scale notes (semitones above the key) and how many there are
struct Scale { int n; int s[7]; };
constexpr Scale kScales[7] = {
    { 7, { 0, 2, 4, 5, 7, 9, 11 } },     // Major
    { 7, { 0, 2, 3, 5, 7, 8, 10 } },     // Minor
    { 7, { 0, 2, 3, 5, 7, 9, 10 } },     // Dorian
    { 7, { 0, 2, 4, 5, 7, 9, 10 } },     // Mixolydian
    { 7, { 0, 2, 3, 5, 7, 8, 11 } },     // Harmonic minor
    { 5, { 0, 2, 4, 7, 9 } },            // Major pentatonic
    { 5, { 0, 3, 5, 7, 10 } } };         // Minor pentatonic
// voice choices: Off, Octave down, 6th down, 5th down, 4th down, 3rd down, Unison, 3rd up, 4th up, 5th up, 6th up, Octave up
// as scale steps for a 7-note scale (an octave = all the notes of the scale)
constexpr int kVoiceSteps[12] = { 0, -7, -5, -4, -3, -2, 0, 2, 3, 4, 5, 7 };

// scale step for a 7-note interval in a 5-note scale (3rd -> 1 note, 4th -> 2, 5th -> 3, 6th -> 4, octave -> 5)
int stepsFor (int voice, int scaleN)
{
    const int s = kVoiceSteps[voice];
    if (scaleN == 7) return s;
    static const int map[8] = { 0, 0, 1, 2, 3, 4, 4, 5 };
    const int a = std::abs (s);
    return s < 0 ? -map[a] : map[a];
}

// the semitones from scale note `idx` (counted from the key, across octaves) to the one `steps` further
int intervalFrom (const Scale& sc, int idx, int steps)
{
    auto semis = [&] (int i) { const int oct = (i >= 0 ? i / sc.n : -((-i + sc.n - 1) / sc.n)); return oct * 12 + sc.s[i - oct * sc.n]; };
    return semis (idx + steps) - semis (idx);
}

// a small monophonic pitch detector (YIN on a 2x-decimated ring), run every few milliseconds on the audio thread
struct NoteFinder
{
    std::vector<float> ring, work, d;
    int w = 0, dec = 2, since = 0, hop = 256;
    double rate = 24000.0;
    float lp = 0;
    void prepare (double sr)
    {
        dec = sr > 120000.0 ? 8 : sr > 60000.0 ? 4 : 2;
        rate = sr / dec;
        ring.assign (1024, 0.0f); work.assign (1024, 0.0f); d.assign (512, 0.0f);
        hop = std::max (64, (int) (rate * 0.008));
        w = 0; since = 0; lp = 0;
    }
    int phase = 0;
    // returns true when a new estimate was made; hz = 0 if no clear note
    bool push (float x, float& hz, float& clarity)
    {
        lp += 0.35f * (x - lp);                          // a gentle anti-alias before keeping every dec-th sample
        if (++phase < dec) return false;
        phase = 0;
        ring[(size_t) w] = lp; w = (w + 1) & 1023;
        if (++since < hop) return false;
        since = 0;
        for (int i = 0; i < 1024; ++i) work[(size_t) i] = ring[(size_t) ((w + i) & 1023)];
        float pk = 0; for (int i = 512; i < 1024; ++i) pk = std::max (pk, std::fabs (work[(size_t) i]));
        hz = 0; clarity = 0;
        if (pk < 0.004f) return true;
        const int maxLag = std::min (500, (int) (rate / 70.0)), minLag = std::max (2, (int) (rate / 1500.0)), W = 1024 - maxLag;
        double run = 0; d[0] = 1;
        for (int tau = 1; tau <= maxLag; ++tau)
        {
            float s = 0; const float* a = work.data() + (1024 - W - maxLag) + maxLag; const float* b = a - tau;
            for (int j = 0; j < W; j += 2) { const float df = a[j] - b[j]; s += df * df; }
            run += s;
            d[(size_t) tau] = run > 0 ? s * tau / (float) run : 1.0f;
        }
        int best = -1;
        for (int tau = minLag; tau < maxLag; ++tau)
            if (d[(size_t) tau] < 0.15f) { while (tau + 1 < maxLag && d[(size_t) tau + 1] < d[(size_t) tau]) ++tau; best = tau; break; }
        if (best < 0) return true;
        const float y0 = d[(size_t) best - 1], y1 = d[(size_t) best], y2 = d[(size_t) best + 1];
        const float den = y0 - 2 * y1 + y2;
        const float t = best + (std::fabs (den) > 1e-9f ? 0.5f * (y0 - y2) / den : 0.0f);
        hz = (float) (rate / t); clarity = 1.0f - y1;
        return true;
    }
};
} // namespace

struct HarmonyFx final : Effect
{
    GrainShifter sh[2][2];                 // [voice][channel]
    DelayLine hum[2];                      // a few ms of delay per voice (Humanize)
    NoteFinder finder;
    float note = -1.0f;                    // the MIDI note being harmonised (-1 = none yet)
    float semis[2] = { 0, 0 }, cur[2] = { 0, 0 };
    int heard = 0;
    Smooth lv[2], dry;
    void prepare (double s, int b) override
    {
        Effect::prepare (s, b);
        for (auto& v : sh) for (auto& g : v) g.init ((int) (0.06 * sr));
        for (auto& h : hum) h.init ((int) (0.03 * sr) + 4);
        finder.prepare (sr);
        for (auto* sm : { &lv[0], &lv[1], &dry }) sm->setTime (20.0f, sr);
        reset();
    }
    void reset() override
    {
        for (auto& v : sh) for (auto& g : v) g.clear();
        for (auto& h : hum) h.clear();
        note = -1.0f; semis[0] = semis[1] = cur[0] = cur[1] = 0; heard = 0;
        for (auto* sm : { &lv[0], &lv[1], &dry }) sm->reset (-1.0f);
    }
    void process (float* L, float* R, int n, const float* v, const Context&) override
    {
        const int key = std::clamp ((int) v[0], 0, 11), scale = std::clamp ((int) v[1], 0, 6);
        const int voice[2] = { std::clamp ((int) v[2], 0, 11), std::clamp ((int) v[3], 0, 11) };
        const auto& sc = kScales[scale];
        lv[0].tgt = voice[0] == 0 ? 0.0f : v[4] * 0.01f;
        lv[1].tgt = voice[1] == 0 ? 0.0f : v[5] * 0.01f;
        dry.tgt = v[6] * 0.01f;
        const float humz = clampf (v[7] * 0.01f, 0.0f, 1.0f);
        for (auto* sm : { &lv[0], &lv[1], &dry }) if (sm->cur < 0.0f) sm->reset (sm->tgt);
        const float win = 0.035f * float (sr);
        const float glide = 1.0f - std::exp (-1.0f / (0.006f * float (sr)));
        const float detune[2] = { -6.0f * humz, 7.0f * humz };                  // cents
        const float lag[2] = { (2.0f + 9.0f * humz) * 0.001f * float (sr), (4.0f + 14.0f * humz) * 0.001f * float (sr) };
        auto retarget = [&]
        {
            if (note < 0.0f) return;
            // the scale note nearest to what's played, then each voice moves along the scale from it
            const int m = (int) std::lround (note);
            int bestIdx = 0, bestDist = 99;
            for (int oct = -1; oct <= 11; ++oct)
                for (int k = 0; k < sc.n; ++k)
                {
                    const int mn = key + 12 * oct + sc.s[k];
                    if (std::abs (mn - m) < bestDist) { bestDist = std::abs (mn - m); bestIdx = (oct + 1) * sc.n + k; }
                }
            const int idx = bestIdx - sc.n;                                       // scale index counted from the key at octave 0
            const int rootNote = key + (idx >= 0 ? idx / sc.n : -((-idx + sc.n - 1) / sc.n)) * 12 + sc.s[((idx % sc.n) + sc.n) % sc.n];
            for (int k = 0; k < 2; ++k)
                semis[k] = voice[k] == 0 ? 0.0f : float (intervalFrom (sc, idx, stepsFor (voice[k], sc.n))) + float (rootNote - m);
        };
        retarget();
        float ys[2][2];
        for (int i = 0; i < n; ++i)
        {
            float hz = 0, cl = 0;
            if (finder.push (0.5f * (L[i] + R[i]), hz, cl))
            {
                if (hz > 0.0f && cl > 0.8f)
                {
                    const float mn = 69.0f + 12.0f * std::log2 (hz / 440.0f);
                    if (note < 0.0f || std::fabs (mn - note) > 0.6f) { if (++heard >= 2) { note = mn; heard = 0; retarget(); } }
                    else { note = mn; heard = 0; }
                }
                else heard = 0;
            }
            for (int k = 0; k < 2; ++k) cur[k] += (semis[k] - cur[k]) * glide;
            const float d = dry.next(), l0 = lv[0].next(), l1 = lv[1].next();
            float* ch[2] = { L, R };
            for (int k = 0; k < 2; ++k)
            {
                const float lvl = k == 0 ? l0 : l1;
                hum[k].push (0.5f * (L[i] + R[i]));
                if (lvl <= 0.0f && (k == 0 ? lv[0].tgt : lv[1].tgt) <= 0.0f) { ys[k][0] = ys[k][1] = 0; continue; }
                const float ratio = std::exp2 ((cur[k] + detune[k] * 0.01f) / 12.0f);
                const float x = hum[k].read (lag[k]);
                const float y = sh[k][0].tick (x, ratio, win) * lvl;
                // voice 1 a little left, voice 2 a little right
                ys[k][0] = y * (k == 0 ? 1.0f : 0.7f);
                ys[k][1] = y * (k == 0 ? 0.7f : 1.0f);
            }
            for (int c = 0; c < 2; ++c) ch[c][i] = ch[c][i] * d + ys[0][c] + ys[1][c];
        }
        status[0] = note;
        status[1] = semis[0]; status[2] = semis[1];
        meter = note >= 0.0f ? 1.0f : 0.0f;
    }
};

struct CapoFx final : Effect
{
    GrainShifter sh[2];
    OnePole tone[2];
    Smooth amt, dry, wet;
    float pedalCur = 0;
    void prepare (double s, int b) override
    {
        Effect::prepare (s, b);
        for (auto& g : sh) g.init ((int) (0.12 * sr));
        for (auto* sm : { &amt, &dry, &wet }) sm->setTime (25.0f, sr);
        reset();
    }
    void reset() override { for (auto& g : sh) g.clear(); for (auto& t : tone) t.reset(); for (auto* sm : { &amt, &dry, &wet }) sm->reset (-1.0f); pedalCur = -1; }
    void process (float* L, float* R, int n, const float* v, const Context&) override
    {
        // Shift (st), Fine (ct), Mode (0 Capo / tuning, 1 Whammy, 2 Harmony), Pedal (%), Dry (%), Tracking (%), Tone (Hz)
        const int mode = std::clamp ((int) v[2], 0, 2);
        const float shift = v[0] + v[1] * 0.01f;
        const float pedal = clampf (v[3] * 0.01f, 0.0f, 1.0f);
        amt.tgt = mode == 1 ? pedal * shift : shift;
        dry.tgt = mode == 2 ? v[4] * 0.01f : 0.0f;          // Dry only in Harmony mode: capo and whammy replace the sound
        wet.tgt = 1.0f;
        for (auto* sm : { &amt, &dry, &wet }) if (sm->cur < -0.5f) sm->reset (sm->tgt);
        amt.setTime (mode == 1 ? 12.0f : 25.0f, sr);
        const float w = lerp (0.02f, 0.09f, clampf (v[5] * 0.01f, 0.0f, 1.0f)) * float (sr);
        const bool toneOn = v[6] < 19500.0f;
        tone[0].setHz (clampf (v[6], 500.0f, 20000.0f), sr); tone[1].a = tone[0].a;
        float* ch[2] = { L, R };
        for (int i = 0; i < n; ++i)
        {
            const float a = amt.next(), d = dry.next();
            const float ratio = std::exp2 (a / 12.0f);
            // at (almost) no shift the shifter's two grains would comb-filter: cross-fade to the straight signal there
            const float k = clampf (std::fabs (a) * 4.0f, 0.0f, 1.0f);
            for (int c = 0; c < 2; ++c)
            {
                const float x = ch[c][i];
                const float s = sh[c].tick (x, ratio, w * (c ? 1.05f : 1.0f));
                const float y = x + k * (s - x);
                ch[c][i] = (toneOn ? tone[c].lp (y) : y) + x * d;
            }
        }
        meter = clampf (std::fabs (amt.cur) / 12.0f, 0.0f, 1.0f);
    }
};

std::unique_ptr<Effect> createHarmony() { return std::make_unique<HarmonyFx>(); }
std::unique_ptr<Effect> createCapo() { return std::make_unique<CapoFx>(); }
} // namespace oc
