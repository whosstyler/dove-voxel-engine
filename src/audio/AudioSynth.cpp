// Procedural sound synthesis: every sound is generated from filtered noise and simple oscillators.
#include "audio/AudioSynth.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

namespace audio
{
namespace
{
constexpr float SR = static_cast<float>(SAMPLE_RATE);
constexpr float PI_F = 3.14159265358979f;
constexpr float TWO_PI = 6.28318530717959f;
constexpr int SUB = 64; // parameters are updated (and smoothed) every SUB samples

// Final mix levels of each layer when its parameter is 1 (measured RMS targets, see the synth test).
constexpr float K_WIND = 0.20f;
constexpr float K_WHISTLE = 0.030f;
constexpr float K_FALL = 0.42f;
constexpr float K_RUMBLE = 0.50f;
constexpr float K_BABBLE = 0.67f;
constexpr float K_LAP = 0.14f;
constexpr float K_RAIN_HISS = 0.22f;
constexpr float K_RAIN_PATTER = 0.28f;
constexpr float K_RAIN_ROOF = 0.30f;
constexpr float K_DRONE = 0.30f;
constexpr float K_CRICKET = 0.020f;
constexpr float K_THUNDER = 0.9f;
constexpr float MASTER_LEVEL = 0.75f;

float PoleCoef(float fc) { return 1.0f - std::exp(-TWO_PI * std::min(fc, 0.45f * SR) / SR); }
float Lerp(float a, float b, float t) { return a + (b - a) * t; }
float Clampf(float v, float lo, float hi) { return std::min(std::max(v, lo), hi); }
float Sat(float v) { return Clampf(v, 0.0f, 1.0f); }
float SoftClip(float x)
{
    x = Clampf(x, -3.0f, 3.0f);
    return x * (27.0f + x * x) / (27.0f + 9.0f * x * x);
}
// Equal-power pan gains for pan in -1 (left) .. 1 (right).
float PanL(float pan) { return std::cos((Clampf(pan, -1.0f, 1.0f) + 1.0f) * 0.25f * PI_F); }
float PanR(float pan) { return std::sin((Clampf(pan, -1.0f, 1.0f) + 1.0f) * 0.25f * PI_F); }
// Per-block smoothing coefficient for a time constant.
float BlockAlpha(float tau) { return 1.0f - std::exp(-(static_cast<float>(SUB) / SR) / tau); }

// A parameter that eases towards its target once per block and is interpolated per sample.
struct Sm
{
    float cur = 0.0f, prev = 0.0f;
    void Step(float target, float alpha)
    {
        prev = cur;
        cur += (target - cur) * alpha;
    }
    float At(float t) const { return prev + (cur - prev) * t; }
};

// Chamberlin state-variable filter; Bp() returns the band-pass output.
struct Svf
{
    float lp = 0.0f, bp = 0.0f;
    float Bp(float x, float f, float damp)
    {
        lp += f * bp;
        float hp = x - lp - damp * bp;
        bp += f * hp;
        return bp;
    }
};

float SvfF(float fc) { return std::min(1.2f, 2.0f * std::sin(PI_F * std::min(fc, 0.2f * SR) / SR)); }

// ---- Reverb (Freeverb style, small) ----
struct Comb
{
    std::vector<float> buf;
    int pos = 0;
    float store = 0.0f;
    void Init(int n) { buf.assign(static_cast<size_t>(n), 0.0f); }
    float Process(float in, float fb, float damp)
    {
        float out = buf[static_cast<size_t>(pos)];
        store = out * (1.0f - damp) + store * damp;
        buf[static_cast<size_t>(pos)] = in + store * fb;
        if (++pos >= static_cast<int>(buf.size())) pos = 0;
        return out;
    }
};

struct Allpass
{
    std::vector<float> buf;
    int pos = 0;
    void Init(int n) { buf.assign(static_cast<size_t>(n), 0.0f); }
    float Process(float in)
    {
        float b = buf[static_cast<size_t>(pos)];
        float out = b - in;
        buf[static_cast<size_t>(pos)] = in + b * 0.5f;
        if (++pos >= static_cast<int>(buf.size())) pos = 0;
        return out;
    }
};

struct Reverb
{
    Comb combL[4], combR[4];
    Allpass apL[2], apR[2];
    Reverb()
    {
        static const int cl[4] = {1116, 1188, 1277, 1356};
        for (int i = 0; i < 4; ++i)
        {
            combL[i].Init(cl[i]);
            combR[i].Init(cl[i] + 23);
        }
        apL[0].Init(556);
        apL[1].Init(441);
        apR[0].Init(556 + 23);
        apR[1].Init(441 + 23);
    }
    void Process(float in, float& outL, float& outR)
    {
        float l = 0.0f, r = 0.0f;
        for (int i = 0; i < 4; ++i)
        {
            l += combL[i].Process(in, 0.83f, 0.35f);
            r += combR[i].Process(in, 0.83f, 0.35f);
        }
        for (int i = 0; i < 2; ++i)
        {
            l = apL[i].Process(l);
            r = apR[i].Process(r);
        }
        outL = l * 0.25f;
        outR = r * 0.25f;
    }
};

// ---- Bird / frog calls: a sequence of gliding notes ----
struct Note
{
    float start = 0.0f, dur = 0.1f;
    float f0 = 3000.0f, f1 = 3000.0f;
    float vibRate = 0.0f, vibDepth = 0.0f;
    float am = 0.0f, amDepth = 0.0f; // amplitude modulation (frog pulses)
    float amp = 1.0f;
};

struct Call
{
    bool active = false;
    float t = 0.0f;
    int idx = 0, n = 0;
    Note notes[10];
    float phase = 0.0f;
    float harm = 0.0f;
    float gain = 0.1f, gL = 0.7f, gR = 0.7f, rev = 0.3f;
};

struct Cricket
{
    float f = 4500.0f, phase = 0.0f;
    float period = 0.4f, tau = 0.0f, rate = 30.0f;
    float gL = 0.7f, gR = 0.7f;
    float level = 0.0f, prevLevel = 0.0f;
};

struct Lobe
{
    float t = 0.0f, tau = 1.0f, amp = 1.0f;
};

struct Thunder
{
    bool active = false;
    float delay = 0.0f, age = 0.0f, dur = 5.0f, dist = 0.5f, strength = 1.0f;
    Lobe lobes[6];
    float envPrev = 0.0f;
    float s1[2] = {}, s2[2] = {}, crack[2] = {}, clk[2] = {};
};

struct SfxVoice
{
    bool active = false;
    int delay = 0, t = 0, len = 1000, atk = 32;
    float gL = 0.7f, gR = 0.7f, rev = 0.1f;
    float hpA = 0.1f, lpA0 = 0.3f, lpA1 = 0.3f, hpZ = 0.0f, lpZ = 0.0f;
    float noiseAmt = 1.0f, comp = 1.0f;
    float grain = 0.0f, grainEnv = 0.0f;
    float env = 1.0f, envMul = 0.999f;
    float toneF = 0.0f, toneGlide = 1.0f, toneAmt = 0.0f, toneEnv = 1.0f, toneMul = 0.999f;
    float tone2Ratio = 1.0f, tone2Amt = 0.0f, ph = 0.0f;
};

// Per-material footstep recipe.
struct Profile
{
    float hp, lp0, lp1;       // noise band (Hz), low-pass glides lp0 -> lp1 over the sound
    float noise, grain;       // noise level, granular crunch density (per sample)
    float decay;              // noise decay rate (1/s)
    float len;                // seconds
    float tone, toneAmt, toneDecay, glide; // body tone (Hz, level, decay 1/s, per-sample multiplier)
    float tone2Ratio, tone2Amt;
    float loud;               // level trim so every material's footstep peaks about the same
};

Profile ProfileOf(Material m)
{
    switch (m)
    {
    case Material::Grass: return {300, 2600, 1300, 1.0f, 0.0f, 22, 0.16f, 85, 0.45f, 36, 1.0f, 1, 0, 1.5f};
    case Material::Dirt: return {150, 1700, 800, 0.9f, 0.0f, 26, 0.14f, 70, 0.60f, 40, 1.0f, 1, 0, 2.0f};
    case Material::Stone: return {700, 5500, 3000, 0.7f, 0.0f, 75, 0.10f, 190, 0.60f, 75, 1.0f, 2.76f, 0.30f, 6.0f};
    case Material::Sand: return {400, 3600, 2200, 1.0f, 0.010f, 18, 0.17f, 0, 0, 0, 1.0f, 1, 0, 1.1f};
    case Material::Gravel: return {600, 6000, 3500, 1.1f, 0.030f, 14, 0.22f, 90, 0.30f, 40, 1.0f, 1, 0, 0.8f};
    case Material::Snow: return {1500, 7000, 4500, 1.0f, 0.018f, 16, 0.20f, 0, 0, 0, 1.0f, 1, 0, 1.2f};
    case Material::Wood: return {400, 3500, 2000, 0.35f, 0.0f, 60, 0.12f, 230, 0.85f, 40, 1.0f, 1.9f, 0.35f, 4.5f};
    case Material::Water: return {250, 700, 3800, 1.0f, 0.004f, 11, 0.38f, 520, 0.30f, 14, 1.00004f, 1, 0, 1.1f};
    case Material::Glass: return {2500, 9000, 7000, 0.5f, 0.020f, 30, 0.25f, 2900, 0.45f, 22, 1.0f, 1.47f, 0.60f, 2.4f};
    default: break;
    }
    return {600, 4000, 2000, 1.0f, 0.0f, 30, 0.12f, 120, 0.4f, 40, 1.0f, 1, 0, 1.0f};
}
} // namespace

struct Synth::Impl
{
    uint32_t rng = 0x9E3779B9u;
    float Noise()
    {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        return static_cast<float>(static_cast<int32_t>(rng)) * (1.0f / 2147483648.0f);
    }
    float R01()
    {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        return static_cast<float>(rng >> 8) * (1.0f / 16777216.0f);
    }
    float Range(float a, float b) { return a + (b - a) * R01(); }

