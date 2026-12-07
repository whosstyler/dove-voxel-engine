// Box-rigged models of the wildlife. Every model faces +Z, stands on y = 0 and is built from the pose
// parameters the WildAnimal state machine smooths each frame (walkPhase, lie, eatAmt, ...), so drawing is a
// pure function of the entity. LOD: lod >= 1 (far) skips limb animation / small details.
#include <algorithm>
#include <cmath>

#include "core/MathTypes.h"
#include "game/wildlife/WildAnimal.h"

namespace wildlife
{
namespace
{
constexpr float PI_ = 3.14159265f;
using V = Vec3;

float Sin(float x) { return std::sin(x); }
float Cos(float x) { return std::cos(x); }

struct MC
{
    std::vector<RenderBox>& out;
    const WildAnimal& a;
    const Palette& p;
    float t;  // animation clock (seconds)
    float fl; // hit flash
    int lod;
    Mat34 root; // feet position * yaw * scale

    void Box(const Mat34& m, const V& c, const V& s, uint32_t col, uint8_t flags = BOX_NONE)
    {
        PushBox(out, m, c, s, col, flags, fl);
    }
    // Tiny detail: no shadow, skipped by far LOD when optional.
    void Tiny(const Mat34& m, const V& c, const V& s, uint32_t col, uint8_t flags = BOX_NO_SHADOW)
    {
        PushBox(out, m, c, s, col, flags, fl);
    }
    // Dark eye with a tiny emissive glint. side = +1 / -1 (which flank of the head), size = eye height.
    void Eye(const Mat34& m, const V& c, float size, float side, uint32_t col = RGBA8(26, 20, 24))
    {
        float h = size * (1.0f - 0.92f * a.blink);
        PushBox(out, m, c, V(size * 0.55f, h, size), col, BOX_NO_SHADOW, fl);
        if (lod == 0 && a.blink < 0.5f)
        {
            RenderBox& g = PushBox(out, m, c + V(side * size * 0.30f, size * 0.22f, size * 0.20f),
                                   V(size * 0.22f, size * 0.22f, size * 0.22f), RGBA8(255, 255, 255), BOX_NO_SHADOW | BOX_EMISSIVE, fl);
            g.emissive = 150;
        }
    }
    // Eye facing forward (owl).
    void EyeFront(const Mat34& m, const V& c, float size, uint32_t col)
    {
        float h = size * (1.0f - 0.95f * a.blink);
        PushBox(out, m, c, V(size, h, size * 0.5f), col, BOX_NO_SHADOW, fl);
    }
};

struct LegAnim
{
    float swing, bend;
};
// leg: 0 front-left, 1 front-right, 2 hind-left, 3 hind-right. Trot: diagonals together.
LegAnim Gait(const WildAnimal& a, int leg, float amp, float bendAmt)
{
    float ph = a.walkPhase + ((leg == 1 || leg == 2) ? PI_ : 0.0f) + (leg >= 2 ? 0.3f : 0.0f);
    float k = a.moveAmt;
    float amp2 = amp * (0.65f + 0.55f * a.runAmt) * k;
    LegAnim r;
    r.swing = -amp2 * Sin(ph);
    r.bend = k * bendAmt * (0.2f + 0.8f * std::max(0.0f, Cos(ph)));
    return r;
}

// Two-segment leg with a foot box. swing: upper rotX (+ = foot back), bend: lower rotX.
void Leg(MC& m, const Mat34& parent, const V& hip, float up, float lo, float th, float swing, float bend, uint32_t col,
         uint32_t foot, float footLen = 0.07f)
{
    if (m.lod >= 1)
    {
        PushLimb(m.out, parent, hip, V(th, up + lo, th), swing * 0.5f, col, BOX_NONE, m.fl);
        return;
    }
    Mat34 knee = PushLimb(m.out, parent, hip, V(th, up, th), swing, col, BOX_NONE, m.fl);
    Mat34 ankle = PushLimb(m.out, knee, V(0, 0, 0), V(th * 0.78f, lo, th * 0.78f), bend, col, BOX_NONE, m.fl);
    PushBox(m.out, ankle, V(0, footLen * 0.5f, th * 0.1f), V(th * 0.85f, footLen, th * 1.05f), foot, BOX_NONE, m.fl);
}

// Folds a leg under a lying body: blend the walk pose into a tucked pose.
void TuckPose(float lie, float& swing, float& bend)
{
    swing = Lerp(swing, 1.45f, lie);
    bend = Lerp(bend, -2.5f, lie);
}

// Chain of boxes trailing back from `base` (tail / bushy fox tail). Each segment bends by `curl` and waves.
void TailChain(MC& m, const Mat34& base, int segs, float len, const V& thick, uint32_t col, uint32_t tip, float curl,
               float wave, float taper = 0.88f)
{
    Mat34 cur = base;
    V sz = thick;
    for (int i = 0; i < segs; ++i)
    {
        cur = cur * Mat34::RotateX(curl) * Mat34::RotateY(wave * (0.6f + 0.4f * i));
        bool last = i == segs - 1;
        m.Box(cur, V(0, 0, -len * 0.5f), V(sz.x, sz.y, len), last && tip ? tip : col);
        cur = cur * Mat34::Translate(V(0, 0, -len * 0.92f));
        sz = sz * taper;
    }
}

// ---------------------------------------------------------------------------------------------
// Deer
// ---------------------------------------------------------------------------------------------
void DrawDeer(MC& m)
{
    const WildAnimal& a = m.a;
    const Palette& p = m.p;
    const float t = m.t, lie = a.lie;
    const uint32_t fur = p.c[0], belly = p.c[1], dark = p.c[2], horn = p.c[3];
    const float bodyY = Lerp(0.98f, 0.40f, lie);
    const float bob = a.moveAmt * (0.02f + 0.05f * a.runAmt) * std::fabs(Sin(a.walkPhase));
    const float breathe = 1.0f + 0.022f * Sin(t * 2.2f);
    Mat34 body = m.root * Mat34::Translate(V(0, bodyY + bob, 0)) * Mat34::RotateX(a.bodyPitch + a.air * -0.12f);
    m.Box(body, V(0, 0, 0), V(0.5f, 0.46f * breathe, 1.05f), fur);
    m.Box(body, V(0, -0.15f, 0.02f), V(0.46f, 0.15f, 0.92f), belly);
    m.Box(body, V(0, 0.02f, -0.5f), V(0.36f, 0.34f, 0.12f), ShadeColor(fur, 1.05f)); // haunch
    if (a.sex == 0 && m.lod == 0 && p.c[4])
    {
        // fawn-like spots on a saddle of the back
        for (int i = 0; i < 4; ++i)
            m.Tiny(body, V((i & 1) ? 0.1f : -0.1f, 0.235f * breathe, -0.28f + i * 0.2f), V(0.07f, 0.01f, 0.07f), p.c[4]);
    }
    // legs
    const float legX = 0.15f;
    for (int i = 0; i < 4; ++i)
    {
        LegAnim g = Gait(a, i, 0.55f, 0.95f);
        float sw = g.swing, bd = g.bend;
        if (a.air > 0.1f) sw = (i < 2 ? -0.7f : 0.6f) * a.air, bd = 0.9f * a.air;
        if (a.eatAmt > 0.2f && i < 2) sw = Lerp(sw, -0.15f, a.eatAmt), bd = Lerp(bd, 0.5f, a.eatAmt);
        if (lie > 0.01f) TuckPose(lie, sw, bd);
        float x = (i & 1) ? -legX : legX;
        float z = i < 2 ? 0.4f : -0.4f;
        Leg(m, body, V(x, -0.2f, z), 0.42f, 0.34f, i < 2 ? 0.13f : 0.15f, sw, bd, fur, dark, 0.06f);
    }
    // tail
    {
        float up = -0.5f - 0.9f * a.runAmt * a.moveAmt - 0.5f * a.alertAmt;
        Mat34 tail = body * Mat34::Translate(V(0, 0.16f, -0.52f)) * Mat34::RotateX(up) * Mat34::RotateZ(0.2f * Sin(t * 3.0f) * (0.4f + a.tailWag));
        m.Box(tail, V(0, -0.08f, -0.02f), V(0.1f, 0.2f, 0.09f), belly);
    }
    // neck + head
    float neck = Lerp(-0.78f, -1.0f, a.alertAmt);
    neck = Lerp(neck, 1.1f, a.eatAmt);
    neck = Lerp(neck, 0.15f, lie * (a.state == AState::Sleep ? 1.0f : 0.0f));
    neck -= 0.18f * a.callAmt;
    float headP = Lerp(0.72f, 0.65f, a.alertAmt);
    headP = Lerp(headP, 0.55f, a.eatAmt) + Lerp(0.0f, 0.5f, a.state == AState::Sleep ? lie : 0.0f);
    Mat34 nk = body * Mat34::Translate(V(0, 0.12f, 0.46f)) * Mat34::RotateY(a.lookYaw * 0.35f) * Mat34::RotateX(neck);
    m.Box(nk, V(0, 0, 0.22f), V(0.2f, 0.22f, 0.5f), ShadeColor(fur, 1.04f));
    m.Box(nk, V(0, -0.1f, 0.22f), V(0.17f, 0.08f, 0.46f), belly);
    Mat34 hd = nk * Mat34::Translate(V(0, 0, 0.46f)) * Mat34::RotateY(a.lookYaw * 0.65f) * Mat34::RotateX(headP + a.lookPitch);
    m.Box(hd, V(0, 0, 0.1f), V(0.23f, 0.25f, 0.3f), fur);
    m.Box(hd, V(0, -0.045f, 0.3f), V(0.14f, 0.14f, 0.2f), ShadeColor(belly, 0.95f));
    m.Tiny(hd, V(0, -0.02f, 0.41f), V(0.09f, 0.08f, 0.04f), dark, BOX_NONE);
    m.Eye(hd, V(0.118f, 0.05f, 0.16f), 0.055f, 1.0f);
    m.Eye(hd, V(-0.118f, 0.05f, 0.16f), 0.055f, -1.0f);
    // ears (alert = upright, flick = twitch)
    for (int s = -1; s <= 1; s += 2)
    {
        float flick = (s > 0 ? a.earFlick : a.earFlick * 0.3f) * 0.6f;
        float sleepDrop = a.state == AState::Sleep ? lie * 0.5f : 0.0f;
        Mat34 ear = hd * Mat34::Translate(V(0.1f * s, 0.12f, -0.02f)) * Mat34::RotateZ(-s * (0.75f - 0.35f * a.alertAmt + flick + sleepDrop)) *
                    Mat34::RotateX(-0.25f + 0.2f * a.alertAmt);
        m.Box(ear, V(0, 0.09f, 0), V(0.1f, 0.2f, 0.035f), fur);
        m.Tiny(ear, V(0, 0.08f, 0.012f), V(0.06f, 0.14f, 0.015f), belly, BOX_NONE);
    }
    // antlers (stags)
    if (a.sex == 1 && m.lod == 0)
    {
        for (int s = -1; s <= 1; s += 2)
        {
            Mat34 b = hd * Mat34::Translate(V(0.06f * s, 0.12f, -0.03f)) * Mat34::RotateZ(-s * 0.35f) * Mat34::RotateX(-0.2f);
            m.Box(b, V(0, 0.15f, 0), V(0.035f, 0.32f, 0.035f), horn);
            Mat34 t1 = b * Mat34::Translate(V(0, 0.12f, 0)) * Mat34::RotateZ(-s * 0.7f) * Mat34::RotateX(-0.5f);
            m.Box(t1, V(0, 0.07f, 0), V(0.03f, 0.16f, 0.03f), horn);
            Mat34 t2 = b * Mat34::Translate(V(0, 0.27f, 0)) * Mat34::RotateZ(s * 0.5f) * Mat34::RotateX(-0.4f);
            m.Box(t2, V(0, 0.07f, 0), V(0.03f, 0.15f, 0.03f), horn);
        }
    }
}

// ---------------------------------------------------------------------------------------------
// Fox
// ---------------------------------------------------------------------------------------------
void DrawFox(MC& m)
{
    const WildAnimal& a = m.a;
    const Palette& p = m.p;
    const float t = m.t, lie = a.lie;
    const uint32_t fur = p.c[0], belly = p.c[1], dark = p.c[2], tip = p.c[3];
    const float crouch = a.crouch;
    const float bodyY = Lerp(Lerp(0.40f, 0.30f, crouch), 0.17f, lie);
    const float bob = a.moveAmt * (0.02f + 0.04f * a.runAmt) * std::fabs(Sin(a.walkPhase));
    const float breathe = 1.0f + 0.03f * Sin(t * 2.6f);
    Mat34 body = m.root * Mat34::Translate(V(0, bodyY + bob, 0)) * Mat34::RotateX(a.bodyPitch + crouch * 0.28f - a.air * 0.2f);
    m.Box(body, V(0, 0, 0), V(0.3f, 0.27f * breathe, 0.62f), fur);
    m.Box(body, V(0, -0.1f, 0.04f), V(0.26f, 0.1f, 0.5f), belly);
    m.Box(body, V(0, 0.02f, 0.26f), V(0.32f, 0.29f, 0.1f), ShadeColor(fur, 1.06f)); // chest ruff
    for (int i = 0; i < 4; ++i)
    {
        LegAnim g = Gait(a, i, 0.6f, 1.0f);
        float sw = g.swing, bd = g.bend;
        if (a.air > 0.1f) sw = (i < 2 ? -0.9f : 0.9f) * a.air, bd = 0.5f;
        if (crouch > 0.01f && i < 2) sw = Lerp(sw, 0.3f, crouch), bd = Lerp(bd, 1.0f, crouch);
        if (lie > 0.01f) TuckPose(lie, sw, bd);
        float x = (i & 1) ? -0.1f : 0.1f;
        float z = i < 2 ? 0.2f : -0.2f;
        Leg(m, body, V(x, -0.1f, z), 0.17f, 0.17f, 0.075f, sw, bd, i < 2 ? fur : fur, dark, 0.05f);
    }
    // tail: big bushy chain, sleeping fox wraps it round
    {
        float curl = Lerp(0.05f + 0.2f * a.runAmt * a.moveAmt, 0.2f, lie);
        float wave = (0.12f + 0.2f * a.tailWag) * Sin(t * 2.4f) + lie * 0.9f;
        Mat34 tb = body * Mat34::Translate(V(0, 0.04f, -0.3f)) * Mat34::RotateX(-0.25f + a.alertAmt * -0.2f);
        TailChain(m, tb, 3, 0.2f, V(0.17f, 0.17f, 0.2f), fur, tip, curl, wave, 0.92f);
    }
    // head
    float neck = Lerp(-0.45f, -0.7f, a.alertAmt) + 0.7f * a.eatAmt + 0.6f * crouch;
    neck = Lerp(neck, 0.45f, lie);
    neck -= 0.25f * a.callAmt;
    Mat34 nk = body * Mat34::Translate(V(0, 0.07f, 0.28f)) * Mat34::RotateY(a.lookYaw * 0.3f) * Mat34::RotateX(neck);
    m.Box(nk, V(0, 0, 0.07f), V(0.2f, 0.2f, 0.2f), fur);
    Mat34 hd = nk * Mat34::Translate(V(0, 0, 0.14f)) * Mat34::RotateY(a.lookYaw * 0.7f) * Mat34::RotateX(Lerp(0.35f, 0.1f, a.alertAmt) + a.lookPitch);
    m.Box(hd, V(0, 0, 0.04f), V(0.23f, 0.2f, 0.2f), fur);
    m.Box(hd, V(0, -0.04f, 0.17f), V(0.12f, 0.1f, 0.16f), belly);
    m.Tiny(hd, V(0, -0.012f, 0.26f), V(0.055f, 0.05f, 0.04f), RGBA8(24, 20, 22), BOX_NONE);
    m.Box(hd, V(0.1f, -0.06f, 0.07f), V(0.05f, 0.08f, 0.14f), belly); // cheek fluff
    m.Box(hd, V(-0.1f, -0.06f, 0.07f), V(0.05f, 0.08f, 0.14f), belly);
    m.Eye(hd, V(0.092f, 0.035f, 0.1f), 0.05f, 1.0f);
    m.Eye(hd, V(-0.092f, 0.035f, 0.1f), 0.05f, -1.0f);
    for (int s = -1; s <= 1; s += 2)
    {
        float flick = (s > 0 ? a.earFlick : a.earFlick * 0.4f) * 0.5f;
        Mat34 ear = hd * Mat34::Translate(V(0.075f * s, 0.095f, -0.03f)) * Mat34::RotateZ(-s * (0.18f + flick - 0.1f * a.alertAmt)) *
                    Mat34::RotateX(-0.1f);
        m.Box(ear, V(0, 0.07f, 0), V(0.085f, 0.15f, 0.04f), fur);
        m.Tiny(ear, V(0, 0.115f, 0), V(0.07f, 0.07f, 0.045f), dark, BOX_NONE);
    }
}

// ---------------------------------------------------------------------------------------------
// Rabbit
// ---------------------------------------------------------------------------------------------
void DrawRabbit(MC& m)
{
    const WildAnimal& a = m.a;
    const Palette& p = m.p;
    const float t = m.t, lie = a.lie, up = a.stand;
    const uint32_t fur = p.c[0], belly = p.c[1], dark = p.c[2], pink = p.c[3];
    const float hop = a.air; // 1 = mid hop (stretched)
    const float bodyY = Lerp(0.2f, 0.12f, lie);
    const float breathe = 1.0f + 0.05f * Sin(t * 4.0f);
    // sitting up: pivot at the haunches
    Mat34 body = m.root * Mat34::Translate(V(0, bodyY, -0.05f)) * Mat34::RotateX(-up * 0.75f - hop * 0.25f + a.bodyPitch);
    m.Box(body, V(0, 0, 0.04f), V(0.2f, 0.19f * breathe, 0.3f), fur);
    m.Box(body, V(0, -0.06f, 0.06f), V(0.17f, 0.07f, 0.26f), belly);
    m.Box(body, V(0, 0.015f, -0.1f), V(0.24f, 0.22f, 0.16f), fur); // haunch
    m.Tiny(body, V(0, 0.04f, -0.2f), V(0.1f, 0.1f, 0.08f), belly, BOX_NONE); // cotton tail
    // hind feet (big)
    for (int s = -1; s <= 1; s += 2)
    {
        float sw = Lerp(0.2f, -0.8f, hop) * 1.0f;
        sw = Lerp(sw, 0.0f, up);
        Mat34 hip = body * Mat34::Translate(V(0.11f * s, -0.07f, -0.1f)) * Mat34::RotateX(sw * 0.6f);
        m.Box(hip, V(0, -0.05f, 0.0f), V(0.07f, 0.12f, 0.14f), fur);
        m.Box(hip, V(0, -0.11f, 0.08f - hop * 0.04f), V(0.07f, 0.04f, 0.2f), ShadeColor(fur, 0.92f));
    }
    // front legs
    for (int s = -1; s <= 1; s += 2)
    {
        float sw = Lerp(0.15f, -0.9f, hop);
        if (lie > 0.1f) sw = 0.3f;
        sw = Lerp(sw, -0.5f, up);
        PushLimb(m.out, body, V(0.07f * s, -0.04f, 0.15f), V(0.05f, 0.14f, 0.05f), sw, fur, BOX_NONE, m.fl);
    }
    // head
    float neck = Lerp(-0.2f, -0.55f, a.alertAmt) + 0.9f * a.eatAmt + 0.5f * lie + up * 0.75f;
    Mat34 hd = body * Mat34::Translate(V(0, 0.06f, 0.17f)) * Mat34::RotateY(a.lookYaw) * Mat34::RotateX(neck + a.lookPitch);
    m.Box(hd, V(0, 0.01f, 0.06f), V(0.15f, 0.14f, 0.17f), fur);
    m.Box(hd, V(0, -0.04f, 0.11f), V(0.1f, 0.06f, 0.1f), belly);
    float tw = 1.0f + 0.4f * Sin(t * 22.0f) * (a.alertAmt + 0.3f);
    m.Tiny(hd, V(0, 0.0f, 0.155f), V(0.035f * tw, 0.03f, 0.03f), pink, BOX_NONE);
    m.Eye(hd, V(0.078f, 0.04f, 0.07f), 0.04f, 1.0f);
    m.Eye(hd, V(-0.078f, 0.04f, 0.07f), 0.04f, -1.0f);
    for (int s = -1; s <= 1; s += 2)
    {
        float flick = (s > 0 ? a.earFlick : a.earFlick * 0.3f) * 0.5f;
        float lay = Lerp(0.18f, 1.2f, std::max(hop * 0.5f, lie * 0.6f)); // ears fold back while hopping / asleep
        lay = Lerp(lay, 0.08f, a.alertAmt * 0.8f);
        Mat34 ear = hd * Mat34::Translate(V(0.04f * s, 0.07f, 0.0f)) * Mat34::RotateZ(-s * (0.12f + flick)) * Mat34::RotateX(lay);
        m.Box(ear, V(0, 0.13f, 0), V(0.05f, 0.27f, 0.025f), fur);
        m.Tiny(ear, V(0, 0.12f, 0.012f), V(0.03f, 0.2f, 0.012f), pink, BOX_NONE);
    }
}

// ---------------------------------------------------------------------------------------------
// Squirrel
// ---------------------------------------------------------------------------------------------
void DrawSquirrel(MC& m)
{
    const WildAnimal& a = m.a;
    const Palette& p = m.p;
    const float t = m.t;
    const uint32_t fur = p.c[0], belly = p.c[1], dark = p.c[2], tip = p.c[3];
    // pitch: -90deg when climbing (head up), sitting upright (-55deg) when idle / eating.
    float sitUp = std::max(a.sit, a.eatAmt * 0.8f);
    float pitch = Lerp(a.bodyPitch, -0.95f, sitUp * (std::fabs(a.bodyPitch) < 0.2f ? 1.0f : 0.0f));
    bool climbing = a.bodyPitch < -1.0f;
    float bound = a.moveAmt * std::fabs(Sin(a.walkPhase)) * 0.09f * (climbing ? 0.0f : 1.0f);
    float y0 = climbing ? 0.17f : Lerp(0.16f + bound, 0.12f, sitUp);
    Mat34 body = m.root * Mat34::Translate(V(0, y0, climbing ? 0.0f : -0.04f * sitUp)) * Mat34::RotateX(pitch + (climbing ? 0.0f : 0.14f * Sin(a.walkPhase * 2.0f) * a.moveAmt));
    float breathe = 1.0f + 0.04f * Sin(t * 5.0f);
    m.Box(body, V(0, 0, 0), V(0.15f, 0.15f * breathe, 0.28f), fur);
    m.Box(body, V(0, -0.045f, 0.03f), V(0.12f, 0.07f, 0.22f), belly);
    // hind legs / feet
    for (int s = -1; s <= 1; s += 2)
    {
        float sw = Lerp(0.0f, -0.5f, sitUp) + (climbing ? 0.5f * Sin(a.walkPhase + (s > 0 ? PI_ : 0)) * a.moveAmt : -0.9f * a.moveAmt * Sin(a.walkPhase));
        PushLimb(m.out, body, V(0.07f * s, -0.04f, -0.1f), V(0.06f, 0.12f, 0.08f), sw, fur, BOX_NONE, m.fl);
        m.Tiny(body, V(0.07f * s, -0.1f, -0.04f), V(0.06f, 0.03f, 0.12f), dark, BOX_NONE);
    }
    for (int s = -1; s <= 1; s += 2)
    {
        float sw = climbing ? -1.1f + 0.5f * Sin(a.walkPhase + (s > 0 ? 0 : PI_)) * a.moveAmt : Lerp(0.8f * a.moveAmt * Sin(a.walkPhase), -1.2f, sitUp);
        PushLimb(m.out, body, V(0.06f * s, -0.03f, 0.12f), V(0.045f, 0.11f, 0.045f), sw, belly, BOX_NONE, m.fl);
    }
    // head
    float headP = Lerp(0.1f, 0.85f, climbing ? 0.0f : sitUp) - a.alertAmt * 0.15f + a.eatAmt * 0.5f;
    Mat34 hd = body * Mat34::Translate(V(0, 0.05f, 0.15f)) * Mat34::RotateY(a.lookYaw) * Mat34::RotateX(headP + a.lookPitch - (climbing ? 0.7f : 0.0f));
    m.Box(hd, V(0, 0, 0.04f), V(0.14f, 0.13f, 0.14f), fur);
    m.Box(hd, V(0, -0.035f, 0.1f), V(0.08f, 0.06f, 0.08f), belly);
    m.Tiny(hd, V(0, -0.01f, 0.145f), V(0.03f, 0.03f, 0.02f), RGBA8(30, 24, 24), BOX_NONE);
    m.Eye(hd, V(0.07f, 0.03f, 0.06f), 0.04f, 1.0f);
    m.Eye(hd, V(-0.07f, 0.03f, 0.06f), 0.04f, -1.0f);
    for (int s = -1; s <= 1; s += 2)
    {
        Mat34 ear = hd * Mat34::Translate(V(0.05f * s, 0.07f, -0.02f)) * Mat34::RotateZ(-s * (0.15f + a.earFlick * 0.4f));
        m.Box(ear, V(0, 0.035f, 0), V(0.045f, 0.08f, 0.03f), fur);
        m.Tiny(ear, V(0, 0.085f, 0), V(0.03f, 0.04f, 0.03f), dark, BOX_NONE);
    }
    // acorn when eating
    if (a.eatAmt > 0.3f)
        m.Tiny(hd, V(0, -0.08f, 0.12f), V(0.045f, 0.055f, 0.045f), RGBA8(150, 100, 56), BOX_NONE);
    // big tail: arches over the back when sitting, trails when running, hangs when climbing
    {
        float arch = Lerp(Lerp(-0.2f, 0.25f, a.moveAmt), -1.5f, sitUp);
        if (climbing) arch = 0.5f;
        float wave = 0.25f * Sin(t * 3.0f + 1.0f) * (0.3f + a.tailWag);
        Mat34 tb = body * Mat34::Translate(V(0, 0.02f, -0.14f)) * Mat34::RotateX(arch);
        TailChain(m, tb, 3, 0.13f, V(0.1f, 0.16f, 0.14f), fur, tip, -0.22f - 0.15f * sitUp, wave, 0.97f);
    }
}

// ---------------------------------------------------------------------------------------------
// Bear
// ---------------------------------------------------------------------------------------------
void DrawBear(MC& m)
{
    const WildAnimal& a = m.a;
    const Palette& p = m.p;
    const float t = m.t, lie = a.lie, st = a.stand;
    const uint32_t fur = p.c[0], muzzle = p.c[1], dark = p.c[2];
    const float bodyY = Lerp(0.78f, 0.38f, lie);
    const float breathe = 1.0f + 0.03f * Sin(t * 1.7f);
    const float sway = a.moveAmt * 0.05f * Sin(a.walkPhase);
    // body pivots at the hips when standing up
    Mat34 hips = m.root * Mat34::Translate(V(0, bodyY - 0.15f * st, -0.4f)) * Mat34::RotateX(-1.1f * st + a.bodyPitch) * Mat34::RotateZ(sway);
    Mat34 body = hips * Mat34::Translate(V(0, 0.15f, 0.4f));
    m.Box(body, V(0, 0, 0), V(0.8f, 0.72f * breathe, 1.15f), fur);
    m.Box(body, V(0, 0.34f, 0.28f), V(0.66f, 0.18f, 0.5f), ShadeColor(fur, 1.06f)); // shoulder hump
    m.Box(body, V(0, -0.2f, 0.0f), V(0.7f, 0.2f, 0.95f), ShadeColor(fur, 0.9f));
    // legs: hind legs stay on the ground, front legs hang from the (tilted) shoulders
    for (int i = 0; i < 4; ++i)
    {
        LegAnim g = Gait(a, i, 0.5f, 0.6f);
        float sw = g.swing, bd = g.bend;
        float x = (i & 1) ? -0.27f : 0.27f;
        if (i < 2)
        {
            sw = sw + st * 1.1f - st * 0.5f; // arms hang down / reach forward when standing
            bd = bd + st * 0.3f;
            if (lie > 0.01f) TuckPose(lie, sw, bd);
            Leg(m, body, V(x, -0.2f, 0.42f), 0.32f, 0.3f, 0.26f, sw, bd, fur, dark, 0.08f);
        }
        else
        {
            if (lie > 0.01f) TuckPose(lie, sw, bd);
            Leg(m, hips, V(x, 0.2f, 0.0f), 0.32f, 0.3f, 0.29f, sw - st * 0.0f, bd, fur, dark, 0.09f);
        }
    }
    m.Box(body, V(0, 0.05f, -0.6f), V(0.16f, 0.14f, 0.1f), fur); // stub tail
    // head
    float neck = Lerp(-0.1f, -0.4f, a.alertAmt) + 0.95f * a.eatAmt + 1.1f * st - 0.15f * a.callAmt;
    neck = Lerp(neck, 0.9f, lie);
    Mat34 nk = body * Mat34::Translate(V(0, 0.2f, 0.52f)) * Mat34::RotateY(a.lookYaw * 0.4f) * Mat34::RotateX(neck);
    m.Box(nk, V(0, 0, 0.1f), V(0.46f, 0.44f, 0.3f), fur);
    Mat34 hd = nk * Mat34::Translate(V(0, 0, 0.22f)) * Mat34::RotateY(a.lookYaw * 0.6f) * Mat34::RotateX(0.25f * (1 - st) + a.lookPitch);
    m.Box(hd, V(0, 0, 0.06f), V(0.42f, 0.38f, 0.36f), fur);
    m.Box(hd, V(0, -0.07f, 0.28f), V(0.22f, 0.18f, 0.2f), muzzle);
    m.Tiny(hd, V(0, -0.0f, 0.385f), V(0.1f, 0.07f, 0.04f), dark, BOX_NONE);
    m.Eye(hd, V(0.15f, 0.07f, 0.2f), 0.06f, 1.0f);
    m.Eye(hd, V(-0.15f, 0.07f, 0.2f), 0.06f, -1.0f);
    for (int s = -1; s <= 1; s += 2)
    {
        float flick = (s > 0 ? a.earFlick : 0.0f) * 0.4f;
        Mat34 ear = hd * Mat34::Translate(V(0.17f * s, 0.2f, -0.04f)) * Mat34::RotateZ(-s * flick);
        m.Box(ear, V(0, 0.02f, 0), V(0.13f, 0.13f, 0.07f), fur);
        m.Tiny(ear, V(0, 0.02f, 0.03f), V(0.07f, 0.07f, 0.03f), muzzle, BOX_NONE);
    }
}

// ---------------------------------------------------------------------------------------------
// Koala
// ---------------------------------------------------------------------------------------------
void DrawKoala(MC& m)
{
    const WildAnimal& a = m.a;
    const Palette& p = m.p;
    const float t = m.t, lie = a.lie;
    const uint32_t fur = p.c[0], belly = p.c[1], dark = p.c[2], inner = p.c[3];
    bool onTree = a.bodyPitch < -1.0f;
    float sitUp = a.sit;
    float pitch = onTree ? a.bodyPitch : Lerp(0.0f, -0.9f, sitUp);
    float y0 = onTree ? 0.22f : Lerp(0.26f, 0.22f, sitUp);
    y0 = Lerp(y0, 0.2f, lie);
    Mat34 body = m.root * Mat34::Translate(V(0, y0, 0)) * Mat34::RotateX(pitch);
    float breathe = 1.0f + 0.03f * Sin(t * 1.5f);
    m.Box(body, V(0, 0, 0), V(0.3f, 0.28f * breathe, 0.34f), fur);
    m.Box(body, V(0, -0.08f, 0.05f), V(0.24f, 0.1f, 0.26f), belly);
    // arms (hugging the trunk) and legs
    for (int s = -1; s <= 1; s += 2)
    {
        float arm = onTree ? -1.25f + 0.35f * Sin(a.walkPhase + (s > 0 ? 0.0f : PI_)) * a.moveAmt : 0.8f * Sin(a.walkPhase + (s > 0 ? 0.0f : PI_)) * a.moveAmt - sitUp * 0.7f;
        PushLimb(m.out, body, V(0.17f * s, -0.02f, 0.12f), V(0.08f, 0.2f, 0.08f), arm, fur, BOX_NONE, m.fl, s * (onTree ? 0.25f : 0.0f));
        float leg = onTree ? -0.9f + 0.35f * Sin(a.walkPhase + (s > 0 ? PI_ : 0.0f)) * a.moveAmt : -0.8f * Sin(a.walkPhase + (s > 0 ? PI_ : 0.0f)) * a.moveAmt - sitUp * 1.2f;
        PushLimb(m.out, body, V(0.15f * s, -0.06f, -0.12f), V(0.1f, 0.2f, 0.1f), leg, fur, BOX_NONE, m.fl);
    }
    // head: bigger than the body suggests, looks out over the shoulder while clinging
    float headP = onTree ? 0.9f : 0.2f - sitUp * 0.2f;
    headP += 0.6f * lie;
    float yawLook = onTree ? Clamp(a.lookYaw, -2.2f, 2.2f) : a.lookYaw;
    Mat34 hd = body * Mat34::Translate(V(0, 0.1f, 0.18f)) * Mat34::RotateY(yawLook) * Mat34::RotateX(headP + a.lookPitch);
    m.Box(hd, V(0, 0.01f, 0.05f), V(0.28f, 0.24f, 0.24f), fur);
    m.Box(hd, V(0, -0.05f, 0.13f), V(0.16f, 0.1f, 0.12f), ShadeColor(fur, 1.1f));
    m.Tiny(hd, V(0, 0.03f, 0.18f), V(0.1f, 0.13f, 0.07f), RGBA8(34, 30, 34), BOX_NONE); // big nose
    m.Eye(hd, V(0.1f, 0.06f, 0.1f), 0.04f, 1.0f);
    m.Eye(hd, V(-0.1f, 0.06f, 0.1f), 0.04f, -1.0f);
    for (int s = -1; s <= 1; s += 2)
    {
        Mat34 ear = hd * Mat34::Translate(V(0.14f * s, 0.12f, -0.02f)) * Mat34::RotateZ(-s * (0.3f + a.earFlick * 0.4f));
        m.Box(ear, V(0, 0, 0), V(0.14f, 0.16f, 0.07f), ShadeColor(fur, 1.12f));
        m.Tiny(ear, V(0, 0, 0.03f), V(0.09f, 0.1f, 0.03f), inner, BOX_NONE);
    }
}

// ---------------------------------------------------------------------------------------------
// Panda
// ---------------------------------------------------------------------------------------------
void DrawPanda(MC& m)
{
    const WildAnimal& a = m.a;
    const Palette& p = m.p;
    const float t = m.t, lie = a.lie, sit = a.sit;
    const uint32_t white = p.c[0], black = p.c[1], bamboo = p.c[2], pink = p.c[3];
    const float bodyY = Lerp(Lerp(0.5f, 0.55f, sit), 0.3f, lie);
    const float breathe = 1.0f + 0.03f * Sin(t * 1.9f);
    // roll: rotate the whole animal about its centre
    Mat34 root = m.root * Mat34::Translate(V(0, 0.42f, 0)) * Mat34::RotateX(a.spin) * Mat34::Translate(V(0, -0.42f, 0));
    Mat34 body = root * Mat34::Translate(V(0, bodyY, 0)) * Mat34::RotateX(-sit * 0.85f + a.bodyPitch);
    m.Box(body, V(0, 0, 0), V(0.6f, 0.52f * breathe, 0.78f), white);
    m.Box(body, V(0, 0.02f, 0.3f), V(0.64f, 0.5f, 0.2f), black); // shoulder band
    // legs
    for (int i = 0; i < 4; ++i)
    {
        LegAnim g = Gait(a, i, 0.45f, 0.5f);
        float sw = g.swing, bd = g.bend;
        float x = (i & 1) ? -0.2f : 0.2f;
        float z = i < 2 ? 0.28f : -0.27f;
        if (sit > 0.01f)
        {
            if (i < 2) sw = Lerp(sw, -1.15f, sit), bd = Lerp(bd, 0.5f, sit); // arms up holding bamboo
            else sw = Lerp(sw, -1.45f, sit), bd = Lerp(bd, 0.0f, sit);       // legs stretched forward
        }
        if (lie > 0.01f) TuckPose(lie, sw, bd);
        Leg(m, body, V(x, -0.2f, z), 0.2f, 0.17f, 0.2f, sw, bd, black, black, 0.05f);
    }
    // head
    float neck = Lerp(-0.05f, 0.2f, a.eatAmt) + sit * 0.8f + 0.7f * lie;
    Mat34 hd = body * Mat34::Translate(V(0, 0.2f, 0.36f)) * Mat34::RotateY(a.lookYaw * 0.8f) * Mat34::RotateX(neck + a.lookPitch);
    float chew = a.eatAmt > 0.3f || sit > 0.5f ? 0.025f * Sin(t * 9.0f) : 0.0f;
    m.Box(hd, V(0, 0, 0.12f), V(0.42f, 0.36f, 0.34f), white);
    m.Box(hd, V(0, -0.1f + chew, 0.3f), V(0.18f, 0.12f, 0.12f), white);
    m.Tiny(hd, V(0, -0.04f, 0.37f), V(0.07f, 0.05f, 0.03f), black, BOX_NONE);
    for (int s = -1; s <= 1; s += 2)
    {
        m.Tiny(hd, V(0.115f * s, 0.04f, 0.29f), V(0.09f, 0.11f, 0.03f), black, BOX_NONE); // eye patch
        m.Eye(hd, V(0.115f * s, 0.05f, 0.31f), 0.035f, static_cast<float>(s), RGBA8(250, 250, 250));
        Mat34 ear = hd * Mat34::Translate(V(0.17f * s, 0.2f, 0.06f)) * Mat34::RotateZ(-s * (0.15f + a.earFlick * 0.3f));
        m.Box(ear, V(0, 0, 0), V(0.12f, 0.12f, 0.07f), black);
    }
    if (sit > 0.3f && m.lod == 0)
    {
        // bamboo stalk in both paws
        m.Box(hd, V(0, -0.22f - 0.03f * Sin(t * 9.0f) * a.eatAmt, 0.3f), V(0.05f, 0.04f, 0.5f), bamboo);
        m.Tiny(hd, V(0.0f, -0.22f, 0.5f), V(0.07f, 0.06f, 0.05f), ShadeColor(bamboo, 0.7f), BOX_NONE);
        m.Tiny(hd, V(0.0f, -0.22f, 0.12f), V(0.06f, 0.05f, 0.04f), pink ? pink : bamboo, BOX_NONE);
    }
    m.Box(body, V(0, 0.05f, -0.4f), V(0.12f, 0.12f, 0.08f), white);
}

// ---------------------------------------------------------------------------------------------
// Penguin
// ---------------------------------------------------------------------------------------------
void DrawPenguin(MC& m)
{
    const WildAnimal& a = m.a;
    const Palette& p = m.p;
    const float t = m.t;
    const uint32_t back = p.c[0], belly = p.c[1], beak = p.c[2], cheek = p.c[3];
    const float slide = std::min(1.0f, std::max(0.0f, a.bodyPitch / 1.45f));
    const float wal = a.moveAmt * Sin(a.walkPhase);
    const float roll = wal * 0.16f;
    float y0 = Lerp(0.28f + 0.015f * std::fabs(wal), 0.16f, slide);
    y0 = Lerp(y0, 0.18f, a.lie);
    Mat34 body = m.root * Mat34::Translate(V(0, y0, 0)) * Mat34::RotateX(a.bodyPitch) * Mat34::RotateZ(roll) * Mat34::Translate(V(0, 0.22f, 0));
    float breathe = 1.0f + 0.025f * Sin(t * 2.4f);
    m.Box(body, V(0, 0, -0.01f), V(0.38f, 0.58f * breathe, 0.3f), back);
    m.Box(body, V(0, -0.02f, 0.045f), V(0.3f, 0.5f * breathe, 0.22f), belly);
    // flippers
    for (int s = -1; s <= 1; s += 2)
    {
        float out = 0.18f + 0.25f * std::fabs(wal) * (s > 0 ? (wal > 0 ? 1 : 0.3f) : (wal < 0 ? 1 : 0.3f)) + 0.6f * a.alertAmt + 0.4f * slide * 0.0f;
        float swim = a.state == AState::Swim ? 0.5f * Sin(t * 8.0f) : 0.0f;
        Mat34 sh = body * Mat34::Translate(V(0.2f * s, 0.2f, 0.0f)) * Mat34::RotateZ(s * (out + swim)) * Mat34::RotateX(slide * 1.4f);
        m.Box(sh, V(0.03f * s, -0.14f, 0), V(0.06f, 0.3f, 0.15f), back);
    }
    // head
    float yawLook = a.lookYaw;
    Mat34 hd = body * Mat34::Translate(V(0, 0.34f, 0.02f)) * Mat34::RotateY(yawLook) * Mat34::RotateX(a.lookPitch - 0.2f * slide + 0.12f * Sin(t * 1.3f));
    m.Box(hd, V(0, 0.0f, 0.0f), V(0.27f, 0.25f, 0.26f), back);
    m.Tiny(hd, V(0, -0.05f, 0.1f), V(0.2f, 0.13f, 0.08f), belly, BOX_NONE); // pale chin
    if (cheek) m.Tiny(hd, V(0, -0.1f, -0.01f), V(0.28f, 0.06f, 0.27f), cheek, BOX_NONE);
    float open = 0.02f * a.callAmt;
    m.Box(hd, V(0, -0.02f + open, 0.18f), V(0.07f, 0.05f, 0.14f), beak);
    m.Tiny(hd, V(0, -0.05f - open, 0.17f), V(0.05f, 0.025f, 0.11f), ShadeColor(beak, 0.8f), BOX_NONE);
    m.Eye(hd, V(0.115f, 0.04f, 0.07f), 0.045f, 1.0f);
    m.Eye(hd, V(-0.115f, 0.04f, 0.07f), 0.045f, -1.0f);
    // feet
    for (int s = -1; s <= 1; s += 2)
    {
        float lift = a.moveAmt * std::max(0.0f, Sin(a.walkPhase + (s > 0 ? 0.0f : PI_))) * 0.08f;
        Mat34 f = m.root * Mat34::Translate(V(0.1f * s, 0.025f + lift, 0.08f + 0.05f * Sin(a.walkPhase + (s > 0 ? 0.0f : PI_)) * a.moveAmt));
        if (slide < 0.5f) m.Box(f, V(0, 0, 0.03f), V(0.12f, 0.05f, 0.2f), beak);
        else m.Box(body, V(0.08f * s, -0.28f, -0.2f), V(0.1f, 0.12f, 0.05f), beak);
    }
}

// ---------------------------------------------------------------------------------------------
// Frog
// ---------------------------------------------------------------------------------------------
void DrawFrog(MC& m)
{
    const WildAnimal& a = m.a;
    const Palette& p = m.p;
    const float t = m.t;
    const uint32_t skin = p.c[0], belly = p.c[1], dark = p.c[2], gold = p.c[3], spot = p.c[4];
    const float hop = a.air;
    float breathe = 1.0f + 0.07f * Sin(t * 3.2f);
    Mat34 body = m.root * Mat34::Translate(V(0, 0.09f + 0.02f * hop, 0)) * Mat34::RotateX(-0.35f * hop + a.bodyPitch);
    m.Box(body, V(0, 0, 0), V(0.26f, 0.15f * breathe, 0.3f), skin);
    m.Box(body, V(0, -0.045f, 0.01f), V(0.22f, 0.07f, 0.26f), belly);
    m.Tiny(body, V(0.06f, 0.08f, -0.05f), V(0.05f, 0.01f, 0.05f), spot, BOX_NONE);
    m.Tiny(body, V(-0.07f, 0.08f, 0.0f), V(0.05f, 0.01f, 0.05f), spot, BOX_NONE);
    // hind legs: folded when sitting, stretched out mid hop
    for (int s = -1; s <= 1; s += 2)
    {
        Mat34 hip = body * Mat34::Translate(V(0.12f * s, -0.02f, -0.1f));
        float thigh = Lerp(0.9f, -0.2f, hop);
        float shin = Lerp(-1.7f, 0.1f, hop);
        Mat34 knee = PushLimb(m.out, hip, V(0, 0, 0), V(0.07f, 0.14f, 0.09f), thigh, skin, BOX_NONE, m.fl, s * 0.5f * (1.0f - hop));
        Mat34 ank = PushLimb(m.out, knee, V(0, 0, 0), V(0.05f, 0.14f, 0.06f), shin, ShadeColor(skin, 0.92f), BOX_NONE, m.fl);
        m.Tiny(ank, V(0, 0.015f, 0.05f), V(0.08f, 0.03f, 0.12f), gold ? ShadeColor(skin, 1.15f) : skin, BOX_NONE);
    }
    for (int s = -1; s <= 1; s += 2)
        PushLimb(m.out, body, V(0.09f * s, -0.04f, 0.12f), V(0.045f, 0.1f, 0.045f), Lerp(0.2f, -0.9f, hop), skin, BOX_NONE, m.fl);
    // head + bulging eyes
    Mat34 hd = body * Mat34::Translate(V(0, 0.03f, 0.15f)) * Mat34::RotateY(a.lookYaw) * Mat34::RotateX(a.lookPitch - 0.1f * a.alertAmt);
    m.Box(hd, V(0, 0, 0.03f), V(0.24f, 0.11f, 0.14f), skin);
    for (int s = -1; s <= 1; s += 2)
    {
        float lid = 1.0f - 0.8f * a.blink;
        m.Box(hd, V(0.075f * s, 0.075f, 0.0f), V(0.07f, 0.07f * lid + 0.01f, 0.07f), gold ? gold : belly);
        if (a.blink < 0.6f) m.Tiny(hd, V(0.08f * s, 0.085f, 0.03f), V(0.04f, 0.04f, 0.02f), RGBA8(20, 18, 18), BOX_NONE);
    }
    // throat sac (croak)
    float puff = a.callAmt;
    m.Box(hd, V(0, -0.06f - 0.02f * puff, 0.04f), V(0.13f + 0.1f * puff, 0.06f + 0.12f * puff, 0.1f + 0.08f * puff), ShadeColor(belly, 1.0f + 0.1f * puff));
}

// ---------------------------------------------------------------------------------------------
// Birds (songbirds, gulls) / owl / bat / butterfly / dragonfly
// ---------------------------------------------------------------------------------------------
void BirdWing(MC& m, const Mat34& body, float side, float len, float chord, float angle, float fold, uint32_t col, uint32_t tip)
{
    // shoulder pivot; angle > 0 raises the wing tip. fold 1 = folded against the body.
    Mat34 sh = body * Mat34::Translate(V(0.075f * side, 0.03f, 0.04f));
    if (fold > 0.5f)
    {
        m.Box(sh, V(0.012f * side, -0.02f, -0.08f), V(0.03f, 0.1f, chord * 1.35f), col);
        m.Tiny(sh, V(0.014f * side, -0.03f, -0.17f - chord * 0.3f), V(0.028f, 0.06f, 0.1f), tip, BOX_NONE);
        return;
    }
    Mat34 w1 = sh * Mat34::RotateZ(side * angle);
    m.Box(w1, V(side * len * 0.25f, 0, 0), V(len * 0.5f, 0.018f, chord), col);
    Mat34 w2 = w1 * Mat34::Translate(V(side * len * 0.5f, 0, 0)) * Mat34::RotateZ(side * angle * 0.6f) * Mat34::RotateY(-side * 0.15f);
    m.Box(w2, V(side * len * 0.25f, 0, -0.01f), V(len * 0.5f, 0.014f, chord * 0.85f), tip);
}

void DrawBird(MC& m, bool gull)
{
    const WildAnimal& a = m.a;
    const Palette& p = m.p;
    const float t = m.t;
    const uint32_t back = p.c[0], belly = p.c[1], wingc = p.c[2], beak = p.c[3], headc = p.c[4] ? p.c[4] : p.c[0];
    const float k = gull ? 1.7f : 1.0f;
    const bool parrot = a.def && std::string(a.def->key) == "bird.parrot";
    const float airborne = a.air;
    const float tailLen = parrot ? 0.34f : 0.14f;
    float pitch = Lerp(0.5f + 0.1f * Sin(t * 1.7f) * (1 - airborne), -0.1f - 0.12f * a.flap, airborne) + a.bodyPitch;
    if (a.state == AState::Sleep) pitch = 0.2f;
    float hopY = airborne < 0.5f ? 0.07f * a.moveAmt * std::fabs(Sin(a.walkPhase)) : 0.0f;
    float y0 = Lerp(0.09f * k, 0.0f, airborne) + hopY;
    Mat34 root = m.root * Mat34::Scale(V(k, k, k));
    Mat34 body = root * Mat34::Translate(V(0, 0.1f + y0, 0)) * Mat34::RotateZ(a.bank) * Mat34::RotateX(pitch);
    float breathe = 1.0f + 0.04f * Sin(t * 5.0f);
    m.Box(body, V(0, 0, 0), V(0.14f, 0.12f * breathe, 0.22f), back);
    m.Box(body, V(0, -0.035f, 0.03f), V(0.12f, 0.06f, 0.17f), belly);
    // tail
    Mat34 tl = body * Mat34::Translate(V(0, 0.0f, -0.11f)) * Mat34::RotateX(0.25f - 0.3f * a.tailWag * Sin(t * 5.0f) + 0.2f * (1 - airborne));
    m.Box(tl, V(0, 0, -tailLen * 0.5f), V(0.09f, 0.02f, tailLen), wingc);
    // wings
    bool spread = airborne > 0.5f;
    float ang = spread ? (0.1f + 0.75f * a.flap * Sin(a.wingPhase) + 0.18f * (1 - a.flap)) : 0.0f;
    float wlen = gull ? 0.62f : 0.3f;
    for (int s = -1; s <= 1; s += 2) BirdWing(m, body, static_cast<float>(s), wlen, gull ? 0.17f : 0.13f, ang, spread ? 0.0f : 1.0f, wingc, gull ? p.c[5] : ShadeColor(wingc, 0.85f));
    // head
    Mat34 hd = body * Mat34::Translate(V(0, 0.06f, 0.1f)) * Mat34::RotateY(a.lookYaw) * Mat34::RotateX(-pitch * 0.8f + a.lookPitch + 0.15f * a.eatAmt);
    m.Box(hd, V(0, 0.015f, 0.02f), V(0.11f, 0.1f, 0.11f), headc);
    float open = 0.015f * a.callAmt;
    m.Box(hd, V(0, 0.0f + open, 0.1f), V(0.04f, 0.03f, parrot ? 0.07f : 0.065f), beak);
    m.Tiny(hd, V(0, -0.02f - open, 0.095f), V(0.03f, 0.015f, 0.05f), ShadeColor(beak, 0.85f), BOX_NONE);
    m.Eye(hd, V(0.056f, 0.03f, 0.04f), 0.03f, 1.0f);
    m.Eye(hd, V(-0.056f, 0.03f, 0.04f), 0.03f, -1.0f);
    if (a.def && std::string(a.def->key) == "bird.bluejay") m.Tiny(hd, V(0, 0.08f, -0.02f), V(0.05f, 0.06f, 0.06f), back, BOX_NONE); // crest
    // legs (perched / running)
    if (airborne < 0.5f)
        for (int s = -1; s <= 1; s += 2)
        {
            float sw = 0.5f * a.moveAmt * Sin(a.walkPhase + (s > 0 ? 0.0f : PI_));
            Mat34 lg = m.root * Mat34::Translate(V(0.03f * s * k, 0.095f * k, 0.0f)) * Mat34::RotateX(sw);
            m.Tiny(lg, V(0, -0.045f * k, 0), V(0.012f * k, 0.09f * k, 0.012f * k), ShadeColor(beak, 0.7f), BOX_NONE);
        }
}

void DrawOwl(MC& m)
{
    const WildAnimal& a = m.a;
    const Palette& p = m.p;
    const float t = m.t;
    const uint32_t back = p.c[0], belly = p.c[1], wingc = p.c[2], face = p.c[3], eyec = p.c[4];
    const float airborne = a.air;
    float pitch = Lerp(0.0f, -0.35f - 0.15f * a.flap, airborne);
    Mat34 body = m.root * Mat34::Translate(V(0, Lerp(0.0f, 0.3f, airborne) + 0.27f, 0)) * Mat34::RotateZ(a.bank) * Mat34::RotateX(pitch);
    float breathe = 1.0f + 0.03f * Sin(t * 2.0f);
    m.Box(body, V(0, 0, 0), V(0.3f, 0.36f * breathe, 0.25f), back);
    m.Box(body, V(0, -0.02f, 0.06f), V(0.22f, 0.3f, 0.12f), belly);
    for (int i = 0; i < 6 && m.lod == 0; ++i) // chest speckles
        m.Tiny(body, V((i % 3 - 1) * 0.07f, 0.08f - (i / 3) * 0.12f, 0.125f), V(0.035f, 0.045f, 0.01f), wingc, BOX_NONE);
    // tail
    Mat34 tl = body * Mat34::Translate(V(0, -0.14f, -0.1f)) * Mat34::RotateX(0.5f - 0.5f * airborne);
    m.Box(tl, V(0, -0.07f, 0), V(0.14f, 0.18f, 0.03f), wingc);
    // wings
    bool spread = airborne > 0.5f;
    float ang = spread ? 0.1f + 0.7f * a.flap * Sin(a.wingPhase) : 0.0f;
    for (int s = -1; s <= 1; s += 2)
    {
        float sd = static_cast<float>(s);
        if (!spread)
        {
            m.Box(body, V(0.16f * sd, -0.01f, -0.02f), V(0.05f, 0.3f, 0.2f), wingc);
            continue;
        }
        Mat34 sh = body * Mat34::Translate(V(0.14f * sd, 0.1f, 0.0f)) * Mat34::RotateZ(sd * ang);
        m.Box(sh, V(sd * 0.2f, 0, 0), V(0.4f, 0.02f, 0.26f), wingc);
        Mat34 w2 = sh * Mat34::Translate(V(sd * 0.4f, 0, 0)) * Mat34::RotateZ(sd * ang * 0.5f);
        m.Box(w2, V(sd * 0.15f, 0, -0.02f), V(0.3f, 0.015f, 0.22f), ShadeColor(wingc, 0.85f));
    }
    // head: turns far round (owls look backwards), big face disc and glowing eyes
    Mat34 hd = body * Mat34::Translate(V(0, 0.22f, 0.0f)) * Mat34::RotateY(a.lookYaw) * Mat34::RotateX(a.lookPitch - pitch * 0.8f);
    m.Box(hd, V(0, 0.0f, 0.02f), V(0.3f, 0.24f, 0.24f), back);
    m.Box(hd, V(0, -0.005f, 0.125f), V(0.26f, 0.2f, 0.02f), face);
    m.Tiny(hd, V(0, -0.04f, 0.145f), V(0.04f, 0.06f, 0.05f), RGBA8(230, 170, 70), BOX_NONE);
    for (int s = -1; s <= 1; s += 2)
    {
        float sd = static_cast<float>(s);
        m.Tiny(hd, V(0.075f * sd, 0.025f, 0.135f), V(0.095f, 0.095f, 0.02f), ShadeColor(wingc, 0.6f), BOX_NONE);
        float h = 0.075f * (1.0f - 0.95f * a.blink);
        RenderBox& e = PushBox(m.out, hd, V(0.075f * sd, 0.025f, 0.15f), V(0.075f, h, 0.02f), eyec, BOX_EMISSIVE | BOX_NO_SHADOW, m.fl);
        e.emissive = a.blink > 0.5f ? 0 : 150;
        if (a.blink < 0.5f) m.Tiny(hd, V(0.075f * sd, 0.025f, 0.162f), V(0.03f, 0.04f, 0.01f), RGBA8(10, 8, 8), BOX_NONE);
        Mat34 tuft = hd * Mat34::Translate(V(0.1f * sd, 0.12f, 0.0f)) * Mat34::RotateZ(-sd * 0.25f);
        m.Box(tuft, V(0, 0.03f, 0), V(0.055f, 0.1f, 0.05f), wingc);
    }
    if (airborne < 0.5f)
        for (int s = -1; s <= 1; s += 2) m.Tiny(m.root, V(0.06f * s, 0.04f, 0.02f), V(0.05f, 0.08f, 0.07f), RGBA8(210, 180, 120), BOX_NONE);
}

void DrawBat(MC& m)
{
    const WildAnimal& a = m.a;
    const Palette& p = m.p;
    const float t = m.t;
    const uint32_t fur = p.c[0], membrane = p.c[1], inner = p.c[2], eyec = p.c[3];
    const float hang = a.hanging ? 1.0f : 0.0f;
    // hanging: flip the model upside down around its centre (pos is the feet / claws at the ceiling)
    Mat34 root = m.root;
    if (a.hanging) root = m.root * Mat34::Translate(V(0, 0.2f, 0)) * Mat34::RotateZ(PI_);
    Mat34 body = root * Mat34::Translate(V(0, a.hanging ? 0.1f : 0.13f, 0)) * Mat34::RotateZ(a.bank) * Mat34::RotateX(a.bodyPitch);
    m.Box(body, V(0, 0, 0), V(0.12f, 0.12f, 0.16f), fur);
    for (int s = -1; s <= 1; s += 2)
    {
        float sd = static_cast<float>(s);
        float ang = hang > 0 ? 0.0f : 0.15f + 0.9f * a.flap * Sin(a.wingPhase + 0.0f);
        if (hang > 0)
        {
            // wings wrapped around the body like a cloak
            m.Box(body, V(0.075f * sd, 0, 0), V(0.035f, 0.13f, 0.18f), membrane);
            continue;
        }
        Mat34 sh = body * Mat34::Translate(V(0.06f * sd, 0.02f, 0.03f)) * Mat34::RotateZ(sd * ang);
        m.Box(sh, V(sd * 0.1f, 0, 0), V(0.2f, 0.012f, 0.05f), fur); // arm
        m.Box(sh, V(sd * 0.1f, 0, -0.07f), V(0.2f, 0.008f, 0.14f), membrane);
        Mat34 w2 = sh * Mat34::Translate(V(sd * 0.2f, 0, 0)) * Mat34::RotateZ(sd * ang * 0.8f - sd * 0.1f);
        m.Box(w2, V(sd * 0.12f, 0, 0.0f), V(0.24f, 0.012f, 0.04f), fur);
        m.Box(w2, V(sd * 0.12f, 0, -0.09f), V(0.24f, 0.008f, 0.17f), ShadeColor(membrane, 0.92f));
    }
    Mat34 hd = body * Mat34::Translate(V(0, 0.02f, 0.09f)) * Mat34::RotateY(a.lookYaw) * Mat34::RotateX(a.lookPitch);
    m.Box(hd, V(0, 0, 0.02f), V(0.1f, 0.09f, 0.09f), fur);
    m.Tiny(hd, V(0, -0.02f, 0.07f), V(0.05f, 0.04f, 0.03f), ShadeColor(fur, 0.7f), BOX_NONE);
    for (int s = -1; s <= 1; s += 2)
    {
        float sd = static_cast<float>(s);
        Mat34 ear = hd * Mat34::Translate(V(0.04f * sd, 0.05f, 0.0f)) * Mat34::RotateZ(-sd * 0.2f);
        m.Box(ear, V(0, 0.04f, 0), V(0.04f, 0.1f, 0.02f), fur);
        m.Tiny(ear, V(0, 0.04f, 0.01f), V(0.025f, 0.07f, 0.01f), inner, BOX_NONE);
        if (a.blink < 0.5f)
        {
            RenderBox& e = PushBox(m.out, hd, V(0.032f * sd, 0.015f, 0.065f), V(0.02f, 0.02f, 0.01f), eyec, BOX_EMISSIVE | BOX_NO_SHADOW, m.fl);
            e.emissive = 180;
        }
    }
    (void)t;
}

void DrawButterfly(MC& m)
{
    const WildAnimal& a = m.a;
    const Palette& p = m.p;
    const uint32_t wing = p.c[0], edge = p.c[1], spot = p.c[2], bodyc = p.c[3];
    const bool glow = p.c[4] != 0;
    const bool resting = a.state == AState::Rest;
    float flapSpeed = resting ? 1.0f : 1.0f;
    float ang = resting ? 1.25f + 0.12f * Sin(a.wingPhase * 0.2f) : 0.15f + 0.95f * (0.5f + 0.5f * Sin(a.wingPhase));
    (void)flapSpeed;
    Mat34 body = m.root * Mat34::Translate(V(0, 0.07f, 0)) * Mat34::RotateX(-0.3f * (1.0f - a.flap) + a.bodyPitch) * Mat34::RotateZ(a.bank);
    const uint8_t fl = BOX_NO_SHADOW | (glow ? BOX_EMISSIVE : 0);
    PushBox(m.out, body, V(0, 0, 0), V(0.035f, 0.035f, 0.15f), bodyc, BOX_NO_SHADOW, m.fl);
    PushBox(m.out, body, V(0, 0.01f, 0.1f), V(0.045f, 0.045f, 0.04f), bodyc, BOX_NO_SHADOW, m.fl);
    PushBox(m.out, body, V(0.025f, 0.04f, 0.14f), V(0.008f, 0.07f, 0.008f), bodyc, BOX_NO_SHADOW, m.fl);
    PushBox(m.out, body, V(-0.025f, 0.04f, 0.14f), V(0.008f, 0.07f, 0.008f), bodyc, BOX_NO_SHADOW, m.fl);
    for (int s = -1; s <= 1; s += 2)
    {
        float sd = static_cast<float>(s);
        Mat34 sh = body * Mat34::Translate(V(0.018f * sd, 0.012f, 0.0f)) * Mat34::RotateZ(sd * ang);
        RenderBox& w1 = PushBox(m.out, sh, V(sd * 0.095f, 0, 0.035f), V(0.19f, 0.01f, 0.14f), wing, fl, m.fl);
        RenderBox& w2 = PushBox(m.out, sh, V(sd * 0.075f, -0.002f, -0.075f), V(0.15f, 0.01f, 0.1f), ShadeColor(wing, 0.9f), fl, m.fl);
        PushBox(m.out, sh, V(sd * 0.15f, 0.0055f, 0.045f), V(0.07f, 0.004f, 0.1f), edge, fl, m.fl);
        PushBox(m.out, sh, V(sd * 0.11f, 0.0065f, 0.02f), V(0.035f, 0.004f, 0.035f), spot, fl, m.fl);
        if (glow) w1.emissive = w2.emissive = 70;
    }
}

void DrawDragonfly(MC& m)
{
    const WildAnimal& a = m.a;
    const Palette& p = m.p;
    const uint32_t bodyc = p.c[0], tailc = p.c[1], wingc = p.c[2], eyec = p.c[3];
    Mat34 body = m.root * Mat34::Translate(V(0, 0.08f, 0)) * Mat34::RotateX(a.bodyPitch) * Mat34::RotateZ(a.bank);
    const uint8_t fl = BOX_NO_SHADOW;
    PushBox(m.out, body, V(0, 0, 0.03f), V(0.05f, 0.05f, 0.1f), bodyc, fl, m.fl);
    PushBox(m.out, body, V(0, 0.005f, 0.1f), V(0.06f, 0.06f, 0.05f), eyec, fl, m.fl);
    for (int i = 0; i < 4; ++i)
        PushBox(m.out, body, V(0, 0, -0.07f - i * 0.065f), V(0.028f - i * 0.003f, 0.028f - i * 0.003f, 0.07f), (i & 1) ? tailc : bodyc, fl, m.fl);
    for (int s = -1; s <= 1; s += 2)
    {
        float sd = static_cast<float>(s);
        for (int r = 0; r < 2; ++r)
        {
            float flap = 0.18f * Sin(a.wingPhase * 1.0f + r * 1.6f);
            Mat34 sh = body * Mat34::Translate(V(0.02f * sd, 0.03f, 0.03f - r * 0.05f)) * Mat34::RotateZ(sd * flap) * Mat34::RotateY(-sd * (0.15f + 0.2f * r));
            PushBox(m.out, sh, V(sd * 0.1f, 0, 0), V(0.2f, 0.004f, 0.045f), wingc, fl, m.fl);
        }
    }
}
} // namespace

void DrawWildAnimal(const WildAnimal& a, std::vector<RenderBox>& out, int lod)
{
    if (!a.def) return;
    const Palette& pal = a.def->pal[a.variant < 3 ? a.variant : 0];
    Mat34 root = Mat34::Translate(a.pos) * Mat34::RotateY(a.yaw) * Mat34::Scale(V(a.scale, a.scale, a.scale));
    MC r{out, a, pal, a.Time(), a.hitFlash, lod, root};
    switch (a.def->model)
    {
    case Model::Deer: DrawDeer(r); break;
    case Model::Fox: DrawFox(r); break;
    case Model::Rabbit: DrawRabbit(r); break;
    case Model::Squirrel: DrawSquirrel(r); break;
    case Model::Bear: DrawBear(r); break;
    case Model::Koala: DrawKoala(r); break;
    case Model::Panda: DrawPanda(r); break;
    case Model::Penguin: DrawPenguin(r); break;
    case Model::Frog: DrawFrog(r); break;
    case Model::Songbird: DrawBird(r, false); break;
    case Model::Gull: DrawBird(r, true); break;
    case Model::Owl: DrawOwl(r); break;
    case Model::Bat: DrawBat(r); break;
    case Model::Butterfly: DrawButterfly(r); break;
    case Model::Dragonfly: DrawDragonfly(r); break;
    }
}
} // namespace wildlife
