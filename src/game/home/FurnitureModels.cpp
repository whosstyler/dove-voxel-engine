#include <cmath>
#include <cstring>

#include "game/home/Furniture.h"

// Box models of the furniture catalogue. Conventions in Furniture.h (+Z = front, floor origin at the bottom
// centre of the footprint, wall origin on the wall surface). Static parts are cached by the HomeSystem; the
// `anim` functions run every frame for nearby pieces only, so keep them small.
namespace Home
{
namespace
{
// ---- palette (sRGB) ----
constexpr uint32_t WOOD_L = RGBA8(206, 154, 100), WOOD = RGBA8(170, 114, 68), WOOD_D = RGBA8(122, 80, 48),
                   WOOD_DD = RGBA8(86, 55, 34);
constexpr uint32_t CREAM = RGBA8(246, 234, 210), WHITE = RGBA8(250, 248, 242), LINEN = RGBA8(236, 224, 200);
constexpr uint32_t CLAY = RGBA8(200, 112, 74), SOIL = RGBA8(88, 60, 40);
constexpr uint32_t LEAF = RGBA8(104, 172, 84), LEAF_D = RGBA8(62, 128, 64), LEAF_L = RGBA8(150, 204, 104),
                   PINE = RGBA8(48, 106, 72);
constexpr uint32_t GOLD = RGBA8(236, 194, 92), BRASS = RGBA8(196, 156, 82), IRON = RGBA8(64, 64, 72),
                   SILVER = RGBA8(208, 212, 226);
constexpr uint32_t FLAME_O = RGBA8(255, 140, 46), FLAME_Y = RGBA8(255, 224, 128);
constexpr uint32_t PINK = RGBA8(246, 172, 192), PINK_D = RGBA8(222, 122, 152), BLOSSOM = RGBA8(255, 200, 218),
                   LACQUER = RGBA8(176, 54, 46), LACQUER_D = RGBA8(64, 32, 28);
constexpr uint32_t RED = RGBA8(204, 72, 62), RED_D = RGBA8(150, 52, 46), BUTTER = RGBA8(242, 204, 118),
                   SAGE = RGBA8(132, 168, 126), SAGE_L = RGBA8(160, 192, 150), SAGE_D = RGBA8(108, 142, 104),
                   MINT = RGBA8(150, 214, 178), SKY = RGBA8(140, 196, 236), CORAL = RGBA8(240, 132, 112);
constexpr uint32_t STONE = RGBA8(156, 150, 142), STONE_D = RGBA8(122, 116, 110), SOOT = RGBA8(44, 36, 32);
constexpr uint32_t VIOLET = RGBA8(186, 136, 255), CYAN = RGBA8(120, 228, 255), CPINK = RGBA8(255, 150, 214);

Mat34 T(float x, float y, float z) { return Mat34::Translate(Vec3(x, y, z)); }
Mat34 TY(float x, float y, float z, float a) { return T(x, y, z) * Mat34::RotateY(a); }
Mat34 TX(float x, float y, float z, float a) { return T(x, y, z) * Mat34::RotateX(a); }
Mat34 TZ(float x, float y, float z, float a) { return T(x, y, z) * Mat34::RotateZ(a); }

uint32_t Hash(uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    x *= 0x846CA68Bu;
    x ^= x >> 16;
    return x;
}
float H01(uint32_t a, uint32_t b) { return static_cast<float>(Hash(a * 0x9E3779B9u + b) & 0xFFFF) / 65535.0f; }

void Legs(ModelCtx& m, float hx, float hz, float h, float t, uint32_t col)
{
    for (int i = 0; i < 4; ++i)
        m.B(Vec3((i & 1) ? hx : -hx, h * 0.5f, (i & 2) ? hz : -hz), Vec3(t, h, t), col);
}
// Rounded (octagonal) prism standing on Y.
void OctY(ModelCtx& m, const Vec3& c, float w, float h, uint32_t col, uint8_t fl = BOX_NONE)
{
    m.B(c, Vec3(w, h, w * 0.6f), col, fl);
    m.B(c, Vec3(w * 0.6f, h, w), col, fl);
    m.BM(TY(c.x, c.y, c.z, PI * 0.25f), Vec3(), Vec3(w * 0.84f, h, w * 0.84f), col, fl);
}
// Rounded disc facing +Z (wall items).
void OctZ(ModelCtx& m, const Vec3& c, float w, float dz, uint32_t col, uint8_t fl = BOX_NONE)
{
    m.B(c, Vec3(w, w * 0.6f, dz), col, fl);
    m.B(c, Vec3(w * 0.6f, w, dz), col, fl);
    m.BM(TZ(c.x, c.y, c.z, PI * 0.25f), Vec3(), Vec3(w * 0.84f, w * 0.84f, dz), col, fl);
}
// Ring of n segments in the XY plane (wreaths, wheels, frames).
void RingZ(ModelCtx& m, const Vec3& c, float r, int n, float thick, float dz, uint32_t a, uint32_t b)
{
    const float seg = 2.0f * PI * r / static_cast<float>(n) * 1.08f;
    for (int i = 0; i < n; ++i)
    {
        const float ang = 2.0f * PI * static_cast<float>(i) / static_cast<float>(n);
        m.BM(TZ(c.x + r * std::cos(ang), c.y + r * std::sin(ang), c.z, ang + PI * 0.5f), Vec3(), Vec3(seg, thick, dz),
             (i & 1) ? b : a);
    }
}
// Clay pot with a rim and soil, standing at (x, 0, z).
void Pot(ModelCtx& m, float x, float z, float w, float h, uint32_t col)
{
    OctY(m, Vec3(x, h * 0.42f, z), w * 0.8f, h * 0.84f, col);
    OctY(m, Vec3(x, h * 0.9f, z), w, h * 0.2f, ShadeColor(col, 1.12f));
    m.B(Vec3(x, h * 0.99f, z), Vec3(w * 0.72f, 0.02f, w * 0.72f), SOIL);
}
// Flickering flame (only while lit).
void Flame(ModelCtx& m, const Vec3& base, float s, float phase)
{
    if (!m.lit) return;
    const float f = 1.0f + 0.16f * std::sin(m.t * 11.0f + phase) + 0.08f * std::sin(m.t * 23.0f + phase * 2.3f);
    const float sway = 0.12f * s * std::sin(m.t * 6.5f + phase);
    m.Glow(base + Vec3(sway * 0.6f, 0.5f * s * f, 0), Vec3(0.55f * s, s * f, 0.55f * s), FLAME_O, 230);
    m.Glow(base + Vec3(sway * 0.3f, 0.36f * s * f, 0), Vec3(0.3f * s, 0.64f * s * f, 0.3f * s), FLAME_Y, 255);
}
// Clock hands for an hour of the day, on a face centred at c (front = +Z).
void Hands(ModelCtx& m, const Vec3& c, float len, uint32_t col)
{
    const float hour = std::fmod(m.hour, 12.0f), minute = std::fmod(m.hour, 1.0f);
    const float ah = hour / 12.0f * 2.0f * PI, am = minute * 2.0f * PI;
    m.BM(TZ(c.x, c.y, c.z, ah), Vec3(0, len * 0.3f, 0), Vec3(0.03f, len * 0.6f, 0.012f), col, BOX_NO_SHADOW);
    m.BM(TZ(c.x, c.y, c.z + 0.008f, am), Vec3(0, len * 0.45f, 0), Vec3(0.02f, len * 0.9f, 0.012f), col, BOX_NO_SHADOW);
    m.B(c + Vec3(0, 0, 0.012f), Vec3(0.04f, 0.04f, 0.015f), GOLD, BOX_NO_SHADOW);
}
// A five-dot blossom on a surface facing +Z (or +Y when flat).
void Blossom(ModelCtx& m, const Vec3& c, float s, uint32_t col, bool flat)
{
    const Vec3 a = flat ? Vec3(s, 0.012f, s * 0.4f) : Vec3(s, s * 0.4f, 0.012f);
    const Vec3 b = flat ? Vec3(s * 0.4f, 0.012f, s) : Vec3(s * 0.4f, s, 0.012f);
    m.B(c, a, col, BOX_NO_SHADOW);
    m.B(c, b, col, BOX_NO_SHADOW);
    m.B(c + (flat ? Vec3(0, 0.004f, 0) : Vec3(0, 0, 0.004f)), Vec3(s * 0.3f, flat ? 0.014f : s * 0.3f, flat ? s * 0.3f : 0.014f),
        BUTTER, BOX_NO_SHADOW);
}

// =============================================================================================
// Rustic wood
// =============================================================================================
void RusticBed(ModelCtx& m)
{
    for (int i = 0; i < 4; ++i)
    {
        const bool head = (i & 2) == 0;
        const float ph = head ? 1.0f : 0.62f;
        m.Bev(Vec3((i & 1) ? 0.42f : -0.42f, ph * 0.5f, head ? -0.92f : 0.92f), Vec3(0.12f, ph, 0.12f), WOOD_D, 0.02f);
        m.B(Vec3((i & 1) ? 0.42f : -0.42f, ph + 0.03f, head ? -0.92f : 0.92f), Vec3(0.09f, 0.06f, 0.09f), WOOD_L);
    }
    m.B(Vec3(0, 0.62f, -0.93f), Vec3(0.74f, 0.5f, 0.06f), WOOD);
    m.Bev(Vec3(0, 0.9f, -0.93f), Vec3(0.92f, 0.08f, 0.1f), WOOD_L, 0.02f);
    for (int i = -1; i <= 1; ++i) m.B(Vec3(i * 0.22f, 0.62f, -0.9f), Vec3(0.05f, 0.4f, 0.03f), WOOD_L);
    m.B(Vec3(0, 0.42f, 0.93f), Vec3(0.74f, 0.3f, 0.06f), WOOD);
    m.Bev(Vec3(0, 0.6f, 0.93f), Vec3(0.92f, 0.07f, 0.1f), WOOD_L, 0.02f);
    for (int s = -1; s <= 1; s += 2) m.B(Vec3(s * 0.42f, 0.26f, 0), Vec3(0.08f, 0.14f, 1.72f), WOOD_D);
    m.Bev(Vec3(0, 0.37f, 0), Vec3(0.82f, 0.16f, 1.76f), CREAM, 0.04f);
    m.Bev(Vec3(0, 0.44f, 0.22f), Vec3(0.88f, 0.08f, 1.32f), RED, 0.03f);
    static const uint32_t patch[3] = {BUTTER, CREAM, RGBA8(232, 120, 100)};
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 2; ++c)
            if ((r + c) & 1) m.B(Vec3(c ? 0.2f : -0.2f, 0.485f, -0.2f + r * 0.4f), Vec3(0.36f, 0.01f, 0.36f), patch[r], BOX_NO_SHADOW);
    m.Bev(Vec3(0, 0.47f, -0.44f), Vec3(0.9f, 0.1f, 0.14f), WHITE, 0.03f);
    m.Bev(Vec3(0, 0.52f, -0.68f), Vec3(0.6f, 0.12f, 0.28f), WHITE, 0.045f);
}

void RusticTable(ModelCtx& m)
{
    m.Bev(Vec3(0, 0.76f, 0), Vec3(0.96f, 0.08f, 0.96f), WOOD_L, 0.025f);
    m.B(Vec3(0, 0.67f, 0), Vec3(0.82f, 0.1f, 0.82f), WOOD);
    Legs(m, 0.38f, 0.38f, 0.64f, 0.1f, WOOD_D);
    m.B(Vec3(0, 0.805f, 0), Vec3(0.3f, 0.012f, 0.98f), CREAM, BOX_NO_SHADOW);
    m.B(Vec3(0, 0.807f, 0), Vec3(0.24f, 0.012f, 0.98f), RGBA8(226, 120, 110), BOX_NO_SHADOW);
}

void RusticChair(ModelCtx& m)
{
    Legs(m, 0.2f, 0.2f, 0.48f, 0.07f, WOOD_D);
    m.Bev(Vec3(0, 0.5f, 0), Vec3(0.5f, 0.06f, 0.5f), WOOD_L, 0.02f);
    m.Bev(Vec3(0, 0.555f, 0.02f), Vec3(0.42f, 0.06f, 0.42f), RED, 0.025f);
    for (int s = -1; s <= 1; s += 2) m.B(Vec3(s * 0.21f, 0.8f, -0.22f), Vec3(0.07f, 0.6f, 0.07f), WOOD_D);
    m.Bev(Vec3(0, 1.08f, -0.22f), Vec3(0.52f, 0.08f, 0.08f), WOOD, 0.02f);
    for (int s = -1; s <= 1; s += 2) m.B(Vec3(s * 0.08f, 0.82f, -0.22f), Vec3(0.06f, 0.46f, 0.035f), WOOD_L);
}

void RusticBookshelf(ModelCtx& m)
{
    for (int s = -1; s <= 1; s += 2) m.Bev(Vec3(s * 0.45f, 0.98f, 0), Vec3(0.1f, 1.96f, 0.5f), WOOD, 0.02f);
    m.B(Vec3(0, 0.98f, -0.22f), Vec3(0.84f, 1.9f, 0.05f), WOOD_D);
    m.Bev(Vec3(0, 1.97f, 0), Vec3(1.0f, 0.07f, 0.56f), WOOD_L, 0.02f);
    static const uint32_t books[8] = {RGBA8(196, 74, 64),  RGBA8(70, 112, 170), RGBA8(232, 184, 82), RGBA8(92, 146, 96),
                                      RGBA8(150, 96, 170), RGBA8(226, 130, 96), RGBA8(80, 150, 160), RGBA8(236, 222, 196)};
    for (int sh = 0; sh < 4; ++sh)
    {
        const float y = 0.06f + sh * 0.47f;
        m.B(Vec3(0, y, 0), Vec3(0.82f, 0.06f, 0.46f), WOOD_L);
        if (sh == 2)
        { // a little plant and a jar on the third shelf
            Mat34 sav = m.root;
            m.root = m.root * T(0.22f, y + 0.03f, 0);
            Pot(m, 0, 0, 0.16f, 0.14f, CLAY);
            for (int k = 0; k < 3; ++k)
                m.BM(TZ(0, 0.16f, 0, -0.6f + 0.6f * k), Vec3(0, 0.08f, 0), Vec3(0.06f, 0.16f, 0.06f), LEAF, BOX_WAVING);
            m.root = sav;
        }
        float x = -0.38f;
        const float xEnd = sh == 2 ? 0.08f : 0.38f;
        int k = 0;
        while (x < xEnd)
        {
            const float bw = 0.06f + 0.05f * H01(sh, k * 3 + 1), bh = 0.26f + 0.12f * H01(sh, k * 3 + 2);
            if (x + bw > xEnd) break;
            const uint32_t col = books[Hash(sh * 17 + k) & 7];
            if (k == 4 && sh != 1)
            { // a leaning book
                m.BM(TZ(x + bw * 0.5f + 0.05f, y + 0.03f, 0.02f, -0.35f), Vec3(0, bh * 0.5f, 0), Vec3(bw, bh, 0.3f), col);
                x += bw + 0.12f;
            }
            else
            {
                m.B(Vec3(x + bw * 0.5f, y + 0.03f + bh * 0.5f, 0.02f), Vec3(bw, bh, 0.3f), col);
                m.B(Vec3(x + bw * 0.5f, y + 0.03f + bh * 0.72f, 0.172f), Vec3(bw * 0.8f, 0.02f, 0.01f), GOLD, BOX_NO_SHADOW);
                x += bw + 0.008f;
            }
            ++k;
        }
    }
}

void RusticDresser(ModelCtx& m)
{
    m.Bev(Vec3(0, 0.5f, 0), Vec3(0.92f, 0.86f, 0.56f), WOOD, 0.025f);
    m.Bev(Vec3(0, 0.96f, 0), Vec3(0.98f, 0.07f, 0.62f), WOOD_L, 0.02f);
    Legs(m, 0.4f, 0.22f, 0.08f, 0.1f, WOOD_D);
    for (int i = 0; i < 3; ++i)
    {
        const float y = 0.24f + i * 0.26f;
        m.Bev(Vec3(0, y, 0.28f), Vec3(0.8f, 0.22f, 0.04f), WOOD_L, 0.012f);
        for (int s = -1; s <= 1; s += 2) m.B(Vec3(s * 0.2f, y, 0.31f), Vec3(0.06f, 0.05f, 0.04f), BRASS);
    }
    // a doily and a tiny vase on top
    m.B(Vec3(-0.18f, 1.0f, 0), Vec3(0.3f, 0.01f, 0.3f), WHITE, BOX_NO_SHADOW);
}

void RusticLanternBody(ModelCtx& m)
{
    m.Bev(Vec3(0, 0.03f, 0), Vec3(0.3f, 0.06f, 0.3f), IRON, 0.015f);
    for (int i = 0; i < 4; ++i) m.B(Vec3((i & 1) ? 0.13f : -0.13f, 0.28f, (i & 2) ? 0.13f : -0.13f), Vec3(0.035f, 0.44f, 0.035f), IRON);
    m.Bev(Vec3(0, 0.51f, 0), Vec3(0.32f, 0.05f, 0.32f), IRON, 0.012f);
    m.B(Vec3(0, 0.56f, 0), Vec3(0.18f, 0.05f, 0.18f), IRON);
    m.B(Vec3(0, 0.62f, 0), Vec3(0.04f, 0.08f, 0.04f), IRON);
    m.B(Vec3(0, 0.68f, 0), Vec3(0.16f, 0.03f, 0.04f), IRON);
    m.B(Vec3(0, 0.12f, 0), Vec3(0.08f, 0.12f, 0.08f), CREAM);
    RenderBox& g = m.B(Vec3(0, 0.28f, 0), Vec3(0.24f, 0.42f, 0.24f), m.lit ? RGBA8(255, 214, 150, 80) : RGBA8(220, 230, 235, 70), BOX_NO_SHADOW);
    g.pixelDensity = 0.0f;
}
void RusticLanternAnim(ModelCtx& m) { Flame(m, Vec3(0, 0.18f, 0), 0.11f, static_cast<float>(m.seed & 63)); }

void RusticBench(ModelCtx& m)
{
    m.Bev(Vec3(0, 0.45f, 0), Vec3(1.9f, 0.08f, 0.44f), WOOD_L, 0.025f);
    for (int s = -1; s <= 1; s += 2)
    {
        m.Bev(Vec3(s * 0.78f, 0.21f, 0), Vec3(0.1f, 0.42f, 0.36f), WOOD_D, 0.02f);
        m.B(Vec3(s * 0.45f, 0.51f, 0.01f), Vec3(0.8f, 0.05f, 0.38f), s < 0 ? SAGE_L : BUTTER);
    }
    m.B(Vec3(0, 0.15f, 0), Vec3(1.5f, 0.06f, 0.06f), WOOD_D);
}

void RusticRug(ModelCtx& m)
{
    m.B(Vec3(0, 0.01f, 0), Vec3(1.88f, 0.02f, 1.88f), RED_D, BOX_NO_SHADOW);
    m.B(Vec3(0, 0.018f, 0), Vec3(1.74f, 0.02f, 1.74f), BUTTER, BOX_NO_SHADOW);
    m.B(Vec3(0, 0.026f, 0), Vec3(1.56f, 0.02f, 1.56f), RED, BOX_NO_SHADOW);
    m.BM(TY(0, 0.034f, 0, PI * 0.25f), Vec3(), Vec3(0.8f, 0.02f, 0.8f), CREAM, BOX_NO_SHADOW);
    m.BM(TY(0, 0.042f, 0, PI * 0.25f), Vec3(), Vec3(0.44f, 0.02f, 0.44f), RED_D, BOX_NO_SHADOW);
    for (int c = 0; c < 4; ++c)
        m.BM(TY((c & 1) ? 0.6f : -0.6f, 0.034f, (c & 2) ? 0.6f : -0.6f, PI * 0.25f), Vec3(), Vec3(0.18f, 0.02f, 0.18f), BUTTER, BOX_NO_SHADOW);
    for (int i = 0; i < 7; ++i)
        for (int s = -1; s <= 1; s += 2)
            m.B(Vec3(-0.75f + i * 0.25f, 0.008f, s * 0.98f), Vec3(0.05f, 0.016f, 0.1f), CREAM, BOX_NO_SHADOW);
}

void GrandfatherClock(ModelCtx& m)
{
    m.Bev(Vec3(0, 0.3f, 0), Vec3(0.6f, 0.6f, 0.42f), WOOD_D, 0.03f);
    m.B(Vec3(0, 0.3f, 0.215f), Vec3(0.4f, 0.4f, 0.02f), WOOD);
    m.Bev(Vec3(0, 1.04f, 0), Vec3(0.48f, 0.9f, 0.36f), WOOD, 0.02f);
    m.B(Vec3(0, 1.0f, 0.172f), Vec3(0.36f, 0.76f, 0.03f), WOOD_DD);
    RenderBox& g = m.B(Vec3(0, 1.0f, 0.19f), Vec3(0.3f, 0.7f, 0.015f), RGBA8(210, 228, 236, 60), BOX_NO_SHADOW);
    g.pixelDensity = 0;
    m.Bev(Vec3(0, 1.72f, 0), Vec3(0.62f, 0.52f, 0.44f), WOOD_D, 0.03f);
    OctZ(m, Vec3(0, 1.72f, 0.222f), 0.4f, 0.02f, CREAM);
    for (int i = 0; i < 12; ++i)
    {
        const float a = i * PI / 6.0f;
        m.B(Vec3(0.16f * std::sin(a), 1.72f + 0.16f * std::cos(a), 0.234f), Vec3(0.025f, 0.025f, 0.01f), WOOD_DD, BOX_NO_SHADOW);
    }
    m.Bev(Vec3(0, 2.0f, 0), Vec3(0.68f, 0.07f, 0.48f), WOOD_L, 0.02f);
    m.B(Vec3(0, 2.06f, 0), Vec3(0.3f, 0.06f, 0.3f), WOOD_L);
    m.B(Vec3(0, 2.11f, 0), Vec3(0.08f, 0.06f, 0.08f), GOLD);
}
void GrandfatherClockAnim(ModelCtx& m)
{
    Hands(m, Vec3(0, 1.72f, 0.242f), 0.15f, WOOD_DD);
    const float swing = 0.22f * std::sin(m.t * PI);
    const Mat34 p = TZ(0, 1.4f, 0.1f, swing);
    m.BM(p, Vec3(0, -0.24f, 0), Vec3(0.02f, 0.48f, 0.02f), BRASS, BOX_NO_SHADOW);
    OctZ(m, p.Point(Vec3(0, -0.5f, 0)), 0.12f, 0.03f, GOLD, BOX_NO_SHADOW);
}

void Fireplace(ModelCtx& m)
{
    m.Bev(Vec3(0, 0.06f, 0.06f), Vec3(2.0f, 0.12f, 0.88f), STONE_D, 0.03f);
    for (int s = -1; s <= 1; s += 2)
        for (int r = 0; r < 4; ++r)
        {
            const uint32_t c = ((r + (s > 0)) & 1) ? STONE : ShadeColor(STONE, 0.9f);
            m.Bev(Vec3(s * 0.74f + ((r & 1) ? 0.02f : -0.02f) * s, 0.27f + r * 0.27f, -0.08f), Vec3(0.5f, 0.26f, 0.62f), c, 0.025f);
        }
    m.Bev(Vec3(0, 1.26f, -0.08f), Vec3(2.0f, 0.34f, 0.62f), STONE, 0.03f);
    m.Bev(Vec3(0, 1.48f, 0.0f), Vec3(2.12f, 0.1f, 0.76f), WOOD_D, 0.025f);
    m.B(Vec3(0, 0.6f, -0.33f), Vec3(1.0f, 1.0f, 0.1f), SOOT);
    m.B(Vec3(0, 1.06f, -0.1f), Vec3(1.0f, 0.06f, 0.56f), SOOT);
    m.B(Vec3(0, 0.13f, -0.08f), Vec3(1.0f, 0.03f, 0.5f), RGBA8(76, 66, 60));
    // grate and logs
    for (int i = -2; i <= 2; ++i) m.B(Vec3(i * 0.16f, 0.2f, 0.1f), Vec3(0.025f, 0.14f, 0.025f), IRON);
    m.B(Vec3(0, 0.26f, 0.1f), Vec3(0.7f, 0.025f, 0.025f), IRON);
    m.BM(TY(0, 0.2f, -0.1f, 0.35f), Vec3(), Vec3(0.8f, 0.12f, 0.12f), WOOD_DD);
    m.BM(TY(0, 0.3f, -0.1f, -0.4f), Vec3(), Vec3(0.74f, 0.11f, 0.11f), WOOD_D);
    // mantel decor: two candles, a sprig of greenery
    for (int s = -1; s <= 1; s += 2) m.B(Vec3(s * 0.8f, 1.6f, 0.05f), Vec3(0.06f, 0.14f, 0.06f), CREAM);
    for (int i = 0; i < 5; ++i)
        m.BM(TZ(-0.3f + i * 0.15f, 1.56f, 0.2f, (i & 1) ? 0.4f : -0.4f), Vec3(), Vec3(0.18f, 0.05f, 0.06f), (i & 1) ? PINE : LEAF_D);
    m.B(Vec3(0.0f, 1.57f, 0.24f), Vec3(0.05f, 0.05f, 0.05f), RED, BOX_NO_SHADOW);
}
void FireplaceAnim(ModelCtx& m)
{
    for (int s = -1; s <= 1; s += 2) Flame(m, Vec3(s * 0.8f, 1.67f, 0.05f), 0.06f, s * 1.7f);
    if (!m.lit) return;
    m.Glow(Vec3(0, 0.165f, -0.06f), Vec3(0.7f, 0.04f, 0.32f), RGBA8(255, 104, 36), 200);
    for (int i = 0; i < 3; ++i) Flame(m, Vec3(-0.2f + i * 0.2f, 0.24f, -0.1f), 0.42f - (i == 1 ? 0.0f : 0.1f), i * 2.1f);
}

// =============================================================================================
// Cherry blossom
// =============================================================================================
void CherryFuton(ModelCtx& m)
{
    m.Bev(Vec3(0, 0.06f, 0), Vec3(0.96f, 0.12f, 1.96f), LACQUER_D, 0.02f);
    m.Bev(Vec3(0, 0.18f, 0), Vec3(0.9f, 0.12f, 1.88f), CREAM, 0.04f);
    m.Bev(Vec3(0, 0.25f, 0.2f), Vec3(0.94f, 0.07f, 1.42f), PINK, 0.03f);
    for (int i = 0; i < 7; ++i)
        Blossom(m, Vec3(-0.34f + 0.68f * H01(i, 7), 0.29f, -0.36f + 1.2f * H01(i, 9)), 0.09f, (i & 1) ? WHITE : BLOSSOM, true);
    m.Bev(Vec3(0, 0.28f, -0.46f), Vec3(0.94f, 0.07f, 0.12f), WHITE, 0.025f);
    m.Bev(Vec3(0, 0.3f, -0.72f), Vec3(0.5f, 0.1f, 0.26f), LINEN, 0.04f);
}

void CherryLowTable(ModelCtx& m)
{
    m.Bev(Vec3(0, 0.36f, 0), Vec3(0.96f, 0.06f, 0.96f), LACQUER, 0.02f);
    m.B(Vec3(0, 0.31f, 0), Vec3(0.84f, 0.06f, 0.84f), LACQUER_D);
    Legs(m, 0.4f, 0.4f, 0.3f, 0.08f, LACQUER_D);
    // tea set
    OctY(m, Vec3(0.24f, 0.44f, -0.2f), 0.14f, 0.1f, CREAM);
    m.B(Vec3(0.24f, 0.5f, -0.2f), Vec3(0.05f, 0.03f, 0.05f), PINK_D);
    m.BM(TZ(0.33f, 0.45f, -0.2f, -0.7f), Vec3(), Vec3(0.08f, 0.025f, 0.025f), CREAM);
    for (int i = 0; i < 2; ++i) OctY(m, Vec3(0.06f + i * 0.14f, 0.42f, -0.32f), 0.06f, 0.06f, i ? PINK : CREAM);
    m.B(Vec3(-0.2f, 0.4f, 0.15f), Vec3(0.3f, 0.01f, 0.18f), RGBA8(150, 190, 150), BOX_NO_SHADOW);
}

void CherryCushion(ModelCtx& m)
{
    m.Bev(Vec3(0, 0.07f, 0), Vec3(0.72f, 0.12f, 0.72f), PINK_D, 0.04f);
    m.B(Vec3(0, 0.134f, 0), Vec3(0.6f, 0.02f, 0.6f), PINK);
    for (int c = 0; c < 4; ++c) m.B(Vec3((c & 1) ? 0.37f : -0.37f, 0.07f, (c & 2) ? 0.37f : -0.37f), Vec3(0.05f, 0.06f, 0.05f), GOLD);
    m.B(Vec3(0, 0.15f, 0), Vec3(0.07f, 0.02f, 0.07f), GOLD);
    Blossom(m, Vec3(0.16f, 0.147f, 0.16f), 0.1f, WHITE, true);
}

void CherryPaperLamp(ModelCtx& m)
{
    m.Bev(Vec3(0, 0.04f, 0), Vec3(0.42f, 0.08f, 0.42f), LACQUER_D, 0.015f);
    for (int i = 0; i < 4; ++i) m.B(Vec3((i & 1) ? 0.17f : -0.17f, 0.46f, (i & 2) ? 0.17f : -0.17f), Vec3(0.04f, 0.8f, 0.04f), LACQUER_D);
    for (float y : {0.12f, 0.46f, 0.8f}) m.B(Vec3(0, y, 0), Vec3(0.37f, 0.025f, 0.37f), LACQUER_D);
    m.Glow(Vec3(0, 0.46f, 0), Vec3(0.32f, 0.7f, 0.32f), RGBA8(255, 234, 196), 150);
    m.Bev(Vec3(0, 0.88f, 0), Vec3(0.44f, 0.05f, 0.44f), LACQUER, 0.012f);
    Blossom(m, Vec3(0.0f, 0.36f, 0.165f), 0.1f, PINK_D, false);
}

void CherryBonsai(ModelCtx& m)
{
    m.Bev(Vec3(0, 0.05f, 0), Vec3(0.38f, 0.1f, 0.26f), RGBA8(74, 104, 150), 0.02f);
    m.B(Vec3(0, 0.1f, 0), Vec3(0.32f, 0.02f, 0.2f), SOIL);
    m.B(Vec3(0.1f, 0.11f, 0.04f), Vec3(0.06f, 0.03f, 0.05f), STONE);
    const uint32_t bark = RGBA8(96, 64, 50);
    m.BM(TZ(-0.02f, 0.11f, 0, 0.25f), Vec3(0, 0.07f, 0), Vec3(0.05f, 0.14f, 0.05f), bark);
    m.BM(TZ(-0.05f, 0.24f, 0, -0.5f), Vec3(0, 0.06f, 0), Vec3(0.04f, 0.13f, 0.04f), bark);
    m.BM(TZ(0.0f, 0.3f, 0, 0.9f), Vec3(0, 0.06f, 0), Vec3(0.03f, 0.13f, 0.03f), bark);
    const float r = (m.season == 1) ? 1.0f : 1.0f;
    (void)r;
    const uint32_t bloom = m.season == 2 ? RGBA8(236, 130, 80) : m.season == 3 ? RGBA8(250, 236, 240) : BLOSSOM;
    m.Bev(Vec3(0.04f, 0.38f, 0), Vec3(0.2f, 0.1f, 0.16f), bloom, 0.025f);
    m.Bev(Vec3(-0.1f, 0.33f, 0.02f), Vec3(0.14f, 0.08f, 0.12f), ShadeColor(bloom, 0.92f), 0.02f);
    m.Bev(Vec3(0.12f, 0.31f, -0.02f), Vec3(0.12f, 0.07f, 0.12f), ShadeColor(bloom, 1.05f), 0.02f);
    m.B(Vec3(0.0f, 0.44f, 0.0f), Vec3(0.1f, 0.05f, 0.1f), bloom, BOX_WAVING);
}

void CherryScreen(ModelCtx& m)
{
    for (int i = 0; i < 3; ++i)
    {
        const float x = -0.6f + i * 0.6f;
        const Mat34 p = TY(x, 0, 0, (i & 1) ? 0.3f : -0.3f);
        m.BevM(p, Vec3(0, 0.76f, 0), Vec3(0.6f, 1.44f, 0.05f), LACQUER, 0.02f);
        m.BM(p, Vec3(0, 0.8f, 0), Vec3(0.5f, 1.24f, 0.06f), CREAM);
        m.BM(p, Vec3(0, 0.03f, 0), Vec3(0.12f, 0.06f, 0.2f), LACQUER_D);
        // a painted branch with blossoms crossing the panels
        m.BM(p * TZ(0, 0.8f + (i - 1) * 0.12f, 0.033f, 0.35f - i * 0.1f), Vec3(), Vec3(0.5f, 0.025f, 0.004f), RGBA8(90, 60, 52), BOX_NO_SHADOW);
        for (int k = 0; k < 3; ++k)
        {
            const Vec3 c = p.Point(Vec3(-0.17f + k * 0.17f, 0.84f + (i - 1) * 0.12f + (k - 1) * 0.06f + 0.08f * H01(i, k), 0.036f));
            Mat34 sav = m.root;
            m.root = m.root * T(c.x, c.y, c.z) * Mat34::RotateY((i & 1) ? 0.3f : -0.3f);
            Blossom(m, Vec3(), 0.07f, (k & 1) ? WHITE : PINK, false);
            m.root = sav;
        }
    }
}

void CherryScroll(ModelCtx& m)
{
    m.B(Vec3(0, 0.98f, 0.01f), Vec3(0.02f, 0.04f, 0.02f), GOLD);
    m.Bev(Vec3(0, 0.9f, 0.035f), Vec3(0.58f, 0.045f, 0.045f), LACQUER_D, 0.01f);
    m.B(Vec3(0, 0.53f, 0.018f), Vec3(0.5f, 0.74f, 0.012f), RGBA8(110, 140, 120));
    m.B(Vec3(0, 0.55f, 0.026f), Vec3(0.42f, 0.6f, 0.01f), CREAM, BOX_NO_SHADOW);
    m.B(Vec3(-0.06f, 0.46f, 0.033f), Vec3(0.3f, 0.12f, 0.006f), RGBA8(140, 146, 160), BOX_NO_SHADOW);
    m.B(Vec3(-0.06f, 0.54f, 0.033f), Vec3(0.18f, 0.06f, 0.006f), RGBA8(160, 166, 180), BOX_NO_SHADOW);
    m.B(Vec3(-0.06f, 0.585f, 0.034f), Vec3(0.08f, 0.03f, 0.006f), WHITE, BOX_NO_SHADOW);
    OctZ(m, Vec3(0.1f, 0.7f, 0.034f), 0.09f, 0.006f, RGBA8(220, 70, 60), BOX_NO_SHADOW);
    m.BM(TZ(0.12f, 0.42f, 0.034f, 0.7f), Vec3(), Vec3(0.16f, 0.012f, 0.006f), RGBA8(80, 60, 50), BOX_NO_SHADOW);
    Blossom(m, Vec3(0.16f, 0.46f, 0.035f), 0.05f, PINK, false);
    m.Bev(Vec3(0, 0.15f, 0.035f), Vec3(0.56f, 0.05f, 0.05f), LACQUER_D, 0.01f);
    for (int s = -1; s <= 1; s += 2) m.B(Vec3(s * 0.3f, 0.15f, 0.035f), Vec3(0.04f, 0.06f, 0.06f), GOLD);
}

void MusicBox(ModelCtx& m)
{
    const uint32_t box = RGBA8(236, 170, 186);
    m.Bev(Vec3(0, 0.085f, 0), Vec3(0.34f, 0.15f, 0.24f), box, 0.02f);
    m.B(Vec3(0, 0.02f, 0), Vec3(0.36f, 0.03f, 0.26f), GOLD);
    m.B(Vec3(0, 0.155f, 0), Vec3(0.35f, 0.015f, 0.25f), GOLD);
    m.B(Vec3(0, 0.163f, 0), Vec3(0.3f, 0.01f, 0.2f), RED_D);
    Blossom(m, Vec3(0, 0.09f, 0.122f), 0.07f, WHITE, false);
}
void MusicBoxAnim(ModelCtx& m)
{
    const float open = m.on ? 1.25f : 0.0f;
    const Mat34 lid = TX(0, 0.165f, -0.12f, -open);
    const uint32_t box = RGBA8(236, 170, 186);
    m.BM(lid, Vec3(0, 0.02f, 0.12f), Vec3(0.34f, 0.04f, 0.24f), box);
    m.BM(lid, Vec3(0, 0.0f, 0.12f), Vec3(0.3f, 0.01f, 0.2f), m.on ? RGBA8(200, 220, 240) : box);
    // wind-up key on the side
    m.BM(TX(0.19f, 0.09f, 0, m.on ? m.t * 1.5f : 0.0f), Vec3(0.02f, 0, 0), Vec3(0.03f, 0.08f, 0.03f), GOLD);
    if (!m.on) return;
    const Mat34 d = TY(0, 0.17f, 0.0f, m.t * 1.8f) * T(0, 0.01f * std::sin(m.t * 3.6f), 0);
    m.BM(d, Vec3(0, 0.02f, 0), Vec3(0.012f, 0.04f, 0.012f), GOLD);
    m.BM(d, Vec3(0, 0.06f, 0), Vec3(0.07f, 0.035f, 0.07f), PINK, BOX_NO_SHADOW);
    m.BM(d, Vec3(0, 0.09f, 0), Vec3(0.025f, 0.035f, 0.025f), WHITE, BOX_NO_SHADOW);
    m.BM(d, Vec3(0, 0.117f, 0), Vec3(0.025f, 0.025f, 0.025f), RGBA8(250, 214, 186), BOX_NO_SHADOW);
    m.BM(d, Vec3(0, 0.1f, 0), Vec3(0.09f, 0.008f, 0.008f), RGBA8(250, 214, 186), BOX_NO_SHADOW);
}

// =============================================================================================
// Snowy cabin
// =============================================================================================
constexpr uint32_t BARK = RGBA8(98, 66, 44), BARK_END = RGBA8(214, 172, 120);

void Log(ModelCtx& m, const Mat34& at, float len, float r)
{
    m.BM(at, Vec3(), Vec3(len, r, r * 0.7f), BARK);
    m.BM(at, Vec3(), Vec3(len, r * 0.7f, r), BARK);
    for (int s = -1; s <= 1; s += 2) m.BM(at, Vec3(s * len * 0.5f, 0, 0), Vec3(0.02f, r * 0.8f, r * 0.8f), BARK_END);
}

void CabinBed(ModelCtx& m)
{
    for (int i = 0; i < 4; ++i)
    {
        const bool head = (i & 2) == 0;
        const float ph = head ? 1.05f : 0.7f;
        Log(m, TZ((i & 1) ? 0.42f : -0.42f, ph * 0.5f, head ? -0.92f : 0.92f, PI * 0.5f), ph, 0.15f);
    }
    Log(m, T(0, 0.58f, -0.93f), 0.72f, 0.13f);
    Log(m, T(0, 0.8f, -0.93f), 0.72f, 0.13f);
    Log(m, T(0, 0.46f, 0.93f), 0.72f, 0.13f);
    for (int s = -1; s <= 1; s += 2) m.B(Vec3(s * 0.42f, 0.26f, 0), Vec3(0.1f, 0.14f, 1.72f), BARK);
    m.Bev(Vec3(0, 0.37f, 0), Vec3(0.82f, 0.16f, 1.76f), CREAM, 0.04f);
    const uint32_t plaid = RGBA8(70, 112, 82), stripe = RGBA8(186, 64, 54);
    m.Bev(Vec3(0, 0.44f, 0.22f), Vec3(0.88f, 0.08f, 1.32f), plaid, 0.03f);
    for (int k = -1; k <= 1; ++k)
    {
        m.B(Vec3(k * 0.28f, 0.483f, 0.22f), Vec3(0.06f, 0.01f, 1.3f), stripe, BOX_NO_SHADOW);
        m.B(Vec3(0, 0.485f, 0.22f + k * 0.4f), Vec3(0.86f, 0.01f, 0.06f), stripe, BOX_NO_SHADOW);
    }
    m.Bev(Vec3(0, 0.49f, 0.62f), Vec3(0.92f, 0.07f, 0.34f), RGBA8(232, 228, 220), 0.03f);
    m.Bev(Vec3(0, 0.52f, -0.68f), Vec3(0.6f, 0.12f, 0.28f), WHITE, 0.045f);
}

void CabinArmchair(ModelCtx& m)
{
    const uint32_t rust = RGBA8(164, 74, 56), rustL = RGBA8(190, 98, 70), rustD = RGBA8(128, 58, 46);
    Legs(m, 0.34f, 0.3f, 0.1f, 0.07f, WOOD_D);
    m.Bev(Vec3(0, 0.25f, 0.02f), Vec3(0.84f, 0.3f, 0.78f), rust, 0.05f);
    m.Bev(Vec3(0, 0.44f, 0.08f), Vec3(0.58f, 0.12f, 0.6f), rustL, 0.04f);
    m.Bev(Vec3(0, 0.7f, -0.3f), Vec3(0.84f, 0.62f, 0.2f), rust, 0.06f);
    for (int s = -1; s <= 1; s += 2) m.Bev(Vec3(s * 0.36f, 0.52f, 0.02f), Vec3(0.14f, 0.24f, 0.78f), rustD, 0.05f);
    // knit blanket over the back
    m.BM(TZ(0.16f, 0.86f, -0.24f, -0.15f), Vec3(), Vec3(0.36f, 0.34f, 0.26f), CREAM);
    m.BM(TZ(0.16f, 0.86f, -0.24f, -0.15f), Vec3(0, 0.06f, 0), Vec3(0.37f, 0.05f, 0.27f), RGBA8(120, 160, 200));
}

void CabinFurRug(ModelCtx& m)
{
    const uint32_t fur = RGBA8(236, 232, 226), furD = RGBA8(214, 208, 200);
    m.B(Vec3(0, 0.014f, 0), Vec3(1.5f, 0.028f, 1.0f), fur, BOX_NO_SHADOW);
    m.B(Vec3(0, 0.012f, 0), Vec3(1.0f, 0.024f, 1.6f), fur, BOX_NO_SHADOW);
    for (int c = 0; c < 4; ++c)
        m.BM(TY((c & 1) ? 0.62f : -0.62f, 0.01f, (c & 2) ? 0.62f : -0.62f, PI * 0.25f), Vec3(), Vec3(0.34f, 0.02f, 0.16f), furD, BOX_NO_SHADOW);
    for (int i = 0; i < 6; ++i)
        m.B(Vec3(-0.5f + H01(i, 3), 0.03f, -0.5f + H01(i, 4)), Vec3(0.2f, 0.012f, 0.14f), WHITE, BOX_NO_SHADOW);
}

void CabinCandles(ModelCtx& m)
{
    OctY(m, Vec3(0, 0.015f, 0), 0.36f, 0.03f, BRASS);
    static const float hs[3] = {0.22f, 0.3f, 0.16f};
    static const Vec3 ps[3] = {Vec3(-0.08f, 0, 0.04f), Vec3(0.05f, 0, -0.04f), Vec3(0.09f, 0, 0.08f)};
    for (int i = 0; i < 3; ++i)
    {
        OctY(m, ps[i] + Vec3(0, 0.03f + hs[i] * 0.5f, 0), 0.07f, hs[i], RGBA8(244, 232, 206));
        m.B(ps[i] + Vec3(0.03f, 0.03f + hs[i] * 0.8f, 0.02f), Vec3(0.02f, hs[i] * 0.3f, 0.02f), WHITE);
        m.B(ps[i] + Vec3(0, 0.04f + hs[i], 0), Vec3(0.01f, 0.025f, 0.01f), SOOT);
    }
}
void CabinCandlesAnim(ModelCtx& m)
{
    static const float hs[3] = {0.22f, 0.3f, 0.16f};
    static const Vec3 ps[3] = {Vec3(-0.08f, 0, 0.04f), Vec3(0.05f, 0, -0.04f), Vec3(0.09f, 0, 0.08f)};
    for (int i = 0; i < 3; ++i) Flame(m, ps[i] + Vec3(0, 0.05f + hs[i], 0), 0.07f, i * 1.9f);
}

void CabinSnowglobe(ModelCtx& m)
{
    m.Bev(Vec3(0, 0.05f, 0), Vec3(0.26f, 0.1f, 0.26f), WOOD_D, 0.02f);
    m.B(Vec3(0, 0.09f, 0), Vec3(0.27f, 0.02f, 0.27f), GOLD);
    m.B(Vec3(0, 0.11f, 0), Vec3(0.2f, 0.03f, 0.2f), WHITE);
    for (int k = 0; k < 3; ++k) m.B(Vec3(0.05f, 0.15f + k * 0.04f, -0.02f), Vec3(0.09f - k * 0.025f, 0.05f, 0.09f - k * 0.025f), PINE);
    m.B(Vec3(-0.05f, 0.15f, 0.02f), Vec3(0.07f, 0.06f, 0.06f), RED);
    m.B(Vec3(-0.05f, 0.19f, 0.02f), Vec3(0.08f, 0.025f, 0.07f), WHITE);
    for (int r = 0; r < 2; ++r)
    {
        RenderBox& g = m.BM(TY(0, 0.25f, 0, r * PI * 0.25f), Vec3(), Vec3(0.25f, 0.28f, 0.25f), RGBA8(214, 236, 250, 46), BOX_NO_SHADOW);
        g.pixelDensity = 0;
    }
}
void CabinSnowglobeAnim(ModelCtx& m)
{
    const float speed = 0.25f + 2.5f * m.kick;
    for (int i = 0; i < 7; ++i)
    {
        const float ph = i * 1.7f, tt = m.t * speed + ph;
        const float y = 0.14f + std::fmod(1000.0f - m.t * (0.03f + 0.08f * m.kick) + i * 0.031f, 0.22f);
        m.B(Vec3(0.08f * std::sin(tt), y, 0.08f * std::cos(tt * 1.3f)), Vec3(0.014f, 0.014f, 0.014f), WHITE, BOX_NO_SHADOW);
    }
}

void CabinWreath(ModelCtx& m)
{
    const Vec3 c(0, 0.55f, 0.06f);
    for (int i = 0; i < 10; ++i)
    {
        const float a = 2.0f * PI * i / 10.0f;
        const Vec3 p = c + Vec3(0.26f * std::cos(a), 0.26f * std::sin(a), (i & 1) ? 0.01f : 0.0f);
        m.BM(TZ(p.x, p.y, p.z, a + 0.4f), Vec3(), Vec3(0.18f, 0.12f, 0.1f), (i & 1) ? PINE : LEAF_D);
        if (m.season == 3 && std::sin(a) > 0.2f) m.BM(TZ(p.x, p.y + 0.05f, p.z, a + 0.4f), Vec3(), Vec3(0.12f, 0.03f, 0.09f), WHITE);
        if (i % 3 == 0) m.B(p + Vec3(0.03f, 0.02f, 0.06f), Vec3(0.045f, 0.045f, 0.045f), RED, BOX_NO_SHADOW);
    }
    for (int s = -1; s <= 1; s += 2) m.BM(TZ(c.x + s * 0.07f, c.y - 0.28f, c.z + 0.07f, s * 0.5f), Vec3(), Vec3(0.12f, 0.08f, 0.03f), RED);
    for (int s = -1; s <= 1; s += 2) m.BM(TZ(c.x + s * 0.05f, c.y - 0.38f, c.z + 0.07f, s * 0.3f), Vec3(), Vec3(0.04f, 0.14f, 0.02f), RED_D);
    m.B(Vec3(c.x, c.y - 0.28f, c.z + 0.08f), Vec3(0.05f, 0.05f, 0.04f), RED_D);
}

void CabinFirewood(ModelCtx& m)
{
    static const int rows[3] = {3, 3, 2};
    for (int r = 0; r < 3; ++r)
        for (int i = 0; i < rows[r]; ++i)
        {
            const float z = (i - (rows[r] - 1) * 0.5f) * 0.24f;
            Log(m, TY(0.02f * ((i + r) & 1), 0.11f + r * 0.2f, z, PI * 0.0f + 0.04f * (i - 1)), 0.9f, 0.2f);
        }
    m.BM(TZ(0.38f, 0.75f, 0.0f, -0.5f), Vec3(0, 0.0f, 0), Vec3(0.04f, 0.4f, 0.04f), WOOD_L);
    m.BM(TZ(0.38f, 0.75f, 0.0f, -0.5f), Vec3(0.04f, 0.17f, 0), Vec3(0.1f, 0.07f, 0.02f), SILVER);
}

// =============================================================================================
// Seaside
// =============================================================================================
constexpr uint32_t SEA = RGBA8(84, 150, 212), DRIFT = RGBA8(196, 178, 150), SAND = RGBA8(232, 214, 176);

void SeasideDeckChair(ModelCtx& m)
{
    for (int s = -1; s <= 1; s += 2)
    {
        m.BM(TX(s * 0.3f, 0.32f, 0.0f, -0.75f), Vec3(), Vec3(0.05f, 0.05f, 0.9f), WOOD_L);
        m.BM(TX(s * 0.3f, 0.3f, 0.06f, 0.85f), Vec3(), Vec3(0.05f, 0.05f, 0.76f), WOOD);
        m.B(Vec3(s * 0.3f, 0.4f, 0.12f), Vec3(0.05f, 0.04f, 0.4f), WOOD_L);
    }
    for (int k = 0; k < 4; ++k)
    {
        const float x = -0.21f + k * 0.14f;
        const uint32_t c = (k & 1) ? WHITE : SEA;
        m.BM(TX(x, 0.34f, 0.12f, -0.12f), Vec3(), Vec3(0.14f, 0.03f, 0.46f), c);
        m.BM(TX(x, 0.62f, -0.2f, -0.95f), Vec3(), Vec3(0.14f, 0.03f, 0.56f), c);
    }
    m.Bev(Vec3(0, 0.84f, -0.32f), Vec3(0.3f, 0.12f, 0.1f), WHITE, 0.03f);
}

void SeasideShellLamp(ModelCtx& m)
{
    OctY(m, Vec3(0, 0.03f, 0), 0.28f, 0.06f, SAND);
    m.BM(TZ(0, 0.06f, 0, 0.12f), Vec3(0, 0.12f, 0), Vec3(0.04f, 0.24f, 0.04f), DRIFT);
    for (int i = 0; i < 6; ++i)
    {
        const float a = -0.75f + i * 0.3f;
        m.GlowM(TZ(0, 0.3f, 0, a), Vec3(0, 0.12f, 0), Vec3(0.075f, 0.26f, 0.06f + 0.01f * (i & 1)), (i & 1) ? RGBA8(255, 206, 186) : RGBA8(255, 226, 206), 140);
    }
    m.B(Vec3(0, 0.3f, 0.0f), Vec3(0.08f, 0.05f, 0.08f), RGBA8(250, 190, 170));
}

void SeasideShipWheel(ModelCtx& m) { m.B(Vec3(0, 0.5f, 0.012f), Vec3(0.08f, 0.08f, 0.024f), WOOD_DD); }
void SeasideShipWheelAnim(ModelCtx& m)
{
    const Mat34 w = TZ(0, 0.5f, 0.06f, m.spin);
    Mat34 sav = m.root;
    m.root = m.root * w;
    RingZ(m, Vec3(), 0.27f, 10, 0.06f, 0.05f, WOOD, WOOD_L);
    OctZ(m, Vec3(), 0.13f, 0.08f, WOOD_D);
    m.B(Vec3(0, 0, 0.045f), Vec3(0.05f, 0.05f, 0.02f), BRASS);
    for (int i = 0; i < 8; ++i)
    {
        const float a = i * PI * 0.25f;
        m.BM(Mat34::RotateZ(a), Vec3(0, 0.27f, 0), Vec3(0.03f, 0.3f, 0.03f), WOOD_L);
        m.BM(Mat34::RotateZ(a), Vec3(0, 0.38f, 0), Vec3(0.045f, 0.1f, 0.045f), WOOD_D);
    }
    m.root = sav;
}

void SeasideLifeRing(ModelCtx& m)
{
    RingZ(m, Vec3(0, 0.5f, 0.05f), 0.25f, 12, 0.13f, 0.1f, RED, WHITE);
    for (int i = 0; i < 4; ++i)
    {
        const float a = PI * 0.25f + i * PI * 0.5f;
        m.BM(TZ(0.25f * std::cos(a), 0.5f + 0.25f * std::sin(a), 0.05f, a), Vec3(), Vec3(0.16f, 0.03f, 0.12f), CREAM);
    }
    m.B(Vec3(0, 0.86f, 0.02f), Vec3(0.03f, 0.08f, 0.03f), DRIFT);
}

void SeasideBottle(ModelCtx& m)
{
    for (int s = -1; s <= 1; s += 2) m.Bev(Vec3(s * 0.13f, 0.04f, 0), Vec3(0.05f, 0.08f, 0.18f), WOOD_D, 0.012f);
    m.B(Vec3(0, 0.02f, 0), Vec3(0.34f, 0.03f, 0.08f), WOOD);
    m.B(Vec3(-0.02f, 0.11f, 0), Vec3(0.22f, 0.035f, 0.07f), WOOD_D);
    m.B(Vec3(-0.02f, 0.165f, 0), Vec3(0.015f, 0.09f, 0.015f), WOOD_DD);
    m.B(Vec3(-0.01f, 0.17f, 0), Vec3(0.1f, 0.07f, 0.01f), WHITE);
    m.B(Vec3(-0.09f, 0.155f, 0), Vec3(0.05f, 0.05f, 0.01f), WHITE);
    m.B(Vec3(-0.02f, 0.098f, 0), Vec3(0.3f, 0.014f, 0.12f), SKY);
    m.B(Vec3(0.24f, 0.14f, 0), Vec3(0.04f, 0.05f, 0.05f), DRIFT);
    for (int r = 0; r < 2; ++r)
    {
        RenderBox& g = m.BM(TX(-0.02f, 0.14f, 0, r * PI * 0.25f), Vec3(), Vec3(0.36f, 0.16f, 0.16f), RGBA8(170, 226, 206, 60), BOX_NO_SHADOW);
        g.pixelDensity = 0;
    }
    RenderBox& n = m.B(Vec3(0.2f, 0.14f, 0), Vec3(0.06f, 0.07f, 0.07f), RGBA8(170, 226, 206, 70), BOX_NO_SHADOW);
    n.pixelDensity = 0;
}

void SeasideLighthouse(ModelCtx& m)
{
    m.Bev(Vec3(0, 0.05f, 0), Vec3(0.42f, 0.1f, 0.4f), STONE, 0.03f);
    m.B(Vec3(0.12f, 0.1f, 0.1f), Vec3(0.12f, 0.06f, 0.1f), STONE_D);
    for (int k = 0; k < 4; ++k)
    {
        const float w = 0.26f - k * 0.025f;
        OctY(m, Vec3(0, 0.17f + k * 0.12f, 0), w, 0.12f, (k & 1) ? WHITE : RED);
    }
    m.B(Vec3(0, 0.66f, 0), Vec3(0.26f, 0.03f, 0.26f), IRON);
    m.Glow(Vec3(0, 0.735f, 0), Vec3(0.12f, 0.12f, 0.12f), RGBA8(255, 232, 150), 220);
    for (int i = 0; i < 4; ++i) m.B(Vec3((i & 1) ? 0.07f : -0.07f, 0.735f, (i & 2) ? 0.07f : -0.07f), Vec3(0.02f, 0.12f, 0.02f), IRON);
    OctY(m, Vec3(0, 0.82f, 0), 0.18f, 0.06f, RED);
    m.B(Vec3(0, 0.87f, 0), Vec3(0.07f, 0.05f, 0.07f), RED_D);
}
void SeasideLighthouseAnim(ModelCtx& m)
{
    if (!m.lit) return;
    RenderBox& b = m.BM(TY(0, 0.735f, 0, m.t * 1.4f), Vec3(0.26f, 0, 0), Vec3(0.42f, 0.05f, 0.05f), RGBA8(255, 240, 180, 110), BOX_EMISSIVE | BOX_NO_SHADOW);
    b.emissive = 160;
    b.pixelDensity = 0;
}

void FishTank(ModelCtx& m)
{
    m.Bev(Vec3(0, 0.3f, 0), Vec3(1.9f, 0.6f, 0.78f), WOOD_D, 0.03f);
    for (int s = -1; s <= 1; s += 2)
    {
        m.Bev(Vec3(s * 0.46f, 0.3f, 0.39f), Vec3(0.84f, 0.46f, 0.03f), WOOD, 0.012f);
        m.B(Vec3(s * 0.1f, 0.3f, 0.41f), Vec3(0.04f, 0.08f, 0.03f), BRASS);
    }
    m.B(Vec3(0, 0.63f, 0), Vec3(1.9f, 0.06f, 0.78f), IRON);
    m.B(Vec3(0, 1.27f, 0), Vec3(1.9f, 0.06f, 0.78f), IRON);
    for (int i = 0; i < 4; ++i) m.B(Vec3((i & 1) ? 0.925f : -0.925f, 0.95f, (i & 2) ? 0.36f : -0.36f), Vec3(0.05f, 0.62f, 0.05f), IRON);
    m.B(Vec3(0, 0.685f, 0), Vec3(1.8f, 0.05f, 0.7f), SAND);
    m.B(Vec3(0.5f, 0.72f, -0.1f), Vec3(0.2f, 0.08f, 0.16f), STONE);
    m.B(Vec3(0.6f, 0.71f, 0.12f), Vec3(0.1f, 0.05f, 0.1f), STONE_D);
    // little castle
    m.B(Vec3(-0.55f, 0.79f, -0.15f), Vec3(0.18f, 0.18f, 0.14f), RGBA8(214, 190, 150));
    m.B(Vec3(-0.55f, 0.92f, -0.15f), Vec3(0.08f, 0.1f, 0.08f), RGBA8(214, 190, 150));
    m.B(Vec3(-0.55f, 0.76f, -0.078f), Vec3(0.06f, 0.08f, 0.01f), SOOT);
    for (int k = 0; k < 5; ++k)
    {
        const float x = -0.8f + k * 0.38f + 0.1f * H01(k, 1), z = -0.25f + 0.2f * H01(k, 2);
        for (int s = 0; s < 3; ++s)
            m.B(Vec3(x + 0.02f * (s & 1), 0.76f + s * 0.12f, z), Vec3(0.05f, 0.14f, 0.03f), s == 2 ? LEAF_L : LEAF, BOX_WAVING | BOX_NO_SHADOW);
    }
    RenderBox& w = m.B(Vec3(0, 0.95f, 0), Vec3(1.82f, 0.56f, 0.72f), RGBA8(110, 190, 230, 70), BOX_NO_SHADOW | (m.lit ? BOX_EMISSIVE : 0));
    w.emissive = 40;
    w.pixelDensity = 0;
    m.Glow(Vec3(0, 1.235f, 0), Vec3(1.6f, 0.02f, 0.5f), RGBA8(200, 240, 255), 120);
}
void FishTankAnim(ModelCtx& m)
{
    static const uint32_t cols[4] = {RGBA8(255, 140, 50), RGBA8(90, 160, 255), RGBA8(255, 214, 80), RGBA8(255, 130, 170)};
    for (int i = 0; i < 4; ++i)
    {
        const float sp = 0.3f + 0.08f * i, ph = i * 1.9f + static_cast<float>(m.seed & 7);
        const float a = m.t * sp + ph;
        const float x = 0.66f * std::sin(a), dx = std::cos(a);
        const float z = 0.2f * std::sin(a * 1.7f + i), y = 0.88f + 0.12f * std::sin(m.t * 0.45f + ph * 2.0f);
        const Mat34 f = TY(x, y, z, dx >= 0 ? PI * 0.5f : -PI * 0.5f) * Mat34::RotateY(0.25f * std::cos(a * 1.7f + i));
        m.BM(f, Vec3(), Vec3(0.035f, 0.07f, 0.12f), cols[i], BOX_NO_SHADOW);
        m.BM(f * TY(0, 0, -0.07f, 0.45f * std::sin(m.t * 9.0f + ph)), Vec3(0, 0, -0.02f), Vec3(0.01f, 0.07f, 0.045f), ShadeColor(cols[i], 0.85f), BOX_NO_SHADOW);
        m.BM(f, Vec3(0, 0.015f, 0.04f), Vec3(0.04f, 0.015f, 0.015f), SOOT, BOX_NO_SHADOW);
    }
}

// =============================================================================================
// Jungle
// =============================================================================================
constexpr uint32_t BAMBOO = RGBA8(204, 184, 104), RATTAN = RGBA8(218, 184, 124), RATTAN_D = RGBA8(176, 140, 86);

void JungleTikiTorch(ModelCtx& m)
{
    m.B(Vec3(0, 0.7f, 0), Vec3(0.08f, 1.4f, 0.08f), BAMBOO);
    for (float y : {0.3f, 0.65f, 1.0f, 1.32f}) m.B(Vec3(0, y, 0), Vec3(0.095f, 0.03f, 0.095f), RGBA8(150, 130, 70));
    OctY(m, Vec3(0, 1.48f, 0), 0.22f, 0.16f, RATTAN_D);
    m.BM(TY(0, 1.48f, 0, 0.4f), Vec3(), Vec3(0.235f, 0.03f, 0.05f), RATTAN);
    m.BM(TY(0, 1.48f, 0, -0.4f), Vec3(), Vec3(0.235f, 0.03f, 0.05f), RATTAN);
    m.B(Vec3(0, 1.57f, 0), Vec3(0.16f, 0.02f, 0.16f), SOOT);
}
void JungleTikiTorchAnim(ModelCtx& m) { Flame(m, Vec3(0, 1.58f, 0), 0.26f, static_cast<float>(m.seed & 31)); }

void JungleMonstera(ModelCtx& m)
{
    Pot(m, 0, 0, 0.4f, 0.36f, RGBA8(226, 214, 196));
    m.B(Vec3(0, 0.2f, 0.205f), Vec3(0.3f, 0.04f, 0.01f), RGBA8(90, 150, 140));
    for (int i = 0; i < 6; ++i)
    {
        const float a = i * PI / 3.0f + 0.3f, tilt = 0.4f + 0.25f * (i & 1), len = 0.45f + 0.18f * H01(i, 5);
        const Mat34 st = TY(0, 0.34f, 0, a) * Mat34::RotateX(tilt);
        m.BM(st, Vec3(0, len * 0.5f, 0), Vec3(0.025f, len, 0.025f), LEAF_D, BOX_WAVING);
        const Mat34 lf = st * T(0, len, 0) * Mat34::RotateX(0.9f);
        const uint32_t c = (i & 1) ? LEAF : RGBA8(76, 150, 76);
        m.BM(lf, Vec3(-0.08f, 0, 0.12f), Vec3(0.13f, 0.02f, 0.3f), c, BOX_WAVING);
        m.BM(lf, Vec3(0.08f, 0, 0.12f), Vec3(0.13f, 0.02f, 0.3f), c, BOX_WAVING);
        m.BM(lf, Vec3(0, 0.004f, 0.12f), Vec3(0.02f, 0.02f, 0.28f), LEAF_L, BOX_WAVING);
    }
}

void JungleRattanChair(ModelCtx& m)
{
    OctY(m, Vec3(0, 0.18f, 0), 0.34f, 0.36f, RATTAN_D);
    OctY(m, Vec3(0, 0.03f, 0), 0.46f, 0.06f, RATTAN_D);
    OctY(m, Vec3(0, 0.41f, 0.04f), 0.6f, 0.1f, RATTAN);
    for (int i = 0; i < 9; ++i)
    {
        const float a = -1.3f + i * 0.325f;
        m.BM(TZ(0, 0.46f, -0.24f, a) * Mat34::RotateX(-0.25f), Vec3(0, 0.42f, 0), Vec3(0.12f, 0.84f, 0.05f), (i & 1) ? RATTAN : RATTAN_D);
    }
    m.Bev(Vec3(0, 0.49f, 0.06f), Vec3(0.5f, 0.08f, 0.46f), RGBA8(80, 172, 160), 0.035f);
    m.Bev(Vec3(0, 0.66f, -0.18f), Vec3(0.36f, 0.24f, 0.1f), RGBA8(240, 196, 110), 0.04f);
}

void JungleMask(ModelCtx& m)
{
    m.Bev(Vec3(0, 0.48f, 0.05f), Vec3(0.36f, 0.64f, 0.08f), WOOD, 0.02f);
    m.B(Vec3(0, 0.68f, 0.1f), Vec3(0.32f, 0.06f, 0.04f), WOOD_D);
    for (int s = -1; s <= 1; s += 2)
    {
        m.B(Vec3(s * 0.085f, 0.6f, 0.095f), Vec3(0.1f, 0.08f, 0.02f), WHITE);
        m.Glow(Vec3(s * 0.085f, 0.6f, 0.107f), Vec3(0.045f, 0.045f, 0.01f), RGBA8(90, 230, 200), 200);
        m.B(Vec3(s * 0.15f, 0.44f, 0.095f), Vec3(0.03f, 0.18f, 0.012f), RGBA8(80, 172, 160), BOX_NO_SHADOW);
    }
    m.B(Vec3(0, 0.5f, 0.12f), Vec3(0.06f, 0.14f, 0.06f), WOOD_L);
    m.B(Vec3(0, 0.34f, 0.095f), Vec3(0.22f, 0.08f, 0.03f), SOOT);
    for (int k = -2; k <= 2; ++k) m.B(Vec3(k * 0.04f, 0.36f, 0.108f), Vec3(0.025f, 0.03f, 0.01f), WHITE, BOX_NO_SHADOW);
    static const uint32_t fe[5] = {RED, BUTTER, LEAF, BUTTER, RED};
    for (int i = 0; i < 5; ++i) m.BM(TZ((i - 2) * 0.07f, 0.82f, 0.03f, -(i - 2) * 0.25f), Vec3(0, 0.09f, 0), Vec3(0.05f, 0.2f, 0.02f), fe[i]);
}

void JungleDrum(ModelCtx& m)
{
    OctY(m, Vec3(0, 0.3f, 0), 0.44f, 0.5f, WOOD);
    OctY(m, Vec3(0, 0.1f, 0), 0.46f, 0.06f, RED_D);
    OctY(m, Vec3(0, 0.5f, 0), 0.46f, 0.05f, RED_D);
    for (int i = 0; i < 8; ++i)
    {
        const float a = i * PI * 0.25f;
        m.BM(TY(0, 0.3f, 0, a), Vec3(0, 0, 0.225f), Vec3(0.03f, 0.36f, 0.015f), CREAM);
    }
}
void JungleDrumAnim(ModelCtx& m)
{
    const float b = 1.0f + 0.5f * m.kick * std::sin(m.t * 40.0f);
    OctY(m, Vec3(0, 0.545f + 0.01f * (b - 1.0f), 0), 0.44f, 0.03f * b, RGBA8(236, 220, 186));
}

void JungleParrotPerch(ModelCtx& m)
{
    m.Bev(Vec3(0, 0.04f, 0), Vec3(0.42f, 0.08f, 0.42f), WOOD_D, 0.02f);
    m.B(Vec3(0, 0.7f, 0), Vec3(0.06f, 1.3f, 0.06f), WOOD);
    m.Bev(Vec3(0, 1.32f, 0), Vec3(0.62f, 0.05f, 0.05f), WOOD_L, 0.012f);
    m.B(Vec3(0.26f, 1.3f, 0), Vec3(0.1f, 0.06f, 0.1f), BRASS);
    m.B(Vec3(0.26f, 1.335f, 0), Vec3(0.07f, 0.02f, 0.07f), BUTTER);
}
void JungleParrotPerchAnim(ModelCtx& m)
{
    const float hop = m.kick * std::fabs(std::sin(m.t * 14.0f)) * 0.06f;
    const Mat34 p = T(-0.12f, 1.345f + hop + 0.006f * std::sin(m.t * 2.2f), 0);
    const uint32_t r = RGBA8(222, 58, 52);
    m.BM(p, Vec3(0, 0.11f, 0), Vec3(0.12f, 0.2f, 0.13f), r);
    m.BM(p, Vec3(0, 0.08f, 0.055f), Vec3(0.08f, 0.1f, 0.03f), BUTTER);
    const float flap = m.kick * 0.9f * std::fabs(std::sin(m.t * 18.0f));
    for (int s = -1; s <= 1; s += 2)
    {
        const Mat34 w = p * TZ(s * 0.065f, 0.18f, -0.01f, s * flap);
        m.BM(w, Vec3(s * 0.005f, -0.07f, 0), Vec3(0.03f, 0.16f, 0.11f), RGBA8(60, 120, 220));
        m.BM(w, Vec3(s * 0.006f, -0.13f, -0.02f), Vec3(0.03f, 0.06f, 0.08f), BUTTER);
    }
    m.BM(p * TX(0, 0.04f, -0.07f, 0.6f), Vec3(0, -0.1f, 0), Vec3(0.06f, 0.22f, 0.03f), RGBA8(60, 120, 220));
    const float look = 0.7f * std::sin(m.t * 0.6f + m.seed) * (std::sin(m.t * 0.21f) > 0 ? 1.0f : 0.2f);
    const Mat34 h = p * TY(0, 0.25f, 0.01f, look);
    m.BM(h, Vec3(), Vec3(0.11f, 0.11f, 0.11f), r);
    m.BM(h, Vec3(0, -0.01f, 0.065f), Vec3(0.05f, 0.06f, 0.05f), RGBA8(60, 56, 54));
    m.BM(h, Vec3(0, 0.0f, 0.075f), Vec3(0.04f, 0.03f, 0.04f), CREAM);
    for (int s = -1; s <= 1; s += 2)
    {
        m.BM(h, Vec3(s * 0.056f, 0.02f, 0.02f), Vec3(0.01f, 0.04f, 0.04f), WHITE, BOX_NO_SHADOW);
        m.BM(h, Vec3(s * 0.06f, 0.02f, 0.022f), Vec3(0.01f, 0.02f, 0.02f), SOOT, BOX_NO_SHADOW);
    }
}

// =============================================================================================
// Crystal / magic
// =============================================================================================
void CrystalLamp(ModelCtx& m)
{
    OctY(m, Vec3(0, 0.04f, 0), 0.36f, 0.08f, SILVER);
    for (int i = 0; i < 4; ++i) m.BM(TY(0, 0.18f + i * 0.2f, 0, i * 0.4f), Vec3(), Vec3(0.05f, 0.21f, 0.05f), i & 1 ? SILVER : RGBA8(170, 176, 200));
    m.B(Vec3(0, 0.92f, 0), Vec3(0.16f, 0.04f, 0.16f), SILVER);
    m.Glow(Vec3(0, 1.12f, 0), Vec3(0.28f, 0.34f, 0.28f), VIOLET, 200);
    m.GlowM(TY(0, 1.13f, 0, PI * 0.25f), Vec3(), Vec3(0.22f, 0.44f, 0.22f), RGBA8(214, 180, 255), 220);
    m.GlowM(TY(0, 1.36f, 0, PI * 0.25f), Vec3(), Vec3(0.1f, 0.1f, 0.1f), RGBA8(240, 220, 255), 255);
}

void CrystalOrb(ModelCtx& m)
{
    OctY(m, Vec3(0, 0.04f, 0), 0.26f, 0.08f, RGBA8(90, 90, 120));
    for (int i = 0; i < 3; ++i)
        m.BM(TY(0, 0.08f, 0, i * 2.0f * PI / 3.0f) * Mat34::RotateX(-0.35f), Vec3(0, 0.08f, 0.0f), Vec3(0.03f, 0.18f, 0.03f), SILVER);
}
void CrystalOrbAnim(ModelCtx& m)
{
    const float y = 0.36f + 0.03f * std::sin(m.t * 1.6f);
    const uint8_t em = static_cast<uint8_t>(150 + 80 * (0.5f + 0.5f * std::sin(m.t * 2.3f)));
    for (int r = 0; r < 3; ++r)
        m.GlowM(TY(0, y, 0, r * PI / 6.0f + m.t * 0.3f) * Mat34::RotateX(r * 0.5f), Vec3(), Vec3(0.2f, 0.2f, 0.2f), r ? RGBA8(140, 220, 255) : CYAN, em);
    m.GlowM(TY(0, y, 0, -m.t * 1.2f), Vec3(), Vec3(0.09f, 0.09f, 0.09f), WHITE, 255);
}

void CrystalCluster(ModelCtx& m)
{
    m.Bev(Vec3(0, 0.07f, 0), Vec3(0.66f, 0.14f, 0.52f), RGBA8(74, 74, 100), 0.03f);
    m.B(Vec3(0.15f, 0.15f, 0.1f), Vec3(0.24f, 0.1f, 0.2f), RGBA8(90, 90, 120));
    static const float xs[6] = {0.0f, -0.18f, 0.18f, -0.08f, 0.12f, 0.24f};
    static const float zs[6] = {-0.05f, 0.05f, -0.1f, 0.14f, 0.12f, 0.08f};
    static const float ls[6] = {0.8f, 0.5f, 0.55f, 0.35f, 0.4f, 0.28f};
    static const uint32_t cs[3] = {VIOLET, CPINK, CYAN};
    for (int i = 0; i < 6; ++i)
    {
        const Mat34 c = T(xs[i], 0.12f, zs[i]) * Mat34::RotateZ(-xs[i] * 1.4f) * Mat34::RotateX(zs[i] * 2.0f) * Mat34::RotateY(i * 0.7f);
        const float w = 0.08f + ls[i] * 0.12f;
        m.GlowM(c, Vec3(0, ls[i] * 0.45f, 0), Vec3(w, ls[i] * 0.9f, w), cs[i % 3], 170);
        m.GlowM(c * TY(0, ls[i] * 0.93f, 0, PI * 0.25f), Vec3(), Vec3(w * 0.55f, w * 0.7f, w * 0.55f), ShadeColor(cs[i % 3], 1.2f), 230);
    }
}

void CrystalCanopyBed(ModelCtx& m)
{
    const uint32_t post = RGBA8(232, 232, 244), navy = RGBA8(52, 62, 124);
    for (int i = 0; i < 4; ++i)
    {
        const Vec3 p((i & 1) ? 0.44f : -0.44f, 0, (i & 2) ? 0.94f : -0.94f);
        m.B(p + Vec3(0, 1.0f, 0), Vec3(0.07f, 2.0f, 0.07f), post);
        m.GlowM(TY(p.x, 2.06f, p.z, PI * 0.25f), Vec3(), Vec3(0.1f, 0.1f, 0.1f), VIOLET, 200);
    }
    for (int s = -1; s <= 1; s += 2)
    {
        m.B(Vec3(s * 0.44f, 1.98f, 0), Vec3(0.06f, 0.06f, 1.9f), post);
        m.B(Vec3(0, 1.98f, s * 0.94f), Vec3(0.9f, 0.06f, 0.06f), post);
        RenderBox& d = m.B(Vec3(s * 0.47f, 1.5f, -0.35f), Vec3(0.02f, 0.9f, 1.2f), RGBA8(214, 196, 255, 110), BOX_NO_SHADOW);
        d.pixelDensity = 0;
    }
    RenderBox& top = m.B(Vec3(0, 1.99f, 0), Vec3(0.86f, 0.02f, 1.86f), RGBA8(214, 196, 255, 120), BOX_NO_SHADOW);
    top.pixelDensity = 0;
    m.Bev(Vec3(0, 0.6f, -0.93f), Vec3(0.82f, 0.6f, 0.06f), post, 0.02f);
    OctZ(m, Vec3(0, 0.7f, -0.89f), 0.22f, 0.02f, VIOLET);
    m.B(Vec3(0, 0.2f, 0), Vec3(0.88f, 0.2f, 1.86f), post);
    m.Bev(Vec3(0, 0.37f, 0), Vec3(0.82f, 0.16f, 1.76f), WHITE, 0.04f);
    m.Bev(Vec3(0, 0.44f, 0.22f), Vec3(0.88f, 0.08f, 1.32f), navy, 0.03f);
    for (int i = 0; i < 9; ++i)
        m.Glow(Vec3(-0.36f + 0.72f * H01(i, 11), 0.485f, -0.36f + 1.12f * H01(i, 13)), Vec3(0.04f, 0.01f, 0.04f), RGBA8(255, 232, 150), 160);
    m.Bev(Vec3(0, 0.47f, -0.44f), Vec3(0.9f, 0.1f, 0.14f), RGBA8(226, 214, 250), 0.03f);
    for (int s = -1; s <= 1; s += 2) m.Bev(Vec3(s * 0.2f, 0.52f, -0.68f), Vec3(0.34f, 0.12f, 0.26f), RGBA8(214, 196, 255), 0.045f);
}
void CrystalCanopyBedAnim(ModelCtx& m)
{
    for (int i = 0; i < 10; ++i)
    {
        const float f = static_cast<float>(i) / 9.0f;
        const bool side = i < 5;
        const Vec3 p = side ? Vec3(-0.44f + f * 2.0f * 0.88f, 1.93f - 0.05f * std::sin(f * 2.0f * PI * 2.5f), 0.94f)
                            : Vec3(0.44f, 1.93f - 0.05f * std::sin((f - 0.5f) * 2.0f * PI), -0.94f + (f - 0.5f) * 2.0f * 1.88f);
        const uint8_t em = static_cast<uint8_t>(110 + 120 * (0.5f + 0.5f * std::sin(m.t * 2.4f + i * 1.3f)));
        m.Glow(p, Vec3(0.035f, 0.035f, 0.035f), (i & 1) ? RGBA8(255, 236, 170) : RGBA8(220, 200, 255), em);
    }
}

void CrystalMoonMirror(ModelCtx& m)
{
    RingZ(m, Vec3(0, 0.52f, 0.03f), 0.3f, 12, 0.06f, 0.05f, SILVER, RGBA8(190, 196, 220));
    OctZ(m, Vec3(0, 0.52f, 0.02f), 0.56f, 0.02f, RGBA8(184, 206, 236));
    m.B(Vec3(-0.08f, 0.62f, 0.035f), Vec3(0.18f, 0.06f, 0.008f), WHITE, BOX_NO_SHADOW);
    m.GlowM(TZ(0.0f, 0.52f, 0.04f, 0.3f), Vec3(0.06f, 0, 0), Vec3(0.06f, 0.24f, 0.012f), RGBA8(255, 240, 180), 200);
    m.GlowM(TZ(0.0f, 0.52f, 0.04f, 0.3f), Vec3(0.0f, 0.1f, 0), Vec3(0.08f, 0.05f, 0.012f), RGBA8(255, 240, 180), 200);
    m.GlowM(TZ(0.0f, 0.52f, 0.04f, 0.3f), Vec3(0.0f, -0.1f, 0), Vec3(0.08f, 0.05f, 0.012f), RGBA8(255, 240, 180), 200);
    for (int i = 0; i < 4; ++i)
    {
        const float a = PI * 0.5f + i * PI * 0.5f + 0.4f;
        m.GlowM(TZ(0.36f * std::cos(a), 0.52f + 0.36f * std::sin(a), 0.05f, PI * 0.25f), Vec3(), Vec3(0.05f, 0.05f, 0.02f), RGBA8(220, 200, 255), 220);
    }
}

void CrystalFloatingBook(ModelCtx& m)
{
    OctY(m, Vec3(0, 0.12f, 0), 0.18f, 0.24f, RGBA8(226, 222, 236));
    OctY(m, Vec3(0, 0.255f, 0), 0.24f, 0.03f, SILVER);
    OctY(m, Vec3(0, 0.015f, 0), 0.24f, 0.03f, SILVER);
}
void CrystalFloatingBookAnim(ModelCtx& m)
{
    const float y = 0.44f + 0.035f * std::sin(m.t * 1.4f);
    const Mat34 b = TY(0, y, 0, 0.3f * std::sin(m.t * 0.4f)) * Mat34::RotateX(-0.35f);
    const uint32_t cover = RGBA8(120, 70, 170);
    for (int s = -1; s <= 1; s += 2)
    {
        m.BM(b * TZ(s * 0.005f, 0, 0, -s * 0.12f), Vec3(s * 0.08f, 0, 0), Vec3(0.17f, 0.02f, 0.22f), cover);
        m.BM(b * TZ(s * 0.005f, 0.015f, 0, -s * 0.12f), Vec3(s * 0.075f, 0, 0), Vec3(0.15f, 0.03f, 0.2f), CREAM);
    }
    const float ph = std::fmod(m.t * 0.6f, 1.0f);
    const float a = SmoothStep(0.0f, 1.0f, ph) * PI;
    m.BM(b * TZ(0, 0.03f, 0, -a), Vec3(0.075f, 0, 0), Vec3(0.15f, 0.006f, 0.2f), WHITE, BOX_NO_SHADOW);
    for (int i = 0; i < 3; ++i)
    {
        const float o = m.t * 0.9f + i * 2.0f * PI / 3.0f;
        m.Glow(Vec3(0.24f * std::cos(o), y + 0.05f * std::sin(o * 2.0f), 0.24f * std::sin(o)), Vec3(0.035f, 0.035f, 0.035f), (i & 1) ? CYAN : VIOLET, 230);
    }
}

// =============================================================================================
// Cozy classics
// =============================================================================================
void CozyFairyLights(ModelCtx& m) { (void)m; }
void CozyFairyLightsAnim(ModelCtx& m)
{
    static const uint32_t bulbs[5] = {RGBA8(255, 226, 160), RGBA8(255, 170, 200), RGBA8(170, 240, 200), RGBA8(255, 236, 130), RGBA8(170, 214, 255)};
    const int N = 8;
    Vec3 prev;
    for (int i = 0; i <= N; ++i)
    {
        const float f = static_cast<float>(i) / N;
        const Vec3 p(-0.5f + f, 0.84f - 0.14f * std::sin(f * PI), 0.05f);
        if (i > 0)
        {
            const Vec3 d = p - prev, c = (p + prev) * 0.5f;
            m.BM(TZ(c.x, c.y, c.z, std::atan2(d.y, d.x)), Vec3(), Vec3(Length(d) + 0.01f, 0.012f, 0.012f), RGBA8(50, 80, 56), BOX_NO_SHADOW);
        }
        if (i > 0 && i < N && (i & 1))
        {
            const int k = (i / 2 + static_cast<int>(m.seed)) % 5;
            const uint8_t em = static_cast<uint8_t>(120 + 110 * (0.5f + 0.5f * std::sin(m.t * 2.2f + i * 1.7f + m.seed)));
            m.Glow(p + Vec3(0, -0.04f, 0.0f), Vec3(0.04f, 0.055f, 0.04f), bulbs[k], em);
        }
        prev = p;
    }
}

void CozyWindchime(ModelCtx& m)
{
    m.B(Vec3(0, -0.05f, 0), Vec3(0.025f, 0.1f, 0.025f), IRON);
    OctY(m, Vec3(0, -0.12f, 0), 0.26f, 0.035f, WOOD);
    m.B(Vec3(0, -0.1f, 0), Vec3(0.12f, 0.02f, 0.12f), WOOD_L);
}
void CozyWindchimeAnim(ModelCtx& m)
{
    static const uint32_t tubes[5] = {RGBA8(200, 210, 226), RGBA8(176, 214, 236), RGBA8(236, 196, 210), RGBA8(196, 230, 206), RGBA8(236, 222, 176)};
    const float amp = 0.04f + m.wind * 0.32f + m.kick * 0.5f;
    for (int i = 0; i < 5; ++i)
    {
        const float a = i * 2.0f * PI / 5.0f, len = 0.2f + 0.04f * i;
        const float sx = amp * std::sin(m.t * (2.1f + i * 0.37f) + i * 1.3f), sz = amp * 0.6f * std::sin(m.t * (1.7f + i * 0.29f) + i);
        const Mat34 p = T(0.09f * std::cos(a), -0.14f, 0.09f * std::sin(a)) * Mat34::RotateZ(sx) * Mat34::RotateX(sz);
        m.BM(p, Vec3(0, -0.02f, 0), Vec3(0.006f, 0.04f, 0.006f), IRON, BOX_NO_SHADOW);
        m.BM(p, Vec3(0, -0.04f - len * 0.5f, 0), Vec3(0.03f, len, 0.03f), tubes[i]);
    }
    const Mat34 c = T(0, -0.14f, 0) * Mat34::RotateZ(amp * 0.7f * std::sin(m.t * 1.9f)) * Mat34::RotateX(amp * 0.5f * std::sin(m.t * 1.3f));
    m.BM(c, Vec3(0, -0.15f, 0), Vec3(0.006f, 0.3f, 0.006f), IRON, BOX_NO_SHADOW);
    OctY(m, c.Point(Vec3(0, -0.2f, 0)), 0.07f, 0.02f, WOOD_L);
    m.BM(c, Vec3(0, -0.36f, 0), Vec3(0.08f, 0.12f, 0.012f), RGBA8(246, 170, 190));
}

void CozyPottedFern(ModelCtx& m)
{
    Pot(m, 0, 0, 0.3f, 0.26f, CLAY);
    for (int i = 0; i < 8; ++i)
    {
        const float a = i * PI * 0.25f + 0.2f * (i & 1);
        Mat34 p = TY(0, 0.25f, 0, a) * Mat34::RotateX(0.35f + 0.15f * (i & 1));
        for (int s = 0; s < 3; ++s)
        {
            const float len = 0.16f - s * 0.025f;
            m.BM(p, Vec3(0, len * 0.5f, 0), Vec3(0.09f - s * 0.02f, len, 0.02f), s == 2 ? LEAF_L : ((i & 1) ? LEAF : LEAF_D), BOX_WAVING);
            p = p * T(0, len, 0) * Mat34::RotateX(0.45f);
        }
    }
}

void CozySunflowerPot(ModelCtx& m)
{
    Pot(m, 0, 0, 0.3f, 0.26f, RGBA8(84, 126, 186));
    m.B(Vec3(0, 0.55f, 0), Vec3(0.04f, 0.6f, 0.04f), LEAF_D);
    for (int s = -1; s <= 1; s += 2) m.BM(TZ(s * 0.08f, 0.45f + (s > 0) * 0.12f, 0, -s * 0.6f), Vec3(), Vec3(0.16f, 0.02f, 0.1f), LEAF, BOX_WAVING);
}
void CozySunflowerPotAnim(ModelCtx& m)
{
    // The flower follows the sun across the day and droops a little at night.
    const float day = Saturate((m.hour - 5.0f) / 15.0f);
    const bool night = m.hour < 6.0f || m.hour > 19.5f;
    const Mat34 h = TY(0, 0.86f, 0, (day - 0.5f) * 1.6f) * Mat34::RotateX(night ? 0.55f : -0.15f);
    m.BM(h, Vec3(0, 0, 0.03f), Vec3(0.15f, 0.15f, 0.04f), RGBA8(110, 70, 40));
    for (int i = 0; i < 8; ++i)
        m.BM(h * Mat34::RotateZ(i * PI * 0.25f), Vec3(0, 0.12f, 0.02f), Vec3(0.07f, 0.1f, 0.02f), (i & 1) ? RGBA8(255, 206, 60) : RGBA8(250, 190, 40));
}

void Painting(ModelCtx& m, float w, float h, uint32_t frame)
{
    m.Bev(Vec3(0, 0.5f, 0.025f), Vec3(w, h, 0.05f), frame, 0.015f);
    m.B(Vec3(0, 0.5f, 0.04f), Vec3(w - 0.1f, h - 0.1f, 0.03f), CREAM);
}
void CozyPaintingLandscape(ModelCtx& m)
{
    Painting(m, 0.86f, 0.62f, RGBA8(214, 168, 90));
    const float z = 0.057f;
    m.B(Vec3(0, 0.66f, z), Vec3(0.74f, 0.2f, 0.006f), RGBA8(150, 206, 240), BOX_NO_SHADOW);
    m.B(Vec3(0, 0.53f, z), Vec3(0.74f, 0.08f, 0.006f), RGBA8(190, 226, 244), BOX_NO_SHADOW);
    OctZ(m, Vec3(0.22f, 0.66f, z + 0.002f), 0.1f, 0.006f, RGBA8(255, 220, 120), BOX_NO_SHADOW);
    m.BM(TZ(-0.16f, 0.46f, z + 0.003f, 0.25f), Vec3(), Vec3(0.5f, 0.16f, 0.006f), RGBA8(110, 170, 100), BOX_NO_SHADOW);
    m.BM(TZ(0.18f, 0.44f, z + 0.004f, -0.2f), Vec3(), Vec3(0.5f, 0.14f, 0.006f), RGBA8(130, 190, 110), BOX_NO_SHADOW);
    m.B(Vec3(0, 0.33f, z + 0.005f), Vec3(0.74f, 0.1f, 0.006f), RGBA8(96, 150, 90), BOX_NO_SHADOW);
    m.B(Vec3(-0.22f, 0.44f, z + 0.007f), Vec3(0.08f, 0.06f, 0.006f), WHITE, BOX_NO_SHADOW);
    m.B(Vec3(-0.22f, 0.485f, z + 0.008f), Vec3(0.1f, 0.03f, 0.006f), RED, BOX_NO_SHADOW);
    m.B(Vec3(0.28f, 0.4f, z + 0.008f), Vec3(0.02f, 0.08f, 0.006f), WOOD_D, BOX_NO_SHADOW);
    OctZ(m, Vec3(0.28f, 0.46f, z + 0.009f), 0.08f, 0.006f, LEAF_D, BOX_NO_SHADOW);
}
void CozyPaintingCat(ModelCtx& m)
{
    m.Bev(Vec3(0, 0.5f, 0.025f), Vec3(0.58f, 0.72f, 0.05f), WOOD_D, 0.015f);
    m.B(Vec3(0, 0.5f, 0.04f), Vec3(0.48f, 0.62f, 0.03f), RGBA8(170, 200, 170));
    const float z = 0.057f;
    const uint32_t cat = RGBA8(240, 150, 70), catL = RGBA8(250, 214, 170);
    m.B(Vec3(0, 0.3f, z), Vec3(0.36f, 0.08f, 0.006f), RGBA8(200, 110, 130), BOX_NO_SHADOW);
    m.B(Vec3(0, 0.42f, z + 0.002f), Vec3(0.24f, 0.18f, 0.006f), cat, BOX_NO_SHADOW);
    m.B(Vec3(0, 0.4f, z + 0.003f), Vec3(0.12f, 0.12f, 0.006f), catL, BOX_NO_SHADOW);
    m.B(Vec3(0, 0.6f, z + 0.002f), Vec3(0.2f, 0.16f, 0.006f), cat, BOX_NO_SHADOW);
    for (int s = -1; s <= 1; s += 2)
    {
        m.BM(TZ(s * 0.07f, 0.7f, z + 0.002f, s * -0.3f), Vec3(), Vec3(0.06f, 0.07f, 0.006f), cat, BOX_NO_SHADOW);
        m.B(Vec3(s * 0.045f, 0.61f, z + 0.004f), Vec3(0.03f, 0.035f, 0.006f), RGBA8(60, 50, 40), BOX_NO_SHADOW);
    }
    m.B(Vec3(0, 0.575f, z + 0.004f), Vec3(0.03f, 0.02f, 0.006f), PINK_D, BOX_NO_SHADOW);
    m.BM(TZ(0.16f, 0.4f, z + 0.002f, 0.9f), Vec3(), Vec3(0.18f, 0.04f, 0.006f), cat, BOX_NO_SHADOW);
}

void CozySofa(ModelCtx& m)
{
    Legs(m, 0.86f, 0.36f, 0.08f, 0.07f, WOOD_D);
    m.Bev(Vec3(0, 0.22f, 0.02f), Vec3(1.9f, 0.28f, 0.84f), SAGE, 0.04f);
    for (int s = -1; s <= 1; s += 2)
    {
        m.Bev(Vec3(s * 0.4f, 0.42f, 0.08f), Vec3(0.78f, 0.14f, 0.64f), SAGE_L, 0.045f);
        m.Bev(Vec3(s * 0.4f, 0.67f, -0.2f), Vec3(0.76f, 0.4f, 0.14f), SAGE_L, 0.05f);
        m.Bev(Vec3(s * 0.88f, 0.44f, 0.02f), Vec3(0.18f, 0.36f, 0.84f), SAGE_D, 0.06f);
    }
    m.Bev(Vec3(0, 0.62f, -0.33f), Vec3(1.8f, 0.6f, 0.2f), SAGE, 0.05f);
    m.BM(TZ(-0.56f, 0.62f, -0.08f, 0.25f), Vec3(), Vec3(0.26f, 0.26f, 0.1f), BUTTER);
    m.BM(TZ(0.58f, 0.6f, -0.08f, -0.2f), Vec3(), Vec3(0.24f, 0.24f, 0.1f), PINK);
    Blossom(m, Vec3(0.58f, 0.6f, -0.025f), 0.08f, WHITE, false);
}

void CozyWallClock(ModelCtx& m)
{
    OctZ(m, Vec3(0, 0.55f, 0.03f), 0.48f, 0.05f, WOOD);
    OctZ(m, Vec3(0, 0.55f, 0.045f), 0.4f, 0.03f, CREAM);
    for (int i = 0; i < 12; ++i)
    {
        const float a = i * PI / 6.0f;
        const float s = (i % 3 == 0) ? 0.035f : 0.02f;
        m.B(Vec3(0.15f * std::sin(a), 0.55f + 0.15f * std::cos(a), 0.062f), Vec3(s, s, 0.008f), WOOD_DD, BOX_NO_SHADOW);
    }
    m.B(Vec3(0, 0.84f, 0.03f), Vec3(0.12f, 0.08f, 0.04f), WOOD_D);
}
void CozyWallClockAnim(ModelCtx& m)
{
    Hands(m, Vec3(0, 0.55f, 0.066f), 0.15f, WOOD_DD);
    const Mat34 p = TZ(0, 0.3f, 0.02f, 0.25f * std::sin(m.t * PI));
    m.BM(p, Vec3(0, -0.1f, 0), Vec3(0.015f, 0.2f, 0.01f), BRASS);
    OctZ(m, p.Point(Vec3(0, -0.22f, 0)), 0.07f, 0.015f, GOLD);
}

void CozyRoundRug(ModelCtx& m)
{
    static const uint32_t rings[4] = {CORAL, BUTTER, MINT, CREAM};
    static const float ws[4] = {1.9f, 1.5f, 1.1f, 0.6f};
    for (int i = 0; i < 4; ++i)
    {
        const float y = 0.008f + i * 0.006f;
        m.B(Vec3(0, y, 0), Vec3(ws[i], 0.016f, ws[i] * 0.5f), rings[i], BOX_NO_SHADOW);
        m.B(Vec3(0, y, 0), Vec3(ws[i] * 0.5f, 0.016f, ws[i]), rings[i], BOX_NO_SHADOW);
        m.BM(TY(0, y, 0, PI * 0.25f), Vec3(), Vec3(ws[i] * 0.84f, 0.016f, ws[i] * 0.84f), rings[i], BOX_NO_SHADOW);
    }
}

void CozyFloorLamp(ModelCtx& m)
{
    OctY(m, Vec3(0, 0.03f, 0), 0.34f, 0.06f, BRASS);
    m.B(Vec3(0, 0.75f, 0), Vec3(0.04f, 1.4f, 0.04f), BRASS);
    m.B(Vec3(0, 1.38f, 0), Vec3(0.12f, 0.08f, 0.12f), m.lit ? RGBA8(255, 240, 200) : CREAM, m.lit ? (BOX_EMISSIVE | BOX_NO_SHADOW) : BOX_NO_SHADOW).emissive = 255;
    m.Glow(Vec3(0, 1.5f, 0), Vec3(0.46f, 0.3f, 0.46f), RGBA8(255, 228, 184), 120);
    m.GlowM(TY(0, 1.5f, 0, PI * 0.25f), Vec3(), Vec3(0.4f, 0.3f, 0.4f), RGBA8(255, 228, 184), 120);
    m.B(Vec3(0, 1.36f, 0), Vec3(0.5f, 0.035f, 0.5f), BUTTER);
    m.B(Vec3(0, 1.66f, 0), Vec3(0.4f, 0.03f, 0.4f), BUTTER);
}

// =============================================================================================
// Catalogue
// =============================================================================================
FurnitureDef D(const char* key, const char* name, const char* desc, const char* set, int price, int w, int d, float h,
               Mount mount, uint32_t flags, Act act, ModelFn build, ModelFn anim = nullptr)
{
    FurnitureDef f;
    f.key = key, f.name = name, f.desc = desc, f.set = set, f.price = price;
    f.w = w, f.d = d, f.h = h, f.mount = mount, f.flags = flags | (anim ? FF_ANIM : 0), f.act = act;
    f.build = build, f.anim = anim;
    f.topY = h;
    return f;
}
LightSpec L(float y, float r, float g, float b, float radius, float flicker, float z = 0.0f)
{
    LightSpec l;
    l.y = y, l.z = z, l.r = r, l.g = g, l.b = b, l.radius = radius, l.flicker = flicker;
    return l;
}

std::vector<FurnitureDef> MakeCatalog()
{
    using M = Mount;
    std::vector<FurnitureDef> c;
    auto add = [&](FurnitureDef f) -> FurnitureDef& {
        c.push_back(std::move(f));
        return c.back();
    };
    const uint32_t SOL = FF_SOLID;
    // ---- Rustic wood ----
    add(D("furniture.rustic_bed", "Rustic Bed", "A sturdy oak bed with a patchwork quilt. Sleep here at night.", "Rustic", 1200, 1, 2, 1.0f, M::Floor, SOL, Act::Sleep, RusticBed)).seatY = 0.5f;
    add(D("furniture.rustic_table", "Rustic Table", "A farmhouse table with a little runner. Put small things on it.", "Rustic", 480, 1, 1, 0.82f, M::Floor, SOL | FF_SURFACE, Act::None, RusticTable)).topY = 0.81f;
    add(D("furniture.rustic_chair", "Rustic Chair", "A ladder-back chair with a red cushion. Have a seat!", "Rustic", 260, 1, 1, 1.12f, M::Floor, SOL, Act::Sit, RusticChair)).seatY = 0.56f;
    add(D("furniture.rustic_bookshelf", "Rustic Bookshelf", "Packed with well-loved books.", "Rustic", 900, 1, 1, 2.0f, M::Floor, SOL | FF_SURFACE, Act::None, RusticBookshelf)).topY = 2.0f;
    add(D("furniture.rustic_dresser", "Rustic Dresser", "Three drawers of cozy sweaters.", "Rustic", 640, 1, 1, 1.0f, M::Floor, SOL | FF_SURFACE, Act::None, RusticDresser)).topY = 1.0f;
    add(D("furniture.rustic_lantern", "Rustic Lantern", "A candle lantern. Glows warmly after dusk. RMB toggles it.", "Rustic", 220, 1, 1, 0.72f, M::Floor, FF_SMALL | FF_LIGHT, Act::Light, RusticLanternBody, RusticLanternAnim)).light = L(0.3f, 1.0f, 0.6f, 0.26f, 7.0f, 0.25f);
    add(D("furniture.rustic_bench", "Rustic Bench", "A long bench with two cushions.", "Rustic", 380, 2, 1, 0.56f, M::Floor, SOL, Act::Sit, RusticBench)).seatY = 0.52f;
    add(D("decor.rustic_rug", "Rustic Rug", "A hand-woven diamond rug that ties the room together.", "Rustic", 420, 2, 2, 0.05f, M::Floor, FF_RUG, Act::None, RusticRug));
    add(D("furniture.grandfather_clock", "Grandfather Clock", "Tick... tock... Always shows the right time.", "Rustic", 1600, 1, 1, 2.0f, M::Floor, SOL, Act::None, GrandfatherClock, GrandfatherClockAnim));
    {
        FurnitureDef& f = add(D("furniture.fireplace", "Stone Fireplace", "Crackling logs for chilly evenings. RMB lights it.", "Rustic", 2400, 2, 1, 1.66f, M::Floor, SOL | FF_SURFACE | FF_LIGHT | FF_ALWAYS_LIT, Act::Fire, Fireplace, FireplaceAnim));
        f.light = L(0.5f, 1.0f, 0.46f, 0.16f, 10.0f, 0.55f, 0.4f);
        f.topY = 1.53f;
    }
    // ---- Cherry blossom ----
    add(D("furniture.cherry_futon", "Blossom Futon", "A soft futon with a petal-pink quilt.", "Cherry Blossom", 1100, 1, 2, 0.36f, M::Floor, 0, Act::Sleep, CherryFuton)).seatY = 0.3f;
    add(D("furniture.cherry_low_table", "Lacquer Low Table", "Tea for two, cherry-blossom style.", "Cherry Blossom", 520, 1, 1, 0.5f, M::Floor, SOL | FF_SURFACE, Act::None, CherryLowTable)).topY = 0.39f;
    add(D("furniture.cherry_cushion", "Zabuton Cushion", "A floor cushion with golden tassels.", "Cherry Blossom", 180, 1, 1, 0.16f, M::Floor, 0, Act::Sit, CherryCushion)).seatY = 0.15f;
    add(D("furniture.cherry_paper_lamp", "Andon Paper Lamp", "Soft light through washi paper.", "Cherry Blossom", 460, 1, 1, 0.92f, M::Floor, SOL | FF_LIGHT, Act::Light, CherryPaperLamp)).light = L(0.5f, 1.0f, 0.74f, 0.44f, 7.5f, 0.04f);
    add(D("decor.cherry_bonsai", "Blossom Bonsai", "A tiny cherry tree that changes with the seasons.", "Cherry Blossom", 340, 1, 1, 0.48f, M::Floor, FF_SMALL, Act::None, CherryBonsai));
    add(D("decor.cherry_screen", "Folding Screen", "Painted with a blossoming branch.", "Cherry Blossom", 760, 2, 1, 1.5f, M::Floor, SOL, Act::None, CherryScreen));
    add(D("decor.cherry_scroll", "Mountain Scroll", "A hanging scroll of misty mountains.", "Cherry Blossom", 300, 1, 1, 1.0f, M::Wall, 0, Act::None, CherryScroll));
    {
        FurnitureDef& f = add(D("furniture.music_box", "Music Box", "Wind it up and a tiny dancer twirls. RMB plays a tune.", "Cherry Blossom", 880, 1, 1, 0.36f, M::Floor, FF_SMALL, Act::MusicBox, MusicBox, MusicBoxAnim));
        (void)f;
    }
    // ---- Snowy cabin ----
    add(D("furniture.cabin_bed", "Log Cabin Bed", "Plaid blankets and a fur throw. Toasty!", "Snowy Cabin", 1300, 1, 2, 1.05f, M::Floor, SOL, Act::Sleep, CabinBed)).seatY = 0.5f;
    add(D("furniture.cabin_armchair", "Fireside Armchair", "Sink in with a knitted blanket.", "Snowy Cabin", 720, 1, 1, 1.0f, M::Floor, SOL, Act::Sit, CabinArmchair)).seatY = 0.5f;
    add(D("decor.cabin_fur_rug", "Faux Fur Rug", "Soft and fluffy underfoot.", "Snowy Cabin", 400, 2, 2, 0.04f, M::Floor, FF_RUG, Act::None, CabinFurRug));
    add(D("furniture.cabin_candles", "Candle Trio", "Three candles that flicker at night.", "Snowy Cabin", 160, 1, 1, 0.4f, M::Floor, FF_SMALL | FF_LIGHT, Act::Light, CabinCandles, CabinCandlesAnim)).light = L(0.35f, 1.0f, 0.64f, 0.3f, 5.5f, 0.35f);
    {
        FurnitureDef& f = add(D("decor.cabin_snowglobe", "Snow Globe", "Shake it (RMB) and watch the snow swirl.", "Snowy Cabin", 420, 1, 1, 0.4f, M::Floor, FF_SMALL, Act::Kick, CabinSnowglobe, CabinSnowglobeAnim));
        f.cue = "ui.click.snowglobe";
    }
    add(D("decor.cabin_wreath", "Pine Wreath", "Evergreen with red berries (snowy in winter).", "Snowy Cabin", 260, 1, 1, 1.0f, M::Wall, 0, Act::None, CabinWreath));
    add(D("decor.cabin_firewood", "Firewood Stack", "Neatly stacked logs and a hatchet.", "Snowy Cabin", 240, 1, 1, 0.75f, M::Floor, SOL | FF_SURFACE, Act::None, CabinFirewood)).topY = 0.62f;
    // ---- Seaside ----
    add(D("furniture.seaside_deck_chair", "Striped Deck Chair", "Lounge like you're on the beach.", "Seaside", 420, 1, 1, 0.92f, M::Floor, SOL, Act::Sit, SeasideDeckChair)).seatY = 0.4f;
    add(D("furniture.seaside_shell_lamp", "Scallop Lamp", "A seashell glowing like a sunset.", "Seaside", 360, 1, 1, 0.56f, M::Floor, FF_SMALL | FF_LIGHT, Act::Light, SeasideShellLamp)).light = L(0.4f, 1.0f, 0.7f, 0.56f, 6.0f, 0.03f);
    {
        FurnitureDef& f = add(D("decor.seaside_ship_wheel", "Ship's Wheel", "Give it a spin (RMB). Ahoy!", "Seaside", 520, 1, 1, 1.0f, M::Wall, 0, Act::Kick, SeasideShipWheel, SeasideShipWheelAnim));
        f.cue = "world.lever.wheel";
    }
    add(D("decor.seaside_life_ring", "Life Ring", "Red and white, ready for rescue.", "Seaside", 240, 1, 1, 1.0f, M::Wall, 0, Act::None, SeasideLifeRing));
    add(D("decor.seaside_bottle", "Ship in a Bottle", "How did they get it in there?", "Seaside", 380, 1, 1, 0.24f, M::Floor, FF_SMALL, Act::None, SeasideBottle));
    add(D("furniture.seaside_lighthouse", "Mini Lighthouse", "Its little lamp sweeps the room at night.", "Seaside", 640, 1, 1, 0.9f, M::Floor, FF_SMALL | FF_LIGHT, Act::Light, SeasideLighthouse, SeasideLighthouseAnim)).light = L(0.74f, 1.0f, 0.88f, 0.55f, 5.0f, 0.0f);
    {
        FurnitureDef& f = add(D("furniture.fish_tank", "Aquarium", "Four little fish, a castle and swaying kelp.", "Seaside", 2200, 2, 1, 1.3f, M::Floor, SOL | FF_SURFACE | FF_LIGHT | FF_ALWAYS_LIT, Act::Light, FishTank, FishTankAnim));
        f.light = L(0.95f, 0.3f, 0.62f, 0.85f, 6.0f, 0.0f);
        f.topY = 1.3f;
    }
    // ---- Jungle ----
    {
        FurnitureDef& f = add(D("furniture.jungle_tiki_torch", "Tiki Torch", "A bamboo torch for balmy nights.", "Jungle", 300, 1, 1, 1.9f, M::Floor, SOL | FF_LIGHT, Act::Light, JungleTikiTorch, JungleTikiTorchAnim));
        f.light = L(1.72f, 1.0f, 0.52f, 0.2f, 9.0f, 0.55f);
    }
    add(D("decor.jungle_monstera", "Monstera Plant", "Big, glossy, split leaves.", "Jungle", 460, 1, 1, 1.1f, M::Floor, 0, Act::None, JungleMonstera));
    add(D("furniture.jungle_rattan_chair", "Peacock Chair", "A grand woven rattan throne.", "Jungle", 640, 1, 1, 1.32f, M::Floor, SOL, Act::Sit, JungleRattanChair)).seatY = 0.52f;
    add(D("decor.jungle_mask", "Tiki Mask", "Its eyes seem to glint at night...", "Jungle", 320, 1, 1, 1.0f, M::Wall, 0, Act::None, JungleMask));
    {
        FurnitureDef& f = add(D("decor.jungle_drum", "Bongo Drum", "Bom-bom! (RMB)", "Jungle", 340, 1, 1, 0.58f, M::Floor, SOL | FF_SURFACE, Act::Kick, JungleDrum, JungleDrumAnim));
        f.cue = "world.door.drum";
        f.topY = 0.57f;
    }
    {
        FurnitureDef& f = add(D("decor.jungle_parrot_perch", "Parrot Perch", "A chatty parrot who loves company. Say hi (RMB)!", "Jungle", 1400, 1, 1, 1.62f, M::Floor, SOL, Act::Kick, JungleParrotPerch, JungleParrotPerchAnim));
        f.cue = "animal.parrot.call";
    }
    // ---- Crystal ----
    add(D("furniture.crystal_lamp", "Amethyst Lamp", "A glowing geode on a silver stand.", "Crystal", 900, 1, 1, 1.42f, M::Floor, SOL | FF_LIGHT, Act::Light, CrystalLamp)).light = L(1.1f, 0.66f, 0.42f, 1.0f, 8.0f, 0.03f);
    add(D("decor.crystal_orb", "Seer's Orb", "Swirling starlight in glass.", "Crystal", 1100, 1, 1, 0.5f, M::Floor, FF_SMALL | FF_LIGHT | FF_ALWAYS_LIT, Act::Light, CrystalOrb, CrystalOrbAnim)).light = L(0.36f, 0.35f, 0.75f, 1.0f, 5.0f, 0.05f);
    add(D("decor.crystal_cluster", "Crystal Cluster", "Humming softly with cave magic.", "Crystal", 760, 1, 1, 0.95f, M::Floor, SOL | FF_LIGHT | FF_ALWAYS_LIT, Act::Light, CrystalCluster)).light = L(0.5f, 0.8f, 0.46f, 1.0f, 6.0f, 0.02f);
    {
        FurnitureDef& f = add(D("furniture.crystal_canopy_bed", "Starlight Canopy Bed", "Sheer drapes and twinkling stars. Sweet dreams.", "Crystal", 3200, 1, 2, 2.1f, M::Floor, SOL | FF_LIGHT, Act::Sleep, CrystalCanopyBed, CrystalCanopyBedAnim));
        f.seatY = 0.5f;
        f.light = L(1.8f, 0.6f, 0.5f, 1.0f, 5.0f, 0.02f);
    }
    add(D("decor.crystal_moon_mirror", "Moon Mirror", "A silver mirror with a glowing crescent.", "Crystal", 980, 1, 1, 1.0f, M::Wall, FF_LIGHT | FF_ALWAYS_LIT, Act::Light, CrystalMoonMirror)).light = L(0.55f, 0.7f, 0.66f, 1.0f, 3.5f, 0.0f, 0.3f);
    add(D("decor.crystal_floating_book", "Floating Grimoire", "Its pages turn by themselves.", "Crystal", 1300, 1, 1, 0.55f, M::Floor, FF_SMALL | FF_LIGHT | FF_ALWAYS_LIT, Act::Light, CrystalFloatingBook, CrystalFloatingBookAnim)).light = L(0.45f, 0.62f, 0.5f, 1.0f, 4.0f, 0.06f);
    // ---- Cozy classics ----
    add(D("furniture.cozy_fairy_lights", "Fairy Lights", "A garland of twinkling bulbs. Hang several in a row!", "Cozy", 240, 1, 1, 1.0f, M::Wall, FF_LIGHT, Act::Light, CozyFairyLights, CozyFairyLightsAnim)).light = L(0.78f, 1.0f, 0.78f, 0.56f, 4.0f, 0.05f, 0.2f);
    {
        FurnitureDef& f = add(D("decor.cozy_windchime", "Wind Chime", "Hang it from a ceiling or eave; it sings in the breeze.", "Cozy", 280, 1, 1, 0.5f, M::Ceiling, 0, Act::Kick, CozyWindchime, CozyWindchimeAnim));
        f.cue = "ui.toast.chime";
    }
    add(D("decor.cozy_potted_fern", "Potted Fern", "Lush fronds in a terracotta pot.", "Cozy", 180, 1, 1, 0.62f, M::Floor, FF_SMALL, Act::None, CozyPottedFern));
    add(D("decor.cozy_sunflower_pot", "Sunflower Pot", "It turns to follow the sun.", "Cozy", 200, 1, 1, 1.0f, M::Floor, FF_SMALL, Act::None, CozySunflowerPot, CozySunflowerPotAnim));
    add(D("decor.cozy_painting_landscape", "Meadow Painting", "Rolling hills and a little red-roofed cottage.", "Cozy", 520, 1, 1, 1.0f, M::Wall, 0, Act::None, CozyPaintingLandscape));
    add(D("decor.cozy_painting_cat", "Cat Portrait", "A very important orange cat.", "Cozy", 480, 1, 1, 1.0f, M::Wall, 0, Act::None, CozyPaintingCat));
    add(D("furniture.cozy_sofa", "Sage Sofa", "Plump cushions and two throw pillows.", "Cozy", 1500, 2, 1, 0.94f, M::Floor, SOL, Act::Sit, CozySofa)).seatY = 0.5f;
    add(D("decor.cozy_wall_clock", "Wall Clock", "Never be late for the café again.", "Cozy", 380, 1, 1, 1.0f, M::Wall, 0, Act::None, CozyWallClock, CozyWallClockAnim));
    add(D("decor.cozy_round_rug", "Pastel Round Rug", "Rings of coral, butter and mint.", "Cozy", 460, 2, 2, 0.04f, M::Floor, FF_RUG, Act::None, CozyRoundRug));
    add(D("furniture.cozy_floor_lamp", "Floor Lamp", "A tall lamp with a linen shade.", "Cozy", 560, 1, 1, 1.7f, M::Floor, SOL | FF_LIGHT, Act::Light, CozyFloorLamp)).light = L(1.42f, 1.0f, 0.76f, 0.48f, 8.0f, 0.02f);
    return c;
}
} // namespace

const std::vector<FurnitureDef>& Catalog()
{
    static const std::vector<FurnitureDef> c = MakeCatalog();
    return c;
}

const FurnitureDef* Find(uint16_t furnitureId)
{
    const auto& c = Catalog();
    return furnitureId >= 1 && furnitureId <= c.size() ? &c[furnitureId - 1] : nullptr;
}

const FurnitureDef* FindKey(const std::string& key)
{
    for (const auto& d : Catalog())
        if (d.key == key) return &d;
    return nullptr;
}

void BuildModel(const FurnitureDef& d, ModelCtx& m)
{
    if (d.build) d.build(m);
    if (d.anim) d.anim(m);
}
} // namespace Home
