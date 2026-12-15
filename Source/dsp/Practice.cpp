#include "Practice.h"
#include <cmath>
#include <algorithm>
#include <climits>

namespace oc::practice
{
namespace
{
constexpr double kTwoPi = 6.283185307179586;
constexpr double kPi = 3.141592653589793;
// one bar of 4 beats. 'X' accent, 'x' hit, 'g' ghost note, 'o' open hi-hat, 'c' crash
struct Pattern { int steps; const char* kick; const char* snare; const char* hat; };
constexpr Pattern kPatterns[kNumStyles] = {
    { 16, "x.......x.x.....", "....X.......X...", "x.x.x.x.x.x.x.x." },   // Rock
    { 16, "x.....x...x.....", "....X.......X...", "xxxXxxxXxxxXxxxX" },   // Pop 16ths
    { 16, "x..x..x...x..x..", "....X..g.g..X..g", "xxxxxxxxxxxxxxox" },   // Funk
    { 12, "x.....x.....",     "...X.....X..",     "x.xx.xx.xx.x"     },   // Shuffle (triplets)
    { 16, "xxxxxxxxxxxxxxxx", "....X.......X...", "x...x...x...x..." },   // Metal
    { 16, "x.........x.....", "........X.......", "x.x.x.x.x.x.x.x." },   // Half-time
    { 16, "x...x...x...x...", "....X.......X...", "x.o.x.o.x.o.x.o." },   // Disco
    { 16, "........x.......", "........X.......", "x.x.x.x.x.x.x.x." },   // Reggae one drop
};
float velOf (char c) { return c == 'X' ? 1.0f : c == 'x' ? 0.72f : c == 'g' ? 0.28f : c == 'o' ? 0.7f : c == 'c' ? 0.9f : 0.0f; }
inline float onePoleA (double hz, double sr) { return (float) std::exp (-kTwoPi * hz / sr); }
inline float polyBlep (float t, float dt)
{
    if (t < dt) { t /= dt; return t + t - t * t - 1.0f; }
    if (t > 1.0f - dt) { t = (t - 1.0f) / dt; return t * t + t + t + 1.0f; }
    return 0.0f;
}
// the drum bus never goes past full scale: untouched below 0.8, rounded off above
inline float softClip (float x)
{
    const float a = std::abs (x);
    return a < 0.8f ? x : std::copysign (0.8f + 0.2f * std::tanh ((a - 0.8f) / 0.2f), x);
}
// the six square-wave oscillators of a classic analogue cymbal / hi-hat (inharmonic, so they sound metallic)
constexpr float kMetal[6] = { 205.3f, 304.4f, 369.6f, 522.7f, 540.0f, 800.0f };
}

// ------------------------------------------------------------------------------------------------ meter
Meter Meter::make (int numerator, int denominator)
{
    Meter m;
    m.num = std::clamp (numerator, 1, 32);
    m.den = denominator >= 8 ? denominator : (denominator <= 2 ? 2 : 4);
    m.barQ = m.num * 4.0 / m.den;
    m.groups = 0;
    if (m.den >= 8)
    {
        // eighth notes (16ths count as halves of them): threes, with twos at the end for what's left (7 = 2+2+3, 5 = 3+2)
        const double eighthQ = 4.0 / m.den * (m.den >= 16 ? 2.0 : 1.0);
        int e = std::max (1, m.den >= 16 ? (m.num + 1) / 2 : m.num);
        int threes = e / 3, twos = 0;
        if (e % 3 == 1) { if (threes > 0) { --threes; twos = 2; } else twos = 0; }
        else if (e % 3 == 2) twos = 1;
        if (e == 1) { m.start[0] = 0; m.len[0] = eighthQ; m.triple[0] = false; m.groups = 1; }
        else
        {
            const bool twosFirst = e == 7;      // 7/8 is usually felt 2+2+3
            double at = 0.0;
            auto add = [&] (int eighths) { if (m.groups >= kMaxGroups) return; m.start[m.groups] = at; m.len[m.groups] = eighths * eighthQ;
                                           m.triple[m.groups] = eighths == 3; at += eighths * eighthQ; ++m.groups; };
            if (twosFirst) { for (int i = 0; i < twos; ++i) add (2); for (int i = 0; i < threes; ++i) add (3); }
            else { for (int i = 0; i < threes; ++i) add (3); for (int i = 0; i < twos; ++i) add (2); }
        }
        m.barQ = 0.0;
        for (int g = 0; g < m.groups; ++g) m.barQ += m.len[g];
    }
    else
    {
        // a group per quarter note (2/2 plays like 4/4)
        m.groups = std::clamp ((int) std::lround (m.barQ), 1, kMaxGroups);
        for (int g = 0; g < m.groups; ++g) { m.start[g] = g; m.len[g] = 1.0; m.triple[g] = false; }
        m.barQ = m.groups;
    }
    return m;
}

int Meter::groupAt (double inBar) const
{
    int g = 0;
    while (g + 1 < groups && inBar + 1.0e-9 >= start[g + 1]) ++g;
    return g;
}

// ------------------------------------------------------------------------------------------------ drums
void Drums::Svf::set (double hz, double q, double sr)
{
    const double g = std::tan (kPi * std::min (hz, sr * 0.45) / sr);
    k = (float) (1.0 / q);
    a1 = (float) (1.0 / (1.0 + g * (g + k))); a2 = (float) g * a1; a3 = (float) g * a2;
}

void Drums::Svf::tick (float x)
{
    const float v3 = x - ic2, v1 = a1 * ic1 + a2 * v3, v2 = ic2 + a2 * ic1 + a3 * v3;
    ic1 = 2.0f * v1 - ic1; ic2 = 2.0f * v2 - ic2;
    lp = v2; bp = v1; hp = x - k * v1 - v2;
}

void Drums::prepare (double sampleRate)
{
    sr = sampleRate;
    static const double ms[4] = { 11.3, 14.9, 19.7, 23.9 };
    for (int i = 0; i < 4; ++i) { rlen[i] = std::max (8, (int) (ms[i] * 0.001 * sr)); rbuf[i].assign ((size_t) rlen[i], 0.0f); }
    rhpA = onePoleA (180.0, sr); rdampA = onePoleA (5500.0, sr);
    meter = Meter::make (4, 4);
    reset();
}

void Drums::reset()
{
    for (auto& v : voices) v.kind = -1;
    lastKey = INT64_MIN; hits = 0;
    for (auto& h : hitsOf) h = 0;
    for (int i = 0; i < 4; ++i) { std::fill (rbuf[i].begin(), rbuf[i].end(), 0.0f); rlp[i] = 0.0f; }
    rpos = 0; rhpState = 0.0f;
}

void Drums::trigger (int kind, float vel)
{
    if (vel <= 0.0f) return;
    if (kind == Hat) for (auto& v : voices) if (v.kind == OpenHat) v.kind = -1;      // a closed hi-hat chokes the open one
    Voice* best = &voices[0];
    for (auto& v : voices) { if (v.kind < 0) { best = &v; break; } if (v.t > best->t) best = &v; }
    *best = Voice();
    auto& v = *best;
    v.kind = kind; v.rng = (seed = seed * 1664525u + 1013904223u) | 1u;
    // a little life: no two hits are quite the same loudness or pitch
    const float r1 = (float) ((seed >> 8) & 0xffff) / 65535.0f - 0.5f, r2 = (float) ((seed >> 4) & 0xfff) / 4095.0f - 0.5f;
    v.vel = std::clamp (vel * (1.0f + 0.08f * r1), 0.05f, 1.1f);
    v.tune = 1.0f + 0.012f * r2;
    switch (kind)
    {
        case Kick:   v.f1.set (2800.0, 0.9, sr); break;                                           // beater click
        case Snare:  v.f1.set (4200.0 * v.tune, 0.65, sr); v.f2.set (1600.0, 0.707, sr); break;  // wires, their low cut
        case Hat: case OpenHat: v.f1.set (10500.0, 1.1, sr); v.f2.set (7200.0, 0.707, sr); break;
        case Crash:  v.f1.set (6500.0, 0.8, sr); v.f2.set (3200.0, 0.707, sr); v.f3.set (12000.0, 0.7, sr); break;
        default:     v.f1.set (900.0, 1.2, sr); break;                                             // toms: stick noise
    }
    if (kind >= Hat && kind <= Crash) for (int i = 0; i < 6; ++i) v.sq[i] = (float) ((seed >> (i * 5)) & 31) / 31.0f;
    ++hits;
    if (kind >= 0 && kind < 9) ++hitsOf[kind];
}

float Drums::render (Voice& v, float& pan)
{
    const float t = v.t, isr = (float) (1.0 / sr);
    v.t += isr;
    v.rng ^= v.rng << 13; v.rng ^= v.rng >> 17; v.rng ^= v.rng << 5;
    const float noise = (float) (int32_t) v.rng * (1.0f / 2147483648.0f);
    float out = 0.0f;
    switch (v.kind)
    {
        case Kick:
        {
            // a sine whose pitch falls fast (the punch) then settles low, a felt-beater click, and gentle saturation
            const float f = (47.0f + 95.0f * std::exp (-t / 0.028f) + 260.0f * std::exp (-t / 0.0025f)) * v.tune;
            v.ph += f * isr; v.ph -= std::floor (v.ph);
            const float att = 1.0f - std::exp (-t / 0.0004f);
            const float body = std::sin ((float) kTwoPi * v.ph) * att * (0.75f * std::exp (-t / 0.30f) + 0.25f * std::exp (-t / 0.06f));
            v.f1.tick (noise);
            const float click = v.f1.bp * 0.9f * std::exp (-t / 0.0035f);
            const float drive = 1.0f + 1.2f * v.vel;
            out = std::tanh ((body * 1.05f + click) * drive) / std::tanh (drive);
            pan = 0.0f; if (t > 1.0f) v.kind = -1;
            break;
        }
        case Snare:
        {
            // two drum-head modes that drop in pitch as they're struck, plus the snare wires (band-passed noise)
            const float bend = 1.0f + 0.18f * std::exp (-t / 0.012f);
            v.ph  += 182.0f * v.tune * bend * isr; v.ph  -= std::floor (v.ph);
            v.ph2 += 331.0f * v.tune * bend * isr; v.ph2 -= std::floor (v.ph2);
            const float head = (std::sin ((float) kTwoPi * v.ph) * 0.65f + std::sin ((float) kTwoPi * v.ph2) * 0.35f)
                                 * std::exp (-t / 0.075f) * (1.0f - std::exp (-t / 0.0003f));
            v.f2.tick (noise); v.f1.tick (v.f2.hp);
            const float wiresDecay = 0.11f + 0.09f * v.vel;      // harder hits ring longer
            const float wires = (v.f1.bp * 1.6f + v.f2.hp * 0.35f) * (0.75f * std::exp (-t / wiresDecay) + 0.6f * std::exp (-t / 0.008f));
            out = std::tanh ((head * 0.9f + wires) * 1.3f) * 0.95f;
            pan = 0.05f; if (t > 0.9f) v.kind = -1;
            break;
        }
        case Hat: case OpenHat: case Crash:
        {
            // band-limited square waves at metallic ratios, mixed with noise, then high-passed
            const float base = v.kind == Crash ? 1.45f : 1.0f;
            float metal = 0.0f;
            for (int i = 0; i < 6; ++i)
            {
                const float dt = kMetal[i] * base * v.tune * isr;
                float& p = v.sq[i];
                p += dt; if (p >= 1.0f) p -= 1.0f;
                float s = p < 0.5f ? 1.0f : -1.0f;
                s += polyBlep (p, dt);
                float p2 = p + 0.5f; if (p2 >= 1.0f) p2 -= 1.0f;
                s -= polyBlep (p2, dt);
                metal += s;
            }
            metal *= 1.0f / 6.0f;
            const float mixN = v.kind == Crash ? 0.55f : 0.4f;
            const float x = metal * (1.0f - mixN) + noise * mixN;
            v.f1.tick (x); v.f2.tick (v.f1.bp);
            float y = v.f2.hp;
            if (v.kind == Crash) { v.f3.tick (noise); y = y * 0.8f + v.f3.bp * 0.45f; }
            const float dec = v.kind == Hat ? 0.028f + 0.03f * v.vel : v.kind == OpenHat ? 0.32f : 1.5f;
            const float env = std::exp (-t / dec) * (1.0f - std::exp (-t / 0.0002f));
            out = y * env * (v.kind == Crash ? 2.2f : 2.6f);
            pan = v.kind == Crash ? -0.4f : 0.3f;
            if (t > dec * 8.0f) v.kind = -1;
            break;
        }
        default:  // toms (high, mid, floor): a sine that drops a little in pitch, with some stick noise
        {
            const float f0 = (v.kind == TomHi ? 196.0f : v.kind == TomMid ? 147.0f : 98.0f) * v.tune;
            const float dec = v.kind == TomHi ? 0.32f : v.kind == TomMid ? 0.4f : 0.5f;
            v.ph += f0 * (1.0f + 0.45f * std::exp (-t / 0.03f)) * isr; v.ph -= std::floor (v.ph);
            v.f1.tick (noise);
            const float tone = std::sin ((float) kTwoPi * v.ph) * std::exp (-t / dec) * (1.0f - std::exp (-t / 0.0004f));
            out = std::tanh ((tone + v.f1.bp * 0.5f * std::exp (-t / 0.012f)) * 1.4f) * 0.9f;
            pan = v.kind == TomHi ? 0.35f : v.kind == TomMid ? 0.05f : -0.4f;
            if (t > dec * 7.0f) v.kind = -1;
            break;
        }
    }
    return out * v.vel;
}

void Drums::room (float& l, float& r)
{
    // feed the room with the kit minus its lowest lows (a dry kick keeps the low end tight)
    const float in = 0.5f * (l + r);
    rhpState = rhpA * (rhpState - in) + in;
    const float x = (in - rhpState) * 0.35f;
    float d[4];
    for (int i = 0; i < 4; ++i)
    {
        const float o = rbuf[i][(size_t) (rpos % rlen[i])];
        rlp[i] = rdampA * (rlp[i] - o) + o;                          // walls soak up the highs
        d[i] = rlp[i];
    }
    // Hadamard mix keeps the energy, 0.5 feedback = a short, live room
    const float fb = 0.5f * 0.5f;
    const float h0 = d[0] + d[1] + d[2] + d[3], h1 = d[0] - d[1] + d[2] - d[3], h2 = d[0] + d[1] - d[2] - d[3], h3 = d[0] - d[1] - d[2] + d[3];
    const float w[4] = { h0, h1, h2, h3 };
    for (int i = 0; i < 4; ++i) rbuf[i][(size_t) (rpos % rlen[i])] = x + fb * w[i];
    ++rpos; if (rpos >= 1 << 30) rpos = 0;
    l += 0.55f * (d[0] + d[2]);
    r += 0.55f * (d[1] + d[3]);
}

void Drums::process (float* L, float* R, int n, double beatPos, double bpm, int num, int den, int style, float volume, bool fills)
{
    const auto& p = kPatterns[std::clamp (style, 0, kNumStyles - 1)];
    if (meter.num != num || meter.den != std::max (2, den) || meter.groups == 0) meter = Meter::make (num, den);
    const int sb = p.steps / 4;                                // pattern steps per beat (4 = 16ths, 3 = triplets)
    const double bps = bpm / 60.0 / sr;
    const float g = 0.42f * std::clamp (volume, 0.0f, 1.0f);
    // the beat of the 4-beat pattern each group plays: 1 2 3 4 1 2 3 4..., and an odd count ends on the backbeat
    int lastBeat = 3;
    { bool s4 = false; for (int k = 0; k < sb; ++k) s4 |= p.snare[3 * sb + k] != '.'; if (! s4) lastBeat = 2; }
    auto srcBeat = [&] (int gi) { return (meter.groups % 2 == 1 && meter.groups > 1 && gi == meter.groups - 1) ? lastBeat : gi % 4; };
    for (int i = 0; i < n; ++i)
    {
        const double b = beatPos + i * bps;
        const int64_t barIdx = (int64_t) std::floor ((b + 1.0e-9) / meter.barQ);
        const double inBar = std::max (0.0, b - (double) barIdx * meter.barQ);
        const int gi = meter.groupAt (inBar);
        const bool tri = meter.triple[gi];
        const int subs = tri ? 3 : std::max (1, (int) std::lround (sb * meter.len[gi]));
        const int sub = std::clamp ((int) std::floor ((inBar - meter.start[gi]) / meter.len[gi] * subs + 1.0e-6), 0, subs - 1);
        const int64_t key = barIdx * 4096 + gi * 64 + sub;
        if (key != lastKey)
        {
            lastKey = key;
            const int sbeat = srcBeat (gi);
            // where in the 4-step (or 3-step) source beat this sub-step lands; three eighths in a 16th pattern = 1, "and", "a"
            const int k = tri ? (sb == 3 ? sub : (sub == 0 ? 0 : sub == 1 ? 2 : 3)) : sub % sb;
            const int s = (sbeat * sb + k) % p.steps;
            const bool fillGroup = fills && (barIdx % 4 == 3) && gi == meter.groups - 1;
            if (fills && barIdx % 4 == 0 && barIdx > 0 && gi == 0 && sub == 0) trigger (Crash, 0.9f);
            if (fillGroup)
            {
                // the last group of every 4th bar: snare into the toms, high to low, getting louder
                const int part = std::min (3, sub * 4 / subs);
                static const int order[4] = { Snare, TomHi, TomMid, TomFloor };
                trigger (order[part], 0.6f + 0.12f * (float) part);
                if (sub == 0) trigger (Kick, 0.8f);
            }
            else
            {
                trigger (Kick, velOf (p.kick[s]));
                trigger (Snare, velOf (p.snare[s]));
                char h = p.hat[s];
                if (tri && h == '.') h = 'x';                   // compound time: the hats keep every eighth
                if (h != '.')
                {
                    float hv = velOf (h) * 0.8f;
                    if (tri) hv *= sub == 0 ? 1.0f : 0.7f;      // and a lilt: 1-2-3, 1-2-3
                    trigger (h == 'o' ? OpenHat : h == 'c' ? Crash : Hat, hv);
                }
            }
        }
        float l = 0, r = 0;
        for (auto& v : voices)
        {
            if (v.kind < 0) continue;
            float pan = 0;
            const float x = render (v, pan);
            l += x * (1.0f - std::max (0.0f, pan)); r += x * (1.0f + std::min (0.0f, pan));
        }
        room (l, r);
        L[i] += softClip (l * g); R[i] += softClip (r * g);
    }
}

// ------------------------------------------------------------------------------------------------
void Stretcher::prepare (double sampleRate)
{
    sr = sampleRate;
    win = std::max (64, (int) std::lround (0.06 * sr) & ~1);
    hop = win / 2;
    search = (int) (0.012 * sr);
    wtab.resize ((size_t) win);
    for (int k = 0; k < win; ++k) { const double s = std::sin (3.141592653589793 * k / win); wtab[(size_t) k] = (float) (s * s); }
    reset();
}

void Stretcher::reset (double position) { pos = position; outCount = 0; g[0] = g[1] = Grain(); next = 0; jumped = true; }

double Stretcher::read (const float* s, int len, double i) const
{
    if (i < 0.0 || i >= len - 1) return 0.0;
    const int k = (int) i; const double f = i - k;
    return s[k] + f * (s[k + 1] - s[k]);
}

bool Stretcher::process (const float* const* src, int channels, int len, float* L, float* R, int n,
                         double speed, double semitones, float gain, bool loop, double loopA, double loopB)
{
    if (len < win * 2) return false;
    const double rate = std::pow (2.0, semitones / 12.0);
    const float* s0 = src[0]; const float* s1 = channels > 1 ? src[1] : src[0];
    const bool ab = loop && loopB > loopA + win;
    bool live = true;
    for (int i = 0; i < n; ++i)
    {
        if (outCount == 0)
        {
            if (ab && (pos >= loopB || pos < loopA - 1.0)) { pos = loopA; jumped = true; }
            else if (loop && ! ab && pos >= len - win) { pos = 0; jumped = true; }
            double start = pos;
            const Grain& prev = g[next ^ 1];
            if (! jumped && prev.on)
            {
                // WSOLA: start where the track sounds most like the natural continuation of the grain that's playing
                const double natural = prev.start + hop * rate;
                // look outwards from the natural spot, so a steady sound (or speed 100%) keeps its exact place
                const int centre = (int) std::clamp (std::lround (natural - pos), (long) -search, (long) search);
                auto score = [&] (int o)
                {
                    double c = 0, e = 1.0e-12;
                    for (int k = 0; k < 256; k += 4)
                    {
                        const double a = read (s0, len, natural + k * rate) + read (s1, len, natural + k * rate);
                        const double b = read (s0, len, pos + o + k * rate) + read (s1, len, pos + o + k * rate);
                        c += a * b; e += b * b;
                    }
                    return c / std::sqrt (e);                // normalised, so a louder spot doesn't win by being louder
                };
                double best = score (centre); int bo = centre;
                for (int d = 4; d <= 2 * search; d += 4)
                    for (int o : { centre - d, centre + d })
                    {
                        if (o < -search || o > search) continue;
                        const double c = score (o);
                        if (c > best + 1.0e-6 * std::abs (best)) { best = c; bo = o; }
                    }
                start = pos + bo;
            }
            jumped = false;
            if (pos < len) { g[next] = { start, 0, true }; next ^= 1; }
            pos += hop * speed;
        }
        outCount = (outCount + 1) % hop;
        double l = 0, r = 0;
        for (auto& gr : g)
        {
            if (! gr.on) continue;
            const double idx = gr.start + gr.age * rate;
            const float w = wtab[(size_t) gr.age];
            l += read (s0, len, idx) * w; r += read (s1, len, idx) * w;
            if (++gr.age >= win) gr.on = false;
        }
        L[i] += (float) l * gain; R[i] += (float) r * gain;
        if (! loop && pos >= len && ! g[0].on && ! g[1].on) live = false;
    }
    return live;
}
} // namespace oc::practice
