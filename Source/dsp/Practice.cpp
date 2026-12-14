#include "Practice.h"
#include <cmath>
#include <algorithm>
#include <climits>

namespace oc::practice
{
namespace
{
constexpr double kTwoPi = 6.283185307179586;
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
}

void Drums::prepare (double sampleRate) { sr = sampleRate; reset(); }
void Drums::reset() { for (auto& v : voices) v.kind = -1; lastStep = INT64_MIN; hits = 0; }

void Drums::trigger (int kind, float vel)
{
    if (vel <= 0.0f) return;
    if (kind == 2) for (auto& v : voices) if (v.kind == 3) v.kind = -1;      // a closed hi-hat chokes the open one
    Voice* best = &voices[0];
    for (auto& v : voices) { if (v.kind < 0) { best = &v; break; } if (v.t > best->t) best = &v; }
    *best = Voice();
    best->kind = kind; best->vel = vel; best->rng = (seed = seed * 1664525u + 1013904223u) | 1u;
    ++hits;
}

float Drums::render (Voice& v, float& pan)
{
    const float t = v.t;
    v.t += (float) (1.0 / sr);
    v.rng ^= v.rng << 13; v.rng ^= v.rng >> 17; v.rng ^= v.rng << 5;
    const float noise = (float) (int32_t) v.rng * (1.0f / 2147483648.0f);
    float out = 0.0f;
    switch (v.kind)
    {
        case 0:   // kick: a falling sine with a click
        {
            const float f = 48.0f + 120.0f * std::exp (-t / 0.035f);
            v.ph += f / (float) sr; v.ph -= std::floor (v.ph);
            out = std::sin ((float) kTwoPi * v.ph) * std::exp (-t / 0.28f) + noise * 0.3f * std::exp (-t / 0.002f);
            pan = 0.0f; if (t > 1.2f) v.kind = -1;
            break;
        }
        case 1:   // snare: body tone + band-passed noise
        {
            v.hp = onePoleA (1200.0, sr) * (v.hp - noise) + noise; const float hpn = noise - v.hp;     // crude HP
            v.lp += (1.0f - onePoleA (7000.0, sr)) * (hpn - v.lp);
            out = std::sin ((float) kTwoPi * 190.0f * t) * 0.6f * std::exp (-t / 0.07f) + v.lp * 1.4f * std::exp (-t / 0.16f);
            pan = 0.0f; if (t > 1.0f) v.kind = -1;
            break;
        }
        default:  // hi-hats and crash: high-passed noise
        {
            const double hz = v.kind == 4 ? 4000.0 : 7000.0;
            const float a = onePoleA (hz, sr);
            v.bp1 = a * (v.bp1 - noise) + noise; const float h1 = noise - v.bp1;
            v.bp2 = a * (v.bp2 - h1) + h1;       const float h2 = h1 - v.bp2;
            const float dec = v.kind == 2 ? 0.035f : v.kind == 3 ? 0.28f : 1.3f;
            out = h2 * (v.kind == 4 ? 0.8f : 1.0f) * std::exp (-t / dec);
            pan = v.kind == 4 ? -0.35f : 0.3f;
            if (t > dec * 9.0f) v.kind = -1;
            break;
        }
    }
    return out * v.vel;
}

void Drums::process (float* L, float* R, int n, double beatPos, double bpm, double beatsPerBar, int style, float volume, bool fills)
{
    const auto& p = kPatterns[std::clamp (style, 0, kNumStyles - 1)];
    const double perBeat = p.steps / 4.0, bps = bpm / 60.0 / sr;
    const double bar = std::max (1.0, beatsPerBar);
    const float g = 0.5f * std::clamp (volume, 0.0f, 1.0f);
    for (int i = 0; i < n; ++i)
    {
        const double b = beatPos + i * bps;
        // count steps on one grid, then split into bars, so a bar line never lands half a step early
        const int perBar = std::max (1, (int) std::lround (bar * perBeat));
        const int64_t gstep = (int64_t) std::floor (b * perBeat + 1.0e-9);
        const int64_t barIdx = gstep >= 0 ? gstep / perBar : -((-gstep + perBar - 1) / perBar);
        const int step = (int) (gstep - barIdx * perBar);
        const double inBar = step / perBeat;
        const int64_t key = gstep;
        if (key != lastStep)
        {
            lastStep = key;
            const int s = step % p.steps;
            const bool fillBeat = fills && (barIdx % 4 == 3) && inBar >= bar - 1.0;
            if (fills && barIdx % 4 == 0 && barIdx > 0 && step == 0) trigger (4, 0.9f);
            if (fillBeat)
            {
                // the last beat of every 4th bar: a snare roll that grows, kick on the beat
                const int inBeat = std::max (0, (int) std::floor ((inBar - (bar - 1.0)) * perBeat + 1.0e-9));
                trigger (1, 0.45f + 0.15f * (float) inBeat);
                if (inBeat == 0) trigger (0, 0.8f);
            }
            else
            {
                trigger (0, velOf (p.kick[s]));
                trigger (1, velOf (p.snare[s]));
                const char h = p.hat[s];
                if (h != '.') trigger (h == 'o' ? 3 : h == 'c' ? 4 : 2, velOf (h) * 0.8f);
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
        L[i] += l * g; R[i] += r * g;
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
