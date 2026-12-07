#include "game/cozy/ItemIcons.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace Cozy
{
namespace
{
struct Rgb
{
    float r = 0, g = 0, b = 0;
};
constexpr Rgb RGB(float r, float g, float b) { return {r, g, b}; }
Rgb Mix(Rgb a, Rgb b, float t) { return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t}; }
Rgb Mul(Rgb a, float f) { return {a.r * f, a.g * f, a.b * f}; }
float Hash01(int x, int y, int s)
{
    uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u + static_cast<uint32_t>(s) * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return static_cast<float>(h & 0xFFFF) / 65535.0f;
}

// Metal / gem palettes for the seven tool tiers.
struct Pal
{
    Rgb dark, mid, light, hi;
    int fx; // 0 plain, 1 gem sparkle, 2 magma cracks, 3 starlight
};
const Pal kMetal[TOOL_MATERIALS] = {
    {RGB(104, 104, 110), RGB(142, 142, 148), RGB(178, 178, 184), RGB(212, 212, 218), 0}, // basic: flint
    {RGB(124, 62, 34), RGB(184, 100, 54), RGB(228, 142, 80), RGB(255, 196, 140), 0},     // copper
    {RGB(92, 100, 114), RGB(156, 166, 178), RGB(202, 212, 222), RGB(244, 248, 252), 0},  // iron
    {RGB(160, 110, 20), RGB(222, 168, 38), RGB(252, 214, 74), RGB(255, 246, 170), 0},    // gold
    {RGB(40, 112, 190), RGB(90, 190, 236), RGB(160, 236, 252), RGB(240, 255, 255), 1},   // crystal
    {RGB(72, 24, 20), RGB(132, 44, 28), RGB(214, 88, 34), RGB(255, 196, 80), 2},         // magmite
    {RGB(84, 52, 150), RGB(142, 100, 226), RGB(200, 172, 255), RGB(255, 250, 255), 3},   // starlight
};
const Rgb kHandle = RGB(124, 82, 44);
const Rgb kHandleLight = RGB(158, 112, 62);

// 16x16 canvas of coloured pixels with a post pass: top-left lit bevel shading and a darkened outline.
struct Canvas
{
    static constexpr int N = 16;
    uint8_t role[N * N] = {}; // 0 empty, 1 shaded, 2 flat, 3 outline
    uint8_t grp[N * N] = {};  // 1 handle, 2 metal head
    Rgb col[N * N];

    bool InRange(int x, int y) const { return x >= 0 && y >= 0 && x < N && y < N; }
    bool Solid(int x, int y) const { return InRange(x, y) && role[y * N + x] != 0; }
    void Put(int x, int y, Rgb c, uint8_t r = 1, uint8_t g = 0)
    {
        if (!InRange(x, y)) return;
        role[y * N + x] = r;
        grp[y * N + x] = g;
        col[y * N + x] = c;
    }
    void Disc(float cx, float cy, float rad, Rgb c, uint8_t r = 1, uint8_t g = 0)
    {
        for (int y = 0; y < N; ++y)
            for (int x = 0; x < N; ++x)
            {
                float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
                if (dx * dx + dy * dy <= rad * rad) Put(x, y, c, r, g);
            }
    }
    void Ellipse(float cx, float cy, float rx, float ry, Rgb c, uint8_t r = 1, uint8_t g = 0)
    {
        for (int y = 0; y < N; ++y)
            for (int x = 0; x < N; ++x)
            {
                float dx = (x + 0.5f - cx) / rx, dy = (y + 0.5f - cy) / ry;
                if (dx * dx + dy * dy <= 1.0f) Put(x, y, c, r, g);
            }
    }
    void Line(float x0, float y0, float x1, float y1, Rgb c, uint8_t r = 1, uint8_t g = 0)
    {
        int n = static_cast<int>(std::max(std::fabs(x1 - x0), std::fabs(y1 - y0)) * 2.0f) + 1;
        for (int i = 0; i <= n; ++i)
        {
            float t = static_cast<float>(i) / n;
            Put(static_cast<int>(std::floor(x0 + (x1 - x0) * t)), static_cast<int>(std::floor(y0 + (y1 - y0) * t)), c, r, g);
        }
    }
    // Convex polygon fill (vertices in pixel coordinates).
    void Poly(const std::pair<float, float>* v, int n, Rgb c, uint8_t r = 1, uint8_t g = 0)
    {
        for (int y = 0; y < N; ++y)
            for (int x = 0; x < N; ++x)
            {
                float px = x + 0.5f, py = y + 0.5f;
                bool inside = true;
                for (int i = 0; i < n && inside; ++i)
                {
                    const auto& a = v[i];
                    const auto& b = v[(i + 1) % n];
                    float cr = (b.first - a.first) * (py - a.second) - (b.second - a.second) * (px - a.first);
                    if (cr < 0.0f) inside = false;
                }
                if (inside) Put(x, y, c, r, g);
            }
    }

    void Finish()
    {
        for (int y = 0; y < N; ++y)
            for (int x = 0; x < N; ++x)
            {
                int i = y * N + x;
                if (role[i] != 1) continue;
                float k = 1.0f;
                if (!Solid(x, y - 1)) k += 0.2f;
                if (!Solid(x - 1, y)) k += 0.1f;
                if (!Solid(x, y + 1)) k -= 0.24f;
                if (!Solid(x + 1, y)) k -= 0.14f;
                k += (Hash01(x, y, 77) - 0.5f) * 0.07f;
                col[i] = Mul(col[i], k);
            }
        uint8_t outline[N * N] = {};
        Rgb oc[N * N];
        for (int y = 0; y < N; ++y)
            for (int x = 0; x < N; ++x)
            {
                if (role[y * N + x] != 0) continue;
                const int dx[4] = {0, -1, 1, 0}, dy[4] = {-1, 0, 0, 1};
                for (int d = 0; d < 4; ++d)
                    if (Solid(x + dx[d], y + dy[d]) && role[(y + dy[d]) * N + x + dx[d]] != 3)
                    {
                        outline[y * N + x] = 1;
                        oc[y * N + x] = Mix(Mul(col[(y + dy[d]) * N + x + dx[d]], 0.28f), RGB(28, 18, 30), 0.5f);
                        break;
                    }
            }
        for (int i = 0; i < N * N; ++i)
            if (outline[i])
            {
                role[i] = 3;
                col[i] = oc[i];
            }
    }

    void ToRgba(uint32_t* out, int size) const
    {
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x)
            {
                int sx = std::min(N - 1, x * N / size), sy = std::min(N - 1, y * N / size);
                int i = sy * N + sx;
                if (role[i] == 0)
                {
                    out[y * size + x] = 0;
                    continue;
                }
                auto ch = [](float v) { return static_cast<uint32_t>(std::min(255.0f, std::max(0.0f, v)) + 0.5f); };
                out[y * size + x] = ch(col[i].r) | (ch(col[i].g) << 8) | (ch(col[i].b) << 16) | 0xFF000000u;
            }
    }

    // Finishing touches on the metal/gem pixels of a tool head.
    void Sparkle(const Pal& m)
    {
        for (int y = 0; y < N; ++y)
            for (int x = 0; x < N; ++x)
            {
                int i = y * N + x;
                if (role[i] == 0 || grp[i] != 2) continue;
                float h = Hash01(x, y, 31);
                if (m.fx == 1 && h > 0.84f) col[i] = Mix(col[i], m.hi, 0.85f);
                if (m.fx == 2 && h > 0.72f) col[i] = h > 0.88f ? RGB(255, 210, 90) : RGB(255, 122, 36);
                if (m.fx == 3 && h > 0.86f) col[i] = RGB(255, 255, 255);
                if (m.fx == 3 && h < 0.2f) col[i] = Mix(col[i], RGB(120, 220, 255), 0.5f);
            }
    }
};

