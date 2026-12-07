#include <algorithm>
#include <cmath>

#include "game/Rig.h"
#include "game/village/Villager.h"

// ---------------------------------------------------------------------------------------------
// Chibi villager rig: big head on a short body, blinking glinting eyes, blush, a talking mouth, hair styles,
// hats and themed outfits. Poses blend walk / idle / talk / wave / work / sit / sleep / umbrella / lantern.
// ---------------------------------------------------------------------------------------------
namespace village
{
namespace
{
constexpr float PI = 3.14159265f;
constexpr uint32_t kWhite = RGBA8(250, 248, 242);
constexpr uint32_t kDark = RGBA8(52, 40, 40);

struct VB
{
    std::vector<RenderBox>& out;
    uint8_t flags;
    float flash;
    RenderBox& Box(const Mat34& m, const Vec3& c, const Vec3& s, uint32_t col, uint8_t extra = 0)
    {
        return PushBox(out, m, c, s, col, static_cast<uint8_t>(flags | extra), flash);
    }
    Mat34 Limb(const Mat34& m, const Vec3& pivot, const Vec3& size, float rx, uint32_t col, float rz = 0.0f,
               uint8_t extra = 0)
    {
        return PushLimb(out, m, pivot, size, rx, col, static_cast<uint8_t>(flags | extra), flash, rz);
    }
    void Glow(const Mat34& m, const Vec3& c, const Vec3& s, uint32_t col, uint8_t strength)
    {
        RenderBox& b = Box(m, c, s, col, BOX_EMISSIVE | BOX_NO_SHADOW);
        b.emissive = strength;
    }
};

uint32_t Mix(uint32_t a, uint32_t b, float t)
{
    auto ch = [&](int sh) {
        const float x = static_cast<float>((a >> sh) & 255u), y = static_cast<float>((b >> sh) & 255u);
        return static_cast<uint32_t>(x + (y - x) * t + 0.5f) << sh;
    };
    return ch(0) | ch(8) | ch(16) | 0xFF000000u;
}

bool HatCoversTop(Hat h)
{
    switch (h)
    {
    case Hat::None:
    case Hat::Kanzashi:
    case Hat::LeafCrown:
    case Hat::FlowerCrown:
    case Hat::Earmuffs:
    case Hat::Bandana: return false;
    default: return true;
    }
}

float HatHeight(Hat h)
{
    switch (h)
    {
    case Hat::TopHat: return 0.36f;
    case Hat::ChefHat: return 0.32f;
    case Hat::Mushroom: return 0.22f;
    case Hat::Straw:
    case Hat::RainHat:
    case Hat::Explorer: return 0.14f;
    default: return 0.06f;
    }
}

void DrawHair(VB& b, const Mat34& head, const Look& L, float t, float sway, int lod)
{
    const uint32_t hc = L.hair, hd = ShadeColor(L.hair, 0.84f);
    const bool hood = L.hatKind == Hat::Hood;
    const bool wrap = L.hatKind == Hat::Headwrap;
    HairStyle st = L.hairStyle;
    if (HatCoversTop(L.hatKind) && (st == HairStyle::Buns || st == HairStyle::Spiky)) st = HairStyle::Short;

    // Fringe (always visible, even under hoods): a straight cut with a side swoop.
    b.Box(head, {0.02f, 0.415f, 0.232f}, {0.5f, 0.085f, 0.06f}, hc);
    if (lod == 0) b.Box(head, {-0.16f, 0.37f, 0.236f}, {0.15f, 0.07f, 0.05f}, hc, BOX_NO_SHADOW);
    if (hood || wrap) return;

    b.Box(head, {0.0f, 0.47f, -0.01f}, {0.57f, 0.12f, 0.52f}, hc);   // cap
    b.Box(head, {0.0f, 0.3f, -0.226f}, {0.57f, 0.38f, 0.08f}, hd);   // back
    const bool longSides = st == HairStyle::Bob || st == HairStyle::Long;
    for (float sx : {-1.0f, 1.0f})
        b.Box(head, {sx * 0.276f, longSides ? 0.26f : 0.35f, -0.04f}, {0.05f, longSides ? 0.4f : 0.24f, 0.42f}, hc);

    switch (st)
    {
    case HairStyle::Bob: b.Box(head, {0.0f, 0.2f, -0.23f}, {0.58f, 0.2f, 0.09f}, hd); break;
    case HairStyle::Long:
    {
        Mat34 m = head * Mat34::Translate({0.0f, 0.36f, -0.24f}) * Mat34::RotateX(0.08f + sway * 0.5f);
        b.Box(m, {0.0f, -0.3f, 0.0f}, {0.55f, 0.66f, 0.09f}, hd);
        break;
    }
    case HairStyle::Buns:
        for (float sx : {-1.0f, 1.0f}) b.Box(head, {sx * 0.18f, 0.57f, -0.06f}, {0.17f, 0.17f, 0.17f}, hc);
        break;
    case HairStyle::Ponytail:
        b.Box(head, {0.0f, 0.38f, -0.275f}, {0.1f, 0.08f, 0.06f}, L.hat2, BOX_NO_SHADOW);
        b.Limb(head, {0.0f, 0.38f, -0.29f}, {0.12f, 0.34f, 0.1f}, 0.32f + sway, hc);
        break;
    case HairStyle::Spiky:
        for (int i = 0; i < 4; ++i)
        {
            const float a = static_cast<float>(i) * 1.57f + 0.4f;
            Mat34 m = head * Mat34::Translate({std::sin(a) * 0.14f, 0.53f, std::cos(a) * 0.12f - 0.02f}) *
                      Mat34::RotateY(a) * Mat34::RotateX(0.5f);
            b.Box(m, {0.0f, 0.04f, 0.0f}, {0.12f, 0.16f, 0.12f}, hc);
        }
        break;
    case HairStyle::Braids:
        for (float sx : {-1.0f, 1.0f})
        {
            Mat34 e = b.Limb(head, {sx * 0.24f, 0.2f, -0.1f}, {0.08f, 0.36f, 0.08f}, 0.15f + sway * 0.6f, hc);
            b.Box(e, {0.0f, 0.03f, 0.0f}, {0.1f, 0.05f, 0.1f}, L.hat2, BOX_NO_SHADOW);
        }
        break;
    default: break;
    }
    (void)t;
}

void DrawHat(VB& b, const Mat34& head, const Look& L, float t, float sway, int lod)
{
    const uint32_t h = L.hat, h2 = L.hat2;
    switch (L.hatKind)
    {
    case Hat::Straw:
        b.Box(head, {0.0f, 0.53f, 0.0f}, {0.86f, 0.035f, 0.82f}, h);
        b.Box(head, {0.0f, 0.62f, -0.01f}, {0.5f, 0.16f, 0.48f}, h);
        b.Box(head, {0.0f, 0.565f, -0.01f}, {0.52f, 0.05f, 0.5f}, h2);
        break;
    case Hat::Beanie:
        b.Box(head, {0.0f, 0.5f, -0.01f}, {0.6f, 0.2f, 0.55f}, h);
        b.Box(head, {0.0f, 0.43f, 0.0f}, {0.61f, 0.07f, 0.56f}, h2);
        b.Box(head, {0.0f, 0.64f, -0.02f}, {0.14f, 0.14f, 0.14f}, h2);
        break;
    case Hat::Hood:
        b.Box(head, {0.0f, 0.545f, -0.02f}, {0.64f, 0.1f, 0.58f}, h);
        b.Box(head, {0.0f, 0.27f, -0.29f}, {0.64f, 0.56f, 0.07f}, h);
        for (float sx : {-1.0f, 1.0f})
        {
            b.Box(head, {sx * 0.31f, 0.27f, -0.02f}, {0.06f, 0.56f, 0.56f}, h);
            b.Box(head, {sx * 0.32f, 0.26f, 0.265f}, {0.09f, 0.56f, 0.08f}, h2);
        }
        b.Box(head, {0.0f, 0.53f, 0.265f}, {0.72f, 0.1f, 0.08f}, h2);
        break;
    case Hat::Earmuffs:
        b.Box(head, {0.0f, 0.55f, 0.0f}, {0.62f, 0.05f, 0.08f}, ShadeColor(h, 0.6f));
        for (float sx : {-1.0f, 1.0f})
        {
            b.Box(head, {sx * 0.31f, 0.42f, 0.0f}, {0.04f, 0.22f, 0.06f}, ShadeColor(h, 0.6f));
            b.Box(head, {sx * 0.31f, 0.22f, 0.0f}, {0.11f, 0.18f, 0.18f}, h);
        }
        break;
    case Hat::Headwrap:
        b.Box(head, {0.0f, 0.47f, -0.01f}, {0.6f, 0.2f, 0.56f}, h);
        b.Box(head, {0.0f, 0.58f, 0.05f}, {0.3f, 0.09f, 0.36f}, ShadeColor(h, 1.08f));
        b.Box(head, {0.0f, 0.44f, 0.0f}, {0.61f, 0.05f, 0.57f}, h2);
        b.Limb(head, {0.0f, 0.42f, -0.29f}, {0.18f, 0.32f, 0.04f}, 0.25f + sway, h);
        for (float sx : {-1.0f, 1.0f}) b.Box(head, {sx * 0.29f, 0.25f, -0.05f}, {0.05f, 0.3f, 0.36f}, h);
        break;
    case Hat::SunHat:
        b.Box(head, {0.0f, 0.53f, 0.0f}, {1.0f, 0.03f, 0.96f}, h);
        b.Box(head, {0.0f, 0.6f, -0.01f}, {0.48f, 0.13f, 0.46f}, h);
        b.Box(head, {0.0f, 0.56f, -0.01f}, {0.5f, 0.05f, 0.48f}, h2);
        if (lod == 0)
        {
            b.Box(head, {0.21f, 0.59f, 0.21f}, {0.11f, 0.11f, 0.11f}, ShadeColor(h2, 1.15f), BOX_NO_SHADOW);
            b.Box(head, {0.21f, 0.6f, 0.24f}, {0.05f, 0.05f, 0.08f}, RGBA8(252, 220, 90), BOX_NO_SHADOW);
        }
        break;
    case Hat::LeafCrown:
    case Hat::FlowerCrown:
    {
        const bool flowers = L.hatKind == Hat::FlowerCrown;
        const int n = 9;
        for (int i = 0; i < n; ++i)
        {
            const float a = static_cast<float>(i) * (2.0f * PI / static_cast<float>(n));
            Mat34 m = head * Mat34::Translate({std::sin(a) * 0.285f, 0.49f, std::cos(a) * 0.26f - 0.01f}) * Mat34::RotateY(a);
            if (flowers)
            {
                const uint32_t c = i % 3 == 0 ? h : i % 3 == 1 ? h2 : kWhite;
                b.Box(m, {0.0f, 0.0f, 0.0f}, {0.1f, 0.1f, 0.1f}, c, BOX_NO_SHADOW);
                if (lod == 0) b.Box(m, {0.0f, 0.0f, 0.04f}, {0.04f, 0.04f, 0.04f}, RGBA8(252, 214, 80), BOX_NO_SHADOW);
            }
            else
            {
                b.Box(m * Mat34::RotateX(-0.5f + 0.2f * static_cast<float>(i & 1)), {0.0f, 0.04f, 0.0f},
                      {0.15f, 0.04f, 0.12f}, i % 2 ? h : ShadeColor(h, 0.82f), BOX_NO_SHADOW);
                if (i % 4 == 0) b.Box(m, {0.0f, 0.02f, 0.06f}, {0.06f, 0.06f, 0.06f}, h2, BOX_NO_SHADOW);
            }
        }
        break;
    }
    case Hat::RainHat:
        b.Box(head, {0.0f, 0.6f, -0.02f}, {0.5f, 0.17f, 0.48f}, h);
        b.Box(head, {0.0f, 0.52f, 0.02f}, {0.74f, 0.04f, 0.72f}, h);
        b.Box(head * Mat34::Translate({0.0f, 0.5f, -0.36f}) * Mat34::RotateX(-0.35f), {0.0f, 0.0f, 0.0f},
              {0.72f, 0.035f, 0.18f}, ShadeColor(h, 0.95f));
        break;
    case Hat::Beret:
    {
        Mat34 m = head * Mat34::Translate({-0.03f, 0.55f, -0.02f}) * Mat34::RotateZ(0.2f);
        b.Box(m, {0.0f, 0.0f, 0.0f}, {0.64f, 0.09f, 0.58f}, h);
        b.Box(m, {0.0f, 0.07f, 0.0f}, {0.05f, 0.06f, 0.05f}, ShadeColor(h, 0.8f), BOX_NO_SHADOW);
        break;
    }
    case Hat::Mushroom:
        b.Box(head, {0.0f, 0.5f, 0.0f}, {0.74f, 0.03f, 0.7f}, RGBA8(240, 226, 200));
        b.Box(head, {0.0f, 0.6f, 0.0f}, {0.84f, 0.18f, 0.8f}, h);
        b.Box(head, {0.0f, 0.72f, 0.0f}, {0.56f, 0.08f, 0.54f}, h);
        if (lod <= 1)
        {
            b.Box(head, {0.16f, 0.765f, 0.1f}, {0.12f, 0.02f, 0.12f}, h2, BOX_NO_SHADOW);
            b.Box(head, {-0.14f, 0.765f, -0.12f}, {0.1f, 0.02f, 0.1f}, h2, BOX_NO_SHADOW);
            b.Box(head, {0.0f, 0.62f, 0.405f}, {0.12f, 0.1f, 0.02f}, h2, BOX_NO_SHADOW);
            b.Box(head, {-0.425f, 0.6f, 0.08f}, {0.02f, 0.1f, 0.12f}, h2, BOX_NO_SHADOW);
            b.Box(head, {0.425f, 0.62f, -0.12f}, {0.02f, 0.08f, 0.1f}, h2, BOX_NO_SHADOW);
        }
        break;
    case Hat::TopHat:
    {
        Mat34 m = head * Mat34::Translate({0.0f, 0.53f, 0.0f}) * Mat34::RotateZ(-0.06f);
        b.Box(m, {0.0f, 0.0f, 0.0f}, {0.66f, 0.035f, 0.62f}, h);
        b.Box(m, {0.0f, 0.2f, 0.0f}, {0.42f, 0.38f, 0.4f}, h);
        b.Box(m, {0.0f, 0.055f, 0.0f}, {0.43f, 0.07f, 0.41f}, h2);
        break;
    }
    case Hat::Kanzashi:
    {
        Mat34 m = head * Mat34::Translate({0.18f, 0.6f, -0.06f}) * Mat34::RotateZ(0.7f);
        b.Box(m, {0.0f, 0.0f, 0.0f}, {0.3f, 0.025f, 0.025f}, h, BOX_NO_SHADOW);
        b.Box(head, {0.3f, 0.66f, -0.06f}, {0.08f, 0.08f, 0.08f}, h2, BOX_NO_SHADOW);
        b.Box(head, {0.24f, 0.7f, -0.02f}, {0.06f, 0.06f, 0.06f}, kWhite, BOX_NO_SHADOW);
        if (lod == 0)
        {
            for (int i = 0; i < 3; ++i)
            {
                const float fi = static_cast<float>(i);
                Mat34 d = head * Mat34::Translate({0.27f + fi * 0.03f, 0.62f, -0.02f - fi * 0.03f}) *
                          Mat34::RotateZ(std::sin(t * 2.2f + fi) * 0.15f + sway * 0.5f);
                b.Box(d, {0.0f, -0.07f - fi * 0.02f, 0.0f}, {0.012f, 0.14f + fi * 0.04f, 0.012f}, h, BOX_NO_SHADOW);
                b.Box(d, {0.0f, -0.15f - fi * 0.04f, 0.0f}, {0.035f, 0.035f, 0.035f}, h2, BOX_NO_SHADOW);
            }
        }
        break;
    }
    case Hat::Explorer:
        b.Box(head, {0.0f, 0.58f, -0.01f}, {0.58f, 0.18f, 0.56f}, h);
        b.Box(head, {0.0f, 0.52f, 0.0f}, {0.76f, 0.035f, 0.74f}, ShadeColor(h, 0.92f));
        b.Box(head, {0.0f, 0.545f, -0.01f}, {0.6f, 0.04f, 0.58f}, h2);
        break;
    case Hat::Bandana:
        b.Box(head, {0.0f, 0.47f, -0.01f}, {0.6f, 0.11f, 0.56f}, h);
        b.Box(head, {0.0f, 0.43f, -0.3f}, {0.1f, 0.08f, 0.06f}, ShadeColor(h, 0.85f));
        for (float sx : {-1.0f, 1.0f})
            b.Limb(head, {sx * 0.04f, 0.42f, -0.31f}, {0.05f, 0.14f, 0.03f}, 0.3f + sway, h, sx * 0.3f);
        break;
    case Hat::Cap:
        b.Box(head, {0.0f, 0.52f, -0.02f}, {0.58f, 0.14f, 0.54f}, h);
        b.Box(head, {0.0f, 0.47f, 0.32f}, {0.44f, 0.035f, 0.2f}, h2);
        b.Box(head, {0.0f, 0.6f, -0.02f}, {0.06f, 0.03f, 0.06f}, h2, BOX_NO_SHADOW);
        break;
    case Hat::ChefHat:
        b.Box(head, {0.0f, 0.52f, 0.0f}, {0.54f, 0.1f, 0.5f}, kWhite);
        b.Box(head, {0.0f, 0.69f, 0.0f}, {0.64f, 0.24f, 0.6f}, kWhite);
        b.Box(head, {0.0f, 0.82f, 0.0f}, {0.48f, 0.08f, 0.44f}, kWhite);
        break;
    default: break;
    }
}

void DrawFace(VB& b, const Villager& v, const Mat34& head, int lod)
{
    const Look& L = v.look;
    const float open = std::clamp(v.blink, 0.0f, 1.0f) * (L.sleepyEyes ? 0.62f : 1.0f);
    const uint32_t eyeCol = L.eye;
    const uint8_t ns = BOX_NO_SHADOW;
    for (float sx : {-1.0f, 1.0f})
    {
        const float x = sx * 0.105f;
        if (v.happy > 0.35f && v.lieAmt < 0.5f)
        {
            // ^ ^ happy eyes
            for (float k : {-1.0f, 1.0f})
            {
                Mat34 m = head * Mat34::Translate({x + k * 0.022f, 0.222f, 0.247f}) * Mat34::RotateZ(-k * 0.65f);
                b.Box(m, {0.0f, 0.0f, 0.0f}, {0.055f, 0.022f, 0.02f}, eyeCol, ns);
            }
        }
        else if (open < 0.22f)
            b.Box(head, {x, 0.2f, 0.247f}, {0.085f, 0.02f, 0.02f}, eyeCol, ns);
        else
        {
            const float eh = 0.105f * open;
            const float ey = L.sleepyEyes ? 0.2f : 0.215f;
            b.Box(head, {x, ey, 0.246f}, {0.075f, eh, 0.02f}, eyeCol, ns);
            if (lod == 0 && open > 0.5f)
                b.Glow(head, {x - sx * 0.012f + 0.008f, ey + eh * 0.25f, 0.257f}, {0.03f, 0.03f, 0.012f}, kWhite, 110);
            if (L.sleepyEyes && lod == 0)
                b.Box(head, {x, ey + eh * 0.5f + 0.01f, 0.25f}, {0.085f, 0.02f, 0.02f}, ShadeColor(L.skin, 0.88f), ns);
        }
        if (lod == 0)
        {
            if ((L.extras & EX_BLUSH) || v.happy > 0.3f)
                b.Box(head, {sx * 0.172f, 0.135f, 0.244f}, {0.075f, 0.035f, 0.012f}, RGBA8(250, 152, 160), ns);
            if (L.extras & EX_FRECKLES)
            {
                b.Box(head, {sx * 0.15f, 0.15f, 0.245f}, {0.022f, 0.022f, 0.012f}, RGBA8(196, 126, 92), ns);
                b.Box(head, {sx * 0.19f, 0.13f, 0.245f}, {0.022f, 0.022f, 0.012f}, RGBA8(196, 126, 92), ns);
            }
            if (L.brows || v.sulk > 0.3f)
            {
                Mat34 m = head * Mat34::Translate({sx * 0.105f, 0.29f, 0.248f}) * Mat34::RotateZ(sx * 0.32f);
                b.Box(m, {0.0f, 0.0f, 0.0f}, {0.09f, 0.024f, 0.015f}, ShadeColor(L.hair, 0.7f), ns);
            }
        }
        if ((L.extras & EX_GLASSES) && lod <= 1)
        {
            const uint32_t fr = RGBA8(70, 50, 40);
            b.Box(head, {x, 0.285f, 0.255f}, {0.13f, 0.018f, 0.012f}, fr, ns);
            b.Box(head, {x, 0.145f, 0.255f}, {0.13f, 0.018f, 0.012f}, fr, ns);
            b.Box(head, {x + sx * 0.065f, 0.215f, 0.255f}, {0.018f, 0.15f, 0.012f}, fr, ns);
            b.Box(head, {x - sx * 0.065f, 0.215f, 0.255f}, {0.018f, 0.15f, 0.012f}, fr, ns);
        }
    }
    if ((L.extras & EX_GLASSES) && lod <= 1) b.Box(head, {0.0f, 0.23f, 0.255f}, {0.08f, 0.018f, 0.012f}, RGBA8(70, 50, 40), ns);
    if (lod >= 2) return;

    // Nose + mouth.
    b.Box(head, {0.0f, 0.152f, 0.254f}, {0.045f, 0.035f, 0.03f}, ShadeColor(L.skin, 0.92f), ns);
    const uint32_t lip = RGBA8(150, 66, 70);
    if (v.mouth > 0.06f)
        b.Box(head, {0.0f, 0.095f, 0.246f}, {0.075f, 0.022f + 0.055f * v.mouth, 0.015f}, RGBA8(112, 40, 50), ns);
    else if (v.sulk > 0.3f)
    {
        b.Box(head, {0.0f, 0.1f, 0.246f}, {0.06f, 0.016f, 0.012f}, lip, ns);
        for (float sx : {-1.0f, 1.0f}) b.Box(head, {sx * 0.035f, 0.09f, 0.246f}, {0.02f, 0.016f, 0.012f}, lip, ns);
    }
    else if (v.personality == Personality::Grumpy && v.happy < 0.3f)
        b.Box(head, {0.0f, 0.1f, 0.246f}, {0.07f, 0.016f, 0.012f}, lip, ns);
    else
    {
        b.Box(head, {0.0f, 0.098f, 0.246f}, {0.05f, 0.018f, 0.012f}, lip, ns);
        if (lod == 0)
            for (float sx : {-1.0f, 1.0f}) b.Box(head, {sx * 0.033f, 0.108f, 0.246f}, {0.02f, 0.018f, 0.012f}, lip, ns);
    }
    if (L.extras & EX_MUSTACHE)
    {
        b.Box(head, {0.0f, 0.125f, 0.258f}, {0.17f, 0.045f, 0.03f}, ShadeColor(L.hair, 0.9f), ns);
        if (lod == 0)
            for (float sx : {-1.0f, 1.0f})
                b.Box(head, {sx * 0.1f, 0.145f, 0.256f}, {0.045f, 0.04f, 0.03f}, ShadeColor(L.hair, 0.9f), ns);
    }
}

void DrawProp(VB& b, const Mat34& hand, WorkProp p, const Look& L)
{
    const uint8_t ns = BOX_NO_SHADOW;
    switch (p)
    {
    case WorkProp::Hammer:
        b.Box(hand, {0.0f, -0.03f, 0.12f}, {0.045f, 0.045f, 0.28f}, RGBA8(150, 104, 64), ns);
        b.Box(hand, {0.0f, -0.03f, 0.27f}, {0.18f, 0.09f, 0.09f}, RGBA8(120, 124, 136));
        break;
    case WorkProp::Cup:
        b.Box(hand, {0.0f, -0.07f, 0.05f}, {0.08f, 0.1f, 0.08f}, kWhite, ns);
        b.Box(hand, {0.0f, -0.025f, 0.05f}, {0.065f, 0.012f, 0.065f}, RGBA8(120, 74, 44), ns);
        break;
    case WorkProp::Book:
        b.Box(hand, {0.0f, -0.05f, 0.09f}, {0.22f, 0.025f, 0.17f}, RGBA8(140, 60, 60), ns);
        b.Box(hand, {0.0f, -0.035f, 0.09f}, {0.2f, 0.02f, 0.15f}, RGBA8(246, 236, 210), ns);
        break;
    case WorkProp::Clipboard:
        b.Box(hand, {0.0f, -0.05f, 0.09f}, {0.17f, 0.02f, 0.22f}, RGBA8(150, 104, 64), ns);
        b.Box(hand, {0.0f, -0.037f, 0.08f}, {0.14f, 0.01f, 0.17f}, kWhite, ns);
        break;
    case WorkProp::Fish:
        b.Box(hand, {0.0f, -0.06f, 0.1f}, {0.06f, 0.1f, 0.22f}, RGBA8(236, 140, 80), ns);
        b.Box(hand, {0.0f, -0.06f, 0.24f}, {0.03f, 0.12f, 0.06f}, RGBA8(220, 110, 70), ns);
        break;
    case WorkProp::Yarn:
        b.Box(hand, {0.0f, -0.07f, 0.06f}, {0.12f, 0.12f, 0.12f}, RGBA8(240, 150, 180), ns);
        b.Box(hand, {0.04f, -0.03f, 0.1f}, {0.015f, 0.015f, 0.2f}, RGBA8(200, 170, 120), ns);
        break;
    case WorkProp::WateringCan:
        b.Box(hand, {0.0f, -0.1f, 0.08f}, {0.12f, 0.12f, 0.16f}, RGBA8(90, 170, 180));
        b.Box(hand, {0.0f, -0.08f, 0.21f}, {0.03f, 0.03f, 0.12f}, RGBA8(90, 170, 180), ns);
        break;
    case WorkProp::Snack:
        b.Box(hand, {0.0f, -0.05f, 0.06f}, {0.1f, 0.08f, 0.05f}, kWhite, ns);
        b.Box(hand, {0.0f, -0.07f, 0.06f}, {0.105f, 0.03f, 0.055f}, RGBA8(40, 60, 44), ns);
        break;
    default: (void)L; break;
    }
}
} // namespace

void DrawVillager(const Villager& v, RenderList& rl, int lod, float lanternGlow)
{
    const Look& L = v.look;
    const float t = v.age + static_cast<float>(v.npc) * 1.37f;
    const float w = L.width;
    const uint8_t base = static_cast<uint8_t>((v.highlighted ? BOX_OUTLINE : 0) | (lod >= 2 ? BOX_NO_SHADOW : 0));
    VB b{rl.boxes, base, v.hitFlash};
    const uint8_t ns = BOX_NO_SHADOW;

    const float sit = v.sitAmt, lie = v.lieAmt;
    const float upright = 1.0f - std::max(sit, lie);
    const float swing = std::sin(v.walkPhase) * 0.72f * v.moveAmt * upright;
    const float bob = std::fabs(std::sin(v.walkPhase)) * 0.05f * v.moveAmt + v.hop;
    const float breathe = std::sin(t * 2.1f) * 0.012f;
    const float sway = std::sin(v.walkPhase) * 0.15f * v.moveAmt + std::sin(t * 1.3f) * 0.04f;

    // ---- root: standing / sitting / lying ----
    Mat34 root = Mat34::Translate(v.pos) * Mat34::RotateY(v.yaw);
    if (lie > 0.001f)
    {
        const float sl = 1.0f - 0.25f * lie;
        root = root * Mat34::Translate({0.0f, lie * 0.34f * L.scale * sl, lie * 0.55f * L.scale * sl}) *
               Mat34::RotateX(-PI * 0.5f * lie) * Mat34::Scale({sl, sl, sl});
    }
    root = root * Mat34::Scale({L.scale, L.scale, L.scale});
    const float lean = 0.06f * v.moveAmt + 0.16f * v.farmAmt - 0.25f * v.flinch + 0.08f * v.sulk;
    Mat34 body = root * Mat34::Translate({0.0f, bob - sit * 0.36f, 0.0f});
    Mat34 torsoF = body * Mat34::Translate({0.0f, 0.42f, 0.0f}) * Mat34::RotateX(lean) * Mat34::Translate({0.0f, -0.42f, 0.0f});

    const Outfit o = L.outfit;
    const bool robe = o == Outfit::Kimono || o == Outfit::DesertWrap;
    const bool dress = !robe && (L.extras & EX_DRESS);
    const bool shorts = o == Outfit::Beach || o == Outfit::Jungle;
    const bool overalls = !dress && (o == Outfit::Swamp || o == Outfit::Meadow);

    // ---- legs ----
    const float kick = std::sin(t * 2.3f) * 0.16f * sit;
    const float legSit = -1.45f * sit;
    const uint32_t legCol = shorts ? L.skin : L.bottom;
    for (float sx : {-1.0f, 1.0f})
    {
        const float rx = sx * swing + legSit + sx * kick;
        const Vec3 pivot{sx * 0.085f * w, 0.42f, 0.0f};
        Mat34 foot = b.Limb(body, pivot, {0.125f, 0.34f, 0.14f}, rx, legCol);
        if (shorts) b.Limb(body, pivot, {0.135f, 0.17f, 0.15f}, rx, L.bottom);
        if (o == Outfit::Swamp || o == Outfit::Parka)
            b.Box(foot, {0.0f, 0.07f, 0.015f}, {0.145f, 0.15f, 0.18f}, L.shoes);
        else
            b.Box(foot, {0.0f, 0.035f, 0.025f}, {0.14f, 0.075f, 0.19f}, L.shoes);
    }

    // ---- hips, torso, skirts ----
    b.Box(torsoF, {0.0f, 0.44f, 0.0f}, {0.3f * w, 0.1f, 0.2f}, overalls ? L.bottom : (robe ? L.top : L.bottom));
    const float torsoW = (o == Outfit::Parka ? 0.38f : 0.34f) * w;
    b.Box(torsoF, {0.0f, 0.62f, 0.0f}, {torsoW, 0.32f + breathe, o == Outfit::Parka ? 0.25f : 0.22f}, L.top);
    if (robe || dress)
    {
        const uint32_t sc = robe ? ShadeColor(L.top, 0.94f) : ShadeColor(L.top, 0.9f);
        if (sit > 0.5f)
            b.Box(torsoF, {0.0f, 0.43f, 0.12f}, {0.4f * w, 0.12f, 0.36f}, sc);
        else if (robe)
            b.Box(torsoF, {0.0f, 0.27f, 0.0f}, {0.38f * w, 0.4f, 0.27f + 0.06f * v.moveAmt}, sc);
        else
            b.Box(torsoF, {0.0f, 0.38f, 0.0f}, {0.42f * w, 0.22f, 0.3f}, sc);
    }

    // ---- outfit details (lod 0/1) ----
    if (lod <= 1)
    {
        const float fz = (o == Outfit::Parka ? 0.125f : 0.11f) + 0.004f;
        switch (o)
        {
        case Outfit::Kimono:
            b.Box(torsoF, {0.0f, 0.53f, 0.0f}, {torsoW + 0.02f, 0.09f, 0.235f}, L.top2);
            for (float sx : {-1.0f, 1.0f})
                b.Box(torsoF * Mat34::Translate({sx * 0.045f, 0.68f, fz}) * Mat34::RotateZ(sx * 0.55f), {0.0f, 0.0f, 0.0f},
                      {0.03f, 0.2f, 0.012f}, kWhite, ns);
            if (lod == 0) b.Box(torsoF, {0.0f, 0.55f, -0.135f}, {0.18f, 0.12f, 0.06f}, L.top2);
            break;
        case Outfit::Parka:
            b.Box(torsoF, {0.0f, 0.79f, 0.0f}, {torsoW + 0.04f, 0.08f, 0.29f}, L.top2);
            b.Box(torsoF, {0.0f, 0.6f, fz}, {0.025f, 0.28f, 0.012f}, ShadeColor(L.top, 0.75f), ns);
            b.Box(torsoF, {0.0f, 0.47f, 0.0f}, {torsoW + 0.02f, 0.05f, 0.27f}, L.top2);
            break;
        case Outfit::DesertWrap:
            b.Box(torsoF, {0.0f, 0.5f, 0.0f}, {torsoW + 0.02f, 0.06f, 0.235f}, L.top2);
            break;
        case Outfit::Jungle:
            for (float sx : {-1.0f, 1.0f}) b.Box(torsoF, {sx * 0.1f * w, 0.63f, fz}, {0.1f, 0.28f, 0.014f}, L.top2, ns);
            break;
        case Outfit::Forest:
            b.Box(torsoF, {0.0f, 0.49f, 0.0f}, {torsoW + 0.02f, 0.05f, 0.235f}, RGBA8(110, 76, 50));
            if (lod == 0) b.Box(torsoF, {0.0f, 0.49f, fz + 0.005f}, {0.06f, 0.05f, 0.012f}, RGBA8(230, 190, 90), ns);
            break;
        case Outfit::Beach:
            if (lod == 0)
                for (int i = 0; i < 3; ++i)
                    b.Box(torsoF, {-0.09f + 0.09f * static_cast<float>(i), 0.58f + 0.06f * static_cast<float>(i & 1), fz},
                          {0.05f, 0.05f, 0.012f}, L.top2, ns);
            break;
        default: break;
        }
        if (overalls)
        {
            b.Box(torsoF, {0.0f, 0.6f, fz}, {0.22f * w, 0.18f, 0.012f}, L.bottom, ns);
            for (float sx : {-1.0f, 1.0f}) b.Box(torsoF, {sx * 0.09f * w, 0.72f, fz}, {0.04f, 0.1f, 0.012f}, L.bottom, ns);
        }
        if (L.extras & (EX_APRON | EX_LEATHER))
        {
            const uint32_t ac = (L.extras & EX_LEATHER) ? RGBA8(122, 80, 50) : kWhite;
            b.Box(torsoF, {0.0f, 0.5f, fz + 0.006f}, {0.27f * w, 0.36f, 0.014f}, ac, ns);
            b.Box(torsoF, {0.0f, 0.75f, fz + 0.006f}, {0.2f, 0.04f, 0.014f}, ac, ns);
            if (lod == 0 && !(L.extras & EX_LEATHER))
                b.Box(torsoF, {0.0f, 0.45f, fz + 0.014f}, {0.12f, 0.08f, 0.01f}, ShadeColor(L.top, 1.0f), ns);
        }
        if (L.extras & EX_SASH)
            b.Box(torsoF * Mat34::Translate({0.0f, 0.62f, 0.0f}) * Mat34::RotateZ(0.72f), {0.0f, 0.0f, 0.0f},
                  {0.07f, 0.44f, (o == Outfit::Parka ? 0.25f : 0.22f) + 0.02f}, L.top2, ns);
        if (L.extras & EX_SCARF)
        {
            const uint32_t sc = L.hatKind == Hat::Beanie || L.hatKind == Hat::Earmuffs ? L.hat : RGBA8(206, 84, 80);
            b.Box(torsoF, {0.0f, 0.78f, 0.0f}, {torsoW + 0.03f, 0.08f, 0.27f}, sc);
            Mat34 tail = torsoF * Mat34::Translate({0.08f, 0.76f, fz + 0.02f}) * Mat34::RotateX(-0.1f - 0.25f * v.moveAmt);
            b.Box(tail, {0.0f, -0.1f, 0.0f}, {0.08f, 0.2f, 0.03f}, sc, ns);
        }
        if (L.extras & EX_LEI)
            for (int i = 0; i < 7; ++i)
            {
                const float a = -1.4f + static_cast<float>(i) * 0.47f;
                const uint32_t c = i % 2 ? RGBA8(252, 140, 170) : RGBA8(252, 220, 100);
                b.Box(torsoF, {std::sin(a) * 0.15f * w, 0.76f - std::cos(a) * 0.08f, 0.1f + std::cos(a) * 0.03f},
                      {0.065f, 0.065f, 0.05f}, c, ns);
            }
        if ((L.extras & EX_BOWTIE) && lod == 0)
        {
            for (float sx : {-1.0f, 1.0f}) b.Box(torsoF, {sx * 0.035f, 0.755f, fz + 0.01f}, {0.055f, 0.05f, 0.025f}, RGBA8(200, 60, 70), ns);
            b.Box(torsoF, {0.0f, 0.755f, fz + 0.015f}, {0.025f, 0.03f, 0.025f}, RGBA8(160, 40, 56), ns);
        }
        if (L.extras & EX_SATCHEL)
        {
            b.Box(torsoF * Mat34::Translate({0.0f, 0.62f, 0.0f}) * Mat34::RotateZ(-0.75f), {0.0f, 0.0f, 0.0f},
                  {0.035f, 0.46f, 0.24f}, RGBA8(120, 84, 56), ns);
            b.Box(torsoF, {0.21f * w, 0.42f, 0.03f}, {0.07f, 0.15f, 0.17f}, RGBA8(150, 104, 64));
        }
        if (L.extras & EX_CAPE)
        {
            Mat34 cape = torsoF * Mat34::Translate({0.0f, 0.78f, -0.12f}) * Mat34::RotateX(0.1f + 0.3f * v.moveAmt + sway * 0.4f);
            b.Box(cape, {0.0f, -0.25f, -0.02f}, {torsoW + 0.06f, 0.52f, 0.04f}, L.top2);
        }
    }

    // ---- arms ----
    float armRx[2] = {swing * 0.8f, -swing * 0.8f}; // [0] left (-x), [1] right (+x)
    float armRz[2] = {-0.06f, 0.06f};
    auto blend = [](float& a, float target, float k) { a += (target - a) * std::clamp(k, 0.0f, 1.0f); };
    for (int i = 0; i < 2; ++i) blend(armRx[i], -0.55f, sit + lie);
    // Talking: the right hand gestures.
    blend(armRx[1], -0.55f + std::sin(t * 4.0f) * 0.25f, v.talkAmt * 0.8f);
    // Work poses.
    float workR = -1.0f + std::sin(t * 1.5f) * 0.08f;
    if (v.workProp == WorkProp::Hammer) workR = -1.55f + std::sin(t * 6.0f) * 0.85f;
    if (v.workProp == WorkProp::Crate) blend(armRx[0], -1.2f, v.workAmt);
    blend(armRx[1], v.workProp == WorkProp::Crate ? -1.2f : workR, v.workAmt);
    blend(armRx[1], -0.75f + std::sin(t * 2.0f) * 0.15f, v.farmAmt);
    blend(armRx[0], -0.6f + std::sin(t * 2.0f + 1.0f) * 0.12f, v.farmAmt);
    blend(armRx[1], -2.15f + std::sin(t * 3.0f) * 0.12f, v.eatAmt);
    // Umbrella (left), lantern (left), wave (right).
    blend(armRx[0], -1.05f, v.umbrellaAmt);
    blend(armRx[0], -0.4f, v.lanternAmt);
    blend(armRx[1], -2.75f, v.waveAmt);
    blend(armRz[1], 0.35f + std::sin(t * 13.0f) * 0.38f, v.waveAmt);
    // Happy hop / flinch: arms up.
    blend(armRx[0], -2.4f, std::min(1.0f, v.hop * 6.0f));
    blend(armRx[1], -2.4f, std::min(1.0f, v.hop * 6.0f));
    blend(armRz[0], -0.4f, std::min(1.0f, v.hop * 6.0f));
    blend(armRz[1], 0.4f, std::min(1.0f, v.hop * 6.0f));
    blend(armRx[0], -1.6f, v.flinch);
    blend(armRx[1], -1.6f, v.flinch);

    const bool parka = o == Outfit::Parka;
    const bool shortSleeve = o == Outfit::Beach || o == Outfit::Jungle;
    const uint32_t handCol = parka ? (L.hatKind == Hat::Beanie || L.hatKind == Hat::Earmuffs ? L.hat : L.top2) : L.skin;
    const uint32_t sleeveCol = (L.extras & EX_LEATHER) ? L.top : L.top;
    Mat34 hands[2];
    for (int i = 0; i < 2; ++i)
    {
        const float sx = i == 0 ? -1.0f : 1.0f;
        const Vec3 pivot{sx * (torsoW * 0.5f + 0.055f), 0.755f, 0.0f};
        Mat34 end = b.Limb(torsoF, pivot, {0.1f, 0.3f, 0.11f}, armRx[i], shortSleeve ? L.skin : sleeveCol, armRz[i]);
        if (shortSleeve) b.Limb(torsoF, pivot, {0.11f, 0.11f, 0.12f}, armRx[i], L.top, armRz[i]);
        if (o == Outfit::Kimono && lod <= 1)
        {
            Mat34 j = torsoF * Mat34::Translate(pivot) * Mat34::RotateX(armRx[i]) * Mat34::RotateZ(armRz[i]);
            b.Box(j, {sx * 0.01f, -0.2f, -0.03f}, {0.13f, 0.2f, 0.17f}, L.top);
        }
        b.Box(end, {0.0f, -0.03f, 0.0f}, {0.095f, 0.08f, 0.1f}, handCol);
        hands[i] = end;
    }

    // ---- held things ----
    if (v.workAmt > 0.5f && v.workProp != WorkProp::None && v.workProp != WorkProp::Crate) DrawProp(b, hands[1], v.workProp, L);
    if (v.workAmt > 0.5f && v.workProp == WorkProp::Crate)
    {
        b.Box(torsoF, {0.0f, 0.56f, 0.26f}, {0.32f, 0.22f, 0.22f}, RGBA8(176, 128, 80));
        if (lod == 0)
        {
            b.Box(torsoF, {-0.07f, 0.69f, 0.24f}, {0.1f, 0.06f, 0.1f}, RGBA8(230, 80, 70), ns);
            b.Box(torsoF, {0.07f, 0.69f, 0.28f}, {0.09f, 0.06f, 0.09f}, RGBA8(250, 200, 80), ns);
        }
    }
    if (v.farmAmt > 0.5f) DrawProp(b, hands[1], WorkProp::WateringCan, L);
    if (v.eatAmt > 0.5f) DrawProp(b, hands[1], WorkProp::Snack, L);

    if (v.umbrellaAmt > 0.02f)
    {
        const float u = v.umbrellaAmt;
        const float top = 1.62f + HatHeight(L.hatKind);
        const Vec3 hand = torsoF.Point({0.0f, 0.0f, 0.0f}); // unused base; poles follow the body frame
        (void)hand;
        b.Box(torsoF, {-0.24f, (0.58f + top) * 0.5f, 0.3f}, {0.03f, top - 0.58f, 0.03f}, RGBA8(90, 70, 60), ns);
        Mat34 can = torsoF * Mat34::Translate({-0.14f, top, 0.16f}) * Mat34::RotateZ(sway * 0.3f) * Mat34::Scale({u, 1.0f, u});
        b.Box(can, {0.0f, 0.0f, 0.0f}, {1.12f, 0.07f, 1.12f}, L.umbrella);
        b.Box(can, {0.0f, 0.065f, 0.0f}, {0.8f, 0.07f, 0.8f}, ShadeColor(L.umbrella, 1.08f));
        b.Box(can, {0.0f, 0.12f, 0.0f}, {0.42f, 0.05f, 0.42f}, ShadeColor(L.umbrella, 1.15f));
        b.Box(can, {0.0f, 0.17f, 0.0f}, {0.05f, 0.07f, 0.05f}, RGBA8(90, 70, 60), ns);
        if (lod == 0)
            for (int k = 0; k < 4; ++k)
            {
                const float a = static_cast<float>(k) * PI * 0.5f;
                b.Box(can * Mat34::RotateY(a), {0.0f, -0.03f, 0.55f}, {0.5f, 0.03f, 0.03f}, kWhite, ns);
            }
    }
    if (v.lanternAmt > 0.02f)
    {
        Mat34 lf = hands[0] * Mat34::Translate({0.0f, -0.05f, 0.0f}) * Mat34::RotateX(-armRx[0] + std::sin(v.walkPhase) * 0.2f * v.moveAmt);
        const float k = v.lanternAmt;
        b.Box(lf, {0.0f, -0.03f, 0.0f}, {0.02f, 0.06f, 0.02f}, kDark, ns);
        b.Box(lf, {0.0f, -0.08f, 0.0f}, {0.15f * k, 0.035f, 0.15f * k}, RGBA8(80, 60, 50), ns);
        b.Glow(lf, {0.0f, -0.165f, 0.0f}, {0.11f * k, 0.13f * k, 0.11f * k}, RGBA8(255, 206, 120),
               static_cast<uint8_t>(90.0f + 160.0f * lanternGlow));
        b.Box(lf, {0.0f, -0.245f, 0.0f}, {0.14f * k, 0.03f, 0.14f * k}, RGBA8(80, 60, 50), ns);
        if (lanternGlow > 0.05f)
        {
            const Vec3 p = lf.Point({0.0f, -0.17f, 0.0f});
            PointLight pl;
            pl.pos[0] = p.x, pl.pos[1] = p.y, pl.pos[2] = p.z;
            pl.radius = 7.5f;
            pl.color[0] = 1.7f * lanternGlow, pl.color[1] = 1.05f * lanternGlow, pl.color[2] = 0.45f * lanternGlow;
            pl.flicker = 0.12f;
            rl.lights.push_back(pl);
        }
    }

    // ---- head ----
    const float nod = std::sin(t * 6.0f) * 0.07f * v.talkAmt + 0.22f * v.workAmt + 0.3f * v.farmAmt + 0.25f * v.sulk -
                      0.15f * std::min(1.0f, v.hop * 6.0f) + (v.personality == Personality::Dreamy ? 0.06f : 0.0f) -
                      0.08f * v.waveAmt;
    const float idleSway = std::sin(t * 1.3f) * 0.035f * (1.0f - v.moveAmt) * upright;
    Mat34 head = torsoF * Mat34::Translate({0.0f, 0.8f + breathe * 0.5f, 0.0f}) * Mat34::RotateY(v.lookYaw * upright) *
                 Mat34::RotateX(nod) * Mat34::RotateZ(v.headTilt + idleSway);
    b.Box(head, {0.0f, 0.25f, 0.0f}, {0.54f, 0.48f, 0.48f}, L.skin);
    DrawFace(b, v, head, lod);
    DrawHair(b, head, L, t, sway, lod);
    DrawHat(b, head, L, t, sway, lod);

    // ---- bed things ----
    if (lie > 0.4f)
    {
        b.Box(body, {0.0f, 1.05f, -0.33f}, {0.66f, 0.44f, 0.14f}, kWhite);
        const uint32_t quilt = ShadeColor(L.umbrella, 0.95f);
        b.Box(body, {0.0f, 0.4f, 0.04f}, {0.74f * w, 0.86f, 0.32f}, quilt);
        b.Box(body, {0.0f, 0.84f, 0.05f}, {0.76f * w, 0.08f, 0.34f}, kWhite);
        if (lod == 0)
            for (int k = 0; k < 3; ++k)
                b.Box(body, {0.0f, 0.12f + 0.22f * static_cast<float>(k), 0.205f}, {0.74f * w, 0.05f, 0.012f},
                      ShadeColor(quilt, 1.15f), ns);
    }
}

// ---------------------------------------------------------------------------------------------
// Portrait: 32x32 pixel art upscaled into size x size (head + shoulders, front view).
// ---------------------------------------------------------------------------------------------
void PaintPortrait(const NpcProfile& p, std::vector<uint32_t>& rgba, int size)
{
    rgba.assign(static_cast<size_t>(size) * static_cast<size_t>(size), 0u);
    const int cell = std::max(1, size / 32);
    const Look& L = p.look;
    auto px = [&](int x, int y, uint32_t c) {
        if (x < 0 || y < 0 || x >= 32 || y >= 32) return;
        for (int dy = 0; dy < cell; ++dy)
            for (int dx = 0; dx < cell; ++dx)
            {
                const int X = x * cell + dx, Y = y * cell + dy;
                if (X < size && Y < size) rgba[static_cast<size_t>(Y) * static_cast<size_t>(size) + static_cast<size_t>(X)] = c | 0xFF000000u;
            }
    };
    auto rect = [&](int x0, int y0, int x1, int y1, uint32_t c) {
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) px(x, y, c);
    };
    const uint32_t skin = L.skin, skinD = ShadeColor(skin, 0.82f), hair = L.hair, hairD = ShadeColor(hair, 0.78f);
    const uint32_t top = L.top, topD = ShadeColor(top, 0.8f);
    const bool hood = L.hatKind == Hat::Hood, wrap = L.hatKind == Hat::Headwrap;