    // Smoothed parameters.
    Sm wind, whistle, fall, fallPan, fallDark, babble, babblePan, lap, lapPan, rain, cover, uw, rev, master;
    float masterTarget = 1.0f;

    // Layer state.
    float gust = 0.3f, gustTarget = 0.3f;
    int gustTimer = 0;
    float windLp1[2] = {}, windLp2[2] = {};
    Svf whistleSvf[2];
    float whistlePh = 0.0f;

    float pink[2][3] = {};
    float fallLp[2] = {}, fallBrown[2] = {};
    float turb = 1.0f, turbTarget = 1.0f;
    int turbTimer = 0;

    Svf bab[2], bab2[2];
    float babFc[2] = {600.0f, 900.0f}, babFcT[2] = {600.0f, 900.0f}, babAmp[2] = {0.5f, 0.5f}, babAmpT[2] = {0.5f, 0.5f};

    float lapLp1[2] = {}, lapLp2[2] = {};
    float lapTime = 0.0f;

    float rainHp[2] = {}, rainLp[2] = {}, roofLp[2] = {}, roofLp2[2] = {};
    Svf patter[2];

    float droneZ = 0.0f, droneZ2 = 0.0f;

    Call calls[7];
    Cricket crickets[4];
    Thunder thunder[3];
    SfxVoice sfx[28];
    Reverb reverb;

