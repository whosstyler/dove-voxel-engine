// Cue library and voice pool. Every sound is a short list of "tones": a glide between two frequencies with an
// envelope, optional vibrato / tremolo / harmonics / FM, and/or a band-passed noise component that follows the
// same glide. Recipes only describe those lists; CueBank renders them.
#include "audio/AudioCues.h"

#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

#include "audio/AudioDsp.h"

namespace audio
{
namespace
{
constexpr int MAX_TONES = 16;
constexpr int MAX_VOICES = 36;

struct Tone
{
    float start = 0.0f, dur = 0.1f;
    float f0 = 440.0f, f1 = 440.0f;
    float amp = 1.0f;           // tonal level
    float atk = 0.004f, rel = 0.012f, decay = 0.0f; // seconds, seconds, 1/s
    float vibRate = 0.0f, vibDepth = 0.0f;           // Hz
    float amRate = 0.0f, amDepth = 0.0f;             // tremolo
    float h2 = 0.0f, h3 = 0.0f;                      // added harmonics
    float fmRatio = 0.0f, fmIdx = 0.0f, fmDecay = 0.0f;
    float noise = 0.0f, nDamp = 0.3f;                // band-passed noise level / damping (lower = narrower)
    // run state
    float ph = 0.0f, mph = 0.0f, aph = 0.0f, vph = 0.0f;
    float env = 1.0f, fmEnv = 1.0f, decMul = 1.0f, fmMul = 1.0f;
    Svf svf;
};

struct Voice
{
    bool active = false;
    int cue = -1, prio = 1;
    uint32_t serial = 0;
    int delay = 0;
    float t = 0.0f, endT = 0.0f;
    float gL = 0.7f, gR = 0.7f, dgL = 0.0f, dgR = 0.0f, rev = 0.2f;
    float lpA = 1.0f, lpZ = 0.0f;
    bool lp = false;
    int nTones = 0;
    Tone tones[MAX_TONES];
    Rng rng;
};

struct CueDef;

// Recipe builder: collects tones for one voice. The pitch multiplier scales every frequency.
struct B
{
    Voice& v;
    Rng& r;
    float p;
    int a; // recipe-specific selector from the table (e.g. 0 call / 1 hurt / 2 happy)