// ---- Diagonal tool frame: a runs along the handle (bottom-left -> top-right), b across (towards bottom-right) ----
constexpr float GX = 0.8f, GY = 15.2f, UX = 0.70711f, UY = -0.70711f, VX = 0.70711f, VY = 0.70711f;
inline void AB(float px, float py, float& a, float& b)
{
    float dx = px - GX, dy = py - GY;
    a = dx * UX + dy * UY;
    b = dx * VX + dy * VY;
}
inline std::pair<float, float> FromAB(float a, float b) { return {GX + UX * a + VX * b, GY + UY * a + VY * b}; }

template <class F>
void EachAB(F fn)
{
    for (int y = 0; y < Canvas::N; ++y)
        for (int x = 0; x < Canvas::N; ++x)
        {
            float a, b;
            AB(x + 0.5f, y + 0.5f, a, b);
            fn(x, y, a, b);
        }
}

void DrawTool(Canvas& c, ToolKind kind, int mat)
{
    const Pal& m = kMetal[mat];
    auto handle = [&](int x, int y) { c.Put(x, y, Mix(kHandle, kHandleLight, Hash01(x, y, 1) * 0.7f), 1, 1); };
    auto metal = [&](int x, int y) { c.Put(x, y, Mix(m.mid, m.light, Hash01(x, y, 2) * 0.55f), 1, 2); };
    auto metalDark = [&](int x, int y) { c.Put(x, y, Mix(m.dark, m.mid, Hash01(x, y, 3) * 0.5f), 1, 2); };
    switch (kind)
    {
    case ToolKind::Pickaxe:
        EachAB([&](int x, int y, float a, float b) {
            if (a >= 0.0f && a <= 15.0f && std::fabs(b) < 0.78f) handle(x, y);
            float ac = 15.7f - 0.105f * b * b;
            if (std::fabs(b) <= 6.6f && std::fabs(a - ac) <= 1.2f) metal(x, y);
        });
        break;
    case ToolKind::Axe:
        EachAB([&](int x, int y, float a, float b) {
            if (a >= 0.0f && a <= 15.0f && std::fabs(b) < 0.78f) handle(x, y);
            // Blade: a wedge hanging off the handle on the -b side, with a short poll on the other.
            const float va[] = {16.6f, 16.6f, 15.4f, 10.4f, 9.4f, 10.0f};
            const float vb[] = {1.2f, -1.2f, -5.6f, -5.9f, -1.0f, 1.2f};
            bool inside = true;
            for (int i = 0; i < 6 && inside; ++i)
            {
                int j = (i + 1) % 6;
                float cr = (va[j] - va[i]) * (b - vb[i]) - (vb[j] - vb[i]) * (a - va[i]);
                if (cr > 0.0f) inside = false;
            }
            if (inside) metal(x, y);
        });
        break;
    case ToolKind::Shovel:
        EachAB([&](int x, int y, float a, float b) {
            if (a >= 0.0f && a <= 12.5f && std::fabs(b) < 0.78f) handle(x, y);
            if (a >= 0.0f && a <= 1.7f && std::fabs(b) < 2.1f) handle(x, y); // D-grip
            float ea = (a - 14.2f) / 3.6f, eb = b / 2.9f;
            if (ea * ea + eb * eb <= 1.0f) metal(x, y);
            if (a > 15.5f && a < 17.4f && std::fabs(b) < (17.4f - a) * 1.1f) metal(x, y);
        });
        break;
    case ToolKind::Hoe:
        EachAB([&](int x, int y, float a, float b) {
            if (a >= 0.0f && a <= 15.6f && std::fabs(b) < 0.78f) handle(x, y);
            if (a >= 14.3f && a <= 16.5f && b >= -6.4f && b <= 0.9f) metal(x, y);
            if (a >= 11.2f && a <= 16.5f && b >= -6.4f && b <= -4.3f) metal(x, y);
        });
        break;
    case ToolKind::Sword:
        EachAB([&](int x, int y, float a, float b) {
            if (a >= 1.0f && a <= 4.6f && std::fabs(b) < 0.8f) handle(x, y);
            if (a >= 0.0f && a < 1.2f && std::fabs(b) < 1.5f) metalDark(x, y); // pommel
            if (a >= 4.2f && a <= 5.6f && std::fabs(b) < 3.7f) metalDark(x, y); // cross guard
            float w = 1.25f * std::min(1.0f, (18.4f - a) / 2.4f);
            if (a >= 5.6f && a <= 18.4f && std::fabs(b) < w) metal(x, y);
        });
        break;
    case ToolKind::FishingRod:
    {
        EachAB([&](int x, int y, float a, float b) {
            if (a >= 0.0f && a <= 18.0f && std::fabs(b) < 0.62f) handle(x, y);
            if (a >= 0.0f && a <= 4.4f && std::fabs(b) < 0.95f) c.Put(x, y, RGB(176, 140, 96), 1, 1); // cork grip
        });
        EachAB([&](int x, int y, float a, float b) {
            float dx = a - 6.0f, db = b - 1.9f;
            if (dx * dx + db * db <= 2.1f) metal(x, y); // reel
        });
        c.Line(13.2f, 2.6f, 14.4f, 11.0f, RGB(236, 232, 214), 2);
        c.Disc(14.5f, 12.6f, 1.5f, RGB(224, 64, 56), 1, 0);
        c.Put(14, 13, RGB(246, 244, 240), 1, 0);
        c.Put(15, 13, RGB(246, 244, 240), 1, 0);
        break;
    }
    case ToolKind::BugNet:
        EachAB([&](int x, int y, float a, float b) {
            if (a >= 0.0f && a <= 10.5f && std::fabs(b) < 0.78f) handle(x, y);
            float dx = a - 13.2f, db = b;
            float d = std::sqrt(dx * dx + db * db);
            if (d <= 3.6f && d >= 2.6f) metal(x, y);
            else if (d < 2.6f && ((x + y) & 1)) c.Put(x, y, RGB(226, 240, 232), 2, 0); // mesh
        });
        break;
    case ToolKind::WateringCan:
    {
        for (int y = 6; y <= 12; ++y)
            for (int x = 3; x <= 9; ++x) metal(x, y);
        for (int x = 3; x <= 9; ++x) metalDark(x, 5);
        for (int x = 4; x <= 8; ++x) c.Put(x, 4, Mix(m.dark, RGB(40, 90, 150), 0.5f), 2, 2); // water in the opening
        c.Line(10.0f, 10.0f, 13.2f, 5.0f, m.mid, 1, 2);
        c.Line(10.0f, 11.0f, 13.2f, 6.0f, m.mid, 1, 2);
        c.Disc(14.0f, 4.0f, 1.9f, m.light, 1, 2);
        {
            const int hp[6][2] = {{2, 6}, {1, 7}, {1, 8}, {1, 9}, {1, 10}, {2, 11}};
            for (const auto& p : hp) c.Put(p[0], p[1], kHandle, 1, 1);
        }
        c.Put(14, 8, RGB(120, 190, 255), 2, 0);
        c.Put(15, 10, RGB(150, 210, 255), 2, 0);
        c.Put(14, 12, RGB(120, 190, 255), 2, 0);
        break;
    }
    case ToolKind::Bow:
    {
        for (int i = 0; i <= 60; ++i)
        {
            float t = i / 60.0f, s = 1.0f - t;
            float x = s * s * 12.0f + 2 * s * t * -1.5f + t * t * 12.0f;
            float y = s * s * 1.0f + 2 * s * t * 8.0f + t * t * 15.0f;
            bool tip = t < 0.1f || t > 0.9f, grip = t > 0.43f && t < 0.57f;
            for (int k = 0; k < 2; ++k)
            {
                int px = static_cast<int>(std::floor(x)) + k, py = static_cast<int>(std::floor(y));
                if (tip) metal(px, py);
                else if (grip) c.Put(px, py, RGB(104, 70, 52), 1, 1);
                else handle(px, py);
            }
        }
        c.Line(12.5f, 1.0f, 12.5f, 15.0f, RGB(236, 230, 206), 2, 0);
        break;
    }
    default: break;
    }
    c.Finish();
    c.Sparkle(m);
}