    float uwZ[2] = {};
    float rmsAcc = 0.0f;

    SynthStats* stats = nullptr;

    Impl()
    {
        rain.cur = rain.prev = 0.0f;
        master.cur = master.prev = 0.0f;
        rev.cur = rev.prev = 1.0f;
        for (int i = 0; i < 4; ++i)
        {
            Cricket& c = crickets[i];
            c.f = 4200.0f + 330.0f * static_cast<float>(i) + Range(-60.0f, 60.0f);
            c.period = Range(0.34f, 0.52f);
            c.tau = Range(0.0f, c.period);
            c.rate = Range(27.0f, 34.0f);
            float pan = (i % 2 == 0 ? -1.0f : 1.0f) * Range(0.3f, 0.95f);
            c.gL = PanL(pan);
            c.gR = PanR(pan);
        }
    }

    // ---- spawners ----
    Call* FreeCall()
    {
        for (Call& c : calls)
            if (!c.active) return &c;
        return nullptr;
    }

    void SpawnBird(bool frog)
    {
        Call* c = FreeCall();
        if (!c) return;
        *c = Call();
        c->active = true;
        float pan = Range(-1.0f, 1.0f);
        float dist = Range(0.0f, 1.0f);
        c->gL = PanL(pan);
        c->gR = PanR(pan);
        c->rev = 0.25f + 0.5f * dist;
        Note* n = c->notes;
        if (frog)
        {
            c->gain = Range(0.07f, 0.13f) * (1.0f - 0.6f * dist);
            c->harm = 0.7f;
            if (R01() < 0.6f)
            {
                // "ribbit": a short rough pulse train falling in pitch
                c->n = 3 + static_cast<int>(R01() * 3.0f);
                float base = Range(260.0f, 380.0f), t = 0.0f;
                for (int i = 0; i < c->n; ++i)
                {
                    n[i].start = t;
                    n[i].dur = 0.055f;
                    n[i].f0 = base * (1.0f - 0.04f * static_cast<float>(i));
                    n[i].f1 = n[i].f0 * 0.82f;
                    n[i].am = 85.0f;
                    n[i].amDepth = 0.55f;
                    t += 0.085f;
                }
            }
            else
            {
                // low drawn-out croak
                c->n = 1;
                n[0].dur = Range(0.22f, 0.38f);
                n[0].f0 = Range(150.0f, 200.0f);
                n[0].f1 = n[0].f0 * 0.75f;
                n[0].am = 42.0f;
                n[0].amDepth = 0.7f;
            }
            ++stats->frogCalls;
            return;
        }
        c->gain = Range(0.05f, 0.11f) * (1.0f - 0.7f * dist);
        float base = Range(2300.0f, 4300.0f);
        float r = R01();
        float t = 0.0f;
        if (r < 0.28f) // tweet-tweet
        {
            c->n = 2 + static_cast<int>(R01() * 3.0f);
            c->harm = 0.25f;
            for (int i = 0; i < c->n; ++i)
            {
                n[i].start = t;
                n[i].dur = Range(0.07f, 0.1f);
                n[i].f0 = base * 1.12f;
                n[i].f1 = base * 0.88f;
                n[i].amp = 1.0f - 0.08f * static_cast<float>(i);
                t += n[i].dur + 0.055f;
            }
        }
        else if (r < 0.5f) // trill
        {
            c->n = 1;
            c->harm = 0.15f;
            n[0].dur = Range(0.35f, 0.65f);
            n[0].f0 = base;
            n[0].f1 = base * 1.1f;
            n[0].vibRate = Range(20.0f, 32.0f);
            n[0].vibDepth = base * Range(0.12f, 0.22f);
        }
        else if (r < 0.78f) // song: wandering run of short notes
        {
            c->n = 5 + static_cast<int>(R01() * 5.0f);
            c->harm = 0.3f;
            float f = base;
            for (int i = 0; i < c->n; ++i)
            {
                n[i].start = t;
                n[i].dur = Range(0.06f, 0.14f);
                n[i].f0 = f;
                f = Clampf(f * Range(0.8f, 1.25f), 2000.0f, 5200.0f);
                n[i].f1 = f * Range(0.95f, 1.05f);
                n[i].amp = Range(0.7f, 1.0f);
                t += n[i].dur + Range(0.025f, 0.07f);
            }
        }
        else if (r < 0.92f) // whistle: rising then falling
        {
            c->n = 2;
            c->harm = 0.05f;
            n[0].dur = 0.26f;
            n[0].f0 = base * 0.65f;
            n[0].f1 = base * 0.95f;
            n[1].start = 0.3f;
            n[1].dur = 0.32f;
            n[1].f0 = base * 0.95f;
            n[1].f1 = base * 0.7f;
            n[1].vibRate = 9.0f;
            n[1].vibDepth = base * 0.03f;
        }
        else // coo-coo: low, soft, round
        {
            c->n = 2 + static_cast<int>(R01() * 2.0f);
            c->harm = 0.08f;
            c->gain *= 1.4f;
            float f = Range(520.0f, 700.0f);
            for (int i = 0; i < c->n; ++i)
            {
                n[i].start = t;
                n[i].dur = 0.2f;
                n[i].f0 = f;
                n[i].f1 = f * 0.9f;
                t += 0.34f;
            }
        }
        ++stats->birdCalls;
    }