    Tone& Add(float start, float dur, float f0, float f1, float amp)
    {
        Tone& t = v.tones[v.nTones < MAX_TONES ? v.nTones++ : MAX_TONES - 1];
        t = Tone();
        t.start = start;
        t.dur = std::max(dur, 0.01f);
        t.f0 = f0 * p;
        t.f1 = f1 * p;
        t.amp = amp;
        v.endT = std::max(v.endT, start + t.dur);
        return t;
    }
    Tone& Sn(float start, float dur, float f0, float f1, float amp, float decay)
    {
        Tone& t = Add(start, dur, f0, f1, amp);
        t.decay = decay;
        return t;
    }
    // Soft bell: sine with a decaying FM sideband.
    Tone& Bl(float start, float f, float amp, float decay)
    {
        Tone& t = Add(start, Clampf(4.5f / decay, 0.15f, 2.5f), f, f, amp);
        t.decay = decay;
        t.fmRatio = 3.5f;
        t.fmIdx = 1.3f;
        t.fmDecay = decay * 1.8f;
        t.rel = 0.05f;
        return t;
    }
    Tone& Nz(float start, float dur, float fc0, float fc1, float amp, float damp, float decay)
    {
        Tone& t = Add(start, dur, fc0, fc1, 0.0f);
        t.noise = amp;
        t.nDamp = damp;
        t.decay = decay;
        t.atk = 0.002f;
        return t;
    }
};

using BuildFn = void (*)(B&);

struct CueDef
{
    std::string name;
    BuildFn fn = nullptr;
    int a = 0;
    float gain = 1.0f, rev = 0.2f;
    int prio = 1, maxVoices = 3;
};

constexpr float C5 = 523.25f, D5 = 587.33f, E5 = 659.25f, G5 = 783.99f, A5 = 880.0f, B5 = 987.77f, C6 = 1046.5f,
                D6 = 1174.7f, E6 = 1318.5f, G6 = 1568.0f, A6 = 1760.0f, C7 = 2093.0f;

// ------------------------------------------------------------------------------------------------
// UI
// ------------------------------------------------------------------------------------------------
void UiClick(B& b)
{
    b.Sn(0, 0.06f, 1250, 820, 0.30f, 55);
    b.Nz(0, 0.015f, 4000, 3000, 0.18f, 0.4f, 180);
}
void UiSelect(B& b) { b.Sn(0, 0.04f, 1500, 1350, 0.20f, 70); }
void UiOpen(B& b)
{
    b.Bl(0.0f, E5, 0.30f, 11);
    b.Bl(0.075f, B5, 0.30f, 10);
}
void UiClose(B& b)
{
    b.Bl(0.0f, A5, 0.28f, 12);
    b.Bl(0.07f, D5, 0.30f, 11);
}
void UiCoin(B& b)
{
    b.Bl(0.0f, E6, 0.30f, 9);
    b.Bl(0.07f, 1975.5f, 0.32f, 7);
}
void UiError(B& b)
{
    Tone& a = b.Sn(0, 0.14f, 196, 185, 0.36f, 12);
    a.h3 = 0.35f;
    a.atk = 0.01f;
    Tone& c = b.Sn(0.12f, 0.2f, 165, 155, 0.36f, 10);
    c.h3 = 0.35f;
    c.atk = 0.01f;
}
void UiToast(B& b)
{
    b.Bl(0.0f, A5, 0.24f, 7);
    b.Bl(0.0f, E6, 0.10f, 9);
}
void UiQuest(B& b)
{
    const float n[4] = {C5, E5, G5, C6};
    for (int i = 0; i < 4; ++i) b.Bl(0.095f * static_cast<float>(i), n[i], 0.26f, i == 3 ? 4.0f : 8.0f);
    b.Bl(0.285f, E6, 0.10f, 4.0f);
}
void UiDiscover(B& b)
{
    const float n[6] = {C6, D6, E6, G6, A6, C7};
    for (int i = 0; i < 6; ++i) b.Bl(0.065f * static_cast<float>(i), n[i], 0.20f, 5.0f);
}
void UiLevelUp(B& b)
{
    const float n[5] = {C5, E5, G5, C6, E6};
    for (int i = 0; i < 5; ++i) b.Bl(0.085f * static_cast<float>(i), n[i], 0.24f, i == 4 ? 3.5f : 7.0f);
    b.Bl(0.34f, G6, 0.12f, 3.5f);
}

// ------------------------------------------------------------------------------------------------
// Items
// ------------------------------------------------------------------------------------------------
void ItemPickup(B& b)
{
    Tone& t = b.Sn(0, 0.09f, 500, 1100, 0.34f, 10);
    t.h2 = 0.25f;
    b.Bl(0.05f, C7, 0.10f, 18);
}
void ItemDrop(B& b)
{
    b.Sn(0, 0.1f, 200, 110, 0.35f, 25);
    b.Nz(0, 0.05f, 500, 300, 0.2f, 0.4f, 70);
}
void ItemEquip(B& b)
{
    b.Nz(0, 0.1f, 800, 2500, 0.3f, 0.5f, 18);
    b.Sn(0.07f, 0.05f, 900, 700, 0.25f, 50);
}
void ItemEat(B& b)
{
    for (int i = 0; i < 3; ++i)
    {
        float t = 0.14f * static_cast<float>(i);
        b.Nz(t, 0.09f, 2200, 1400, 0.5f, 0.35f, 35);
        b.Sn(t, 0.06f, 170, 110, 0.3f, 40);
    }
    b.Sn(0.5f, 0.12f, 200, 120, 0.25f, 20);
}
void ItemCraft(B& b)
{
    for (int i = 0; i < 3; ++i)
    {
        float t = 0.17f * static_cast<float>(i);
        b.Nz(t, 0.05f, 1800, 1200, 0.45f, 0.3f, 60);
        b.Sn(t, 0.06f, i == 1 ? 380.0f : 320.0f, 260, 0.3f, 40);
    }
    b.Bl(0.52f, G6, 0.28f, 6);
}
void ItemCook(B& b)
{
    b.Nz(0, 0.9f, 6500, 5000, 0.20f, 0.8f, 2.0f);
    for (int i = 0; i < 7; ++i)
    {
        float t = b.r.Range(0.02f, 0.75f);
        b.Nz(t, 0.012f, b.r.Range(3000, 5500), 3000, 0.45f, 0.4f, 220);
    }
    b.Bl(0.82f, A6, 0.26f, 6);
}

// ------------------------------------------------------------------------------------------------
// Tools
// ------------------------------------------------------------------------------------------------
void ToolSwing(B& b)
{
    Tone& a = b.Nz(0, 0.24f, 500, 2200, 0.5f, 0.45f, 0);
    a.atk = 0.07f;
    a.rel = 0.12f;
    Tone& c = b.Nz(0, 0.24f, 300, 1200, 0.3f, 0.6f, 0);
    c.atk = 0.07f;
    c.rel = 0.12f;
}
void ToolPickaxe(B& b)
{
    b.Nz(0, 0.05f, 2600, 1800, 0.55f, 0.25f, 70);
    Tone& r = b.Sn(0, 0.25f, 1700, 1700, 0.2f, 22);
    r.fmRatio = 2.4f;
    r.fmIdx = 2.0f;
    r.fmDecay = 30;
    b.Sn(0, 0.07f, 150, 95, 0.45f, 35);
}
void ToolAxe(B& b)
{
    Tone& a = b.Sn(0, 0.12f, 260, 170, 0.55f, 28);
    a.h2 = 0.5f;
    b.Nz(0, 0.06f, 900, 2200, 0.5f, 0.4f, 55);
    Tone& h = b.Sn(0, 0.35f, 420, 380, 0.10f, 18);
    h.fmRatio = 1.5f;
    h.fmIdx = 1.0f;
    h.fmDecay = 20;
}
void ToolShovel(B& b)
{
    b.Nz(0, 0.18f, 350, 1500, 0.6f, 0.5f, 16);
    b.Sn(0, 0.1f, 140, 90, 0.35f, 26);
    for (int i = 0; i < 2; ++i) b.Nz(b.r.Range(0.05f, 0.16f), 0.015f, 2500, 2000, 0.3f, 0.4f, 150);
}
void ToolHoe(B& b)
{
    b.Nz(0, 0.12f, 500, 2000, 0.5f, 0.45f, 24);
    b.Sn(0, 0.09f, 170, 110, 0.4f, 30);
    b.Nz(0.08f, 0.18f, 1000, 2500, 0.25f, 0.6f, 10);
}
void ToolWater(B& b)
{
    Tone& a = b.Nz(0, 1.0f, 900, 1400, 0.36f, 0.7f, 0);
    a.atk = 0.15f;
    a.rel = 0.3f;
    a.amRate = 14;
    a.amDepth = 0.5f;
    for (int i = 0; i < 9; ++i)
    {
        float f = b.r.Range(500, 1100);
        b.Sn(b.r.Range(0.1f, 0.85f), 0.05f, f, f * 1.6f, 0.10f, 40);
    }
}
void ToolTreeFall(B& b)
{
    Tone& c = b.Sn(0, 0.55f, 95, 70, 0.33f, 0);
    c.amRate = 16;
    c.amDepth = 0.8f;
    c.h2 = 0.8f;
    c.h3 = 0.5f;
    c.atk = 0.1f;
    c.rel = 0.15f;
    Tone& n = b.Nz(0, 0.6f, 250, 160, 0.22f, 0.8f, 0);
    n.atk = 0.15f;
    b.Nz(0.5f, 1.2f, 1200, 180, 0.8f, 0.9f, 3.0f);
    b.Sn(0.52f, 0.6f, 90, 40, 0.65f, 5);
    b.Nz(0.5f, 0.9f, 2500, 4500, 0.25f, 0.9f, 2.5f);
}

// ------------------------------------------------------------------------------------------------
// Fishing, bugs, crops
// ------------------------------------------------------------------------------------------------
void FishCast(B& b)
{
    Tone& w = b.Nz(0, 0.3f, 600, 3000, 0.42f, 0.5f, 0);
    w.atk = 0.1f;
    w.rel = 0.1f;
    b.Sn(0.5f, 0.12f, 700, 220, 0.4f, 22);
    b.Nz(0.5f, 0.25f, 1200, 2200, 0.35f, 0.6f, 12);
    b.Sn(0.58f, 0.08f, 500, 900, 0.1f, 30);
}
void FishBite(B& b)
{
    b.Sn(0, 0.09f, 720, 980, 0.34f, 14);
    b.Sn(0.12f, 0.09f, 720, 1000, 0.34f, 14);
    b.Bl(0.0f, 2200, 0.14f, 16);
}
void FishReel(B& b)
{
    float t = 0.0f;
    for (int i = 0; i < 9; ++i)
    {
        b.Nz(t, 0.012f, 3200, 3200, 0.5f, 0.3f, 150);
        b.Sn(t, 0.015f, 900, 700, 0.12f, 200);
        t += 0.078f - 0.004f * static_cast<float>(i);
    }
}
void FishCatch(B& b)
{
    b.Nz(0, 0.35f, 900, 2000, 0.5f, 0.8f, 8);
    b.Sn(0, 0.12f, 500, 200, 0.4f, 22);
    b.Bl(0.25f, C6, 0.26f, 6);
    b.Bl(0.33f, E6, 0.26f, 6);
    b.Bl(0.41f, G6, 0.26f, 6);
    b.Bl(0.50f, C7, 0.26f, 5);
}
void BugSwish(B& b)
{
    Tone& a = b.Nz(0, 0.14f, 1200, 3800, 0.42f, 0.4f, 0);
    a.atk = 0.05f;
    a.rel = 0.07f;
}
void BugCatch(B& b)
{
    b.Sn(0, 0.07f, 1500, 2300, 0.28f, 18);
    b.Sn(0.09f, 0.08f, 1900, 2600, 0.26f, 16);
    Tone& f = b.Nz(0, 0.2f, 5000, 6000, 0.1f, 0.8f, 10);
    f.amRate = 40;
    f.amDepth = 0.8f;
}
void CropPlant(B& b)
{
    b.Sn(0, 0.1f, 150, 90, 0.45f, 28);
    b.Nz(0, 0.14f, 300, 900, 0.4f, 0.6f, 20);
}
void CropHarvest(B& b)
{
    b.Nz(0, 0.12f, 1500, 3500, 0.4f, 0.6f, 18);
    b.Sn(0, 0.08f, 420, 780, 0.3f, 15);
    b.Bl(0.08f, G6, 0.22f, 9);
    b.Bl(0.15f, C7, 0.20f, 8);
}

// ------------------------------------------------------------------------------------------------
// Animals: a = 0 call, 1 hurt, 2 happy
// ------------------------------------------------------------------------------------------------
void Deer(B& b)
{
    if (b.a == 0)
    {
        Tone& t = b.Sn(0, 0.42f, 420, 330, 0.34f, 0);
        t.vibRate = 6;
        t.vibDepth = 12;
        t.h2 = 0.5f;
        t.h3 = 0.3f;
        t.amRate = 28;
        t.amDepth = 0.35f;
        t.atk = 0.03f;
        t.rel = 0.1f;
        t.noise = 0.05f;
        t.nDamp = 0.5f;
    }
    else if (b.a == 1)
    {
        Tone& t = b.Sn(0, 0.25f, 700, 450, 0.38f, 6);
        t.h2 = 0.6f;
        t.amRate = 40;
        t.amDepth = 0.4f;
        t.atk = 0.01f;
    }
    else
    {
        b.Nz(0, 0.2f, 700, 500, 0.4f, 0.5f, 10);
        Tone& t = b.Sn(0.1f, 0.25f, 260, 280, 0.2f, 6);
        t.h2 = 0.4f;
        t.atk = 0.05f;
    }
}
void Fox(B& b)
{
    if (b.a == 0)
    {
        for (int i = 0; i < 3; ++i)
        {
            Tone& t = b.Sn(0.16f * static_cast<float>(i), 0.09f, 800 + 80.0f * static_cast<float>(i), 1250, 0.34f, 6);
            t.h2 = 0.4f;
            t.atk = 0.01f;
        }
        Tone& e = b.Sn(0.52f, 0.3f, 1100, 700, 0.3f, 4);
        e.amRate = 60;
        e.amDepth = 0.5f;
        e.noise = 0.08f;
        e.nDamp = 0.5f;
        e.h2 = 0.3f;
    }
    else if (b.a == 1)
    {
        Tone& t = b.Sn(0, 0.22f, 1500, 800, 0.4f, 5);
        t.h2 = 0.5f;
        t.atk = 0.005f;
    }
    else
    {
        for (int i = 0; i < 2; ++i)
        {
            Tone& t = b.Sn(0.14f * static_cast<float>(i), 0.1f, 400, 520, 0.28f, 8);
            t.h2 = 0.4f;
            t.noise = 0.08f;
        }
    }
}
void Rabbit(B& b)
{
    if (b.a == 0)
    {
        b.Sn(0, 0.07f, 1900, 2400, 0.28f, 12);
        b.Sn(0.12f, 0.06f, 2000, 2500, 0.24f, 12);
    }
    else if (b.a == 1)
    {
        Tone& t = b.Sn(0, 0.2f, 2400, 1500, 0.34f, 4);
        t.amRate = 35;
        t.amDepth = 0.4f;
    }
    else
    {
        Tone& p = b.Nz(0, 0.4f, 200, 200, 0.3f, 0.8f, 0);
        p.amRate = 25;
        p.amDepth = 0.8f;
        p.atk = 0.1f;
        p.rel = 0.15f;
        b.Nz(0.45f, 0.02f, 3000, 3000, 0.3f, 0.3f, 120);
        b.Nz(0.52f, 0.02f, 3200, 3200, 0.25f, 0.3f, 120);
    }
}
void Squirrel(B& b)
{
    if (b.a == 0)
    {
        for (int i = 0; i < 8; ++i)
        {
            float t = 0.045f * static_cast<float>(i);
            Tone& k = b.Sn(t, 0.03f, 2600, 2400, 0.26f, 60);
            k.h2 = 0.5f;
            b.Nz(t, 0.012f, 4000, 3000, 0.25f, 0.4f, 150);
        }
        Tone& tr = b.Sn(0.4f, 0.2f, 2200, 2000, 0.2f, 5);
        tr.amRate = 80;
        tr.amDepth = 0.8f;
    }
    else if (b.a == 1)
        b.Sn(0, 0.12f, 3000, 2000, 0.3f, 8);
    else
    {
        Tone& t = b.Sn(0, 0.25f, 1800, 2400, 0.22f, 3);
        t.vibRate = 25;
        t.vibDepth = 150;
    }
}
void Bear(B& b)
{
    if (b.a == 0 || b.a == 1)
    {
        const bool roar = (b.a == 1);
        Tone& t = b.Sn(0, roar ? 0.4f : 0.7f, roar ? 160.0f : 95.0f, roar ? 110.0f : 70.0f, 0.4f, 0);
        t.h2 = 0.8f;
        t.h3 = 0.6f;
        t.amRate = 24;
        t.amDepth = 0.5f;
        t.noise = 0.12f;
        t.nDamp = 0.5f;
        t.atk = roar ? 0.03f : 0.08f;
        t.rel = 0.15f;
    }
    else
    {
        Tone& t = b.Sn(0, 0.5f, 130, 150, 0.3f, 0);
        t.h2 = 0.4f;
        t.vibRate = 5;
        t.vibDepth = 4;
        t.atk = 0.1f;
        t.rel = 0.2f;
    }
}
void Koala(B& b)
{
    if (b.a == 0)
    {
        Tone& t = b.Sn(0, 0.6f, 85, 110, 0.4f, 0);
        t.f1 = 70.0f * b.p;
        t.h2 = 1.0f;
        t.h3 = 0.5f;
        t.amRate = 30;
        t.amDepth = 0.6f;
        t.noise = 0.1f;
        t.nDamp = 0.6f;
        t.atk = 0.05f;
        t.rel = 0.2f;
    }
    else if (b.a == 1)
    {
        Tone& t = b.Sn(0, 0.3f, 600, 400, 0.34f, 4);
        t.amRate = 50;
        t.amDepth = 0.5f;
        t.h2 = 0.5f;
    }
    else
    {
        Tone& t = b.Nz(0, 0.5f, 120, 120, 0.3f, 0.8f, 0);
        t.amRate = 20;
        t.amDepth = 0.8f;
        t.atk = 0.1f;
        t.rel = 0.2f;
        b.Nz(0.55f, 0.1f, 600, 400, 0.2f, 0.6f, 20);
    }
}
void Panda(B& b)
{
    if (b.a == 0)
    {
        Tone& t = b.Sn(0, 0.5f, 380, 300, 0.32f, 0);
        t.amRate = 14;
        t.amDepth = 0.5f;
        t.h2 = 0.4f;
        t.atk = 0.04f;
        t.rel = 0.12f;
    }
    else if (b.a == 1)
    {
        Tone& t = b.Sn(0, 0.25f, 700, 500, 0.34f, 5);
        t.amRate = 30;
        t.amDepth = 0.4f;
    }
    else
    {
        b.Sn(0, 0.12f, 450, 520, 0.28f, 10).h2 = 0.4f;
        b.Sn(0.16f, 0.12f, 470, 540, 0.28f, 10).h2 = 0.4f;
        Tone& m = b.Sn(0.34f, 0.3f, 200, 180, 0.18f, 3);
        m.atk = 0.08f;
    }
}
void Penguin(B& b)
{
    if (b.a == 0 || b.a == 1)
    {
        const float hi = b.a == 1 ? 1.4f : 1.0f;
        for (int i = 0; i < 2; ++i)
        {
            Tone& t = b.Sn(0.25f * static_cast<float>(i), 0.18f, 650 * hi, 550 * hi, 0.3f, 3);
            t.h2 = 0.8f;
            t.h3 = 0.6f;
            t.noise = 0.1f;
            t.nDamp = 0.5f;
            t.atk = 0.02f;
        }
    }
    else
        for (int i = 0; i < 3; ++i) b.Sn(0.13f * static_cast<float>(i), 0.1f, 1200, 1300, 0.22f, 10);
}
void Frog(B& b)
{
    if (b.a == 0)
    {
        int n = 3 + b.r.Int(3);
        float base = b.r.Range(260, 380);
        for (int i = 0; i < n; ++i)
        {
            float f = base * (1.0f - 0.04f * static_cast<float>(i));
            Tone& t = b.Sn(0.085f * static_cast<float>(i), 0.06f, f, f * 0.82f, 0.3f, 0);
            t.h2 = 0.7f;
            t.h3 = 0.4f;
            t.amRate = 85;
            t.amDepth = 0.55f;
        }
    }
    else if (b.a == 1)
    {
        Tone& t = b.Sn(0, 0.12f, 900, 500, 0.3f, 6);
        t.h2 = 0.5f;
    }
    else
    {
        Tone& t = b.Sn(0, 0.3f, 180, 140, 0.3f, 0);
        t.h2 = 0.7f;
        t.amRate = 42;
        t.amDepth = 0.7f;
    }
}
void BirdCall(B& b)
{
    float base = b.r.Range(2300, 4300);
    if (b.a == 1)
    {
        Tone& t = b.Sn(0, 0.15f, 3500, 2000, 0.3f, 6);
        t.h2 = 0.4f;
        t.noise = 0.05f;
        return;
    }
    if (b.a == 2)
    {
        float f = base * 0.8f;
        for (int i = 0; i < 5; ++i)
        {
            Tone& t = b.Sn(0.1f * static_cast<float>(i), 0.09f, f, f * 1.05f, 0.2f, 8);
            t.h2 = 0.2f;
            f *= 1.09f;
        }
        return;
    }
    float r = b.r.R01();
    float t0 = 0.0f;
    if (r < 0.35f) // tweet-tweet
    {
        int n = 2 + b.r.Int(3);
        for (int i = 0; i < n; ++i)
        {
            float d = b.r.Range(0.07f, 0.1f);
            Tone& t = b.Sn(t0, d, base * 1.12f, base * 0.88f, 0.22f * (1.0f - 0.08f * static_cast<float>(i)), 0);
            t.h2 = 0.25f;
            t0 += d + 0.055f;
        }
    }
    else if (r < 0.6f) // trill
    {
        Tone& t = b.Sn(0, b.r.Range(0.35f, 0.6f), base, base * 1.1f, 0.2f, 0);
        t.vibRate = b.r.Range(20, 32);
        t.vibDepth = base * 0.17f;
        t.h2 = 0.15f;
    }
    else // wandering song
    {
        int n = 5 + b.r.Int(4);
        float f = base;
        for (int i = 0; i < n; ++i)
        {
            float d = b.r.Range(0.06f, 0.13f);
            float f1 = Clampf(f * b.r.Range(0.8f, 1.25f), 2000, 5200);
            Tone& t = b.Sn(t0, d, f, f1, 0.2f * b.r.Range(0.7f, 1.0f), 0);
            t.h2 = 0.3f;
            f = f1;
            t0 += d + b.r.Range(0.025f, 0.06f);
        }
    }
}
void Owl(B& b)
{
    if (b.a == 1)
    {
        Tone& t = b.Sn(0, 0.4f, 1800, 1200, 0.28f, 3);
        t.noise = 0.15f;
        t.nDamp = 0.4f;
        t.h2 = 0.5f;
        return;
    }
    const float amp = b.a == 2 ? 0.2f : 0.3f;
    const float d[3] = {0.28f, 0.22f, 0.5f};
    const float s[3] = {0.0f, 0.42f, 0.7f};
    const int n = b.a == 2 ? 1 : 3;
    for (int i = 0; i < n; ++i)
    {
        Tone& t = b.Sn(s[i], d[i], i == 2 ? 300.0f : 330.0f, i == 2 ? 270.0f : 300.0f, amp, 0);
        t.h2 = 0.12f;
        t.atk = 0.06f;
        t.rel = 0.12f;
        t.vibRate = 5;
        t.vibDepth = 3;
    }
}
void Bat(B& b)
{
    const float f = b.a == 1 ? 4500.0f : 3600.0f;
    const int n = b.a == 1 ? 2 : 3;
    for (int i = 0; i < n; ++i) b.Sn(0.08f * static_cast<float>(i), 0.04f, f * 1.4f, f * 0.8f, 0.2f, 20);
}
void Dolphin(B& b)
{
    int n = b.a == 2 ? 2 : 1;
    for (int k = 0; k < n; ++k)
    {
        float s = 0.55f * static_cast<float>(k);
        Tone& t = b.Sn(s, 0.2f, 1800, 5200, 0.24f, 0);
        t.vibRate = 14;
        t.vibDepth = 120;
        t.atk = 0.02f;
        Tone& u = b.Sn(s + 0.2f, 0.25f, 5200, 2800, 0.24f, 0);
        u.vibRate = 14;
        u.vibDepth = 120;
        u.atk = 0.01f;
    }
    if (b.a != 1)
        for (int i = 0; i < 6; ++i) b.Nz(0.5f + 0.03f * static_cast<float>(i), 0.01f, 6000, 6000, 0.3f, 0.2f, 200);
}
void Whale(B& b)
{
    const float len = b.a == 1 ? 1.4f : 3.2f;
    Tone& t = b.Sn(0, len, 90, 140, 0.35f, 0);
    t.vph = 0.0f;
    t.h2 = 0.5f;
    t.h3 = 0.3f;
    t.vibRate = 0.9f;
    t.vibDepth = 30;
    t.atk = 0.8f;
    t.rel = 1.0f;
    Tone& u = b.Sn(0.3f, len - 0.3f, 112, 175, 0.18f, 0);
    u.atk = 0.8f;
    u.rel = 1.0f;
    u.vibRate = 0.7f;
    u.vibDepth = 25;
}
void Gull(B& b)
{
    int n = b.a == 1 ? 1 : 2;
    for (int i = 0; i < n; ++i)
    {
        float s = 0.6f * static_cast<float>(i);
        b.Sn(s, 0.12f, 1700, 2500, 0.24f, 0).h2 = 0.4f;
        Tone& u = b.Sn(s + 0.12f, 0.3f, 2400, 1400, 0.24f, 0);
        u.h2 = 0.5f;
        u.noise = 0.12f;
        u.nDamp = 0.5f;
    }
}
void Crab(B& b)
{
    const float f = b.a == 1 ? 3200.0f : 2400.0f;
    const int n = b.a == 2 ? 6 : 3;
    for (int i = 0; i < n; ++i)
    {
        float t = (b.a == 2 ? 0.045f : 0.08f) * static_cast<float>(i);
        b.Nz(t, 0.02f, f, f * 0.9f, 0.5f, 0.15f, 120);
        b.Sn(t, 0.02f, 1600, 1400, 0.1f, 120);
    }
}
void FishBlub(B& b)
{
    b.Sn(0, 0.08f, 300, 700, 0.3f, 30);
    b.Sn(0.1f, 0.06f, 350, 800, 0.2f, 35);
}
void Turtle(B& b)
{
    Tone& t = b.Sn(0, 0.4f, 150, 120, 0.25f, 0);
    t.h2 = 0.5f;
    t.noise = 0.08f;
    t.atk = 0.08f;
}
void Dragonfly(B& b)
{
    Tone& t = b.Nz(0, 0.35f, 800, 900, 0.3f, 0.5f, 0);
    t.amRate = 90;
    t.amDepth = 0.7f;
    t.atk = 0.08f;
    t.rel = 0.12f;
}
void Butterfly(B& b)
{
    Tone& t = b.Nz(0, 0.18f, 3500, 5000, 0.14f, 0.8f, 0);
    t.amRate = 18;
    t.amDepth = 0.8f;
    t.atk = 0.05f;
}
void Jelly(B& b)
{
    Tone& t = b.Sn(0, 0.3f, 400, 250, 0.2f, 6);
    t.fmRatio = 2;
    t.fmIdx = 1;
    t.fmDecay = 6;
}
void AnimalGeneric(B& b)
{
    if (b.a == 0)
        b.Sn(0, 0.1f, 900, 1200, 0.26f, 10).h2 = 0.3f;
    else if (b.a == 1)
        b.Sn(0, 0.14f, 1400, 800, 0.3f, 8).h2 = 0.4f;
    else
    {
        b.Sn(0, 0.08f, 800, 1000, 0.2f, 10);
        b.Sn(0.11f, 0.08f, 900, 1150, 0.2f, 10);
    }
}

// ------------------------------------------------------------------------------------------------
// NPC voices (Animal-Crossing-style babble: short vowel blips on a pentatonic walk; pitch = the voice)
// ------------------------------------------------------------------------------------------------
void NpcTalk(B& b)
{
    static const float semis[8] = {0, 2, 4, 7, 9, 12, -3, -5};
    const int n = 4 + b.r.Int(4);
    float t = 0.0f;
    for (int i = 0; i < n; ++i)
    {
        float f = 300.0f * std::exp2(semis[b.r.Int(8)] / 12.0f);
        float d = b.r.Range(0.045f, 0.085f);
        Tone& a = b.Sn(t, d, f * 0.97f, f * (i == n - 1 ? 0.9f : 1.04f), 0.30f, 0);
        a.h2 = 0.5f;
        a.h3 = 0.25f;
        a.atk = 0.01f;
        a.rel = 0.02f;
        t += d + b.r.Range(0.02f, 0.05f);
        if (b.r.Chance(0.15f)) t += 0.08f;
    }
}
void NpcHappy(B& b)
{
    const float f[3] = {520, 660, 880};
    for (int i = 0; i < 3; ++i)
    {
        Tone& t = b.Sn(0.1f * static_cast<float>(i), i == 2 ? 0.22f : 0.09f, f[i], f[i] * 1.03f, 0.28f, 3);
        t.h2 = 0.5f;
        t.h3 = 0.2f;
        t.vibRate = 7;
        t.vibDepth = 6;
        t.atk = 0.01f;
    }
}
void NpcSad(B& b)
{
    Tone& a = b.Sn(0, 0.24f, 440, 400, 0.28f, 0);
    a.h2 = 0.3f;
    a.vibRate = 5;
    a.vibDepth = 6;
    a.atk = 0.03f;
    Tone& c = b.Sn(0.28f, 0.4f, 370, 310, 0.26f, 0);
    c.h2 = 0.3f;
    c.vibRate = 5;
    c.vibDepth = 7;
    c.atk = 0.03f;
}

// ------------------------------------------------------------------------------------------------
// Combat, mobs, bosses
// ------------------------------------------------------------------------------------------------
void CombatHit(B& b)
{
    b.Nz(0, 0.09f, 700, 2600, 0.6f, 0.35f, 48);
    b.Sn(0, 0.14f, 200, 90, 0.5f, 28);
}
void CombatCrit(B& b)
{
    CombatHit(b);
    b.Bl(0.0f, A6, 0.26f, 10);
    b.Bl(0.03f, 2637, 0.22f, 10);
    b.Nz(0, 0.08f, 5000, 6000, 0.3f, 0.4f, 40);
}
void CombatSwing(B& b)
{
    Tone& a = b.Nz(0, 0.28f, 350, 1800, 0.55f, 0.5f, 0);
    a.atk = 0.09f;
    a.rel = 0.14f;
    Tone& c = b.Nz(0, 0.28f, 200, 800, 0.35f, 0.7f, 0);
    c.atk = 0.09f;
    c.rel = 0.14f;
}
void CombatBow(B& b)
{
    Tone& t = b.Sn(0, 0.4f, 196, 188, 0.45f, 14);
    t.h2 = 0.6f;
    t.h3 = 0.4f;
    b.Nz(0, 0.03f, 2500, 2000, 0.5f, 0.3f, 150);
    Tone& w = b.Nz(0.03f, 0.3f, 1500, 5000, 0.28f, 0.5f, 0);
    w.atk = 0.04f;
    w.rel = 0.12f;
}
void CombatDodge(B& b)
{
    Tone& a = b.Nz(0, 0.2f, 1200, 4200, 0.38f, 0.5f, 0);
    a.atk = 0.05f;
    a.rel = 0.1f;
    b.Nz(0.1f, 0.06f, 400, 900, 0.25f, 0.8f, 40);
}
void CombatHurt(B& b)
{
    Tone& t = b.Sn(0, 0.22f, 330, 160, 0.42f, 10);
    t.h2 = 0.6f;
    t.amRate = 30;
    t.amDepth = 0.3f;
    b.Nz(0, 0.1f, 500, 1500, 0.4f, 0.5f, 40);
    b.Sn(0, 0.1f, 110, 70, 0.4f, 30);
}
void CombatFaint(B& b)
{
    Tone& t = b.Sn(0, 1.3f, 440, 110, 0.32f, 0);
    t.vibRate = 6;
    t.vibDepth = 12;
    t.h2 = 0.4f;
    t.atk = 0.02f;
    t.rel = 0.5f;
    b.Sn(1.15f, 0.25f, 90, 50, 0.45f, 12);
    b.Nz(1.15f, 0.2f, 300, 150, 0.3f, 0.8f, 18);
}
void MobAttack(B& b)
{
    Tone& t = b.Sn(0, 0.22f, 220, 130, 0.42f, 6);
    t.h2 = 0.8f;
    t.h3 = 0.5f;
    t.amRate = 40;
    t.amDepth = 0.4f;
    b.Nz(0, 0.15f, 800, 2400, 0.4f, 0.4f, 25);
}
void MobHurt(B& b)
{
    Tone& t = b.Sn(0, 0.16f, 520, 300, 0.38f, 12);
    t.h2 = 0.5f;
    t.amRate = 50;
    t.amDepth = 0.3f;
}
void MobDie(B& b)
{
    Tone& t = b.Sn(0, 0.5f, 420, 70, 0.38f, 3);
    t.h2 = 0.6f;
    t.amRate = 30;
    t.amDepth = 0.5f;
    b.Nz(0.35f, 0.25f, 1500, 500, 0.3f, 0.8f, 12);
}
void Slime(B& b)
{
    // a = 0 move/squish, 1 attack, 2 hurt, 3 die
    const bool big = b.a == 1;
    Tone& n = b.Nz(0, big ? 0.3f : 0.18f, 200, 900, 0.5f, 0.35f, 10);
    n.amRate = 24;
    n.amDepth = 0.6f;
    Tone& t = b.Sn(0, big ? 0.3f : 0.18f, big ? 100.0f : 140.0f, big ? 300.0f : 420.0f, 0.34f, 10);
    t.amRate = 30;
    t.amDepth = 0.5f;
    if (b.a == 2) b.Sn(0.0f, 0.12f, 500, 900, 0.3f, 14);
    if (b.a == 3)
    {
        b.Sn(0.3f, 0.05f, 900, 200, 0.4f, 60);
        b.Nz(0.3f, 0.1f, 2000, 1000, 0.4f, 0.5f, 50);
    }
}
void Skeleton(B& b)
{
    int n = b.a == 0 ? 5 : 7;
    for (int i = 0; i < n; ++i)
    {
        float t = 0.035f * static_cast<float>(i);
        b.Nz(t, 0.02f, b.r.Range(1800, 3000), 2000, 0.5f, 0.15f, 100);
        b.Sn(t, 0.03f, b.r.Range(600, 900), 500, 0.2f, 90);
    }
}
void Ghost(B& b)
{
    Tone& t = b.Sn(0, 0.8f, 500, 780, 0.28f, 0);
    t.f1 = 350.0f * b.p;
    t.vibRate = 6;
    t.vibDepth = 20;
    t.h2 = 0.3f;
    t.amRate = 9;
    t.amDepth = 0.4f;
    t.atk = 0.15f;
    t.rel = 0.3f;
}
void Golem(B& b)
{
    b.Nz(0, 0.5f, 120, 70, 0.7f, 0.9f, 3);
    b.Sn(0, 0.3f, 60, 45, 0.55f, 6);
}
void BossRoar(B& b)
{
    Tone& a = b.Sn(0, 1.6f, 85, 55, 0.5f, 0);
    a.h2 = 1.0f;
    a.h3 = 0.7f;
    a.amRate = 22;
    a.amDepth = 0.6f;
    a.atk = 0.2f;
    a.rel = 0.6f;
    a.vibRate = 3;
    a.vibDepth = 4;
    Tone& c = b.Sn(0, 1.4f, 170, 110, 0.25f, 0);
    c.h2 = 0.7f;
    c.amRate = 26;
    c.amDepth = 0.5f;
    c.atk = 0.2f;
    c.rel = 0.6f;
    Tone& n = b.Nz(0, 1.5f, 300, 700, 0.5f, 0.8f, 0);
    n.atk = 0.2f;
    n.rel = 0.8f;
}
void BossPhase(B& b)
{
    Tone& t = b.Sn(0, 1.2f, 110, 330, 0.35f, 0);
    t.h2 = 0.5f;
    t.atk = 0.3f;
    t.rel = 0.5f;
    Tone& w = b.Nz(0, 1.0f, 600, 3200, 0.3f, 0.7f, 0);
    w.atk = 0.6f;
    w.rel = 0.3f;
    b.Bl(0.8f, C5, 0.26f, 3);
    b.Bl(0.85f, E5, 0.26f, 3);
    b.Bl(0.9f, G5, 0.26f, 3);
}
void BossDie(B& b)
{
    Tone& a = b.Sn(0, 2.2f, 120, 40, 0.5f, 0);
    a.h2 = 0.8f;
    a.amRate = 18;
    a.amDepth = 0.7f;
    a.atk = 0.05f;
    a.rel = 1.2f;
    Tone& n = b.Nz(0, 2.0f, 800, 100, 0.45f, 0.8f, 0);
    n.rel = 1.0f;
    const float f[7] = {C7, A6, G6, E6, D6, C6, G5};
    for (int i = 0; i < 7; ++i) b.Bl(1.0f + 0.14f * static_cast<float>(i), f[i], 0.22f, 3);
}

// ------------------------------------------------------------------------------------------------
// World
// ------------------------------------------------------------------------------------------------
void WorldDoor(B& b)
{
    Tone& c = b.Sn(0, 0.3f, 180, 320, 0.28f, 0);
    c.amRate = 22;
    c.amDepth = 0.7f;
    c.h2 = 0.8f;
    c.h3 = 0.5f;
    c.atk = 0.04f;
    c.rel = 0.08f;
    b.Sn(0.28f, 0.1f, 140, 80, 0.5f, 30);
    b.Nz(0.28f, 0.06f, 500, 1500, 0.3f, 0.5f, 50);
}
void WorldChest(B& b)
{
    Tone& c = b.Sn(0, 0.4f, 260, 420, 0.2f, 0);
    c.amRate = 28;
    c.amDepth = 0.6f;
    c.h2 = 0.6f;
    c.atk = 0.05f;
    c.rel = 0.1f;
    b.Sn(0.38f, 0.12f, 130, 80, 0.5f, 25);
    b.Nz(0.38f, 0.05f, 600, 1800, 0.3f, 0.5f, 60);
    b.Bl(0.45f, G6, 0.18f, 7);
    b.Bl(0.50f, C7, 0.18f, 7);
    b.Bl(0.56f, 2637, 0.16f, 7);
}
void WorldRift(B& b)
{
    Tone& t = b.Sn(0, 2.0f, 50, 160, 0.45f, 0);
    t.h2 = 0.5f;
    t.atk = 0.6f;
    t.rel = 0.8f;
    Tone& n = b.Nz(0, 2.2f, 200, 1800, 0.4f, 0.9f, 0);
    n.atk = 0.8f;
    n.rel = 0.8f;
    const float f[4] = {C6, G6, E6, C7};
    for (int i = 0; i < 4; ++i) b.Bl(0.9f + 0.25f * static_cast<float>(i), f[i], 0.16f, 2.0f);
}
void WorldPortal(B& b)
{
    Tone& t = b.Sn(0, 1.6f, 220, 880, 0.28f, 0);
    t.fmRatio = 2.0f;
    t.fmIdx = 2.0f;
    t.atk = 0.5f;
    t.rel = 0.4f;
    Tone& n = b.Nz(0, 1.4f, 800, 6000, 0.33f, 0.8f, 0);
    n.atk = 0.6f;
    n.rel = 0.4f;
    b.Bl(0.9f, G6, 0.22f, 4);
    b.Bl(1.0f, C7, 0.18f, 4);
}
void WorldLever(B& b)
{
    b.Sn(0, 0.05f, 380, 260, 0.4f, 60);
    b.Nz(0, 0.04f, 1500, 3000, 0.5f, 0.3f, 80);
    b.Sn(0.12f, 0.06f, 300, 200, 0.4f, 60);
    Tone& g = b.Nz(0.03f, 0.2f, 300, 600, 0.22f, 0.7f, 10);
    g.amRate = 50;
    g.amDepth = 0.8f;
}
void WorldTrap(B& b)
{
    b.Nz(0, 0.02f, 3000, 5000, 0.6f, 0.3f, 200);
    Tone& t = b.Sn(0.05f, 0.4f, 620, 540, 0.38f, 10);
    t.h2 = 0.7f;
    t.h3 = 0.5f;
    b.Nz(0.05f, 0.2f, 2500, 4500, 0.28f, 0.6f, 10);
    b.Sn(0.05f, 0.08f, 110, 70, 0.4f, 30);
}

// ------------------------------------------------------------------------------------------------
// Ambient events (triggered by the ambience beds; names start with "amb.")
// ------------------------------------------------------------------------------------------------
void AmbDrip(B& b)
{
    float f = b.r.Range(900, 1700);
    b.Sn(0, 0.15f, f * 1.4f, f, 0.30f, 22);
    b.Sn(0, 0.3f, f * 2, f * 2, 0.07f, 14);
}
void AmbChime(B& b)
{
    static const float pent[6] = {C6, D6, E6, G6, A6, C7};
    float f = pent[b.r.Int(6)];
    b.Bl(0, f, 0.20f, 2.5f);
    b.Bl(0, f * 2.0f, 0.06f, 3.0f);
}
void AmbBee(B& b)
{
    Tone& t = b.Sn(0, 2.4f, 200, 228, 0.18f, 0);
    t.h2 = 0.9f;
    t.h3 = 0.6f;
    t.amRate = 100;
    t.amDepth = 0.5f;
    t.vibRate = 6;
    t.vibDepth = 8;
    t.atk = 1.0f;
    t.rel = 1.0f;
}
void AmbLark(B& b)
{
    Tone& t = b.Sn(0, 1.2f, 2800, 4200, 0.16f, 0);
    t.vibRate = 38;
    t.vibDepth = 700;
    t.atk = 0.1f;
    t.rel = 0.2f;
    Tone& u = b.Sn(1.0f, 0.5f, 4200, 3000, 0.14f, 0);
    u.vibRate = 30;
    u.vibDepth = 500;
    u.atk = 0.05f;
}
void AmbParrot(B& b)
{
    Tone& t = b.Sn(0, 0.22f, 900, 1900, 0.28f, 6);
    t.h2 = 0.7f;
    t.h3 = 0.5f;
    t.noise = 0.1f;
    t.nDamp = 0.5f;
    Tone& u = b.Sn(0.3f, 0.3f, 1800, 900, 0.26f, 5);
    u.h2 = 0.7f;
    u.h3 = 0.4f;
}
void AmbMonkey(B& b)
{
    float t0 = 0.0f;
    for (int i = 0; i < 4; ++i)
    {
        Tone& t = b.Sn(t0, 0.12f, 360 + 20.0f * static_cast<float>(i), 450, 0.28f, 5);
        t.h2 = 0.6f;
        t.amRate = 18;
        t.amDepth = 0.3f;
        t0 += 0.18f - 0.02f * static_cast<float>(i);
    }
}
void AmbBubble(B& b)
{
    b.Sn(0, 0.1f, 200, 500, 0.4f, 30);
    b.Sn(0.14f, 0.08f, 260, 620, 0.3f, 30);
    b.Nz(0, 0.08f, 300, 900, 0.18f, 0.7f, 40);
}
void AmbLavaPop(B& b)
{
    b.Sn(0, 0.15f, 90, 160, 0.5f, 20);
    b.Nz(0, 0.1f, 200, 600, 0.4f, 0.7f, 25);
}
void AmbGlow(B& b)
{
    Tone& t = b.Sn(0, 0.4f, 700, 1050, 0.2f, 6);
    t.fmRatio = 2.0f;
    t.fmIdx = 1.0f;
    t.fmDecay = 8;
    t.atk = 0.02f;
}
void AmbCrystal(B& b)
{
    float f = b.r.Range(1500, 3500);
    b.Bl(0, f, 0.20f, 3.5f);
    b.Bl(0.07f, f * 1.5f, 0.10f, 4.0f);
}
void AmbCreak(B& b)
{
    Tone& t = b.Sn(0, 0.9f, 70, 55, 0.2f, 0);
    t.amRate = 9;
    t.amDepth = 0.8f;
    t.h2 = 1.0f;
    t.atk = 0.3f;
    t.rel = 0.4f;
}
void AmbRock(B& b)
{
    for (int i = 0; i < 3; ++i)
    {
        float t = b.r.Range(0.0f, 0.25f);
        b.Nz(t, 0.03f, 1500, 800, 0.4f, 0.5f, 100);
        b.Sn(t, 0.03f, 300, 200, 0.18f, 80);
    }
}

// ------------------------------------------------------------------------------------------------
// Table
// ------------------------------------------------------------------------------------------------
struct Table
{
    std::vector<CueDef> defs;
    std::unordered_map<std::string, int> names;