// ---- Misc sprites ----
const Rgb kIngotCols[5][3] = {
    {RGB(214, 120, 70), RGB(176, 92, 52), RGB(122, 60, 34)},   // copper: top, long side, end
    {RGB(226, 232, 240), RGB(170, 180, 194), RGB(112, 122, 138)},
    {RGB(255, 232, 110), RGB(226, 176, 44), RGB(160, 108, 20)},
    {RGB(250, 140, 60), RGB(170, 62, 30), RGB(96, 30, 22)},
    {RGB(222, 196, 255), RGB(150, 110, 232), RGB(94, 58, 168)},
};
const Rgb kOreCols[6][3] = {
    {RGB(20, 20, 24), RGB(46, 46, 52), RGB(84, 84, 92)},        // coal
    {RGB(124, 62, 34), RGB(196, 108, 58), RGB(238, 160, 96)},   // copper
    {RGB(170, 124, 98), RGB(210, 168, 138), RGB(238, 204, 176)}, // iron
    {RGB(176, 130, 20), RGB(236, 186, 46), RGB(255, 236, 130)}, // gold
    {RGB(120, 36, 24), RGB(220, 84, 30), RGB(255, 190, 70)},    // magmite
    {RGB(100, 66, 188), RGB(166, 128, 240), RGB(236, 220, 255)}, // starlight
};
const Rgb kGemCols[4][3] = {
    {RGB(36, 120, 200), RGB(100, 204, 244), RGB(216, 250, 255)}, // crystal
    {RGB(124, 132, 214), RGB(190, 198, 246), RGB(246, 246, 255)}, // moonstone
    {RGB(28, 120, 78), RGB(70, 190, 120), RGB(180, 246, 200)},   // jade
    {RGB(80, 170, 210), RGB(150, 226, 244), RGB(238, 254, 255)}, // skyglass
};