    void SpawnThunder(float delay, float dist, float strength)
    {
        Thunder* th = nullptr;
        for (Thunder& t : thunder)
            if (!t.active)
            {
                th = &t;
                break;
            }
        if (!th) th = &thunder[0];
        *th = Thunder();
        th->active = true;
        th->delay = delay;
        th->dist = Sat(dist);
        th->strength = Sat(strength);
        th->dur = Range(3.5f, 5.0f) + 3.0f * th->dist;
        float t = 0.0f;
        for (int i = 0; i < 6; ++i)
        {
            Lobe& l = th->lobes[i];
            l.t = t;
            l.tau = Range(0.35f, 0.9f) * (1.0f + th->dist);
            l.amp = (i == 0 ? 1.0f : Range(0.35f, 0.9f));
            t += Range(0.25f, 0.8f);
        }
        ++stats->thunders;
    }

    void SpawnSfxVoice(Material mat, SfxKind kind, float gain, float pan, float dark, float rate, int delaySamples,
                       float extraLen, float extraDecayScale)
    {
        SfxVoice* v = nullptr;
        for (SfxVoice& s : sfx)
            if (!s.active)
            {
                v = &s;
                break;
            }
        if (!v)
        {
            // steal the one that has played longest
            v = &sfx[0];
            for (SfxVoice& s : sfx)
                if (s.t > v->t) v = &s;
        }
        Profile p = ProfileOf(mat);
        *v = SfxVoice();
        v->active = true;
        v->delay = delaySamples;
        float len = p.len * extraLen * Range(0.9f, 1.1f);
        v->len = std::max(64, static_cast<int>(len * SR));
        float fscale = rate * (1.0f - 0.65f * dark);
        float hp = p.hp * rate, lp0 = std::max(300.0f, p.lp0 * fscale), lp1 = std::max(300.0f, p.lp1 * fscale);
        v->hpA = PoleCoef(hp);
        v->lpA0 = PoleCoef(lp0);
        v->lpA1 = PoleCoef(lp1);
        float bw = std::max(200.0f, 0.5f * (lp0 + lp1) - hp);
        v->comp = 1.0f / (0.577f * std::sqrt(bw / (SR * 0.5f))) * 0.55f;
        v->noiseAmt = p.noise;
        v->grain = p.grain;
        v->grainEnv = 0.0f;
        v->env = 1.0f;
        v->envMul = std::exp(-p.decay * extraDecayScale / SR);
        v->toneF = p.tone * rate * Range(0.93f, 1.07f);
        v->toneGlide = p.glide;
        v->toneAmt = p.toneAmt;
        v->toneMul = std::exp(-p.toneDecay * extraDecayScale / SR);
        v->tone2Ratio = p.tone2Ratio;
        v->tone2Amt = p.tone2Amt;
        v->atk = (kind == SfxKind::Splash) ? 400 : 90;
        float trim = (kind == SfxKind::Step || kind == SfxKind::Splash) ? p.loud : std::sqrt(p.loud);
        float g = gain * trim * Range(0.88f, 1.0f);
        v->gL = g * PanL(pan);
        v->gR = g * PanR(pan);
        v->rev = 0.12f + 0.25f * dark;
        ++stats->sfx;
    }

