#include "audio/AudioBeds.h"

#include <cmath>

namespace audio
{
namespace
{
// Mix levels of each bed when its parameter is 1 (RMS targets measured with the offline test harness).
constexpr float K_SURF = 0.32f;
constexpr float K_FOAM = 0.10f;
constexpr float K_SAND = 0.2f;
constexpr float K_INSECT = 0.30f;
constexpr float K_RUMBLE = 0.40f;
constexpr float K_LAVA = 0.38f;
constexpr float K_CRACKLE = 0.18f;
constexpr float K_GLASS = 0.08f;
constexpr float K_HUM = 0.075f;
constexpr float K_PAD = 0.05f;

struct EventSpec
{
    const char* cue;
    float gain;
    float pitchLo, pitchHi;
    float distLo, distHi; // 0 = close .. 1 = far
    bool sweep;           // pass-by (pan moves across)
};

const EventSpec EVENTS[EV_COUNT] = {
    {"amb.drip", 0.55f, 0.8f, 1.3f, 0.0f, 0.8f, false},
    {"amb.chime", 0.50f, 0.9f, 1.1f, 0.1f, 0.8f, false},
    {"amb.bee", 0.50f, 0.9f, 1.15f, 0.0f, 0.5f, true},
    {"amb.lark", 0.70f, 0.9f, 1.1f, 0.3f, 1.0f, false},
    {"amb.parrot", 0.70f, 0.8f, 1.2f, 0.2f, 1.0f, false},
    {"amb.monkey", 0.70f, 0.8f, 1.1f, 0.5f, 1.0f, false},
    {"amb.bubble", 0.60f, 0.8f, 1.4f, 0.0f, 0.6f, false},
    {"amb.lavapop", 0.60f, 0.7f, 1.3f, 0.0f, 0.7f, false},
    {"amb.glow", 0.50f, 0.8f, 1.3f, 0.1f, 0.8f, false},
    {"amb.crystal", 0.55f, 0.8f, 1.3f, 0.1f, 0.9f, false},
    {"amb.creak", 0.50f, 0.8f, 1.3f, 0.3f, 1.0f, false},
    {"amb.rock", 0.50f, 0.8f, 1.2f, 0.2f, 1.0f, false},
    {"animal.gull.call", 0.60f, 0.9f, 1.15f, 0.3f, 1.0f, false},
    {"animal.owl.call", 0.60f, 0.9f, 1.1f, 0.4f, 1.0f, false},
};

constexpr int MAX_AMBIENT_VOICES = 7;
constexpr int GLASS_N = 8, PAD_N = 6;
} // namespace

struct Beds::Impl
{
    CueBank& cues;
    Rng rng{0xBEDC0DE5u};
    int eventCue[EV_COUNT];
    Sm surf, sand, insects, rumble, lava, glass, hum, pad;
    float rates[EV_COUNT] = {};

    // surf
    float surfT = 0.0f;
    float surfLp1[2] = {}, surfLp2[2] = {}, foamHp[2] = {}, foamLp[2] = {};
    // sand
    float sandHp[2] = {}, sandLp[2] = {};
    float sandT = 0.0f;
    // insects
    Svf insectSvf[3];
    float insectT = 0.0f, insectAm[3] = {};
    // rumble / lava
    float rumLp1[2] = {}, rumLp2[2] = {}, rumT = 0.0f;
    float lavaLp1[2] = {}, lavaLp2[2] = {}, lavaT = 0.0f;
    Svf crackle[2];
    float crackleEnv[2] = {};
    // tonal beds
    float glassPh[GLASS_N] = {}, glassT = 0.0f;
    float humPh[4] = {}, humT = 0.0f, humAir[2] = {};
    float padPh[PAD_N * 2] = {}, padT = 0.0f;

    explicit Impl(CueBank& c) : cues(c)
    {
        for (int i = 0; i < EV_COUNT; ++i) eventCue[i] = ResolveCue(EVENTS[i].cue);
    }