void DrawIngot(Canvas& c, int i)
{
    const Rgb* k = kIngotCols[i];
    const std::pair<float, float> top[] = {{1.0f, 8.5f}, {10.5f, 4.0f}, {14.8f, 6.0f}, {5.0f, 10.5f}};
    const std::pair<float, float> side[] = {{5.0f, 10.5f}, {14.8f, 6.0f}, {14.8f, 9.6f}, {5.0f, 14.2f}};
    const std::pair<float, float> end[] = {{1.0f, 8.5f}, {5.0f, 10.5f}, {5.0f, 14.2f}, {1.0f, 12.0f}};
    c.Poly(side, 4, k[1], 1);
    c.Poly(end, 4, k[2], 1);
    c.Poly(top, 4, k[0], 1);
    c.Line(3.0f, 9.0f, 11.0f, 5.2f, Mix(k[0], RGB(255, 255, 255), 0.5f), 2);
    c.Finish();
}

void DrawOre(Canvas& c, int i)
{
    // Rough stone lump with flecks of the ore colour.
    for (int y = 0; y < 16; ++y)
        for (int x = 0; x < 16; ++x)
        {
            float dx = x + 0.5f - 8.0f, dy = y + 0.5f - 8.6f;
            float ang = std::atan2(dy, dx);
            float rad = 5.6f + 1.2f * std::sin(ang * 3.0f + 1.0f) + 0.7f * std::sin(ang * 5.0f + 2.0f);
            if (std::sqrt(dx * dx + dy * dy) > rad) continue;
            Rgb base = i == 0 ? RGB(52, 52, 60) : Mix(RGB(112, 110, 116), RGB(144, 142, 148), Hash01(x, y, 5));
            c.Put(x, y, base, 1);
        }
    const int fl[7][2] = {{6, 6}, {9, 7}, {7, 10}, {10, 10}, {5, 9}, {8, 5}, {11, 8}};
    for (int f = 0; f < 7; ++f)
    {
        int px = fl[f][0], py = fl[f][1];
        const Rgb* k = kOreCols[i];
        for (int dy = 0; dy < 2; ++dy)
            for (int dx = 0; dx < 2; ++dx)
                if (c.Solid(px + dx, py + dy) && (f % 2 == 0 || dx + dy < 2))
                    c.Put(px + dx, py + dy, dx + dy == 0 ? k[2] : (dx + dy == 1 ? k[1] : k[0]), 2);
    }
    c.Finish();
}