    void Add(const char* nameList, BuildFn fn, int a = 0, float gain = 1.0f, float rev = 0.2f, int prio = 1,
             int maxVoices = 3)
    {
        std::string s(nameList);
        size_t pos = 0;
        while (pos <= s.size())
        {
            size_t bar = s.find('|', pos);
            if (bar == std::string::npos) bar = s.size();
            CueDef d;
            d.name = s.substr(pos, bar - pos);
            d.fn = fn;
            d.a = a;
            d.gain = gain;
            d.rev = rev;
            d.prio = prio;
            d.maxVoices = maxVoices;
            names[d.name] = static_cast<int>(defs.size());
            defs.push_back(std::move(d));
            pos = bar + 1;
        }
    }
    void Animal(const char* species, BuildFn fn, float gain = 1.0f, float rev = 0.3f)
    {
        std::string s(species);
        Add(("animal." + s + "|animal." + s + ".call").c_str(), fn, 0, gain, rev, 1, 3);
        Add(("animal." + s + ".hurt").c_str(), fn, 1, gain, rev, 1, 3);
        Add(("animal." + s + ".happy").c_str(), fn, 2, gain, rev, 1, 3);
    }

    Table()
    {
        // ---- UI (important: priority 2, dry) ----
        Add("ui|ui.click", UiClick, 0, 1.0f, 0.08f, 2, 3);
        Add("ui.select|ui.hover|ui.tab|ui.page", UiSelect, 0, 1.8f, 0.06f, 2, 2);
        Add("ui.open", UiOpen, 0, 1.0f, 0.2f, 2, 2);
        Add("ui.close", UiClose, 0, 1.0f, 0.2f, 2, 2);
        Add("ui.coin|ui.buy|ui.sell", UiCoin, 0, 1.0f, 0.25f, 2, 3);
        Add("ui.error|ui.deny", UiError, 0, 1.0f, 0.1f, 2, 2);
        Add("ui.toast|ui.notify", UiToast, 0, 1.0f, 0.3f, 2, 2);
        Add("ui.quest|ui.complete|quest|quest.complete", UiQuest, 0, 1.0f, 0.35f, 2, 2);
        Add("ui.discover|ui.collect", UiDiscover, 0, 1.0f, 0.5f, 2, 2);
        Add("ui.levelup|ui.achievement", UiLevelUp, 0, 1.0f, 0.4f, 2, 2);
        // ---- items ----
        Add("item|item.pickup", ItemPickup, 0, 1.0f, 0.15f, 1, 3);
        Add("item.drop", ItemDrop, 0, 1.0f, 0.1f, 1, 3);
        Add("item.equip", ItemEquip, 0, 0.7f, 0.1f, 1, 2);
        Add("item.eat", ItemEat, 0, 0.4f, 0.1f, 1, 2);
        Add("item.craft", ItemCraft, 0, 0.4f, 0.25f, 1, 2);
        Add("item.cook", ItemCook, 0, 0.6f, 0.2f, 1, 2);
        // ---- tools ----
        Add("tool|tool.swing", ToolSwing, 0, 0.33f, 0.1f, 1, 3);
        Add("tool.pickaxe|tool.stone", ToolPickaxe, 0, 0.4f, 0.2f, 1, 3);
        Add("tool.axe|tool.wood", ToolAxe, 0, 0.38f, 0.2f, 1, 3);
        Add("tool.shovel", ToolShovel, 0, 0.5f, 0.12f, 1, 3);
        Add("tool.hoe", ToolHoe, 0, 0.65f, 0.12f, 1, 3);
        Add("tool.water|tool.wateringcan|tool.pour", ToolWater, 0, 0.5f, 0.15f, 1, 2);
        Add("tool.treefall|tool.tree_fall|world.treefall", ToolTreeFall, 0, 0.28f, 0.3f, 1, 2);
        // ---- fishing / bugs / crops ----
        Add("fish|fish.cast", FishCast, 0, 0.45f, 0.2f, 1, 2);
        Add("fish.bite", FishBite, 0, 1.0f, 0.2f, 1, 2);
        Add("fish.reel", FishReel, 0, 0.7f, 0.1f, 1, 2);
        Add("fish.catch", FishCatch, 0, 0.45f, 0.3f, 1, 2);
        Add("bug|bug.swish", BugSwish, 0, 0.5f, 0.1f, 1, 2);
        Add("bug.catch", BugCatch, 0, 1.3f, 0.2f, 1, 2);
        Add("crop|crop.plant", CropPlant, 0, 0.55f, 0.12f, 1, 3);
        Add("crop.harvest", CropHarvest, 0, 0.5f, 0.25f, 1, 3);
        // ---- animals ----
        Add("animal.call", AnimalGeneric, 0, 1.3f, 0.3f, 1, 3);
        Add("animal.hurt", AnimalGeneric, 1, 1.3f, 0.3f, 1, 3);
        Add("animal.happy", AnimalGeneric, 2, 1.3f, 0.3f, 1, 3);
        Add("animal", AnimalGeneric, 0, 1.3f, 0.3f, 1, 3);
        Animal("deer", Deer, 0.7f, 0.3f);
        Animal("fox", Fox, 0.9f, 0.3f);
        Animal("rabbit", Rabbit, 0.8f, 0.3f);
        Animal("squirrel", Squirrel, 1.0f, 0.3f);
        Animal("bear", Bear, 0.5f, 0.3f);
        Animal("koala", Koala, 0.55f, 0.3f);
        Animal("panda", Panda, 1.1f, 0.3f);
        Animal("penguin", Penguin, 0.7f, 0.3f);
        Animal("frog", Frog, 0.9f, 0.3f);
        Animal("bird", BirdCall, 0.9f, 0.3f);
        Animal("owl", Owl, 0.8f, 0.5f);
        Animal("bat", Bat, 2.0f, 0.3f);
        Animal("dolphin", Dolphin, 1.0f, 0.45f);
        Animal("whale", Whale, 0.7f, 0.7f);
        Animal("gull", Gull, 0.8f, 0.3f);
        Animal("crab", Crab, 0.55f, 0.15f);
        Animal("fish", FishBlub, 1.5f, 0.2f);
        Animal("koi", FishBlub, 1.5f, 0.2f);
        Animal("turtle", Turtle, 1.0f, 0.3f);
        Animal("dragonfly", Dragonfly, 0.7f, 0.2f);
        Animal("butterfly", Butterfly, 1.2f, 0.2f);
        Animal("jellyfish", Jelly, 2.0f, 0.4f);
        // ---- NPCs ----
        Add("npc|npc.talk", NpcTalk, 0, 1.0f, 0.12f, 1, 4);
        Add("npc.happy", NpcHappy, 0, 1.1f, 0.15f, 1, 3);
        Add("npc.sad", NpcSad, 0, 1.2f, 0.2f, 1, 3);
        // ---- combat ----
        Add("combat|combat.hit", CombatHit, 0, 0.4f, 0.15f, 2, 3);
        Add("combat.crit", CombatCrit, 0, 0.35f, 0.3f, 2, 3);
        Add("combat.swing", CombatSwing, 0, 0.3f, 0.1f, 2, 3);
        Add("combat.bow", CombatBow, 0, 0.5f, 0.2f, 2, 3);
        Add("combat.dodge", CombatDodge, 0, 0.4f, 0.1f, 2, 2);
        Add("combat.hurt|player.hurt", CombatHurt, 0, 0.5f, 0.15f, 2, 2);
        Add("combat.faint|player.faint", CombatFaint, 0, 0.6f, 0.4f, 3, 1);
        // ---- mobs ----
        Add("mob|mob.attack", MobAttack, 0, 0.4f, 0.2f, 1, 3);
        Add("mob.hurt", MobHurt, 0, 1.1f, 0.2f, 1, 3);
        Add("mob.die", MobDie, 0, 0.75f, 0.25f, 1, 3);
        Add("mob.slime|mob.slime.move", Slime, 0, 0.6f, 0.15f, 1, 3);
        Add("mob.slime.attack", Slime, 1, 0.6f, 0.15f, 1, 3);
        Add("mob.slime.hurt", Slime, 2, 0.6f, 0.15f, 1, 3);
        Add("mob.slime.die", Slime, 3, 0.6f, 0.2f, 1, 3);
        Add("mob.skeleton|mob.skeleton.attack", Skeleton, 1, 0.6f, 0.25f, 1, 3);
        Add("mob.skeleton.hurt", Skeleton, 0, 0.6f, 0.25f, 1, 3);
        Add("mob.ghost|mob.ghost.attack", Ghost, 0, 1.3f, 0.5f, 1, 2);
        Add("mob.golem|mob.golem.attack", Golem, 0, 0.4f, 0.3f, 1, 2);
        // ---- bosses ----
        Add("boss|boss.roar", BossRoar, 0, 0.3f, 0.6f, 3, 2);
        Add("boss.phase", BossPhase, 0, 0.55f, 0.5f, 3, 2);
        Add("boss.die", BossDie, 0, 0.4f, 0.6f, 3, 2);
        // ---- world ----
        Add("world|world.door", WorldDoor, 0, 0.8f, 0.2f, 1, 3);
        Add("world.chest", WorldChest, 0, 0.7f, 0.3f, 1, 2);
        Add("world.rift", WorldRift, 0, 0.35f, 0.6f, 2, 2);
        Add("world.portal", WorldPortal, 0, 0.45f, 0.5f, 2, 2);
        Add("world.lever", WorldLever, 0, 0.6f, 0.2f, 1, 2);
        Add("world.trap", WorldTrap, 0, 0.4f, 0.2f, 1, 3);
        // ---- ambient events (priority 0: first to be stolen) ----
        Add("amb.drip", AmbDrip, 0, 1.0f, 0.7f, 0, 3);
        Add("amb.chime", AmbChime, 0, 1.0f, 0.6f, 0, 4);
        Add("amb.bee", AmbBee, 0, 1.0f, 0.2f, 0, 3);
        Add("amb.lark", AmbLark, 0, 1.0f, 0.4f, 0, 2);
        Add("amb.parrot", AmbParrot, 0, 0.7f, 0.5f, 0, 2);
        Add("amb.monkey", AmbMonkey, 0, 1.0f, 0.6f, 0, 2);
        Add("amb.bubble", AmbBubble, 0, 0.7f, 0.3f, 0, 3);
        Add("amb.lavapop", AmbLavaPop, 0, 0.6f, 0.4f, 0, 3);
        Add("amb.glow", AmbGlow, 0, 1.5f, 0.6f, 0, 3);
        Add("amb.crystal", AmbCrystal, 0, 1.2f, 0.7f, 0, 4);
        Add("amb.creak", AmbCreak, 0, 1.0f, 0.7f, 0, 1);
        Add("amb.rock", AmbRock, 0, 0.5f, 0.6f, 0, 2);
    }
};

const Table& GetTable()
{
    static const Table t;
    return t;
}

bool IsAction(const std::string& s)
{
    return s == "call" || s == "hurt" || s == "happy" || s == "attack" || s == "die" || s == "open" || s == "close" ||
           s == "move" || s == "talk";
}

// ---- rendering ----
float RenderTone(Tone& t, float local, Rng& rng)
{
    const float u = local / t.dur;
    float f = t.f0 + (t.f1 - t.f0) * u;
    if (t.vibDepth > 0.0f)
    {
        t.vph = Wrap1(t.vph + t.vibRate / SR);
        f += t.vibDepth * SinCyc(t.vph);
    }
    float s = 0.0f;
    if (t.amp > 0.0f)
    {
        t.ph = Wrap1(t.ph + f / SR);
        if (t.fmIdx > 0.0f)
        {
            t.mph = Wrap1(t.mph + f * t.fmRatio / SR);
            t.fmEnv *= t.fmMul;
            s = SinAny(t.ph + t.fmIdx * t.fmEnv * SinCyc(t.mph));
        }
        else
            s = SinCyc(t.ph);
        if (t.h2 > 0.0f) s += t.h2 * SinAny(2.0f * t.ph);
        if (t.h3 > 0.0f) s += t.h3 * SinAny(3.0f * t.ph);
        s *= t.amp;
    }
    if (t.noise > 0.0f)
    {
        // normalise the band-passed noise to roughly the level of a sine (see Svf noise-bandwidth maths)
        float comp = 0.7f / (0.577f * std::sqrt(std::max(0.002f, PI_F * f / (t.nDamp * SR))));
        s += t.noise * t.svf.Bp(rng.Noise(), SvfF(f), t.nDamp) * std::min(comp, 12.0f);
    }
    float env = t.env;
    t.env *= t.decMul;
    if (local < t.atk) env *= local / t.atk;
    const float remain = t.dur - local;
    if (remain < t.rel) env *= remain / t.rel;
    if (t.amDepth > 0.0f)
    {
        t.aph = Wrap1(t.aph + t.amRate / SR);
        env *= 1.0f - t.amDepth * (0.5f + 0.5f * SinCyc(t.aph));
    }
    return s * env;
}
} // namespace

int ResolveCue(const char* name)
{
    if (!name || !*name) return -1;
    const Table& tb = GetTable();
    std::string n(name);
    auto it = tb.names.find(n);
    if (it != tb.names.end()) return it->second;
    // Strip trailing segments; when the last one is an action (call/hurt/...), also try it on each shorter prefix.
    std::string action;
    size_t dot = n.rfind('.');
    if (dot != std::string::npos && IsAction(n.substr(dot + 1))) action = n.substr(dot + 1);
    while ((dot = n.rfind('.')) != std::string::npos)
    {
        n.resize(dot);
        if (!action.empty())
        {
            auto a = tb.names.find(n + "." + action);
            if (a != tb.names.end()) return a->second;
        }
        auto p = tb.names.find(n);
        if (p != tb.names.end()) return p->second;
    }
    return -1;
}

int CueCount() { return static_cast<int>(GetTable().defs.size()); }
const char* CueName(int id)
{
    const Table& tb = GetTable();
    return id >= 0 && id < static_cast<int>(tb.defs.size()) ? tb.defs[static_cast<size_t>(id)].name.c_str() : "";
}

struct CueBank::Impl
{
    Voice voices[MAX_VOICES];
    uint32_t serial = 0;
};

CueBank::CueBank() : m(std::make_unique<Impl>()) {}
CueBank::~CueBank() = default;

int CueBank::ActiveVoices() const
{
    int n = 0;
    for (const Voice& v : m->voices) n += v.active ? 1 : 0;
    return n;
}
int CueBank::AmbientVoices() const
{
    int n = 0;
    for (const Voice& v : m->voices) n += (v.active && v.prio == 0) ? 1 : 0;
    return n;
}

void CueBank::Play(const CuePlay& p)
{
    const Table& tb = GetTable();
    if (p.cue < 0 || p.cue >= static_cast<int>(tb.defs.size()) || p.gain <= 0.0005f) return;
    const CueDef& d = tb.defs[static_cast<size_t>(p.cue)];
    Voice* freeV = nullptr;
    Voice* victim = nullptr;
    Voice* oldestSame = nullptr;
    int same = 0;
    for (Voice& v : m->voices)
    {
        if (!v.active)
        {
            if (!freeV) freeV = &v;
            continue;
        }
        if (v.cue == p.cue)
        {
            ++same;
            if (!oldestSame || v.serial < oldestSame->serial) oldestSame = &v;
        }
        if (!victim || v.prio < victim->prio || (v.prio == victim->prio && v.serial < victim->serial)) victim = &v;
    }
    Voice* v = freeV;
    if (same >= d.maxVoices && oldestSame)
    {
        v = oldestSame;
        ++m_stolen;
    }
    else if (!v)
    {
        if (!victim || victim->prio > d.prio) return;
        v = victim;
        ++m_stolen;
    }
    *v = Voice();
    v->rng = Rng(p.seed * 2654435761u + 12345u);
    v->cue = p.cue;
    v->prio = d.prio;
    v->serial = ++m->serial;
    v->active = true;
    v->delay = static_cast<int>(p.delay * SR);
    B b{*v, v->rng, std::max(0.25f, p.pitch), d.a};
    d.fn(b);
    for (int i = 0; i < v->nTones; ++i)
    {
        Tone& t = v->tones[i];
        t.decMul = std::exp(-t.decay / SR);
        t.fmMul = std::exp(-t.fmDecay / SR);
    }
    v->endT += 0.03f;
    const float g = p.gain * d.gain;
    v->gL = g * PanL(p.pan);
    v->gR = g * PanR(p.pan);
    if (std::fabs(p.panEnd - p.pan) > 0.001f)
    {
        float samples = std::max(1.0f, v->endT * SR);
        v->dgL = (g * PanL(p.panEnd) - v->gL) / samples;
        v->dgR = (g * PanR(p.panEnd) - v->gR) / samples;
    }
    v->rev = d.rev * (1.0f + 0.8f * p.dark);
    if (p.dark > 0.02f)
    {
        v->lp = true;
        v->lpA = PoleCoef(Lerp(16000.0f, 1400.0f, Sat(p.dark)));
    }
    ++m_played;
}

void CueBank::Render(float* L, float* R, float* rv, int n)
{
    for (Voice& v : m->voices)
    {
        if (!v.active) continue;
        for (int i = 0; i < n; ++i)
        {
            if (v.delay > 0)
            {
                --v.delay;
                continue;
            }
            float s = 0.0f;
            for (int k = 0; k < v.nTones; ++k)
            {
                Tone& t = v.tones[k];
                const float local = v.t - t.start;
                if (local < 0.0f || local >= t.dur) continue;
                s += RenderTone(t, local, v.rng);
            }
            v.t += 1.0f / SR;
            if (v.lp)
            {
                v.lpZ += v.lpA * (s - v.lpZ);
                s = v.lpZ;
            }
            v.gL += v.dgL;
            v.gR += v.dgR;
            L[i] += s * v.gL;
            R[i] += s * v.gR;
            rv[i] += s * v.rev * 0.5f * (v.gL + v.gR);
            if (v.t >= v.endT)
            {
                v.active = false;
                break;
            }
        }
    }
}
} // namespace audio