    void Play(const SfxEvent& e)
    {
        float rate = Range(0.9f, 1.12f); // pitch variation so repeated steps don't sound identical
        switch (e.kind)
        {
        case SfxKind::Step:
            SpawnSfxVoice(e.mat, e.kind, 0.9f * e.gain, e.pan, e.dark, rate, 0, 1.0f, 1.0f);
            break;
        case SfxKind::Land:
            SpawnSfxVoice(e.mat, e.kind, 0.9f * e.gain, e.pan, e.dark, rate * 0.85f, 0, 1.4f, 0.7f);
            SpawnSfxVoice(Material::Dirt, e.kind, 0.5f * e.gain, e.pan, e.dark, 0.7f, 0, 1.2f, 0.7f); // body thump
            break;
        case SfxKind::Break:
            SpawnSfxVoice(e.mat, e.kind, 1.0f * e.gain, e.pan, e.dark, rate * 0.9f, 0, 1.8f, 0.55f);
            SpawnSfxVoice(e.mat, e.kind, 0.6f * e.gain, e.pan, e.dark, rate * 1.1f, static_cast<int>(0.045f * SR), 1.5f,
                          0.6f);
            SpawnSfxVoice(e.mat, e.kind, 0.35f * e.gain, e.pan, e.dark, rate * 1.25f, static_cast<int>(0.11f * SR), 1.2f,
                          0.8f);
            break;
        case SfxKind::Place:
            SpawnSfxVoice(e.mat, e.kind, 1.2f * e.gain, e.pan, e.dark, rate * 0.85f, 0, 0.8f, 1.3f);
            break;
        case SfxKind::Splash:
        {
            float s = Sat(e.gain);
            SpawnSfxVoice(Material::Water, e.kind, 0.35f + 0.65f * s, e.pan, e.dark, 1.0f - 0.25f * s, 0,
                          0.8f + 1.2f * s, 1.0f - 0.4f * s);
            if (s > 0.3f)
                SpawnSfxVoice(Material::Water, e.kind, 0.5f * s, e.pan, e.dark, 1.4f, static_cast<int>(0.07f * SR), 0.7f,
                              1.2f);
            break;
        }
        }
    }