void DrawGem(Canvas& c, int i)
{
    const Rgb* k = kGemCols[i];
    const std::pair<float, float> crown[] = {{3.5f, 2.5f}, {12.5f, 2.5f}, {15.0f, 6.5f}, {1.0f, 6.5f}};
    const std::pair<float, float> left[] = {{1.0f, 6.5f}, {15.0f, 6.5f}, {8.0f, 14.5f}};
    c.Poly(left, 3, k[0], 2);
    c.Poly(crown, 4, k[1], 2);
    // Facets.
    const std::pair<float, float> f1[] = {{1.0f, 6.5f}, {8.0f, 6.5f}, {8.0f, 14.5f}};
    c.Poly(f1, 3, Mix(k[0], k[1], 0.45f), 2);
    const std::pair<float, float> f2[] = {{3.5f, 2.5f}, {8.0f, 2.5f}, {6.0f, 6.5f}, {1.0f, 6.5f}};
    c.Poly(f2, 4, k[2], 2);
    c.Line(8.0f, 2.5f, 8.0f, 6.0f, Mix(k[1], k[2], 0.5f), 2);
    c.Put(4, 3, RGB(255, 255, 255), 2);
    c.Put(5, 4, k[2], 2);
    c.Put(11, 9, k[2], 2);
    c.Finish();
}