    // Long hair behind the shoulders.
    if (!hood && !wrap && (L.hairStyle == HairStyle::Long || L.hairStyle == HairStyle::Bob))
        rect(5, 10, 26, L.hairStyle == HairStyle::Long ? 29 : 22, hairD);
    // Shoulders and collar.
    rect(5, 27, 26, 31, top);
    rect(5, 27, 26, 27, ShadeColor(top, 1.1f));
    rect(4, 29, 4, 31, topD), rect(27, 29, 27, 31, topD);
    if (L.outfit == Outfit::Kimono) { rect(13, 27, 14, 31, kWhite), rect(17, 27, 18, 31, kWhite), rect(15, 30, 16, 31, L.top2); }
    if (L.extras & EX_SCARF) rect(8, 26, 23, 28, L.hatKind == Hat::Beanie || L.hatKind == Hat::Earmuffs ? L.hat : RGBA8(206, 84, 80));
    if (L.outfit == Outfit::Parka) rect(7, 26, 24, 27, L.top2);
    if (L.extras & EX_BOWTIE) { rect(13, 28, 14, 29, RGBA8(200, 60, 70)), rect(17, 28, 18, 29, RGBA8(200, 60, 70)), rect(15, 28, 16, 29, RGBA8(160, 40, 56)); }
    if (L.extras & EX_SASH) for (int i = 0; i < 5; ++i) rect(8 + i * 3, 31 - i, 10 + i * 3, 31 - i, L.top2);
    if (L.extras & EX_LEI) for (int x = 8; x <= 23; x += 2) px(x, 27 + ((x / 2) & 1), (x / 2) % 2 ? RGBA8(252, 140, 170) : RGBA8(252, 220, 100));
    if (L.extras & (EX_APRON | EX_LEATHER)) rect(10, 29, 21, 31, (L.extras & EX_LEATHER) ? RGBA8(122, 80, 50) : kWhite);
    // Neck + head (with a soft darker outline).
    rect(13, 24, 18, 26, skinD);
    rect(6, 8, 25, 25, skinD);
    rect(7, 8, 24, 25, skin);
    rect(6, 9, 25, 24, skin);
    // Eyes.
    const bool sleepy = L.sleepyEyes;
    for (int ex : {10, 20})
    {
        rect(ex, sleepy ? 17 : 16, ex + 1, 19, L.eye);
        if (!sleepy) px(ex, 16, kWhite);
        else rect(ex, 16, ex + 1, 16, skinD);
    }
    if (L.brows) { px(9, 14, hairD), px(10, 14, hairD), px(11, 15, hairD), px(20, 15, hairD), px(21, 14, hairD), px(22, 14, hairD); }
    if (L.extras & EX_BLUSH) { rect(7, 20, 9, 21, RGBA8(250, 152, 160)), rect(22, 20, 24, 21, RGBA8(250, 152, 160)); }
    if (L.extras & EX_FRECKLES) { px(8, 19, RGBA8(196, 126, 92)), px(10, 20, RGBA8(196, 126, 92)), px(21, 20, RGBA8(196, 126, 92)), px(23, 19, RGBA8(196, 126, 92)); }
    // Nose + mouth.
    px(15, 20, skinD), px(16, 20, skinD);
    const uint32_t lip = RGBA8(150, 66, 70);
    if (p.personality == Personality::Grumpy) rect(14, 22, 17, 22, lip);
    else { rect(15, 23, 16, 23, lip), px(14, 22, lip), px(17, 22, lip); }
    if (L.extras & EX_MUSTACHE) { rect(12, 21, 19, 21, hair), px(11, 20, hair), px(20, 20, hair); }
    if (L.extras & EX_GLASSES)
    {
        const uint32_t fr = RGBA8(70, 50, 40);
        for (int ex : {9, 19})
        {
            rect(ex, 14, ex + 3, 14, fr), rect(ex, 20, ex + 3, 20, fr);
            rect(ex - 1, 15, ex - 1, 19, fr), rect(ex + 4, 15, ex + 4, 19, fr);
        }
        rect(13, 16, 18, 16, fr);
    }
    // Hair.
    if (!hood && !wrap)
    {
        rect(5, 5, 26, 10, hair);
        rect(6, 4, 25, 4, hair);
        rect(5, 11, 6, L.hairStyle == HairStyle::Short || L.hairStyle == HairStyle::Spiky ? 15 : 22, hair);
        rect(25, 11, 26, L.hairStyle == HairStyle::Short || L.hairStyle == HairStyle::Spiky ? 15 : 22, hair);
        for (int x = 7; x <= 24; ++x) px(x, 11, (x % 3 == 0) ? skin : hair); // jagged fringe
        rect(7, 11, 11, 12, hair);
        rect(5, 5, 26, 5, ShadeColor(hair, 1.15f));
        switch (L.hairStyle)
        {
        case HairStyle::Buns: if (!HatCoversTop(L.hatKind)) { rect(4, 1, 8, 4, hair), rect(23, 1, 27, 4, hair); } break;
        case HairStyle::Spiky: if (!HatCoversTop(L.hatKind)) for (int x = 7; x <= 23; x += 4) rect(x, 2, x + 1, 4, hair); break;
        case HairStyle::Braids: rect(4, 18, 6, 28, hair), rect(25, 18, 27, 28, hair), rect(4, 28, 6, 29, L.hat2), rect(25, 28, 27, 29, L.hat2); break;
        case HairStyle::Ponytail: rect(26, 8, 28, 20, hairD); break;
        default: break;
        }
    }
    else
        rect(7, 8, 24, 10, hair);
    // Hats.
    const uint32_t h = L.hat, h2 = L.hat2;
    switch (L.hatKind)
    {
    case Hat::Straw: case Hat::SunHat:
        rect(8, 0, 23, 5, h), rect(8, 4, 23, 4, h2), rect(1, 6, 30, 7, h), rect(1, 7, 30, 7, ShadeColor(h, 0.85f));
        if (L.hatKind == Hat::SunHat) rect(20, 2, 22, 4, ShadeColor(h2, 1.15f));
        break;
    case Hat::Beanie: rect(5, 1, 26, 9, h), rect(5, 7, 26, 9, h2), rect(14, 0, 17, 1, h2); break;
    case Hat::Hood:
        rect(3, 3, 28, 7, h), rect(3, 3, 5, 27, h), rect(26, 3, 28, 27, h);
        rect(5, 6, 26, 7, h2), rect(5, 6, 6, 27, h2), rect(25, 6, 26, 27, h2);
        break;
    case Hat::Earmuffs: rect(7, 3, 24, 3, ShadeColor(h, 0.6f)), rect(2, 13, 5, 19, h), rect(26, 13, 29, 19, h); break;
    case Hat::Headwrap: rect(4, 1, 27, 9, h), rect(4, 8, 27, 9, h2), rect(12, 0, 19, 2, ShadeColor(h, 1.1f)), rect(4, 9, 6, 20, h), rect(25, 9, 27, 20, h); break;
    case Hat::LeafCrown: for (int x = 5; x <= 25; x += 3) rect(x, 4 + (x & 1), x + 1, 6 + (x & 1), x % 2 ? h : ShadeColor(h, 0.8f)); px(9, 4, h2), px(21, 4, h2); break;
    case Hat::FlowerCrown:
        for (int x = 5; x <= 25; x += 3) rect(x, 4, x + 1, 5, (x / 3) % 3 == 0 ? h : (x / 3) % 3 == 1 ? h2 : kWhite);
        break;
    case Hat::RainHat: rect(8, 0, 23, 6, h), rect(2, 6, 29, 8, h), rect(2, 8, 29, 8, ShadeColor(h, 0.85f)); break;
    case Hat::Beret: rect(4, 2, 25, 6, h), rect(3, 4, 4, 6, h), px(14, 1, ShadeColor(h, 0.8f)); break;
    case Hat::Mushroom:
        rect(1, 1, 30, 7, h), rect(4, 0, 27, 0, h), rect(1, 8, 30, 8, RGBA8(240, 226, 200));
        rect(6, 2, 8, 3, h2), rect(15, 1, 17, 2, h2), rect(23, 3, 25, 4, h2), rect(11, 5, 12, 6, h2);
        break;
    case Hat::TopHat: rect(9, 0, 22, 6, h), rect(9, 4, 22, 5, h2), rect(5, 7, 26, 7, h); break;
    case Hat::Kanzashi: rect(24, 1, 26, 3, h2), px(27, 2, kWhite), rect(26, 4, 26, 8, h), px(26, 9, h2); rect(4, 1, 8, 4, hair), rect(23, 1, 27, 4, hair); rect(24, 1, 26, 3, h2); break;
    case Hat::Explorer: rect(7, 1, 24, 6, h), rect(7, 5, 24, 5, h2), rect(3, 7, 28, 7, ShadeColor(h, 0.9f)); break;
    case Hat::Bandana: rect(5, 4, 26, 8, h), rect(5, 8, 26, 8, ShadeColor(h, 0.8f)); break;
    case Hat::Cap: rect(6, 2, 25, 8, h), rect(8, 8, 24, 9, h2), px(15, 1, h2); break;
    case Hat::ChefHat: rect(6, 0, 25, 8, kWhite), rect(6, 7, 25, 8, RGBA8(230, 226, 218)); break;
    default: break;
    }
}
} // namespace village