    void Emit(int e)
    {
        const EventSpec& sp = EVENTS[e];
        if (eventCue[e] < 0 || cues.AmbientVoices() >= MAX_AMBIENT_VOICES) return;
        CuePlay p;
        p.cue = eventCue[e];
        float dist = rng.Range(sp.distLo, sp.distHi);
        p.gain = sp.gain * (1.0f - 0.7f * dist);
        p.dark = dist * 0.8f;
        p.pan = rng.Range(-0.95f, 0.95f);
        p.panEnd = p.pan;
        if (sp.sweep) p.panEnd = p.pan > 0.0f ? p.pan - rng.Range(1.0f, 1.6f) : p.pan + rng.Range(1.0f, 1.6f);
        p.pitch = rng.Range(sp.pitchLo, sp.pitchHi);
        p.seed = rng.Next();
        cues.Play(p);
    }
};

Beds::Beds(CueBank& cues) : m(std::make_unique<Impl>(cues)) {}
Beds::~Beds() = default;

void Beds::Render(const BedParams& tp, float* L, float* R, float* rv, int n)
{
    Impl& s = *m;
    Rng& rng = s.rng;
    const float dt = static_cast<float>(n) / SR;
    const float aLayer = BlockAlpha(2.4f);
    s.surf.Step(tp.surf, aLayer);
    s.sand.Step(tp.sandHiss, aLayer);
    s.insects.Step(tp.insects, aLayer);
    s.rumble.Step(tp.rumble, aLayer);
    s.lava.Step(tp.lava, aLayer);
    s.glass.Step(tp.glass, aLayer);
    s.hum.Step(tp.hum, aLayer);
    s.pad.Step(tp.pad, aLayer);

    // ---- random events ----
    const float aRate = BlockAlpha(1.5f);
    for (int e = 0; e < EV_COUNT; ++e)
    {
        s.rates[e] += (tp.events[e] - s.rates[e]) * aRate;
        if (s.rates[e] > 0.0005f && rng.R01() < s.rates[e] * dt) s.Emit(e);
    }

    const float inv = 1.0f / static_cast<float>(n);

    // ---- surf ----
    if (s.surf.cur > 1e-4f || s.surf.prev > 1e-4f)
    {
        s.surfT += dt;
        float sw[2], aS[2], comp[2], foam[2];
        const float period[2] = {9.1f, 11.3f};
        for (int c = 0; c < 2; ++c)
        {
            float x = 0.5f + 0.5f * std::sin(TWO_PI * s.surfT / period[c] + 1.9f * static_cast<float>(c));
            sw[c] = std::pow(x, 2.2f);
            aS[c] = PoleCoef(260.0f + 1500.0f * sw[c] * sw[c]);
            comp[c] = 3.46f / std::sqrt(aS[c]) * 0.58f * 0.5f;
            float f = Sat((x - 0.62f) / 0.38f); // foam hiss as the wave breaks
            foam[c] = f * f * 0.5f;
        }
        const float aH = PoleCoef(2400.0f), aF = PoleCoef(7000.0f);
        for (int i = 0; i < n; ++i)
        {
            const float g = s.surf.At(static_cast<float>(i + 1) * inv);
            for (int c = 0; c < 2; ++c)
            {
                float w = rng.Noise();
                s.surfLp1[c] += aS[c] * (w - s.surfLp1[c]);
                s.surfLp2[c] += aS[c] * (s.surfLp1[c] - s.surfLp2[c]);
                float v = s.surfLp2[c] * comp[c] * (0.12f + 0.88f * sw[c]) * K_SURF;
                float w2 = rng.Noise();
                s.foamHp[c] += aH * (w2 - s.foamHp[c]);
                float h = w2 - s.foamHp[c];
                s.foamLp[c] += aF * (h - s.foamLp[c]);
                v += s.foamLp[c] * foam[c] * K_FOAM;
                (c == 0 ? L : R)[i] += v * g;
                rv[i] += v * g * 0.05f;
            }
        }
    }

    // ---- wind-blown sand ----
    if (s.sand.cur > 1e-4f || s.sand.prev > 1e-4f)
    {
        s.sandT += dt;
        float gust = 0.5f + 0.5f * std::sin(TWO_PI * 0.11f * s.sandT) * std::sin(TWO_PI * 0.173f * s.sandT + 1.0f);
        gust = 0.25f + 0.75f * gust * gust;
        const float aH = PoleCoef(2600.0f), aL = PoleCoef(7000.0f);
        for (int i = 0; i < n; ++i)
        {
            const float g = s.sand.At(static_cast<float>(i + 1) * inv) * gust * K_SAND;
            for (int c = 0; c < 2; ++c)
            {
                float w = rng.Noise();
                s.sandHp[c] += aH * (w - s.sandHp[c]);
                float h = w - s.sandHp[c];
                s.sandLp[c] += aL * (h - s.sandLp[c]);
                (c == 0 ? L : R)[i] += s.sandLp[c] * g;
            }
        }
    }

    // ---- cicadas / jungle insects ----
    if (s.insects.cur > 1e-4f || s.insects.prev > 1e-4f)
    {
        s.insectT += dt;
        const float freq[3] = {4300.0f, 5100.0f, 3600.0f};
        const float amHz[3] = {62.0f, 48.0f, 85.0f};
        const float per[3] = {3.1f, 4.7f, 5.9f};
        const float pan[3] = {-0.7f, 0.6f, 0.0f};
        float sw[3], gl[3], gr[3], f[3];
        for (int k = 0; k < 3; ++k)
        {
            float x = 0.5f + 0.5f * std::sin(TWO_PI * s.insectT / per[k] + static_cast<float>(k) * 2.0f);
            sw[k] = 0.15f + 0.85f * x * x;
            gl[k] = PanL(pan[k]);
            gr[k] = PanR(pan[k]);
            f[k] = SvfF(freq[k] * (1.0f + 0.04f * x));
        }
        for (int i = 0; i < n; ++i)
        {
            const float g = s.insects.At(static_cast<float>(i + 1) * inv) * K_INSECT;
            for (int k = 0; k < 3; ++k)
            {
                s.insectAm[k] = Wrap1(s.insectAm[k] + amHz[k] / SR);
                float am = 0.5f + 0.5f * SinCyc(s.insectAm[k]);
                float v = s.insectSvf[k].Bp(rng.Noise(), f[k], 0.12f) * am * sw[k] * g * 0.35f;
                L[i] += v * gl[k];
                R[i] += v * gr[k];
            }
        }
    }

    // ---- deep rumble ----
    if (s.rumble.cur > 1e-4f || s.rumble.prev > 1e-4f)
    {
        s.rumT += dt;
        const float swell = 0.65f + 0.35f * std::sin(TWO_PI * s.rumT / 13.0f) * std::sin(TWO_PI * s.rumT / 7.3f + 0.5f);
        const float a = PoleCoef(70.0f);
        const float comp = 3.46f / std::sqrt(a) * 0.58f * 0.5f;
        for (int i = 0; i < n; ++i)
        {
            const float g = s.rumble.At(static_cast<float>(i + 1) * inv) * swell * K_RUMBLE;
            for (int c = 0; c < 2; ++c)
            {
                s.rumLp1[c] += a * (rng.Noise() - s.rumLp1[c]);
                s.rumLp2[c] += a * (s.rumLp1[c] - s.rumLp2[c]);
                (c == 0 ? L : R)[i] += s.rumLp2[c] * comp * g;
            }
        }
    }

    // ---- lava burble + crackle ----
    if (s.lava.cur > 1e-4f || s.lava.prev > 1e-4f)
    {
        s.lavaT += dt;
        float b0 = std::sin(TWO_PI * 2.9f * s.lavaT), b1 = std::sin(TWO_PI * 5.3f * s.lavaT + 1.0f),
              b2 = std::sin(TWO_PI * 8.1f * s.lavaT + 2.0f);
        float burble = 0.45f + 0.25f * b0 + 0.18f * b1 + 0.12f * b2;
        burble = Clampf(burble, 0.05f, 1.0f);
        const float a = PoleCoef(240.0f);
        const float comp = 3.46f / std::sqrt(a) * 0.58f * 0.5f;
        const float cf = SvfF(2200.0f);
        for (int i = 0; i < n; ++i)
        {
            const float lv = s.lava.At(static_cast<float>(i + 1) * inv);
            for (int c = 0; c < 2; ++c)
            {
                s.lavaLp1[c] += a * (rng.Noise() - s.lavaLp1[c]);
                s.lavaLp2[c] += a * (s.lavaLp1[c] - s.lavaLp2[c]);
                float v = s.lavaLp2[c] * comp * burble * K_LAVA;
                float imp = rng.R01() < 0.0009f ? rng.Noise() * 3.0f : 0.0f;
                v += s.crackle[c].Bp(imp, cf, 0.3f) * K_CRACKLE;
                (c == 0 ? L : R)[i] += v * lv;
                rv[i] += v * lv * 0.1f;
            }
        }
    }

    // ---- crystal drone: detuned pairs of sines with slow independent tremolo ----
    if (s.glass.cur > 1e-4f || s.glass.prev > 1e-4f)
    {
        s.glassT += dt;
        static const float hz[GLASS_N] = {130.8f, 196.0f, 261.6f, 329.6f, 392.0f, 493.9f, 1568.0f, 2349.0f};
        static const float det[GLASS_N] = {1.0007f, 0.9992f, 1.0011f, 0.9990f, 1.0009f, 0.9994f, 1.0030f, 0.9980f};
        static const float per[GLASS_N] = {11.0f, 8.3f, 9.7f, 6.1f, 7.7f, 5.3f, 3.7f, 4.3f};
        static const float lvl[GLASS_N] = {0.9f, 0.7f, 0.6f, 0.5f, 0.45f, 0.3f, 0.12f, 0.09f};
        float amp[GLASS_N], gl[GLASS_N], gr[GLASS_N];
        for (int k = 0; k < GLASS_N; ++k)
        {
            float x = 0.5f + 0.5f * std::sin(TWO_PI * s.glassT / per[k] + static_cast<float>(k) * 1.3f);
            amp[k] = lvl[k] * (0.15f + 0.85f * x * x);
            float pan = (k % 2 == 0 ? -1.0f : 1.0f) * 0.1f * static_cast<float>(k % 4 + 1);
            gl[k] = PanL(pan);
            gr[k] = PanR(pan);
        }
        for (int i = 0; i < n; ++i)
        {
            const float g = s.glass.At(static_cast<float>(i + 1) * inv) * K_GLASS;
            float sl = 0.0f, sr = 0.0f;
            for (int k = 0; k < GLASS_N; ++k)
            {
                s.glassPh[k] = Wrap1(s.glassPh[k] + hz[k] * det[k] / SR);
                float v = SinCyc(s.glassPh[k]) * amp[k];
                sl += v * gl[k];
                sr += v * gr[k];
            }
            L[i] += sl * g;
            R[i] += sr * g;
            rv[i] += (sl + sr) * g * 0.3f;
        }
    }

    // ---- bioluminescent hum ----
    if (s.hum.cur > 1e-4f || s.hum.prev > 1e-4f)
    {
        s.humT += dt;
        const float pulse = 0.72f + 0.28f * std::sin(TWO_PI * 0.27f * s.humT);
        const float a = PoleCoef(420.0f);
        static const float hz[4] = {110.0f, 110.7f, 165.0f, 220.9f};
        static const float lv[4] = {1.0f, 0.8f, 0.5f, 0.25f};
        for (int i = 0; i < n; ++i)
        {
            const float g = s.hum.At(static_cast<float>(i + 1) * inv) * K_HUM * pulse;
            float t = 0.0f;
            for (int k = 0; k < 4; ++k)
            {
                s.humPh[k] = Wrap1(s.humPh[k] + hz[k] / SR);
                t += SinCyc(s.humPh[k]) * lv[k];
            }
            for (int c = 0; c < 2; ++c)
            {
                s.humAir[c] += a * (rng.Noise() - s.humAir[c]);
                (c == 0 ? L : R)[i] += (t * 0.6f + s.humAir[c] * 0.9f) * g;
            }
            rv[i] += t * g * 0.2f;
        }
    }

    // ---- dream pad: a drifting chord of slow swells ----
    if (s.pad.cur > 1e-4f || s.pad.prev > 1e-4f)
    {
        s.padT += dt;
        static const float hz[PAD_N] = {130.8f, 196.0f, 293.7f, 392.0f, 587.3f, 987.8f};
        static const float per[PAD_N] = {14.0f, 11.0f, 9.0f, 12.5f, 7.5f, 16.0f};
        float amp[PAD_N], gl[PAD_N], gr[PAD_N];
        for (int k = 0; k < PAD_N; ++k)
        {
            float x = 0.5f + 0.5f * std::sin(TWO_PI * s.padT / per[k] + static_cast<float>(k) * 2.1f);
            amp[k] = 0.1f + 0.9f * x * x * x;
            float pan = (k % 2 == 0 ? -0.5f : 0.5f);
            gl[k] = PanL(pan);
            gr[k] = PanR(pan);
        }
        for (int i = 0; i < n; ++i)
        {
            const float g = s.pad.At(static_cast<float>(i + 1) * inv) * K_PAD;
            float sl = 0.0f, sr = 0.0f;
            for (int k = 0; k < PAD_N; ++k)
            {
                // two slightly detuned voices per partial
                float v = 0.0f;
                for (int d = 0; d < 2; ++d)
                {
                    float& ph = s.padPh[k * 2 + d];
                    ph = Wrap1(ph + hz[k] * (d == 0 ? 1.0f : 1.0035f) / SR);
                    v += SinCyc(ph);
                }
                v *= amp[k] * (k >= 4 ? 0.5f : 1.0f);
                sl += v * gl[k];
                sr += v * gr[k];
            }
            L[i] += sl * g;
            R[i] += sr * g;
            rv[i] += (sl + sr) * g * 0.5f;
        }
    }
}
} // namespace audio