void DrawMisc(Canvas& c, MiscIcon icon)
{
    const int ii = static_cast<int>(icon);
    const int ingot0 = static_cast<int>(MiscIcon::IngotCopper), ore0 = static_cast<int>(MiscIcon::OreCoal),
              gem0 = static_cast<int>(MiscIcon::GemCrystal);
    if (ii >= ingot0 && ii < ingot0 + 5) return DrawIngot(c, ii - ingot0);
    if (ii >= ore0 && ii < ore0 + 6) return DrawOre(c, ii - ore0);
    if (ii >= gem0 && ii < gem0 + 4) return DrawGem(c, ii - gem0);
    switch (icon)
    {
    case MiscIcon::Wood:
        c.Ellipse(8.0f, 9.0f, 7.0f, 4.2f, RGB(116, 76, 42), 1);
        for (int y = 5; y < 13; ++y)
            for (int x = 1; x < 12; ++x)
                if (c.Solid(x, y)) c.Put(x, y, Mix(RGB(96, 62, 34), RGB(140, 96, 54), Hash01(x / 2, y, 9)), 1);
        c.Ellipse(12.0f, 9.0f, 2.2f, 4.0f, RGB(214, 170, 108), 2);
        c.Ellipse(12.0f, 9.0f, 1.2f, 2.4f, RGB(186, 138, 82), 2);
        c.Put(12, 9, RGB(150, 104, 58), 2);
        break;
    case MiscIcon::Stick:
        c.Line(3.0f, 13.0f, 12.0f, 3.0f, RGB(130, 88, 48), 1);
        c.Line(4.0f, 13.0f, 13.0f, 3.0f, RGB(104, 68, 36), 1);
        c.Put(7, 8, RGB(104, 68, 36), 1);
        c.Put(9, 5, RGB(150, 108, 62), 1);
        break;
    case MiscIcon::Stone:
        c.Ellipse(6.0f, 10.0f, 4.6f, 3.8f, RGB(128, 128, 134), 1);
        c.Ellipse(10.5f, 8.0f, 3.8f, 3.4f, RGB(150, 150, 156), 1);
        c.Ellipse(9.0f, 11.5f, 3.2f, 2.6f, RGB(112, 112, 118), 1);
        break;
    case MiscIcon::Fibre:
        for (int i = 0; i < 6; ++i)
        {
            float t = (i - 2.5f) * 1.6f;
            c.Line(8.0f, 13.0f, 8.0f + t, 2.5f + std::fabs(t) * 0.25f, i % 2 ? RGB(150, 186, 72) : RGB(112, 156, 52), 1);
        }
        c.Line(5.0f, 11.0f, 11.0f, 11.0f, RGB(188, 150, 96), 2);
        c.Line(5.0f, 12.0f, 11.0f, 12.0f, RGB(150, 112, 68), 2);
        break;
    case MiscIcon::Clay:
        c.Ellipse(8.0f, 9.5f, 6.0f, 4.6f, RGB(168, 128, 108), 1);
        c.Ellipse(7.0f, 8.0f, 2.4f, 1.4f, RGB(196, 158, 136), 2);
        break;
    case MiscIcon::Sap:
    {
        const std::pair<float, float> tip[] = {{8.0f, 1.5f}, {12.0f, 8.0f}, {4.0f, 8.0f}};
        c.Poly(tip, 3, RGB(236, 160, 40), 1);
        c.Disc(8.0f, 10.0f, 4.4f, RGB(226, 144, 30), 1);
        c.Put(6, 9, RGB(255, 226, 140), 2);
        c.Put(6, 10, RGB(255, 200, 90), 2);
        break;
    }
    case MiscIcon::Cloth:
        for (int y = 4; y < 12; ++y)
            for (int x = 2; x < 14; ++x) c.Put(x, y, ((x + (y / 2)) % 4 < 2) ? RGB(240, 176, 190) : RGB(250, 214, 220), 1);
        c.Line(2.0f, 8.0f, 13.5f, 8.0f, RGB(214, 140, 160), 1);
        break;
    case MiscIcon::String:
        for (int i = 0; i < 40; ++i)
        {
            float t = i / 40.0f * 6.2832f * 1.6f;
            c.Put(static_cast<int>(8 + std::cos(t) * (2.0f + t * 0.45f)), static_cast<int>(8 + std::sin(t) * (1.8f + t * 0.35f)), RGB(238, 226, 196), 1);
        }
        break;
    case MiscIcon::Feather:
    {
        const std::pair<float, float> vane[] = {{2.5f, 13.5f}, {6.0f, 4.0f}, {13.0f, 2.5f}, {10.5f, 10.5f}};
        c.Poly(vane, 4, RGB(226, 236, 246), 1);
        c.Line(2.0f, 14.0f, 12.5f, 2.5f, RGB(168, 132, 96), 2);
        for (int i = 0; i < 4; ++i) c.Put(5 + i * 2, 11 - i * 2, RGB(170, 196, 226), 1);
        break;
    }
    case MiscIcon::Sapling:
        c.Line(8.0f, 14.0f, 8.0f, 7.0f, RGB(110, 76, 40), 1);
        c.Disc(5.5f, 7.5f, 2.4f, RGB(96, 172, 66), 1);
        c.Disc(10.5f, 6.5f, 2.6f, RGB(120, 190, 78), 1);
        c.Disc(8.0f, 4.0f, 2.4f, RGB(80, 156, 58), 1);
        c.Ellipse(8.0f, 14.0f, 3.0f, 1.0f, RGB(104, 74, 48), 1);
        break;
    case MiscIcon::Berries:
        c.Disc(5.5f, 10.0f, 2.8f, RGB(184, 36, 88), 1);
        c.Disc(10.5f, 10.0f, 2.8f, RGB(150, 28, 96), 1);
        c.Disc(8.0f, 6.5f, 2.8f, RGB(206, 52, 80), 1);
        c.Put(5, 9, RGB(255, 170, 190), 2);
        c.Put(10, 9, RGB(240, 150, 190), 2);
        c.Put(7, 5, RGB(255, 190, 190), 2);
        c.Disc(11.5f, 3.5f, 1.6f, RGB(96, 170, 60), 1);
        c.Line(8.0f, 4.0f, 11.0f, 3.0f, RGB(80, 120, 48), 1);
        break;
    case MiscIcon::Apple:
    case MiscIcon::BakedApple:
    {
        const bool baked = icon == MiscIcon::BakedApple;
        c.Disc(5.8f, 9.2f, 4.2f, baked ? RGB(176, 82, 36) : RGB(214, 44, 44), 1);
        c.Disc(10.2f, 9.2f, 4.2f, baked ? RGB(160, 72, 30) : RGB(198, 34, 40), 1);
        c.Disc(8.0f, 11.0f, 3.8f, baked ? RGB(156, 70, 30) : RGB(196, 34, 40), 1);
        c.Line(8.0f, 5.0f, 9.0f, 2.0f, RGB(104, 70, 38), 1);
        c.Disc(11.2f, 3.4f, 1.9f, RGB(96, 170, 60), 1);
        c.Put(5, 7, baked ? RGB(244, 190, 110) : RGB(255, 140, 130), 2);
        c.Put(5, 8, baked ? RGB(230, 170, 90) : RGB(255, 120, 116), 2);
        if (baked)
        {
            c.Line(5.0f, 6.5f, 11.0f, 7.5f, RGB(252, 232, 190), 2);
            c.Put(8, 8, RGB(252, 232, 190), 2);
        }
        break;
    }
    case MiscIcon::Bread:
        c.Ellipse(8.0f, 9.5f, 7.0f, 4.4f, RGB(196, 130, 58), 1);
        c.Ellipse(8.0f, 8.0f, 6.0f, 2.8f, RGB(222, 160, 80), 1);
        for (int i = 0; i < 3; ++i) c.Line(4.5f + i * 3.0f, 7.0f, 6.0f + i * 3.0f, 9.0f, RGB(244, 206, 130), 2);
        break;
    case MiscIcon::Soup:
    case MiscIcon::Stew:
    case MiscIcon::FruitSalad:
    {
        const bool stew = icon == MiscIcon::Stew, salad = icon == MiscIcon::FruitSalad;
        const std::pair<float, float> bowl[] = {{1.5f, 8.0f}, {14.5f, 8.0f}, {12.0f, 14.0f}, {4.0f, 14.0f}};
        c.Poly(bowl, 4, RGB(214, 226, 236), 1);
        c.Ellipse(8.0f, 8.0f, 6.8f, 2.4f, salad ? RGB(238, 204, 120) : (stew ? RGB(120, 70, 36) : RGB(236, 150, 56)), 1);
        if (stew)
            for (int i = 0; i < 4; ++i) c.Put(4 + i * 2, 7 + (i & 1), i % 2 ? RGB(190, 120, 60) : RGB(96, 150, 60), 2);
        else if (salad)
        {
            c.Disc(5.0f, 7.0f, 1.3f, RGB(206, 44, 52), 2);
            c.Disc(8.5f, 6.6f, 1.3f, RGB(170, 40, 100), 2);
            c.Disc(11.0f, 7.4f, 1.3f, RGB(112, 190, 70), 2);
        }
        else
            for (int i = 0; i < 3; ++i) c.Put(5 + i * 3, 7, RGB(255, 206, 120), 2);
        if (!salad)
        {
            c.Put(6, 4, RGB(236, 240, 244), 2);
            c.Put(7, 3, RGB(226, 232, 238), 2);
            c.Put(10, 4, RGB(236, 240, 244), 2);
            c.Put(9, 2, RGB(226, 232, 238), 2);
        }
        break;
    }
    case MiscIcon::Tea:
        for (int y = 7; y < 13; ++y)
            for (int x = 3; x < 11; ++x) c.Put(x, y, RGB(236, 240, 246), 1);
        for (int x = 4; x < 10; ++x) c.Put(x, 7, RGB(140, 176, 72), 2);
        c.Put(11, 8, RGB(226, 232, 240), 1);
        c.Put(12, 8, RGB(226, 232, 240), 1);
        c.Put(12, 9, RGB(226, 232, 240), 1);
        c.Put(12, 10, RGB(226, 232, 240), 1);
        c.Put(11, 11, RGB(226, 232, 240), 1);
        c.Put(5, 4, RGB(236, 240, 244), 2);
        c.Put(6, 3, RGB(226, 232, 238), 2);
        c.Put(8, 4, RGB(236, 240, 244), 2);
        c.Put(9, 3, RGB(226, 232, 238), 2);
        c.Put(4, 8, RGB(255, 255, 255), 2);
        break;
    case MiscIcon::Pie:
        c.Ellipse(8.0f, 10.0f, 7.4f, 4.0f, RGB(200, 150, 90), 1);
        c.Ellipse(8.0f, 8.6f, 6.4f, 3.2f, RGB(236, 186, 108), 1);
        for (int i = -2; i <= 2; ++i)
        {
            c.Line(8.0f + i * 2.4f - 2.4f, 6.0f, 8.0f + i * 2.4f + 2.4f, 11.0f, RGB(206, 150, 80), 2);
            c.Line(8.0f + i * 2.4f + 2.4f, 6.0f, 8.0f + i * 2.4f - 2.4f, 11.0f, RGB(214, 158, 86), 2);
        }
        c.Put(6, 8, RGB(196, 36, 70), 2);
        c.Put(10, 9, RGB(176, 30, 80), 2);
        c.Put(8, 7, RGB(206, 44, 76), 2);
        break;
    default: break;
    }
    c.Finish();
}

