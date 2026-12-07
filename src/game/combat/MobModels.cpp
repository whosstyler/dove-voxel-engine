// Box-rigged mob models. Every model faces +Z, stands on y = 0 and is a pure function of the Mob's state:
// idle bob / walk cycle, a readable wind-up pose for the telegraph (plus glow), the attack, a hurt flinch and a
// squash-and-flash death. Fading (spawn, dawn flee, shade blink) turns the boxes translucent.
#include <algorithm>
#include <cmath>

#include "game/Rig.h"
#include "game/combat/Mob.h"

namespace Combat
{
namespace
{
using V = Vec3;
float Sn(float x) { return std::sin(x); }
float Ease(float x)
{
    x = Saturate(x);
    return x * x * (3.0f - 2.0f * x);
}
constexpr uint32_t WHITE = RGBA8(255, 255, 255), INK = RGBA8(26, 20, 26);

struct MC
{
    std::vector<RenderBox>& out;
    const Mob& m;
    const MobDef& d;
    float t = 0, fl = 0;
    int lod = 0;
    Mat34 root;
    float tele = 0, atk = 0, hurt = 0, death = 0;

    RenderBox& Box(const Mat34& M, const V& c, const V& s, uint32_t col, uint8_t flags = BOX_NONE)
    {
        return PushBox(out, M, c, s, col, flags, fl);
    }
    void Tiny(const Mat34& M, const V& c, const V& s, uint32_t col)
    {
        if (lod < 2) PushBox(out, M, c, s, col, BOX_NO_SHADOW, fl);
    }
    void Glow(const Mat34& M, const V& c, const V& s, uint32_t col, float em)
    {
        RenderBox& b = PushBox(out, M, c, s, col, BOX_EMISSIVE | BOX_NO_SHADOW, fl);
        b.emissive = static_cast<uint8_t>(Clamp(em, 0.0f, 255.0f));
        b.pixelDensity = 0.0f;
    }
    // Cute eye: dark block with a white glint; closes when blinking, narrows when angry.
    void Eye(const Mat34& M, const V& c, float size, float side, uint32_t col = INK, bool angry = false)
    {
        const float h = size * (1.0f - 0.9f * m.blink) * (angry ? 0.7f : 1.0f);
        PushBox(out, M, c, V(size * 0.8f, h, size * 0.5f), col, BOX_NO_SHADOW, fl);
        if (lod == 0 && m.blink < 0.5f)
        {
            RenderBox& g = PushBox(out, M, c + V(side * size * 0.18f, size * 0.18f, size * 0.22f), V(size * 0.28f, size * 0.28f, size * 0.12f),
                                   WHITE, BOX_NO_SHADOW | BOX_EMISSIVE, fl);
            g.emissive = 120;
        }
        if (angry && lod == 0)
            PushBox(out, M * Mat34::Translate(c + V(0, size * 0.75f, size * 0.1f)) * Mat34::RotateZ(side * 0.45f), V(), V(size * 1.1f, size * 0.22f, size * 0.3f),
                    INK, BOX_NO_SHADOW, fl);
    }
    void GlowEye(const Mat34& M, const V& c, const V& s, uint32_t col, float em)
    {
        const V ss(s.x, s.y * (1.0f - 0.9f * m.blink), s.z);
        Glow(M, c, ss, col, em);
    }
};

// Box from a to b (local points of M), thickness w.
Mat34 Seg(const Mat34& M, const V& a, const V& b, float& len)
{
    const V d = b - a;
    len = std::max(1e-4f, Length(d));
    const float yaw = std::atan2(d.x, d.z);
    const float pitch = -std::asin(Clamp(d.y / len, -1.0f, 1.0f));
    return M * Mat34::Translate((a + b) * 0.5f) * Mat34::RotateY(yaw) * Mat34::RotateX(pitch);
}
void SegBox(MC& c, const Mat34& M, const V& a, const V& b, float w, uint32_t col, uint8_t flags = BOX_NONE)
{
    float len = 0.0f;
    const Mat34 s = Seg(M, a, b, len);
    c.Box(s, V(), V(w, w, len + w * 0.3f), col, flags);
}

// ---------------------------------------------------------------------------------------------- slime
void DrawSlime(MC& c)
{
    const Mob& m = c.m;
    const bool magma = c.d.element == 1;
    const bool air = m.state == MobState::Attack && !m.onGround;
    float sy = 1.0f + 0.05f * Sn(c.t * 3.2f) - 0.34f * Ease(c.tele) - 0.32f * m.squash;
    if (air) sy = 1.22f;
    if (m.state == MobState::Hurt) sy -= 0.2f * c.hurt;
    sy = std::max(0.45f, sy);
    const float sx = 1.0f / std::sqrt(sy);
    const Mat34 body = c.root * Mat34::Scale(V(sx, sy, sx));
    const uint32_t main = c.d.c[0], hi = c.d.c[1], dark = c.d.c[2];
    c.Box(body, V(0, 0.3f, 0), V(0.8f, 0.6f, 0.78f), main);
    c.Box(body, V(0, 0.63f, 0), V(0.6f, 0.08f, 0.58f), magma ? ShadeColor(main, 1.25f) : hi);
    c.Box(body, V(0, 0.035f, 0), V(0.86f, 0.07f, 0.84f), magma ? main : dark);
    if (magma)
    {
        // Molten cracks and a hot crown that brighten during the wind-up.
        const float em = 150.0f + 100.0f * c.tele;
        c.Glow(body, V(0.2f, 0.36f, 0.395f), V(0.06f, 0.32f, 0.02f), hi, em);
        c.Glow(body, V(-0.405f, 0.3f, -0.1f), V(0.02f, 0.22f, 0.36f), hi, em);
        c.Glow(body, V(0.405f, 0.25f, 0.12f), V(0.02f, 0.18f, 0.3f), hi, em);
        c.Glow(body, V(-0.1f, 0.3f, -0.395f), V(0.4f, 0.05f, 0.02f), hi, em);
        c.Glow(body, V(0, 0.675f, 0), V(0.34f, 0.02f, 0.3f), c.d.c[2], em + 40.0f);
    }
    else
    {
        c.Tiny(body, V(-0.24f, 0.5f, 0.2f), V(0.1f, 0.1f, 0.06f), RGBA8(240, 255, 236));
        c.Tiny(body, V(-0.3f, 0.42f, 0.25f), V(0.05f, 0.05f, 0.05f), RGBA8(230, 255, 226));
    }
    const bool angry = m.aggro || c.tele > 0.0f;
    const uint32_t eye = magma ? RGBA8(40, 10, 8) : c.d.c[4];
    c.Eye(body, V(0.17f, 0.37f, 0.395f), 0.13f, 1.0f, eye, angry);
    c.Eye(body, V(-0.17f, 0.37f, 0.395f), 0.13f, -1.0f, eye, angry);
    c.Tiny(body, V(0.29f, 0.26f, 0.392f), V(0.1f, 0.05f, 0.02f), c.d.c[3]);
    c.Tiny(body, V(-0.29f, 0.26f, 0.392f), V(0.1f, 0.05f, 0.02f), c.d.c[3]);
    const float mouth = 0.03f + 0.06f * c.tele;
    c.Tiny(body, V(0, 0.24f, 0.395f), V(0.09f, mouth, 0.02f), RGBA8(60, 24, 30));
}

// ---------------------------------------------------------------------------------------------- wisps
void DrawWisp(MC& c)
{
    const float pulse = 1.0f + 0.08f * Sn(c.t * 5.0f) + 0.35f * c.tele;
    const Mat34 core = c.root * Mat34::Translate(V(0, 0.32f, 0));
    c.Glow(core, V(), V(0.26f, 0.26f, 0.26f) * pulse, c.d.c[0], 200.0f + 50.0f * c.tele);
    RenderBox& shell = PushBox(c.out, core * Mat34::RotateY(c.t * 1.4f) * Mat34::RotateX(0.5f), V(), V(0.46f, 0.46f, 0.46f) * pulse,
                               c.d.c[1], BOX_EMISSIVE | BOX_NO_SHADOW, c.fl);
    shell.emissive = 60;
    shell.pixelDensity = 0.0f;
    // flame tips and a swirling tail
    for (int i = 0; i < 3; ++i)
    {
        const float a = c.t * 2.0f + static_cast<float>(i) * 2.1f;
        c.Glow(core, V(std::sin(a) * 0.1f, 0.22f + 0.05f * Sn(c.t * 7.0f + i), std::cos(a) * 0.1f), V(0.07f, 0.12f, 0.07f), c.d.c[2], 150.0f);
    }
    if (c.lod < 2)
        for (int i = 0; i < 4; ++i)
        {
            const float k = static_cast<float>(i + 1);
            const V p(0.08f * Sn(c.t * 4.0f + k), -0.05f - k * 0.06f, -0.16f - k * 0.13f);
            const float s = 0.17f - k * 0.03f;
            RenderBox& b = PushBox(c.out, core, p, V(s, s, s), (c.d.c[2] & 0x00FFFFFFu) | (static_cast<uint32_t>(200 - i * 35) << 24),
                                   BOX_EMISSIVE | BOX_NO_SHADOW, c.fl);
            b.emissive = 110;
            b.pixelDensity = 0.0f;
        }
    // face
    c.Box(core, V(0.06f, 0.02f, 0.13f * pulse), V(0.05f, 0.075f * (1.0f - 0.9f * c.m.blink), 0.02f), c.d.c[3], BOX_NO_SHADOW);
    c.Box(core, V(-0.06f, 0.02f, 0.13f * pulse), V(0.05f, 0.075f * (1.0f - 0.9f * c.m.blink), 0.02f), c.d.c[3], BOX_NO_SHADOW);
    if (c.tele > 0.0f)
    {
        const float s = 0.06f + 0.18f * Ease(c.tele);
        c.Glow(core, V(0, 0.0f, 0.28f + 0.08f * c.tele), V(s, s, s), c.d.c[4], 255.0f);
    }
}

void DrawPrism(MC& c)
{
    const float spin = c.t * (1.4f + 7.0f * c.tele);
    const Mat34 core = c.root * Mat34::Translate(V(0, 0.34f + 0.03f * Sn(c.t * 2.0f), 0));
    const float em = 170.0f + 85.0f * c.tele;
    c.Glow(core * Mat34::RotateY(spin) * Mat34::RotateX(0.7854f) * Mat34::RotateZ(0.7854f), V(), V(0.28f, 0.28f, 0.28f), c.d.c[0], em);
    c.Glow(core * Mat34::RotateY(-spin * 0.7f) * Mat34::RotateZ(0.7854f), V(), V(0.22f, 0.36f, 0.22f), c.d.c[1], em * 0.8f);
    for (int i = 0; i < 6; ++i)
    {
        const float a = -spin * 0.6f + static_cast<float>(i) * (PI / 3.0f);
        const float r = 0.36f + 0.1f * c.tele;
        const uint32_t col = c.d.c[1 + (i % 3)];
        c.Glow(core * Mat34::Translate(V(std::sin(a) * r, 0.05f * Sn(c.t * 3.0f + i), std::cos(a) * r)) * Mat34::RotateY(a) * Mat34::RotateZ(0.6f),
               V(), V(0.05f, 0.13f, 0.05f), col, 200.0f);
    }
    // single big eye staring out of the crystal
    const float bl = 1.0f - 0.9f * c.m.blink;
    c.Box(core, V(0, 0, 0.2f), V(0.11f, 0.11f * bl, 0.02f), WHITE, BOX_NO_SHADOW);
    c.Box(core, V(0, 0, 0.212f), V(0.055f, 0.07f * bl, 0.02f), c.d.c[4], BOX_NO_SHADOW);
    if (c.tele > 0.0f) c.Glow(core, V(0, 0, 0.3f), V(0.05f, 0.05f, 0.05f) * (1.0f + 2.0f * c.tele), WHITE, 255.0f);
}

// ---------------------------------------------------------------------------------------------- spider
void DrawSpider(MC& c)
{
    const Mob& m = c.m;
    const float bob = 0.025f * Sn(m.walkPhase * 2.0f) * m.moveAmt;
    const float rear = 0.55f * Ease(c.tele) - 0.2f * c.hurt;
    const Mat34 body = c.root * Mat34::Translate(V(0, 0.36f + bob + 0.08f * c.tele, 0)) * Mat34::RotateX(-rear);
    const uint32_t main = c.d.c[0], pat = c.d.c[1], leg = c.d.c[2];
    c.Box(body, V(0, 0.07f, -0.3f), V(0.52f, 0.44f, 0.56f), main);
    c.Box(body, V(0, 0.295f, -0.3f), V(0.18f, 0.03f, 0.42f), pat);
    c.Tiny(body, V(0.13f, 0.29f, -0.2f), V(0.08f, 0.03f, 0.08f), pat);
    c.Tiny(body, V(-0.13f, 0.29f, -0.38f), V(0.08f, 0.03f, 0.08f), pat);
    c.Box(body, V(0, 0, 0.12f), V(0.36f, 0.3f, 0.34f), ShadeColor(main, 1.12f));
    const float em = 120.0f + 135.0f * c.tele;
    c.GlowEye(body, V(0.08f, 0.06f, 0.295f), V(0.08f, 0.08f, 0.02f), c.d.c[3], em);
    c.GlowEye(body, V(-0.08f, 0.06f, 0.295f), V(0.08f, 0.08f, 0.02f), c.d.c[3], em);
    c.GlowEye(body, V(0.15f, 0.11f, 0.27f), V(0.045f, 0.045f, 0.02f), c.d.c[3], em * 0.8f);
    c.GlowEye(body, V(-0.15f, 0.11f, 0.27f), V(0.045f, 0.045f, 0.02f), c.d.c[3], em * 0.8f);
    const float fang = 0.2f + 0.5f * c.tele;
    for (int s = -1; s <= 1; s += 2)
        c.Box(body * Mat34::Translate(V(s * 0.06f, -0.1f, 0.28f)) * Mat34::RotateZ(s * fang), V(0, -0.04f, 0), V(0.04f, 0.1f, 0.04f), c.d.c[4], BOX_NO_SHADOW);
    for (int s = -1; s <= 1; s += 2)
        for (int i = 0; i < 4; ++i)
        {
            const float ph = m.walkPhase * 1.6f + i * (PI * 0.5f) + (s > 0 ? PI : 0.0f);
            float swing = 0.35f * Sn(ph) * m.moveAmt + (static_cast<float>(i) - 1.5f) * -0.35f;
            float lift = 0.0f;
            if (i == 0) swing -= 0.7f * c.tele, lift = 0.5f * c.tele;
            const Mat34 hip = body * Mat34::Translate(V(s * 0.15f, -0.02f, 0.2f - i * 0.12f)) * Mat34::RotateY(s * swing);
            const Mat34 knee = PushLimb(c.out, hip, V(), V(0.06f, 0.34f, 0.06f), 0.0f, leg, BOX_NONE, c.fl, s * (1.9f + lift));
            PushLimb(c.out, knee, V(), V(0.05f, 0.42f, 0.05f), 0.0f, ShadeColor(leg, 0.85f), BOX_NONE, c.fl, s * -1.5f);
        }
}

// ---------------------------------------------------------------------------------------------- bat
void DrawBat(MC& c)
{
    const Mob& m = c.m;
    const bool diving = m.state == MobState::Attack;
    const float flapSpeed = diving ? 0.0f : 13.0f + 10.0f * c.tele;
    const float flap = diving ? 0.0f : Sn(c.t * flapSpeed + m.seed);
    const Mat34 body = c.root * Mat34::Translate(V(0, 0.24f + 0.04f * flap, 0)) * Mat34::RotateX(diving ? 0.55f : -0.35f * c.tele);
    const uint32_t fur = c.d.c[0], wing = c.d.c[1];
    c.Box(body, V(0, 0, 0), V(0.26f, 0.24f, 0.28f), fur);
    c.Box(body, V(0, 0.1f, 0.14f), V(0.24f, 0.2f, 0.18f), ShadeColor(fur, 1.06f));
    for (int s = -1; s <= 1; s += 2)
    {
        const Mat34 ear = body * Mat34::Translate(V(s * 0.08f, 0.2f, 0.14f)) * Mat34::RotateZ(s * -0.25f);
        c.Box(ear, V(0, 0.06f, 0), V(0.08f, 0.13f, 0.04f), fur);
        c.Tiny(ear, V(0, 0.05f, 0.022f), V(0.04f, 0.08f, 0.01f), c.d.c[2]);
        c.GlowEye(body, V(s * 0.06f, 0.13f, 0.235f), V(0.05f, 0.05f, 0.02f), c.d.c[3], 90.0f + 160.0f * c.tele);
        c.Tiny(body, V(s * 0.03f, 0.04f, 0.235f), V(0.02f, 0.04f, 0.02f), WHITE);
        // wings: two segments
        const float spread = diving ? -0.9f : 0.15f + 0.65f * flap + 0.3f * c.tele;
        const Mat34 w1 = body * Mat34::Translate(V(s * 0.12f, 0.04f, 0)) * Mat34::RotateZ(s * spread) * Mat34::RotateY(diving ? s * 0.6f : 0.0f);
        c.Box(w1, V(s * 0.17f, 0, -0.02f), V(0.34f, 0.025f, 0.26f), wing);
        c.Tiny(w1, V(s * 0.17f, 0.02f, 0.1f), V(0.34f, 0.03f, 0.03f), c.d.c[4]);
        const Mat34 w2 = w1 * Mat34::Translate(V(s * 0.34f, 0, 0)) * Mat34::RotateZ(s * (diving ? -0.4f : 0.5f * Sn(c.t * flapSpeed + m.seed - 0.7f)));
        c.Box(w2, V(s * 0.15f, 0, -0.04f), V(0.3f, 0.025f, 0.22f), wing);
    }
    c.Tiny(body, V(0.05f, -0.14f, -0.04f), V(0.04f, 0.06f, 0.04f), c.d.c[4]);
    c.Tiny(body, V(-0.05f, -0.14f, -0.04f), V(0.04f, 0.06f, 0.04f), c.d.c[4]);
}

// ---------------------------------------------------------------------------------------------- crab
void DrawCrab(MC& c)
{
    const Mob& m = c.m;
    const float bob = 0.02f * std::fabs(Sn(m.walkPhase * 2.0f)) * m.moveAmt;
    const Mat34 body = c.root * Mat34::Translate(V(0, 0.3f + bob, 0)) * Mat34::RotateZ(0.05f * Sn(m.walkPhase) * m.moveAmt);
    const uint32_t shell = c.d.c[0], dark = c.d.c[1];
    c.Box(body, V(0, 0.04f, 0), V(0.8f, 0.3f, 0.62f), shell);
    c.Box(body, V(0, 0.22f, -0.02f), V(0.6f, 0.1f, 0.46f), ShadeColor(shell, 1.08f));
    c.Box(body, V(0.1f, 0.28f, -0.06f), V(0.3f, 0.04f, 0.24f), c.d.c[2]);
    c.Tiny(body, V(-0.16f, 0.28f, 0.08f), V(0.12f, 0.03f, 0.1f), c.d.c[2]);
    c.Box(body, V(0, -0.12f, 0), V(0.7f, 0.06f, 0.52f), dark);
    for (int s = -1; s <= 1; s += 2)
    {
        c.Box(body, V(s * 0.12f, 0.3f, 0.26f), V(0.04f, 0.16f, 0.04f), dark);
        c.Box(body, V(s * 0.12f, 0.41f, 0.27f), V(0.09f, 0.09f, 0.09f), WHITE);
        c.Box(body, V(s * 0.12f, 0.41f, 0.315f), V(0.045f, 0.05f * (1.0f - 0.9f * m.blink), 0.02f), c.d.c[4], BOX_NO_SHADOW);
        // claws: raised and open in the wind-up, snapping shut in the attack
        const float snap = m.state == MobState::Attack ? 1.0f - c.atk : 0.0f;
        const float raise = -0.9f * Ease(c.tele) + 0.5f * snap * 0.0f;
        const float open = 0.08f + 0.55f * Ease(c.tele) * (m.state == MobState::Attack ? 0.0f : 1.0f);
        const Mat34 arm = body * Mat34::Translate(V(s * 0.38f, 0.0f, 0.2f)) * Mat34::RotateY(s * (0.45f - 0.3f * c.tele)) * Mat34::RotateX(raise);
        c.Box(arm, V(0, 0, 0.12f), V(0.12f, 0.1f, 0.24f), shell);
        const Mat34 cl = arm * Mat34::Translate(V(0, 0, 0.28f));
        c.Box(cl * Mat34::RotateX(-open), V(0, 0.04f, 0.1f), V(0.17f, 0.08f, 0.22f), shell);
        c.Tiny(cl * Mat34::RotateX(-open), V(0, 0.04f, 0.22f), V(0.12f, 0.06f, 0.04f), c.d.c[3]);
        c.Box(cl * Mat34::RotateX(open), V(0, -0.04f, 0.08f), V(0.14f, 0.06f, 0.17f), dark);
        for (int i = 0; i < 3; ++i)
        {
            const float ph = m.walkPhase * 2.0f + i * 2.1f + (s > 0 ? PI : 0.0f);
            const Mat34 hip = body * Mat34::Translate(V(s * 0.36f, -0.04f, 0.08f - i * 0.16f)) * Mat34::RotateY(s * 0.3f * Sn(ph) * m.moveAmt);
            const Mat34 knee = PushLimb(c.out, hip, V(), V(0.05f, 0.24f, 0.05f), 0.0f, dark, BOX_NONE, c.fl, s * 1.25f);
            PushLimb(c.out, knee, V(), V(0.045f, 0.3f, 0.045f), 0.0f, shell, BOX_NONE, c.fl, s * -1.0f);
        }
    }
}

// ---------------------------------------------------------------------------------------------- mushroom
void DrawMushroom(MC& c)
{
    const Mob& m = c.m;
    const float bob = 0.03f * std::fabs(Sn(m.walkPhase * 2.0f)) * m.moveAmt;
    const Mat34 body = c.root * Mat34::Translate(V(0, 0.3f + bob, 0));
    c.Box(body, V(0, 0.2f, 0), V(0.36f, 0.46f, 0.34f), c.d.c[2]);
    const bool angry = m.aggro || c.tele > 0.0f;
    c.Eye(body, V(0.075f, 0.28f, 0.175f), 0.075f, 1.0f, c.d.c[4], angry);
    c.Eye(body, V(-0.075f, 0.28f, 0.175f), 0.075f, -1.0f, c.d.c[4], angry);
    c.Tiny(body, V(0, 0.18f, 0.172f), V(0.06f, 0.02f + 0.04f * c.tele, 0.01f), RGBA8(90, 40, 50));
    c.Tiny(body, V(0.12f, 0.2f, 0.171f), V(0.05f, 0.03f, 0.01f), RGBA8(255, 170, 170));
    c.Tiny(body, V(-0.12f, 0.2f, 0.171f), V(0.05f, 0.03f, 0.01f), RGBA8(255, 170, 170));
    const float puff = 1.0f + 0.28f * Ease(c.tele) - (m.state == MobState::Attack ? 0.15f * (1.0f - c.atk) : 0.0f);
    const float shake = 0.04f * c.tele * Sn(c.t * 40.0f);
    const Mat34 cap = body * Mat34::Translate(V(0, 0.48f, 0)) * Mat34::RotateZ(0.06f * Sn(c.t * 1.3f) + shake) * Mat34::Scale(V(puff, puff, puff));
    c.Box(cap, V(0, 0.1f, 0), V(0.9f, 0.24f, 0.9f), c.d.c[0]);
    c.Box(cap, V(0, 0.26f, 0), V(0.62f, 0.1f, 0.62f), ShadeColor(c.d.c[0], 1.08f));
    c.Box(cap, V(0, -0.03f, 0), V(0.8f, 0.04f, 0.8f), ShadeColor(c.d.c[3], 0.9f));
    const float em = 70.0f + 180.0f * c.tele;
    const V spots[] = {V(0.2f, 0.32f, 0.12f), V(-0.18f, 0.32f, -0.1f), V(0.02f, 0.32f, -0.22f), V(0.455f, 0.12f, 0.05f), V(-0.455f, 0.1f, 0.18f),
                       V(0.1f, 0.14f, 0.455f), V(-0.2f, 0.1f, -0.455f)};
    for (const V& p : spots)
    {
        const V s(std::fabs(p.x) > 0.4f ? 0.02f : 0.12f, std::fabs(p.y - 0.32f) < 0.01f ? 0.02f : 0.1f, std::fabs(p.z) > 0.4f ? 0.02f : 0.12f);
        c.Glow(cap, p, s, c.d.c[1], em);
    }
    for (int s = -1; s <= 1; s += 2)
    {
        PushLimb(c.out, body, V(s * 0.1f, -0.02f, 0), V(0.12f, 0.3f, 0.12f), 0.6f * Sn(m.walkPhase + (s > 0 ? PI : 0.0f)) * m.moveAmt, c.d.c[3],
                 BOX_NONE, c.fl);
        PushLimb(c.out, body, V(s * 0.21f, 0.3f, 0), V(0.07f, 0.2f, 0.07f), -0.6f * c.tele, c.d.c[2], BOX_NONE, c.fl, s * (0.4f + 0.8f * c.tele));
    }
}

// ---------------------------------------------------------------------------------------------- golem / guardian
// Both raise their fists overhead in the wind-up and slam them down in the attack.
float SlamArm(const MC& c, float walk)
{
    if (c.m.state == MobState::Telegraph) return Lerp(0.0f, -2.75f, Ease(c.tele * 1.3f));
    if (c.m.state == MobState::Attack) return Lerp(-2.75f, 0.35f, Ease(c.atk * 4.0f));
    if (c.m.state == MobState::Recover) return Lerp(0.35f, 0.0f, Ease(c.m.stateTime / std::max(0.1f, c.d.recover)));
    return 0.3f * walk;
}

void DrawGolem(MC& c)
{
    const Mob& m = c.m;
    const float walk = Sn(m.walkPhase) * m.moveAmt;
    const float lean = c.m.state == MobState::Attack ? 0.3f * (1.0f - c.atk) : -0.15f * c.tele;
    const Mat34 body = c.root * Mat34::Translate(V(0, 1.0f + 0.03f * std::fabs(walk), 0)) * Mat34::RotateX(lean);
    const uint32_t stone = c.d.c[0], light = c.d.c[1], crystal = c.d.c[2];
    const float em = 140.0f + 115.0f * c.tele;
    c.Box(body, V(0, 0.15f, 0), V(0.95f, 0.8f, 0.62f), stone);
    c.Box(body, V(0, 0.25f, 0.29f), V(0.6f, 0.4f, 0.06f), light);
    c.Glow(body, V(0, 0.25f, 0.33f), V(0.2f, 0.24f, 0.04f), crystal, em);
    c.Box(body, V(0, 0.68f, 0.05f), V(0.42f, 0.36f, 0.4f), light);
    c.Box(body, V(0, 0.8f, 0.24f), V(0.44f, 0.08f, 0.06f), c.d.c[3]);
    c.GlowEye(body, V(0.1f, 0.7f, 0.26f), V(0.1f, 0.05f, 0.02f), c.d.c[4], 160.0f + 95.0f * c.tele);
    c.GlowEye(body, V(-0.1f, 0.7f, 0.26f), V(0.1f, 0.05f, 0.02f), c.d.c[4], 160.0f + 95.0f * c.tele);
    // crystal growths
    const struct
    {
        V p;
        float rz, rx, h;
    } shards[] = {{V(0.36f, 0.6f, -0.1f), -0.4f, 0.1f, 0.42f}, {V(0.22f, 0.62f, -0.2f), -0.1f, -0.3f, 0.3f}, {V(-0.32f, 0.6f, -0.05f), 0.5f, 0.0f, 0.36f},
                  {V(-0.05f, 0.58f, -0.26f), 0.1f, -0.5f, 0.32f}, {V(0.0f, 0.95f, -0.05f), 0.2f, -0.2f, 0.22f}};
    for (const auto& s : shards)
        c.Glow(body * Mat34::Translate(s.p) * Mat34::RotateZ(s.rz) * Mat34::RotateX(s.rx), V(0, s.h * 0.5f, 0), V(0.12f, s.h, 0.12f), crystal, em * 0.9f);
    const float arm = SlamArm(c, walk);
    for (int s = -1; s <= 1; s += 2)
    {
        const Mat34 sh = body * Mat34::Translate(V(s * 0.62f, 0.4f, 0)) * Mat34::RotateX(arm + (c.m.state == MobState::Chase ? s * 0.25f * walk : 0.0f)) *
                         Mat34::RotateZ(s * (0.12f + 0.25f * c.tele));
        c.Box(sh, V(0, -0.3f, 0), V(0.3f, 0.62f, 0.32f), stone);
        c.Box(sh, V(0, -0.74f, 0.02f), V(0.42f, 0.36f, 0.42f), light);
        c.Glow(sh, V(0, -0.74f, 0.235f), V(0.26f, 0.08f, 0.02f), crystal, em);
        PushLimb(c.out, body, V(s * 0.25f, -0.25f, 0), V(0.34f, 0.76f, 0.36f), 0.45f * walk * (s > 0 ? 1.0f : -1.0f), stone, BOX_NONE, c.fl);
    }
}

void DrawGuardian(MC& c)
{
    const Mob& m = c.m;
    const float walk = Sn(m.walkPhase) * m.moveAmt;
    const float lean = c.m.state == MobState::Attack ? 0.25f * (1.0f - c.atk) : -0.12f * c.tele;
    const Mat34 body = c.root * Mat34::Translate(V(0, 1.15f + 0.03f * std::fabs(walk), 0)) * Mat34::RotateX(lean);
    const uint32_t stone = c.d.c[0], moss = c.d.c[1], jade = c.d.c[2], dark = c.d.c[3], gold = c.d.c[4];
    const float em = 130.0f + 125.0f * c.tele;
    c.Box(body, V(0, 0.12f, 0), V(1.0f, 0.92f, 0.66f), stone);
    c.Box(body, V(0, -0.18f, 0), V(1.04f, 0.1f, 0.7f), gold);
    c.Box(body, V(0.28f, 0.6f, 0), V(0.36f, 0.06f, 0.6f), moss);
    c.Box(body, V(-0.34f, 0.58f, 0.1f), V(0.26f, 0.05f, 0.4f), moss);
    c.Tiny(body, V(-0.51f, 0.2f, 0.1f), V(0.03f, 0.3f, 0.2f), moss);
    // carved runes on the chest
    c.Glow(body, V(0, 0.22f, 0.335f), V(0.08f, 0.3f, 0.02f), jade, em * 0.8f);
    c.Glow(body, V(0, 0.3f, 0.335f), V(0.3f, 0.06f, 0.02f), jade, em * 0.8f);
    // head
    const Mat34 head = body * Mat34::Translate(V(0, 0.84f, 0.02f));
    c.Box(head, V(0, 0, 0), V(0.56f, 0.48f, 0.5f), ShadeColor(stone, 1.06f));
    c.Box(head, V(0, 0.27f, 0), V(0.6f, 0.08f, 0.54f), gold);
    c.Box(head, V(0, 0.08f, 0.26f), V(0.5f, 0.08f, 0.04f), dark);
    c.GlowEye(head, V(0, -0.02f, 0.26f), V(0.36f, 0.07f, 0.02f), jade, 170.0f + 85.0f * c.tele);
    c.Tiny(head, V(0.2f, 0.25f, -0.1f), V(0.18f, 0.06f, 0.2f), moss);
    // both fists rise together, then hammer down
    const float arm = SlamArm(c, walk);
    for (int s = -1; s <= 1; s += 2)
    {
        const Mat34 sh = body * Mat34::Translate(V(s * 0.66f, 0.38f, 0)) * Mat34::RotateX(arm) * Mat34::RotateZ(s * (0.1f + 0.35f * Ease(c.tele)));
        c.Box(sh, V(0, -0.32f, 0), V(0.34f, 0.66f, 0.36f), stone);
        c.Box(sh, V(0, -0.8f, 0.02f), V(0.48f, 0.42f, 0.48f), ShadeColor(stone, 0.92f));
        c.Box(sh, V(0, -0.58f, 0.02f), V(0.5f, 0.06f, 0.5f), gold);
        c.Tiny(sh, V(0.0f, -0.05f, 0.19f), V(0.2f, 0.12f, 0.02f), moss);
        PushLimb(c.out, body, V(s * 0.28f, -0.3f, 0), V(0.38f, 0.85f, 0.4f), 0.4f * walk * (s > 0 ? 1.0f : -1.0f), stone, BOX_NONE, c.fl);
    }
}

// ---------------------------------------------------------------------------------------------- vine snapper
void DrawSnapper(MC& c)
{
    const Mob& m = c.m;
    const uint32_t stem = c.d.c[0], leaf = c.d.c[1], jaw = c.d.c[2], mouth = c.d.c[3], teeth = c.d.c[4];
    for (int i = 0; i < 5; ++i)
    {
        const Mat34 lf = c.root * Mat34::RotateY(static_cast<float>(i) * 1.2566f + 0.3f) * Mat34::Translate(V(0, 0.05f, 0.32f)) *
                         Mat34::RotateX(-0.2f + 0.05f * Sn(c.t * 1.5f + i));
        c.Box(lf, V(0, 0, 0), V(0.28f, 0.04f, 0.56f), leaf);
        c.Glow(lf, V(0, 0.025f, 0.24f), V(0.06f, 0.01f, 0.06f), RGBA8(170, 255, 140), 120.0f);
    }
    // head position: sways idly, coils back in the wind-up, shoots out along the lane in the attack
    V head(0.06f * Sn(c.t * 1.1f), 0.92f + 0.05f * Sn(c.t * 1.7f), 0.12f);
    if (m.state == MobState::Telegraph) head = Lerp(head, V(0, 0.82f, -0.38f), Ease(c.tele));
    if (m.state == MobState::Attack)
    {
        const float reach = c.d.area * std::sin(std::min(1.0f, c.atk * 1.6f) * PI * 0.5f) * (c.atk > 0.75f ? (1.0f - (c.atk - 0.75f) * 2.0f) : 1.0f);
        head = V(0, Lerp(0.82f, 0.55f, Saturate(c.atk * 2.0f)), -0.38f + reach + 0.3f);
    }
    // stem: a bending chain of boxes from the base to the head
    const V base(0, 0.05f, 0), ctrl(0, head.y * 0.75f, head.z * 0.2f - 0.12f);
    V prev = base;
    const int segs = c.lod >= 1 ? 3 : 6;
    for (int i = 1; i <= segs; ++i)
    {
        const float u = static_cast<float>(i) / static_cast<float>(segs);
        const V p = base * ((1 - u) * (1 - u)) + ctrl * (2 * u * (1 - u)) + head * (u * u);
        SegBox(c, c.root, prev, p, 0.14f - 0.03f * u, ShadeColor(stem, 0.9f + 0.2f * u));
        prev = p;
    }
    float open = 0.18f + 0.06f * Sn(c.t * 2.0f);
    if (m.state == MobState::Telegraph) open = Lerp(open, 0.95f, Ease(c.tele));
    if (m.state == MobState::Attack) open = c.atk < 0.35f ? Lerp(0.95f, 0.0f, c.atk / 0.35f) : 0.05f;
    const Mat34 hd = c.root * Mat34::Translate(head) * Mat34::RotateX(-0.15f);
    for (int s = -1; s <= 1; s += 2)
    {
        const Mat34 j = hd * Mat34::RotateX(s < 0 ? -open : open * 0.6f);
        const float y = s < 0 ? 0.07f : -0.06f;
        c.Box(j, V(0, y, 0.17f), V(0.42f, 0.12f, 0.38f), jaw);
        c.Box(j, V(0, y + (s < 0 ? -0.065f : 0.065f), 0.17f), V(0.36f, 0.02f, 0.32f), mouth, BOX_NO_SHADOW);
        if (c.lod == 0)
            for (int k = 0; k < 4; ++k)
            {
                const float tx = -0.15f + static_cast<float>(k) * 0.1f;
                c.Tiny(j, V(tx, y + (s < 0 ? -0.09f : 0.09f), 0.34f), V(0.04f, 0.06f, 0.04f), teeth);
            }
        if (s < 0)
        {
            c.Box(j, V(0.12f, 0.19f, 0.06f), V(0.1f, 0.1f, 0.1f), WHITE);
            c.Box(j, V(-0.12f, 0.19f, 0.06f), V(0.1f, 0.1f, 0.1f), WHITE);
            const float bl = 1.0f - 0.9f * m.blink;
            c.Box(j, V(0.12f, 0.19f, 0.115f), V(0.05f, 0.06f * bl, 0.02f), INK, BOX_NO_SHADOW);
            c.Box(j, V(-0.12f, 0.19f, 0.115f), V(0.05f, 0.06f * bl, 0.02f), INK, BOX_NO_SHADOW);
        }
    }
}

// ---------------------------------------------------------------------------------------------- ember imp
void DrawImp(MC& c)
{
    const Mob& m = c.m;
    const float flap = Sn(c.t * 16.0f + m.seed);
    const Mat34 body = c.root * Mat34::Translate(V(0, 0.4f + 0.03f * flap, 0)) * Mat34::RotateX(0.12f);
    const uint32_t skin = c.d.c[0], belly = c.d.c[1], horn = c.d.c[2], flame = c.d.c[3];
    c.Box(body, V(0, 0, 0), V(0.3f, 0.32f, 0.26f), skin);
    c.Box(body, V(0, -0.02f, 0.131f), V(0.2f, 0.2f, 0.02f), belly);
    const Mat34 head = body * Mat34::Translate(V(0, 0.32f, 0.02f));
    c.Box(head, V(0, 0, 0), V(0.36f, 0.3f, 0.3f), skin);
    for (int s = -1; s <= 1; s += 2)
    {
        c.Box(head * Mat34::Translate(V(s * 0.12f, 0.15f, 0)) * Mat34::RotateZ(s * -0.35f), V(0, 0.07f, 0), V(0.07f, 0.15f, 0.07f), horn);
        c.GlowEye(head, V(s * 0.08f, 0.02f, 0.151f), V(0.07f, 0.07f, 0.02f), c.d.c[4], 170.0f + 85.0f * c.tele);
        c.Tiny(head, V(s * 0.2f, -0.02f, 0.0f), V(0.06f, 0.1f, 0.04f), skin); // pointy ears
        // bat wings
        const Mat34 w = body * Mat34::Translate(V(s * 0.12f, 0.08f, -0.12f)) * Mat34::RotateY(s * 0.5f) * Mat34::RotateZ(s * (0.3f + 0.6f * flap));
        c.Box(w, V(s * 0.16f, 0.04f, 0), V(0.32f, 0.2f, 0.02f), ShadeColor(skin, 0.7f));
    }
    c.Tiny(head, V(0, -0.08f, 0.151f), V(0.16f, 0.03f, 0.02f), RGBA8(60, 16, 16));
    c.Glow(head, V(0.02f * Sn(c.t * 9.0f), 0.2f + 0.02f * Sn(c.t * 13.0f), 0), V(0.1f, 0.14f, 0.1f), flame, 220.0f);
    // tail
    SegBox(c, body, V(0, -0.1f, -0.12f), V(0.05f * Sn(c.t * 3.0f), -0.2f, -0.36f), 0.05f, skin);
    c.Box(body, V(0.05f * Sn(c.t * 3.0f), -0.2f, -0.4f), V(0.09f, 0.09f, 0.06f), horn);
    // arms: the right hand lifts a growing fireball during the wind-up
    const float lift = m.state == MobState::Telegraph ? Ease(c.tele) : (m.state == MobState::Attack ? 1.0f - c.atk : 0.0f);
    const Mat34 hand = PushLimb(c.out, body, V(0.19f, 0.1f, 0.02f), V(0.07f, 0.2f, 0.07f), -2.6f * lift, skin, BOX_NONE, c.fl, 0.2f);
    PushLimb(c.out, body, V(-0.19f, 0.1f, 0.02f), V(0.07f, 0.2f, 0.07f), 0.2f * Sn(c.t * 2.0f), skin, BOX_NONE, c.fl, -0.2f);
    if (m.state == MobState::Telegraph)
    {
        const float s = 0.08f + 0.2f * Ease(c.tele);
        c.Glow(hand, V(0, -0.05f - s * 0.5f, 0), V(s, s, s), flame, 255.0f);
        c.Glow(hand, V(0, -0.05f - s * 0.5f, 0), V(s, s, s) * 0.55f, c.d.c[4], 255.0f);
    }
    PushLimb(c.out, body, V(0.08f, -0.16f, 0), V(0.07f, 0.14f, 0.07f), 0.3f, skin, BOX_NONE, c.fl);
    PushLimb(c.out, body, V(-0.08f, -0.16f, 0), V(0.07f, 0.14f, 0.07f), -0.2f, skin, BOX_NONE, c.fl);
}

// ---------------------------------------------------------------------------------------------- shade
void DrawShade(MC& c)
{
    const Mob& m = c.m;
    const Mat34 body = c.root * Mat34::Translate(V(0, 0.15f + 0.08f * Sn(c.t * 1.8f), 0)) * Mat34::RotateX(0.08f * m.moveAmt);
    const uint32_t robe = c.d.c[0], deep = c.d.c[1];
    for (int i = 0; i < 5; ++i)
    {
        const float y = 0.12f + static_cast<float>(i) * 0.2f;
        const float w = 0.62f - static_cast<float>(i) * 0.05f;
        const float sway = 0.04f * Sn(c.t * 2.0f - i * 0.8f) * static_cast<float>(4 - i) * 0.3f;
        c.Box(body, V(sway, y, 0), V(w, 0.22f, w * 0.85f), i < 2 ? deep : robe);
    }
    if (c.lod < 2)
        for (int i = 0; i < 4; ++i)
        {
            const float a = static_cast<float>(i) * 1.5708f + 0.4f;
            RenderBox& b = PushBox(c.out, body, V(std::sin(a) * 0.24f + 0.04f * Sn(c.t * 3.0f + i), -0.04f - 0.05f * std::fabs(Sn(c.t * 2.5f + i)), std::cos(a) * 0.2f),
                                   V(0.14f, 0.16f, 0.14f), c.d.c[3], BOX_NO_SHADOW | BOX_EMISSIVE, c.fl);
            b.emissive = 40;
        }
    const Mat34 hood = body * Mat34::Translate(V(0, 1.12f, 0));
    c.Box(hood, V(0, 0, 0), V(0.5f, 0.42f, 0.48f), robe);
    c.Box(hood, V(0, 0.24f, -0.06f), V(0.3f, 0.1f, 0.3f), robe);
    c.Box(hood, V(0, -0.04f, 0.2f), V(0.34f, 0.3f, 0.1f), RGBA8(12, 8, 22), BOX_NO_SHADOW);
    const float em = 200.0f + 55.0f * c.tele;
    c.GlowEye(hood, V(0.08f, -0.02f, 0.255f), V(0.08f, 0.05f, 0.02f), c.d.c[2], em);
    c.GlowEye(hood, V(-0.08f, -0.02f, 0.255f), V(0.08f, 0.05f, 0.02f), c.d.c[2], em);
    // sleeves and claws: reach out after the blink
    const float reach = m.state == MobState::Telegraph && m.blinked ? Ease((c.tele - 0.42f) / 0.58f) : (m.state == MobState::Attack ? 1.0f - c.atk : 0.0f);
    for (int s = -1; s <= 1; s += 2)
    {
        const Mat34 arm = body * Mat34::Translate(V(s * 0.3f, 0.85f, 0.05f)) * Mat34::RotateX(-0.4f - 1.6f * reach) * Mat34::RotateZ(s * (0.25f + 0.5f * reach));
        c.Box(arm, V(0, -0.22f, 0), V(0.16f, 0.46f, 0.16f), robe);
        for (int k = -1; k <= 1; ++k)
            c.Glow(arm * Mat34::Translate(V(k * 0.045f, -0.48f, 0.0f)) * Mat34::RotateX(0.3f * reach), V(0, -0.05f, 0), V(0.025f, 0.12f, 0.025f), c.d.c[4],
                   80.0f + 120.0f * reach);
    }
}

// ---------------------------------------------------------------------------------------------- star jelly
void DrawJelly(MC& c)
{
    const Mob& m = c.m;
    float sy = 1.0f + 0.08f * Sn(c.t * 2.4f), sx = 1.0f - 0.05f * Sn(c.t * 2.4f);
    if (m.state == MobState::Telegraph) sy += 0.25f * Ease(c.tele) + 0.05f * Sn(c.t * 20.0f) * c.tele, sx -= 0.18f * Ease(c.tele);
    if (m.state == MobState::Attack) sx += 0.3f * (1.0f - c.atk), sy -= 0.25f * (1.0f - c.atk);
    const Mat34 bell = c.root * Mat34::Translate(V(0, 0.55f, 0)) * Mat34::Scale(V(sx, sy, sx));
    RenderBox& b = c.Box(bell, V(0, 0.1f, 0), V(0.7f, 0.36f, 0.7f), c.d.c[0], BOX_EMISSIVE);
    b.emissive = 30;
    c.Box(bell, V(0, 0.31f, 0), V(0.5f, 0.1f, 0.5f), c.d.c[0], BOX_EMISSIVE).emissive = 30;
    c.Glow(bell, V(0, 0.06f, 0), V(0.4f, 0.2f, 0.4f), c.d.c[1], 110.0f + 140.0f * c.tele);
    c.Glow(bell * Mat34::Translate(V(0, 0.4f, 0)) * Mat34::RotateY(c.t * 0.8f), V(), V(0.22f, 0.05f, 0.06f), c.d.c[3], 230.0f);
    c.Glow(bell * Mat34::Translate(V(0, 0.4f, 0)) * Mat34::RotateY(c.t * 0.8f + 1.5708f), V(), V(0.22f, 0.05f, 0.06f), c.d.c[3], 230.0f);
    c.Eye(bell, V(0.12f, 0.12f, 0.355f), 0.07f, 1.0f, c.d.c[4]);
    c.Eye(bell, V(-0.12f, 0.12f, 0.355f), 0.07f, -1.0f, c.d.c[4]);
    c.Tiny(bell, V(0.22f, 0.05f, 0.352f), V(0.06f, 0.03f, 0.01f), RGBA8(255, 150, 190));
    c.Tiny(bell, V(-0.22f, 0.05f, 0.352f), V(0.06f, 0.03f, 0.01f), RGBA8(255, 150, 190));
    const int tent = c.lod >= 1 ? 3 : 6;
    for (int i = 0; i < tent; ++i)
    {
        const float a = static_cast<float>(i) * (2.0f * PI / static_cast<float>(tent)) + 0.3f;
        V prev(std::sin(a) * 0.24f, 0.5f, std::cos(a) * 0.24f);
        for (int k = 1; k <= 3; ++k)
        {
            const float kk = static_cast<float>(k);
            const V p(std::sin(a) * (0.24f + 0.03f * kk) + 0.05f * Sn(c.t * 3.0f + i + kk), 0.5f - kk * 0.14f, std::cos(a) * 0.24f + 0.05f * Sn(c.t * 2.6f + i * 2.0f + kk));
            SegBox(c, c.root, prev, p, 0.05f, c.d.c[2], BOX_NO_SHADOW);
            prev = p;
        }
    }
}

// ---------------------------------------------------------------------------------------------- storm hawk
void DrawHawk(MC& c)
{
    const Mob& m = c.m;
    const bool diving = m.state == MobState::Attack;
    const float flap = diving ? 0.0f : Sn(c.t * (6.0f + 4.0f * c.tele) + m.seed);
    const Mat34 body = c.root * Mat34::Translate(V(0, 0.3f + 0.05f * flap, 0)) * Mat34::RotateX(diving ? 0.5f : -0.25f * c.tele);
    const uint32_t back = c.d.c[0], chest = c.d.c[1], beak = c.d.c[2], bolt = c.d.c[3];
    c.Box(body, V(0, 0, 0), V(0.3f, 0.28f, 0.5f), back);
    c.Box(body, V(0, -0.05f, 0.08f), V(0.26f, 0.2f, 0.36f), chest);
    const Mat34 head = body * Mat34::Translate(V(0, 0.12f, 0.3f));
    c.Box(head, V(0, 0, 0), V(0.24f, 0.22f, 0.24f), back);
    c.Box(head, V(0, -0.05f, 0.08f), V(0.2f, 0.1f, 0.1f), chest);
    c.Box(head, V(0, -0.02f, 0.16f), V(0.08f, 0.08f, 0.12f), beak);
    c.Box(head, V(0, -0.07f, 0.21f), V(0.06f, 0.06f, 0.04f), ShadeColor(beak, 0.8f));
    c.GlowEye(head, V(0.1f, 0.04f, 0.07f), V(0.02f, 0.05f, 0.06f), bolt, 150.0f + 105.0f * c.tele);
    c.GlowEye(head, V(-0.1f, 0.04f, 0.07f), V(0.02f, 0.05f, 0.06f), bolt, 150.0f + 105.0f * c.tele);
    c.Tiny(head, V(0, 0.13f, -0.04f), V(0.06f, 0.06f, 0.14f), c.d.c[4]); // crest
    c.Box(body * Mat34::Translate(V(0, 0.02f, -0.26f)) * Mat34::RotateX(-0.15f + 0.1f * flap), V(0, 0, -0.13f), V(0.24f, 0.04f, 0.28f), back);
    for (int s = -1; s <= 1; s += 2)
    {
        const float spread = diving ? -0.25f : 0.1f + 0.55f * flap - 0.2f * c.tele;
        const Mat34 w1 = body * Mat34::Translate(V(s * 0.15f, 0.08f, 0.05f)) * Mat34::RotateY(s * (diving ? 0.9f : 0.15f + 0.5f * c.tele)) * Mat34::RotateZ(s * spread);
        c.Box(w1, V(s * 0.22f, 0, -0.04f), V(0.44f, 0.04f, 0.3f), back);
        c.Tiny(w1, V(s * 0.22f, -0.025f, -0.04f), V(0.4f, 0.02f, 0.24f), chest);
        const Mat34 w2 = w1 * Mat34::Translate(V(s * 0.44f, 0, 0)) * Mat34::RotateZ(s * (diving ? -0.1f : 0.4f * Sn(c.t * 6.0f + m.seed - 0.8f)));
        c.Box(w2, V(s * 0.2f, 0, -0.08f), V(0.4f, 0.035f, 0.26f), ShadeColor(back, 0.85f));
        if (c.tele > 0.0f || diving)
        {
            const float em = diving ? 255.0f : 120.0f + 135.0f * c.tele;
            c.Glow(w1, V(s * 0.25f, 0.025f, 0.02f), V(0.3f, 0.015f, 0.03f), bolt, em);
            c.Glow(w2, V(s * 0.18f, 0.02f, -0.04f), V(0.22f, 0.015f, 0.03f), bolt, em);
        }
        PushLimb(c.out, body, V(s * 0.07f, -0.12f, 0.02f), V(0.04f, 0.14f, 0.04f), diving ? -1.1f : 0.3f, beak, BOX_NONE, c.fl);
    }
}

// ---------------------------------------------------------------------------------------------- cloud puff
void DrawCloud(MC& c)
{
    const Mob& m = c.m;
    float puff = 1.0f + 0.04f * Sn(c.t * 2.0f);
    if (m.state == MobState::Telegraph) puff += 0.32f * Ease(c.tele);
    if (m.state == MobState::Attack) puff += 0.32f * (1.0f - Ease(c.atk * 2.0f)) - 0.1f * Sn(c.atk * PI);
    const Mat34 b = c.root * Mat34::Translate(V(0, 0.42f, 0)) * Mat34::Scale(V(puff, puff, puff));
    const uint32_t w = c.d.c[0], sh = c.d.c[1];
    c.Box(b, V(0, 0, 0), V(0.66f, 0.46f, 0.56f), w);
    c.Box(b, V(0.34f, -0.04f, 0), V(0.4f, 0.36f, 0.44f), w);
    c.Box(b, V(-0.34f, -0.04f, 0.02f), V(0.4f, 0.34f, 0.42f), w);
    c.Box(b, V(0.08f, 0.25f, -0.02f), V(0.44f, 0.3f, 0.4f), w);
    c.Box(b, V(-0.16f, 0.18f, 0.08f), V(0.3f, 0.22f, 0.3f), w);
    c.Box(b, V(0, -0.22f, 0), V(0.86f, 0.1f, 0.5f), sh);
    const bool blow = m.state == MobState::Telegraph || m.state == MobState::Attack;
    c.Eye(b, V(0.13f, 0.03f, 0.285f), 0.075f, 1.0f, c.d.c[3], blow);
    c.Eye(b, V(-0.13f, 0.03f, 0.285f), 0.075f, -1.0f, c.d.c[3], blow);
    const float cheek = blow ? 0.1f : 0.07f;
    c.Tiny(b, V(0.23f, -0.06f, 0.283f), V(cheek, cheek * 0.5f, 0.01f), c.d.c[2]);
    c.Tiny(b, V(-0.23f, -0.06f, 0.283f), V(cheek, cheek * 0.5f, 0.01f), c.d.c[2]);
    c.Tiny(b, V(0, -0.08f, 0.285f), blow ? V(0.07f, 0.07f, 0.01f) : V(0.08f, 0.02f, 0.01f), RGBA8(90, 80, 110));
    for (int s = -1; s <= 1; s += 2)
        c.Box(b * Mat34::Translate(V(s * 0.52f, 0.06f, -0.05f)) * Mat34::RotateZ(s * (0.3f + 0.4f * Sn(c.t * 7.0f))), V(s * 0.08f, 0, 0), V(0.16f, 0.04f, 0.14f), w);
}
} // namespace

void DrawMobModel(const Mob& m, std::vector<RenderBox>& out, int lod)
{
    if (!m.def) return;
    const MobDef& d = *m.def;
    const size_t first = out.size();
    MC c{out, m, d};
    c.t = m.anim;
    c.lod = lod;
    c.tele = m.TelegraphProgress();
    c.atk = m.state == MobState::Attack ? Saturate(m.stateTime / std::max(0.05f, d.attackTime)) : 0.0f;
    c.hurt = m.state == MobState::Hurt ? 1.0f - Saturate(m.stateTime / 0.32f) : 0.0f;
    c.death = m.state == MobState::Death ? Saturate(m.stateTime / 0.55f) : 0.0f;
    c.fl = std::max(m.hitFlash, c.death * 0.9f);

    float s = d.scale;
    if (m.state == MobState::Spawn) s *= 0.4f + 0.6f * Ease(m.fade);
    float sy = 1.0f, sxz = 1.0f;
    if (c.death > 0.0f)
    {
        sy = 1.0f - 0.65f * Ease(c.death);
        sxz = 1.0f + 0.35f * Ease(c.death) - 0.6f * Ease((c.death - 0.6f) / 0.4f);
    }
    c.root = Mat34::Translate(m.pos) * Mat34::RotateY(m.yaw) * Mat34::RotateX(-0.35f * c.hurt) * Mat34::Scale(V(s * sxz, s * sy, s * sxz));

    switch (d.model)
    {
    case MobModel::Slime: DrawSlime(c); break;
    case MobModel::Wisp: DrawWisp(c); break;
    case MobModel::Spider: DrawSpider(c); break;
    case MobModel::Bat: DrawBat(c); break;
    case MobModel::Crab: DrawCrab(c); break;
    case MobModel::Mushroom: DrawMushroom(c); break;
    case MobModel::Golem: DrawGolem(c); break;
    case MobModel::Prism: DrawPrism(c); break;
    case MobModel::Snapper: DrawSnapper(c); break;
    case MobModel::Guardian: DrawGuardian(c); break;
    case MobModel::Imp: DrawImp(c); break;
    case MobModel::Shade: DrawShade(c); break;
    case MobModel::Jelly: DrawJelly(c); break;
    case MobModel::Hawk: DrawHawk(c); break;
    case MobModel::Cloud: DrawCloud(c); break;
    }

    // Wind-up rim pulse (late in the telegraph), target highlight, fading.
    const bool rim = m.highlighted || (m.state == MobState::Telegraph && c.tele > 0.35f && std::sin(m.anim * 22.0f) > -0.2f);
    float fade = m.state == MobState::Spawn ? Ease(m.fade) : m.fade;
    if (c.death > 0.75f) fade = std::min(fade, 1.0f - (c.death - 0.75f) * 4.0f);
    for (size_t i = first; i < out.size(); ++i)
    {
        RenderBox& b = out[i];
        if (rim) b.flags |= BOX_OUTLINE;
        if (fade < 0.999f)
        {
            const uint32_t a = static_cast<uint32_t>(static_cast<float>(b.color >> 24) * Saturate(fade));
            b.color = (b.color & 0x00FFFFFFu) | (a << 24);
            if (fade < 0.6f) b.flags |= BOX_NO_SHADOW;
        }
    }
}
} // namespace Combat