    // ---- block rendering ----
    void Block(const SynthParams& tp, float* out, int n)
    {
        const float inv = 1.0f / static_cast<float>(n);
        const float aFast = BlockAlpha(0.15f), aMid = BlockAlpha(0.7f), aSlow = BlockAlpha(1.6f);
        wind.Step(tp.wind, aSlow);
        whistle.Step(tp.windWhistle, aSlow);
        fall.Step(tp.fall, aMid);
        fallPan.Step(tp.fallPan, aMid);
        fallDark.Step(tp.fallDark, aMid);
        babble.Step(tp.babble, aMid);
        babblePan.Step(tp.babblePan, aMid);
        lap.Step(tp.lap, aMid);
        lapPan.Step(tp.lapPan, aMid);
        rain.Step(tp.rain, aSlow);
        cover.Step(tp.rainCover, BlockAlpha(0.35f));
        uw.Step(tp.underwater, aFast);
        rev.Step(tp.reverb, aMid);
        master.Step(tp.master, BlockAlpha(0.06f));

        // ---- Random events: calls ----
        const float blocksPerSec = SR / static_cast<float>(SUB);
        if (tp.birds > 0.001f && R01() < tp.birds * 0.6f / blocksPerSec) SpawnBird(false);
        if (tp.frogs > 0.001f && R01() < tp.frogs * 0.45f / blocksPerSec) SpawnBird(true);

        // ---- Wind: gust, filter coefficients ----
        if (--gustTimer <= 0)
        {
            gustTarget = R01();
            gustTarget *= gustTarget;
            gustTimer = static_cast<int>(Range(1.0f, 3.0f) * blocksPerSec);
        }
        gust += (gustTarget - gust) * BlockAlpha(0.8f);
        const float windFc = 140.0f + 520.0f * gust * (0.4f + wind.cur) + 160.0f * wind.cur;
        const float windA = PoleCoef(windFc);
        const float windComp = 3.46f / std::sqrt(windA) * 0.58f;
        whistlePh += 0.35f * static_cast<float>(n) / SR;
        const float whFc = 520.0f + 520.0f * gust + 140.0f * std::sin(TWO_PI * whistlePh);
        const float whF = SvfF(whFc);

        // ---- Waterfall ----
        const float fallFc = Lerp(7500.0f, 1100.0f, fallDark.cur);
        const float fallA = PoleCoef(fallFc);
        const float rumbA = PoleCoef(Lerp(190.0f, 85.0f, fallDark.cur));
        const float rumbComp = 3.46f / std::sqrt(rumbA) * 0.58f * 0.5f;
        if (--turbTimer <= 0)
        {
            turbTarget = Range(0.8f, 1.2f);
            turbTimer = static_cast<int>(Range(0.25f, 0.7f) * blocksPerSec);
        }
        turb += (turbTarget - turb) * BlockAlpha(0.2f);

        // ---- Babble ----
        for (int c = 0; c < 2; ++c)
        {
            if (R01() < 0.05f)
            {
                float r = R01();
                babFcT[c] = 320.0f + 1500.0f * r * r;
                babAmpT[c] = Range(0.35f, 1.0f);
            }
            babFc[c] += (babFcT[c] - babFc[c]) * 0.22f;
            babAmp[c] += (babAmpT[c] - babAmp[c]) * 0.18f;
        }

        // ---- Lapping ----
        lapTime += static_cast<float>(n) / SR;
        const float swellL = std::pow(0.5f + 0.5f * std::sin(TWO_PI * lapTime / 6.3f), 2.0f);
        const float swellR = std::pow(0.5f + 0.5f * std::sin(TWO_PI * lapTime / 7.4f + 1.7f), 2.0f);
        const float swell[2] = {swellL, swellR};
        const float lapA[2] = {PoleCoef(500.0f + 800.0f * swellL), PoleCoef(500.0f + 800.0f * swellR)};
        const float lapComp = 3.46f / std::sqrt(PoleCoef(800.0f)) * 0.58f;

        // ---- Rain ----
        const float rainHpA = PoleCoef(1700.0f);
        const float rainLpA = PoleCoef(Lerp(9500.0f, 1400.0f, cover.cur));
        const float patterProb = (0.0015f + 0.011f * rain.cur) * (1.0f - 0.35f * cover.cur);
        const float patterF = SvfF(Lerp(3200.0f, 900.0f, cover.cur));
        const float roofA = PoleCoef(330.0f);
        const float roofComp = 3.46f / std::sqrt(roofA) * 0.58f * 0.5f;

        // ---- Underwater ----
        const float uwA = PoleCoef(Lerp(17000.0f, 420.0f, uw.cur));
        const bool uwOn = uw.cur > 0.002f || uw.prev > 0.002f;
        const float droneA = PoleCoef(160.0f);
        const float droneComp = 3.46f / std::sqrt(droneA) * 0.58f * 0.45f;

        // ---- Crickets: per-voice levels ----
        for (int i = 0; i < 4; ++i)
        {
            Cricket& c = crickets[i];
            c.prevLevel = c.level;
            c.level += (Sat(tp.crickets * 4.0f - static_cast<float>(i)) - c.level) * aMid;
        }

        // ---- Thunder: envelopes at block ends ----
        float thEnvStart[3] = {}, thEnvEnd[3] = {};
        for (int i = 0; i < 3; ++i)
        {
            Thunder& th = thunder[i];
            if (!th.active) continue;
            const float dt = static_cast<float>(n) / SR;
            if (th.delay > 0.0f)
            {
                th.delay -= dt;
                if (th.delay > 0.0f) continue;
                th.age = 0.0f; // starts mid-block, close enough
            }
            float e = 0.0f;
            float age = th.age + dt;
            for (const Lobe& l : th.lobes)
            {
                float x = age - l.t;
                if (x > 0.0f)
                {
                    float r = x / l.tau;
                    e += l.amp * r * std::exp(1.0f - r);
                }
            }
            e *= std::exp(-age / (th.dur * 0.38f)) * (1.0f - std::exp(-age * 9.0f));
            thEnvStart[i] = th.envPrev;
            thEnvEnd[i] = e;
            th.envPrev = e;
            th.age = age;
            if (age > th.dur) th.active = false;
        }

        const float revScale = rev.cur;
        for (int i = 0; i < n; ++i)
        {
            const float t = static_cast<float>(i + 1) * inv;
            float L = 0.0f, R = 0.0f, rv = 0.0f;

            // wind
            const float gWind = wind.At(t) * (0.35f + 1.1f * gust) * K_WIND;
            const float gWhistle = whistle.At(t) * gust * K_WHISTLE;
            if (gWind > 1e-5f || gWhistle > 1e-6f)
            {
                for (int c = 0; c < 2; ++c)
                {
                    float w = Noise();
                    windLp1[c] += windA * (w - windLp1[c]);
                    windLp2[c] += windA * (windLp1[c] - windLp2[c]);
                    float s = windLp2[c] * windComp * gWind;
                    if (gWhistle > 1e-6f) s += whistleSvf[c].Bp(w, whF, 0.03f) * gWhistle * 1.5f;
                    (c == 0 ? L : R) += s;
                }
            }

            // waterfall
            const float gFall = fall.At(t);
            if (gFall > 1e-5f)
            {
                const float pan = fallPan.At(t);
                const float gl = gFall * (1.0f - 0.7f * std::max(0.0f, pan));
                const float gr = gFall * (1.0f - 0.7f * std::max(0.0f, -pan));
                for (int c = 0; c < 2; ++c)
                {
                    float w = Noise();
                    float* b = pink[c];
                    b[0] = 0.99765f * b[0] + w * 0.0990460f;
                    b[1] = 0.96300f * b[1] + w * 0.2965164f;
                    b[2] = 0.57000f * b[2] + w * 1.0526913f;
                    float pk = (b[0] + b[1] + b[2] + w * 0.1848f) * 0.21f;
                    fallLp[c] += fallA * (pk - fallLp[c]);
                    float w2 = Noise();
                    fallBrown[c] += rumbA * (w2 - fallBrown[c]);
                    float s = (fallLp[c] * K_FALL + fallBrown[c] * rumbComp * K_RUMBLE) * turb;
                    (c == 0 ? L : R) += s * (c == 0 ? gl : gr);
                }
            }

            // river babble
            const float gBab = babble.At(t);
            if (gBab > 1e-5f)
            {
                const float pan = babblePan.At(t);
                const float gl = gBab * (1.0f - 0.7f * std::max(0.0f, pan)) * K_BABBLE;
                const float gr = gBab * (1.0f - 0.7f * std::max(0.0f, -pan)) * K_BABBLE;
                for (int c = 0; c < 2; ++c)
                {
                    float w = Noise();
                    float a = bab[c].Bp(w, SvfF(babFc[c]), 0.28f);
                    float b = bab2[c].Bp(w, SvfF(babFc[c] * 1.9f + 300.0f), 0.3f);
                    float s = (a + 0.5f * b) * babAmp[c] * 0.55f;
                    (c == 0 ? L : R) += s * (c == 0 ? gl : gr);
                }
            }

            // shore lapping
            const float gLap = lap.At(t);
            if (gLap > 1e-5f)
            {
                const float pan = lapPan.At(t);
                const float gl = gLap * (1.0f - 0.6f * std::max(0.0f, pan)) * K_LAP;
                const float gr = gLap * (1.0f - 0.6f * std::max(0.0f, -pan)) * K_LAP;
                for (int c = 0; c < 2; ++c)
                {
                    float w = Noise();
                    lapLp1[c] += lapA[c] * (w - lapLp1[c]);
                    lapLp2[c] += lapA[c] * (lapLp1[c] - lapLp2[c]);
                    float s = lapLp2[c] * lapComp * (0.15f + 0.85f * swell[c]);
                    (c == 0 ? L : R) += s * (c == 0 ? gl : gr);
                }
            }

            // rain
            const float gRain = rain.At(t);
            if (gRain > 1e-4f)
            {
                const float cv = cover.At(t);
                const float rl = std::pow(gRain, 0.8f);
                for (int c = 0; c < 2; ++c)
                {
                    float w = Noise();
                    rainHp[c] += rainHpA * (w - rainHp[c]);
                    float hiss = w - rainHp[c];
                    rainLp[c] += rainLpA * (hiss - rainLp[c]);
                    float imp = (R01() < patterProb) ? Noise() * 3.0f : 0.0f;
                    float pat = patter[c].Bp(imp, patterF, 0.18f);
                    float s = rainLp[c] * K_RAIN_HISS * rl + pat * K_RAIN_PATTER * gRain;
                    if (cv > 0.01f)
                    {
                        roofLp[c] += roofA * (Noise() - roofLp[c]);
                        roofLp2[c] += roofA * (roofLp[c] - roofLp2[c]);
                        s += roofLp2[c] * roofComp * K_RAIN_ROOF * cv * gRain;
                    }
                    (c == 0 ? L : R) += s;
                }
            }

            // underwater drone
            if (uwOn)
            {
                float g = uw.At(t) * K_DRONE;
                droneZ += droneA * (Noise() - droneZ);
                droneZ2 += droneA * (droneZ - droneZ2);
                float s = droneZ2 * droneComp * g;
                L += s;
                R += s * 0.9f;
            }

            // crickets
            for (Cricket& c : crickets)
            {
                float lvl = c.prevLevel + (c.level - c.prevLevel) * t;
                if (lvl < 1e-4f) continue;
                c.tau += 1.0f / SR;
                if (c.tau >= c.period) c.tau -= c.period;
                if (c.tau < 0.1f)
                {
                    float env = 0.5f - 0.5f * std::cos(TWO_PI * c.tau * c.rate);
                    c.phase += TWO_PI * c.f / SR;
                    if (c.phase > TWO_PI) c.phase -= TWO_PI;
                    float s = (std::sin(c.phase) + 0.25f * std::sin(2.0f * c.phase)) * env * lvl * K_CRICKET * 5.0f;
                    L += s * c.gL;
                    R += s * c.gR;
                    rv += s * 0.15f;
                }
            }

            // bird / frog calls
            for (Call& c : calls)
            {
                if (!c.active) continue;
                float tt = c.t;
                c.t += 1.0f / SR;
                while (c.idx < c.n && tt >= c.notes[c.idx].start + c.notes[c.idx].dur) ++c.idx;
                if (c.idx >= c.n)
                {
                    c.active = false;
                    continue;
                }
                const Note& nt = c.notes[c.idx];
                float u = (tt - nt.start) / nt.dur;
                if (u < 0.0f) continue;
                float f = nt.f0 + (nt.f1 - nt.f0) * u;
                if (nt.vibRate > 0.0f) f += nt.vibDepth * std::sin(TWO_PI * nt.vibRate * (tt - nt.start));
                c.phase += TWO_PI * f / SR;
                if (c.phase > TWO_PI) c.phase -= TWO_PI;
                float s = std::sin(c.phase);
                if (c.harm > 0.0f) s += c.harm * (std::sin(2.0f * c.phase) + 0.6f * std::sin(3.0f * c.phase));
                float env = std::min(1.0f, 1.7f * std::sin(PI_F * u));
                if (nt.am > 0.0f) env *= 1.0f - nt.amDepth * (0.5f + 0.5f * std::sin(TWO_PI * nt.am * (tt - nt.start)));
                float v = s * env * nt.amp * c.gain;
                L += v * c.gL;
                R += v * c.gR;
                rv += v * c.rev;
            }

            // thunder
            for (int k = 0; k < 3; ++k)
            {
                Thunder& th = thunder[k];
                if (!th.active || th.delay > 0.0f) continue;
                float env = Lerp(thEnvStart[k], thEnvEnd[k], t);
                float crackEnv = std::exp(-std::max(0.0f, th.age - (1.0f - t) * static_cast<float>(n) / SR) * 24.0f) *
                                 (1.0f - 0.8f * th.dist);
                const float a1 = PoleCoef(Lerp(260.0f, 90.0f, th.dist));
                const float comp = 3.46f / std::sqrt(a1) * 0.58f * 0.45f;
                for (int c = 0; c < 2; ++c)
                {
                    float w = Noise();
                    th.s1[c] += a1 * (w - th.s1[c]);
                    th.s2[c] += a1 * (th.s1[c] - th.s2[c]);
                    float s = th.s2[c] * comp * env;
                    // sharp crack right at the start: high-passed noise burst
                    if (crackEnv > 0.003f)
                    {
                        th.crack[c] += 0.25f * (w - th.crack[c]);
                        s += (w - th.crack[c]) * crackEnv * 0.55f;
                    }
                    // distant crackle riding the rumble
                    if (R01() < 0.0012f * env) th.clk[c] += Noise() * 1.2f;
                    th.clk[c] *= 0.93f;
                    s += th.clk[c] * 0.35f * env;
                    s *= K_THUNDER * th.strength * (1.0f - 0.35f * th.dist);
                    (c == 0 ? L : R) += s;
                    rv += s * 0.35f;
                }
            }

            // one-shot effects
            for (SfxVoice& v : sfx)
            {
                if (!v.active) continue;
                if (v.delay > 0)
                {
                    --v.delay;
                    continue;
                }
                if (v.t >= v.len)
                {
                    v.active = false;
                    continue;
                }
                float fr = static_cast<float>(v.t) / static_cast<float>(v.len);
                float atk = v.t < v.atk ? static_cast<float>(v.t) / static_cast<float>(v.atk) : 1.0f;
                float fade = 1.0f - fr; // guarantees a click-free end
                v.env *= v.envMul;
                float nz = Noise();
                if (v.grain > 0.0f)
                {
                    if (R01() < v.grain) v.grainEnv = Range(0.5f, 1.0f);
                    nz *= v.grainEnv * 2.2f;
                    v.grainEnv *= 0.994f;
                }
                v.hpZ += v.hpA * (nz - v.hpZ);
                nz -= v.hpZ;
                v.lpZ += (v.lpA0 + (v.lpA1 - v.lpA0) * fr) * (nz - v.lpZ);
                float s = v.lpZ * v.comp * v.noiseAmt * v.env * atk;
                if (v.toneAmt > 0.0f)
                {
                    v.ph += TWO_PI * v.toneF / SR;
                    if (v.ph > TWO_PI) v.ph -= TWO_PI;
                    v.toneF *= v.toneGlide;
                    v.toneEnv *= v.toneMul;
                    float tn = std::sin(v.ph);
                    if (v.tone2Amt > 0.0f) tn += v.tone2Amt * std::sin(v.ph * v.tone2Ratio);
                    s += tn * v.toneAmt * v.toneEnv * std::min(1.0f, static_cast<float>(v.t) / 24.0f);
                }
                s *= fade;
                L += s * v.gL;
                R += s * v.gR;
                rv += s * v.rev;
                ++v.t;
            }

            // reverb return, underwater low-pass, master, clip
            float wl, wr;
            reverb.Process(rv * 0.5f, wl, wr);
            float revG = revScale * (1.0f - uw.At(t));
            L += wl * revG;
            R += wr * revG;
            if (uwOn)
            {
                uwZ[0] += uwA * (L - uwZ[0]);
                uwZ[1] += uwA * (R - uwZ[1]);
                L = uwZ[0];
                R = uwZ[1];
            }
            else
            {
                uwZ[0] = L;
                uwZ[1] = R;
            }
            const float mg = master.At(t) * MASTER_LEVEL;
            L = SoftClip(L * mg);
            R = SoftClip(R * mg);
            out[2 * i] = L;
            out[2 * i + 1] = R;
            rmsAcc += 0.5f * (L * L + R * R);
        }
    }
};

Synth::Synth() : m(std::make_unique<Impl>()) { m->stats = &m_stats; }
Synth::~Synth() = default;

void Synth::PlaySfx(const SfxEvent& e) { m->Play(e); }
void Synth::PlayThunder(float delay, float distance01, float strength) { m->SpawnThunder(delay, distance01, strength); }

void Synth::Render(float* out, int frames)
{
    if (m_target.master <= 0.0f && m->master.cur < 1e-4f)
    {
        std::fill(out, out + 2 * frames, 0.0f);
        m->master.cur = m->master.prev = 0.0f;
        m_lastRms = 0.0f;
        return;
    }
    m->rmsAcc = 0.0f;
    for (int done = 0; done < frames;)
    {
        int n = std::min(SUB, frames - done);
        m->Block(m_target, out + 2 * done, n);
        done += n;
    }
    m_lastRms = std::sqrt(m->rmsAcc / static_cast<float>(std::max(frames, 1)));
}
} // namespace audio