// ---- One plain function per sprite (ItemDef::paintIcon is a bare function pointer) ----
template <int K>
void PaintToolFn(uint32_t* rgba, int size)
{
    Canvas c;
    DrawTool(c, static_cast<ToolKind>(K / TOOL_MATERIALS), K % TOOL_MATERIALS);
    c.ToRgba(rgba, size);
}
template <int K>
void PaintMiscFn(uint32_t* rgba, int size)
{
    Canvas c;
    DrawMisc(c, static_cast<MiscIcon>(K));
    c.ToRgba(rgba, size);
}
template <size_t... I>
constexpr std::array<IconFn, sizeof...(I)> MakeTools(std::index_sequence<I...>)
{
    return {&PaintToolFn<static_cast<int>(I)>...};
}
template <size_t... I>
constexpr std::array<IconFn, sizeof...(I)> MakeMisc(std::index_sequence<I...>)
{
    return {&PaintMiscFn<static_cast<int>(I)>...};
}
constexpr auto kToolFns = MakeTools(std::make_index_sequence<static_cast<size_t>(ToolKind::Count) * TOOL_MATERIALS>());
constexpr auto kMiscFns = MakeMisc(std::make_index_sequence<static_cast<size_t>(MiscIcon::Count)>());
} // namespace

IconFn ToolIcon(ToolKind kind, int material)
{
    int m = std::clamp(material, 0, TOOL_MATERIALS - 1);
    return kToolFns[static_cast<size_t>(kind) * TOOL_MATERIALS + m];
}
IconFn MiscIconFn(MiscIcon icon) { return kMiscFns[static_cast<size_t>(icon)]; }

uint32_t ToolMaterialColor(int material)
{
    const Rgb& c = kMetal[std::clamp(material, 0, TOOL_MATERIALS - 1)].light;
    return static_cast<uint32_t>(c.r) | (static_cast<uint32_t>(c.g) << 8) | (static_cast<uint32_t>(c.b) << 16) | 0xFF000000u;
}
} // namespace Cozy
