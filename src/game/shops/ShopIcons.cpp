// Item content of the shop system: cafe drinks and dishes (drink.*, food.cafe_*), fishing bait (bait.*) and their
// procedural 16x16 pixel-art icons. With VOXEL_MUSEUM_DEMO / VOXEL_SHOP_DEMO=museum a few stand-in museum specimens
// (fish / bugs / relics) are registered too, when no other system provides any, so the displays can be screenshot.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <string>
#include <utility>

#include "game/shops/ShopCommon.h"

namespace Shops
{
namespace
{
struct C3
{
    float r = 0, g = 0, b = 0;
};
constexpr C3 K(float r, float g, float b) { return {r, g, b}; }
C3 Mixc(C3 a, C3 b, float t) { return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t}; }
C3 Mulc(C3 a, float f) { return {a.r * f, a.g * f, a.b * f}; }
float Hash01(int x, int y, int s)
{
    uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u + static_cast<uint32_t>(s) * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return static_cast<float>(h & 0xFFFF) / 65535.0f;
}

// 16x16 canvas. Roles: 0 empty, 1 shaded + outlined, 2 flat + outlined, 5 translucent overlay (steam, glow).
struct Canvas
{
    static constexpr int N = 16;
    uint8_t role[N * N] = {};
    uint8_t alpha[N * N] = {};
    C3 col[N * N];

    bool In(int x, int y) const { return x >= 0 && y >= 0 && x < N && y < N; }
    bool Solid(int x, int y) const { return In(x, y) && (role[y * N + x] == 1 || role[y * N + x] == 2 || role[y * N + x] == 3); }
    void P(int x, int y, C3 c, uint8_t r = 1, uint8_t a = 255)
    {
        if (!In(x, y)) return;
        role[y * N + x] = r;
        alpha[y * N + x] = a;
        col[y * N + x] = c;
    }
    void Clear(int x, int y)
    {
        if (In(x, y)) role[y * N + x] = 0;
    }
    void Rect(int x0, int y0, int x1, int y1, C3 c, uint8_t r = 1)
    {
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) P(x, y, c, r);
    }
    void Ell(float cx, float cy, float rx, float ry, C3 c, uint8_t r = 1, uint8_t a = 255)
    {
        for (int y = 0; y < N; ++y)
            for (int x = 0; x < N; ++x)
            {
                const float dx = (static_cast<float>(x) + 0.5f - cx) / rx, dy = (static_cast<float>(y) + 0.5f - cy) / ry;
                if (dx * dx + dy * dy <= 1.0f) P(x, y, c, r, a);
            }
    }
    void Disc(float cx, float cy, float rad, C3 c, uint8_t r = 1, uint8_t a = 255) { Ell(cx, cy, rad, rad, c, r, a); }
    void Line(float x0, float y0, float x1, float y1, C3 c, uint8_t r = 1)
    {
        const int n = static_cast<int>(std::max(std::fabs(x1 - x0), std::fabs(y1 - y0)) * 2.0f) + 1;
        for (int i = 0; i <= n; ++i)
        {
            const float t = static_cast<float>(i) / static_cast<float>(n);
            P(static_cast<int>(std::floor(x0 + (x1 - x0) * t)), static_cast<int>(std::floor(y0 + (y1 - y0) * t)), c, r);
        }
    }
    // Convex polygon, vertices in clockwise (screen) order.
    void Poly(const std::pair<float, float>* v, int n, C3 c, uint8_t r = 1)
    {
        for (int y = 0; y < N; ++y)
            for (int x = 0; x < N; ++x)
            {
                const float px = static_cast<float>(x) + 0.5f, py = static_cast<float>(y) + 0.5f;
                bool inside = true;
                for (int i = 0; i < n && inside; ++i)
                {
                    const auto& a = v[i];
                    const auto& b = v[(i + 1) % n];
                    if ((b.first - a.first) * (py - a.second) - (b.second - a.second) * (px - a.first) < 0.0f) inside = false;
                }
                if (inside) P(x, y, c, r);
            }
    }

    // Bevel lighting on shaded pixels, then a dark outline around everything solid.
    void Finish()
    {
        for (int y = 0; y < N; ++y)
            for (int x = 0; x < N; ++x)
            {
                const int i = y * N + x;
                if (role[i] != 1) continue;
                float k = 1.0f;
                if (!Solid(x, y - 1)) k += 0.18f;
                if (!Solid(x - 1, y)) k += 0.08f;
                if (!Solid(x, y + 1)) k -= 0.22f;
                if (!Solid(x + 1, y)) k -= 0.12f;
                k += (Hash01(x, y, 91) - 0.5f) * 0.05f;
                col[i] = Mulc(col[i], k);
            }
        uint8_t outline[N * N] = {};
        C3 oc[N * N];
        for (int y = 0; y < N; ++y)
            for (int x = 0; x < N; ++x)
            {
                if (role[y * N + x] != 0 && role[y * N + x] != 5) continue;
                const int dx[4] = {0, -1, 1, 0}, dy[4] = {-1, 0, 0, 1};
                for (int d = 0; d < 4; ++d)
                    if (Solid(x + dx[d], y + dy[d]))
                    {
                        outline[y * N + x] = 1;
                        oc[y * N + x] = Mixc(Mulc(col[(y + dy[d]) * N + x + dx[d]], 0.3f), K(36, 22, 34), 0.5f);
                        break;
                    }
            }
        for (int i = 0; i < N * N; ++i)
            if (outline[i])
            {
                role[i] = 3;
                alpha[i] = 255;
                col[i] = oc[i];
            }
    }

    void ToRgba(uint32_t* out, int size) const
    {
        auto ch = [](float v) { return static_cast<uint32_t>(std::min(255.0f, std::max(0.0f, v)) + 0.5f); };
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x)
            {
                const int sx = std::min(N - 1, x * N / size), sy = std::min(N - 1, y * N / size);
                const int i = sy * N + sx;
                if (role[i] == 0)
                {
                    out[y * size + x] = 0;
                    continue;
                }
                const uint32_t a = role[i] == 5 ? alpha[i] : 255u;
                out[y * size + x] = ch(col[i].r) | (ch(col[i].g) << 8) | (ch(col[i].b) << 16) | (a << 24);
            }
    }
};

const C3 kWhite = K(246, 242, 232), kCream = K(244, 234, 214);

void Steam(Canvas& c, int x, int y)
{
    c.P(x, y, K(255, 255, 255), 5, 170);
    c.P(x + 1, y - 1, K(255, 255, 255), 5, 140);
    c.P(x, y - 2, K(255, 255, 255), 5, 120);
    c.P(x + 1, y - 3, K(255, 255, 255), 5, 90);
}

void Mug(Canvas& c, C3 body, C3 liquid)
{
    c.Ell(7.5f, 14.0f, 6.2f, 1.2f, K(226, 220, 212), 1); // saucer
    c.Rect(3, 6, 10, 12, body);
    c.Rect(4, 13, 9, 13, Mulc(body, 0.9f));
    for (int y = 6; y <= 12; ++y) c.P(10, y, Mulc(body, 0.88f));
    const int hx[] = {11, 12, 13, 13, 13, 12, 11};
    const int hy[] = {7, 7, 8, 9, 10, 11, 11};
    for (int i = 0; i < 7; ++i) c.P(hx[i], hy[i], Mulc(body, 0.92f));
    c.Ell(6.5f, 6.0f, 4.0f, 1.6f, liquid);
}

enum class Ico : int
{
    Coffee, Cocoa, Matcha, Lemonade, Smoothie, MilkTea,
    Pancakes, Mochi, Croissant, HoneyToast, Shortcake, Cookie,
    Worm, Cricket, Minnow, GlowGrub, GoldenFly,
    Fish0, Fish1, Fish2, Fish3, Fish4, Fish5,
    Bug0, Bug1, Bug2, Bug3,
    RelicVase, RelicTablet, RelicIdol,
    Count
};

void DrawGlass(Canvas& c, C3 liquid, C3 liquidTop)
{
    c.Rect(4, 4, 10, 12, K(236, 244, 246));
    for (int y = 4; y <= 12; ++y)
    {
        const float t = static_cast<float>(y - 4) / 8.0f;
        for (int x = 5; x <= 9; ++x) c.P(x, y, Mixc(liquidTop, liquid, t), 1);
    }
    c.Rect(5, 13, 9, 13, K(214, 230, 236));
    for (int y = 5; y <= 11; ++y) c.P(5, y, Mixc(c.col[y * 16 + 5], K(255, 255, 255), 0.45f));
}

void Draw(Canvas& c, Ico ico)
{
    switch (ico)
    {
    case Ico::Coffee:
        Mug(c, kCream, K(112, 68, 40));
        c.P(5, 5, K(204, 160, 112), 2), c.P(7, 5, K(204, 160, 112), 2), c.P(6, 6, K(204, 160, 112), 2);
        c.Finish();
        Steam(c, 5, 3), Steam(c, 8, 3);
        break;
    case Ico::Cocoa:
        Mug(c, K(226, 96, 104), K(94, 54, 40));
        for (int x = 3; x <= 10; ++x) c.P(x, 9, K(250, 232, 228), 1);
        c.Rect(5, 4, 6, 5, K(255, 244, 240));
        c.Rect(8, 4, 9, 5, K(255, 226, 232));
        c.Finish();
        Steam(c, 5, 2), Steam(c, 9, 2);
        break;
    case Ico::Matcha:
        c.Rect(2, 7, 11, 8, kWhite);
        c.Rect(3, 9, 10, 10, kWhite);
        c.Rect(4, 11, 9, 11, kWhite);
        c.Rect(5, 12, 8, 12, Mulc(kWhite, 0.9f));
        c.Rect(3, 9, 10, 9, K(150, 192, 110));
        c.Rect(5, 13, 8, 13, K(204, 192, 172));
        c.Ell(6.5f, 7.0f, 4.8f, 1.8f, K(124, 176, 84));
        c.P(5, 6, K(208, 236, 170), 2), c.P(6, 7, K(208, 236, 170), 2), c.P(7, 6, K(208, 236, 170), 2), c.P(6, 6, K(208, 236, 170), 2);
        c.Finish();
        Steam(c, 6, 4);
        break;
    case Ico::Lemonade:
        DrawGlass(c, K(255, 232, 110), K(255, 246, 170));
        c.Rect(6, 6, 7, 7, K(232, 250, 255), 2);
        c.Rect(8, 9, 9, 10, K(232, 250, 255), 2);
        c.Line(7, 0, 8, 9, K(238, 98, 128), 2);
        c.Disc(10.5f, 4.2f, 2.6f, K(250, 206, 56), 1);
        c.Disc(10.5f, 4.2f, 1.8f, K(255, 238, 140), 2);
        c.P(10, 3, K(250, 206, 56), 2), c.P(11, 5, K(250, 206, 56), 2);
        c.Finish();
        break;
    case Ico::Smoothie:
        DrawGlass(c, K(200, 56, 122), K(240, 120, 176));
        c.Ell(7.0f, 3.8f, 3.8f, 1.8f, K(255, 248, 240), 1);
        c.Disc(7.0f, 2.2f, 1.4f, K(255, 252, 248), 1);
        c.Disc(8.0f, 1.6f, 1.2f, K(204, 30, 72), 2);
        c.P(7, 0, K(96, 180, 80), 2);
        c.Line(9, 0, 9, 9, K(70, 196, 184), 2);
        c.Finish();
        break;
    case Ico::MilkTea:
        c.Rect(8, 0, 9, 4, K(66, 60, 72), 2);
        c.Rect(3, 4, 11, 4, K(250, 248, 244));
        c.Rect(4, 3, 10, 3, K(250, 248, 244));
        for (int y = 5; y <= 13; ++y)
        {
            const int inset = (y - 5) / 5;
            for (int x = 3 + inset; x <= 11 - inset; ++x) c.P(x, y, Mixc(K(226, 188, 140), K(196, 148, 100), static_cast<float>(y - 5) / 9.0f));
        }
        for (int y = 6; y <= 11; ++y) c.P(4, y, K(244, 222, 190));
        {
            const int px[] = {5, 7, 9, 6, 8, 10, 7};
            const int py[] = {13, 13, 13, 12, 12, 12, 11};
            for (int i = 0; i < 7; ++i) c.P(px[i], py[i], K(56, 36, 34), 2);
        }
        c.Finish();
        break;
    case Ico::Pancakes:
        c.Ell(8.0f, 13.0f, 7.4f, 2.2f, K(250, 248, 240));
        c.Ell(8.0f, 10.4f, 5.8f, 2.3f, K(222, 158, 82));
        c.Ell(8.0f, 8.4f, 5.6f, 2.3f, K(232, 176, 96));
        c.Ell(8.0f, 6.4f, 5.4f, 2.3f, K(242, 192, 112));
        c.Ell(8.0f, 5.9f, 3.6f, 1.2f, K(184, 92, 26), 2);
        c.P(12, 8, K(184, 92, 26), 2), c.P(12, 9, K(184, 92, 26), 2), c.P(3, 10, K(184, 92, 26), 2);
        c.Rect(7, 4, 9, 5, K(255, 236, 130));
        c.Finish();
        break;
    case Ico::Mochi:
        c.Ell(8.0f, 12.0f, 7.0f, 2.6f, K(116, 176, 92));
        c.Ell(8.0f, 9.0f, 5.8f, 4.4f, K(250, 222, 232));
        for (int y = 7; y <= 11; ++y) c.P(4, y, K(255, 240, 246), 1);
        for (int k = 0; k < 5; ++k)
        {
            const float a = static_cast<float>(k) * 1.2566f - 1.57f;
            c.Disc(7.5f + std::cos(a) * 1.8f, 7.0f + std::sin(a) * 1.8f, 1.1f, K(244, 132, 170), 2);
        }
        c.Disc(7.5f, 7.0f, 0.9f, K(255, 220, 100), 2);
        c.Disc(11.4f, 4.6f, 1.5f, K(204, 30, 62), 2);
        c.Line(11, 3, 12, 0.5f, K(86, 128, 60), 2);
        c.Finish();
        break;
    case Ico::Croissant:
    {
        const float cx[] = {2.8f, 5.2f, 8.0f, 10.8f, 13.2f};
        const float cy[] = {11.2f, 8.8f, 7.6f, 8.8f, 11.2f};
        const float rx[] = {1.8f, 2.4f, 3.2f, 2.4f, 1.8f};
        const float ry[] = {2.0f, 2.8f, 3.4f, 2.8f, 2.0f};
        const int order[] = {0, 4, 1, 3, 2};
        for (int oi = 0; oi < 5; ++oi)
        {
            const int i = order[oi];
            c.Ell(cx[i], cy[i], rx[i], ry[i], K(210, 140, 58));
            c.Ell(cx[i], cy[i] - 0.7f, rx[i] * 0.7f, ry[i] * 0.55f, K(236, 176, 88), 1);
        }
        for (int i = 0; i < 4; ++i) c.Line((cx[i] + cx[i + 1]) * 0.5f, (cy[i] + cy[i + 1]) * 0.5f - 2.0f, (cx[i] + cx[i + 1]) * 0.5f, (cy[i] + cy[i + 1]) * 0.5f + 2.0f, K(160, 92, 36), 2);
        c.Finish();
        break;
    }
    case Ico::HoneyToast:
        c.Rect(3, 5, 12, 12, K(190, 130, 62));
        c.Rect(4, 6, 11, 11, K(248, 218, 154), 1);
        c.Rect(5, 5, 10, 5, K(190, 130, 62));
        c.Ell(8.0f, 6.6f, 4.4f, 1.3f, K(238, 164, 28), 2);
        c.Rect(5, 8, 5, 10, K(238, 164, 28), 2);
        c.Rect(10, 8, 10, 11, K(238, 164, 28), 2);
        c.Disc(8.0f, 4.4f, 2.4f, K(255, 248, 226), 1);
        c.Disc(12.0f, 4.0f, 1.3f, K(212, 40, 70), 2);
        c.P(12, 2, K(96, 170, 80), 2);
        c.Finish();
        break;
    case Ico::Shortcake:
        c.Ell(8.0f, 14.0f, 7.4f, 1.2f, K(242, 238, 232));
        c.Rect(2, 9, 13, 13, K(250, 222, 146));
        c.Rect(2, 11, 13, 11, K(255, 250, 240), 1);
        c.Rect(2, 8, 13, 8, K(255, 250, 240), 1);
        c.Rect(2, 6, 13, 7, K(255, 232, 240));
        for (int x = 2; x <= 13; x += 2) c.P(x, 8, K(255, 232, 240), 1), c.P(x, 9, K(255, 232, 240), 1);
        c.Disc(8.0f, 4.6f, 2.6f, K(208, 34, 62), 1);
        c.P(7, 4, K(255, 214, 120), 2), c.P(9, 5, K(255, 214, 120), 2);
        c.P(8, 2, K(88, 168, 74), 2), c.P(7, 2, K(88, 168, 74), 2), c.P(9, 2, K(88, 168, 74), 2);
        c.Finish();
        break;
    case Ico::Cookie:
        c.Disc(8.0f, 8.5f, 6.4f, K(206, 150, 82));
        c.Disc(7.6f, 8.0f, 5.2f, K(224, 172, 102), 1);
        c.Clear(14, 3), c.Clear(14, 4), c.Clear(13, 3), c.Clear(14, 5);
        for (auto [x, y] : {std::pair{5, 6}, std::pair{9, 6}, std::pair{7, 9}, std::pair{11, 9}, std::pair{4, 10}, std::pair{8, 12}})
            c.Rect(x, y, x + 1, y + 1, K(88, 52, 38), 2);
        c.Finish();
        break;
    case Ico::Worm:
        c.Ell(8.0f, 13.0f, 6.6f, 2.0f, K(122, 86, 58));
        for (int x = 2; x <= 13; ++x)
        {
            const float y = 8.0f + std::sin(static_cast<float>(x) * 0.95f) * 2.6f;
            c.Disc(static_cast<float>(x) + 0.5f, y, 1.5f, (x / 2) % 2 ? K(226, 132, 142) : K(206, 112, 126));
        }
        c.Disc(13.4f, 6.0f, 1.5f, K(184, 88, 108));
        c.P(13, 5, K(30, 20, 24), 2);
        c.Finish();
        break;
    case Ico::Cricket:
        c.Ell(7.5f, 9.0f, 4.8f, 2.6f, K(94, 126, 52));
        c.Ell(7.5f, 8.2f, 3.6f, 1.2f, K(130, 164, 72), 1);
        c.Disc(12.2f, 8.0f, 2.0f, K(78, 108, 46));
        c.P(12, 7, K(255, 250, 240), 2);
        c.Line(6, 9, 3, 4, K(70, 96, 40), 2);
        c.Line(3, 4, 2, 9, K(70, 96, 40), 2);
        c.Line(8, 11, 8, 14, K(70, 96, 40), 2);
        c.Line(10, 11, 11, 14, K(70, 96, 40), 2);
        c.Line(13, 6, 15, 2, K(70, 96, 40), 2);
        c.Line(12, 6, 13, 1, K(70, 96, 40), 2);
        c.Finish();
        break;
    case Ico::Minnow:
    {
        c.Ell(7.0f, 8.0f, 5.8f, 2.8f, K(150, 178, 196));
        c.Ell(7.0f, 9.2f, 5.0f, 1.4f, K(224, 234, 240), 1);
        const std::pair<float, float> tail[] = {{11.6f, 8.0f}, {15.4f, 4.6f}, {15.4f, 11.4f}};
        c.Poly(tail, 3, K(124, 156, 178));
        const std::pair<float, float> fin[] = {{5.5f, 5.4f}, {9.5f, 5.4f}, {8.0f, 3.2f}};
        c.Poly(fin, 3, K(124, 156, 178));
        c.P(3, 7, K(255, 255, 255), 2), c.P(3, 8, K(24, 24, 32), 2);
        for (int x = 5; x <= 10; x += 2) c.P(x, 8, K(104, 134, 160), 1);
        c.Finish();
        break;
    }
    case Ico::GlowGrub:
    {
        c.Disc(8.0f, 8.5f, 7.0f, K(90, 255, 200), 5, 46);
        c.Disc(8.0f, 8.5f, 4.6f, K(150, 255, 220), 5, 60);
        const float gx[] = {4.0f, 6.4f, 9.0f, 11.4f, 11.6f};
        const float gy[] = {10.0f, 11.4f, 11.0f, 8.8f, 5.6f};
        for (int i = 0; i < 5; ++i) c.Disc(gx[i], gy[i], i == 4 ? 1.9f : 1.7f, i % 2 ? K(120, 244, 190) : K(150, 255, 214));
        c.Disc(4.0f, 8.4f, 1.6f, K(90, 220, 170));
        c.P(11, 5, K(20, 40, 40), 2);
        c.P(4, 8, K(255, 255, 255), 2), c.P(8, 10, K(255, 255, 255), 2);
        c.Finish();
        break;
    }
    case Ico::GoldenFly:
    {
        const std::pair<float, float> w1[] = {{7.2f, 8.0f}, {1.2f, 3.2f}, {4.6f, 3.0f}, {7.4f, 6.4f}};
        const std::pair<float, float> w2[] = {{8.8f, 8.0f}, {14.8f, 3.2f}, {11.4f, 3.0f}, {8.6f, 6.4f}};
        c.Poly(w1, 4, K(255, 250, 210), 5);
        c.Poly(w2, 4, K(255, 250, 210), 5);
        for (int i = 0; i < 256; ++i)
            if (c.role[i] == 5) c.alpha[i] = 190;
        c.Ell(8.0f, 10.0f, 2.2f, 3.6f, K(238, 174, 30));
        c.Rect(7, 9, 8, 9, K(170, 112, 18), 1);
        c.Rect(7, 11, 8, 11, K(170, 112, 18), 1);
        c.Disc(8.0f, 5.8f, 1.9f, K(252, 206, 70));
        c.P(7, 5, K(200, 40, 40), 2), c.P(8, 5, K(200, 40, 40), 2);
        c.Line(6, 12, 4, 14, K(150, 100, 16), 2);
        c.Line(10, 12, 12, 14, K(150, 100, 16), 2);
        c.Finish();
        c.P(2, 1, K(255, 255, 255), 5, 220), c.P(13, 12, K(255, 255, 255), 5, 220), c.P(14, 7, K(255, 240, 160), 5, 200);
        break;
    }
    case Ico::Fish0: case Ico::Fish1: case Ico::Fish2: case Ico::Fish3: case Ico::Fish4: case Ico::Fish5:
    {
        static const C3 body[6] = {K(238, 120, 44), K(240, 190, 60), K(100, 134, 90), K(120, 160, 210), K(236, 90, 110), K(90, 190, 190)};
        static const C3 belly[6] = {K(252, 236, 220), K(255, 244, 200), K(224, 214, 170), K(228, 238, 250), K(255, 214, 220), K(220, 250, 240)};
        const int k = static_cast<int>(ico) - static_cast<int>(Ico::Fish0);
        c.Ell(7.0f, 8.0f, 6.0f, 3.6f, body[k]);
        c.Ell(7.0f, 9.6f, 5.2f, 1.8f, belly[k], 1);
        const std::pair<float, float> tail[] = {{11.6f, 8.0f}, {15.4f, 4.0f}, {15.4f, 12.0f}};
        c.Poly(tail, 3, Mulc(body[k], 0.86f));
        const std::pair<float, float> fin[] = {{4.6f, 4.8f}, {10.0f, 4.8f}, {7.6f, 1.8f}};
        c.Poly(fin, 3, Mulc(body[k], 0.8f));
        if (k % 2 == 0)
            for (int x = 6; x <= 9; x += 3)
                for (int y = 5; y <= 10; ++y) c.P(x, y, Mulc(body[k], 0.72f), 1);
        c.P(3, 7, K(255, 255, 255), 2), c.P(3, 8, K(24, 24, 32), 2);
        c.Finish();
        break;
    }
    case Ico::Bug0: case Ico::Bug1: case Ico::Bug2: case Ico::Bug3:
    {
        static const C3 wing[4] = {K(246, 150, 40), K(60, 130, 236), K(250, 240, 120), K(190, 120, 230)};
        static const C3 acc[4] = {K(40, 24, 24), K(150, 220, 255), K(80, 160, 70), K(255, 230, 250)};
        const int k = static_cast<int>(ico) - static_cast<int>(Ico::Bug0);
        c.Ell(4.6f, 6.0f, 3.8f, 3.4f, wing[k]);
        c.Ell(11.4f, 6.0f, 3.8f, 3.4f, wing[k]);
        c.Ell(5.0f, 11.0f, 2.6f, 2.4f, Mulc(wing[k], 0.9f));
        c.Ell(11.0f, 11.0f, 2.6f, 2.4f, Mulc(wing[k], 0.9f));
        c.Disc(4.2f, 5.6f, 1.3f, acc[k], 2), c.Disc(11.8f, 5.6f, 1.3f, acc[k], 2);
        c.Rect(7, 4, 8, 12, K(40, 30, 34), 1);
        c.Line(7, 4, 5, 1, K(40, 30, 34), 2), c.Line(8, 4, 11, 1, K(40, 30, 34), 2);
        c.Finish();
        break;
    }
    case Ico::RelicVase:
        c.Rect(5, 1, 10, 2, K(190, 98, 58));
        c.Rect(6, 3, 9, 4, K(190, 98, 58));
        c.Ell(7.5f, 8.8f, 5.2f, 4.4f, K(204, 108, 64));
        c.Rect(5, 13, 10, 14, K(176, 88, 52));
        for (int x = 3; x <= 12; ++x) c.P(x, 7, K(54, 34, 30), 2), c.P(x, 11, K(54, 34, 30), 2);
        for (int x = 4; x <= 11; x += 2) c.P(x, 9, K(236, 196, 120), 2);
        c.Finish();
        break;
    case Ico::RelicTablet:
        c.Rect(3, 2, 12, 14, K(150, 150, 142));
        c.Rect(4, 3, 11, 13, K(176, 176, 166), 1);
        for (int y = 4; y <= 12; y += 2)
            for (int x = 5; x <= 10; x += 2)
                if (Hash01(x, y, 5) > 0.35f) c.P(x, y, K(86, 120, 110), 2);
        c.Finish();
        break;
    case Ico::RelicIdol:
        c.Rect(4, 13, 11, 14, K(120, 100, 70));
        c.Rect(5, 6, 10, 12, K(236, 190, 60));
        c.Disc(7.5f, 4.0f, 3.0f, K(244, 202, 76));
        c.Rect(3, 7, 4, 10, K(220, 172, 52)), c.Rect(11, 7, 12, 10, K(220, 172, 52));
        c.P(6, 4, K(50, 150, 190), 2), c.P(9, 4, K(50, 150, 190), 2);
        c.P(7, 6, K(120, 40, 40), 2), c.P(8, 6, K(120, 40, 40), 2);
        c.Finish();
        break;
    default: break;
    }
}

template <int K_>
void PaintFn(uint32_t* rgba, int size)
{
    Canvas c;
    Draw(c, static_cast<Ico>(K_));
    c.ToRgba(rgba, size);
}
template <size_t... I>
constexpr std::array<void (*)(uint32_t*, int), sizeof...(I)> MakeFns(std::index_sequence<I...>)
{
    return {&PaintFn<static_cast<int>(I)>...};
}
constexpr auto kFns = MakeFns(std::make_index_sequence<static_cast<size_t>(Ico::Count)>());

void (*IconOf(Ico i))(uint32_t*, int) { return kFns[static_cast<size_t>(i)]; }

struct Def
{
    const char* key;
    const char* name;
    const char* desc;
    ItemCategory cat;
    Ico icon;
    int sell, buy;
    float energy, health;
    uint8_t seasons;
    uint8_t rarity;
    uint32_t flags;
};

void RegisterDef(const Def& s)
{
    if (Items::Find(s.key) != ITEM_NONE) return;
    ItemDef d;
    d.key = s.key;
    d.name = s.name;
    d.description = s.desc;
    d.category = s.cat;
    d.paintIcon = IconOf(s.icon);
    d.sellPrice = s.sell;
    d.buyPrice = s.buy;
    d.energy = s.energy;
    d.health = s.health;
    d.seasons = s.seasons;
    d.rarity = s.rarity;
    d.flags = s.flags;
    Items::Register(d);
}

constexpr uint8_t SP = SEASON_BIT_SPRING, SU = SEASON_BIT_SUMMER, AU = SEASON_BIT_AUTUMN, WI = SEASON_BIT_WINTER;
constexpr uint32_t FOOD = ITEMF_GIFTABLE | ITEMF_EDIBLE;
constexpr uint32_t DON = ITEMF_GIFTABLE | ITEMF_DONATABLE;
} // namespace

void RegisterShopItems()
{
    static const Def defs[] = {
        // ---- cafe drinks ----
        {"drink.coffee", "Coffee", "Dark, rich and wonderfully warming.", ItemCategory::Food, Ico::Coffee, 22, 48, 34, 0, 0, 0, FOOD},
        {"drink.hot_cocoa", "Hot Cocoa", "Thick chocolate with melting marshmallows.", ItemCategory::Food, Ico::Cocoa, 26, 56, 24, 12,
         static_cast<uint8_t>(AU | WI), 0, FOOD},
        {"drink.matcha_latte", "Matcha Latte", "Earthy green tea with silky milk.", ItemCategory::Food, Ico::Matcha, 30, 64, 30, 12, 0, 0, FOOD},
        {"drink.lemonade", "Lemonade", "Sour, sweet and ice cold.", ItemCategory::Food, Ico::Lemonade, 20, 44, 22, 4,
         static_cast<uint8_t>(SP | SU), 0, FOOD},
        {"drink.berry_smoothie", "Berry Smoothie", "Blended berries with a cloud of cream.", ItemCategory::Food, Ico::Smoothie, 34, 72, 26, 16,
         static_cast<uint8_t>(SP | SU | AU), 1, FOOD},
        {"drink.milk_tea", "Pearl Milk Tea", "Chewy tapioca pearls in sweet creamy tea.", ItemCategory::Food, Ico::MilkTea, 32, 68, 28, 8, 0, 0, FOOD},
        // ---- cafe dishes ----
        {"food.cafe_pancakes", "Fluffy Pancakes", "A tall stack with butter and syrup.", ItemCategory::Food, Ico::Pancakes, 44, 96, 48, 14, 0, 0, FOOD},
        {"food.cafe_cherry_mochi", "Cherry Mochi", "A soft rice cake under a cherry blossom.", ItemCategory::Food, Ico::Mochi, 40, 88, 30, 18,
         static_cast<uint8_t>(SP | AU), 1, FOOD},
        {"food.cafe_croissant", "Butter Croissant", "Flaky, golden and still warm.", ItemCategory::Food, Ico::Croissant, 28, 60, 30, 6, 0, 0, FOOD},
        {"food.cafe_honey_toast", "Honey Toast", "Thick toast drowned in golden honey.", ItemCategory::Food, Ico::HoneyToast, 36, 78, 38, 10, 0, 0, FOOD},
        {"food.cafe_shortcake", "Strawberry Shortcake", "Cream, sponge and one perfect berry.", ItemCategory::Food, Ico::Shortcake, 58, 124, 42, 22,
         static_cast<uint8_t>(SP | SU | WI), 1, FOOD},
        {"food.cafe_cookie", "Choc-Chip Cookie", "Crunchy edge, gooey middle.", ItemCategory::Food, Ico::Cookie, 18, 40, 20, 4, 0, 0, FOOD},
        // ---- bait ----
        {"bait.worm", "Earthworm", "Classic bait. Most fish can't resist a wiggler.", ItemCategory::Misc, Ico::Worm, 2, 6, 0, 0, 0, 0, ITEMF_NONE},
        {"bait.cricket", "Cricket", "Chirpy and crunchy: a favourite of river fish.", ItemCategory::Misc, Ico::Cricket, 3, 9, 0, 0,
         static_cast<uint8_t>(SP | SU | AU), 0, ITEMF_NONE},
        {"bait.minnow", "Live Minnow", "Big fish like a snack their own size.", ItemCategory::Misc, Ico::Minnow, 5, 14, 0, 0, 0, 0, ITEMF_NONE},
        {"bait.glow_grub", "Glow Grub", "Glimmers in the dark and lures night fish.", ItemCategory::Misc, Ico::GlowGrub, 14, 34, 0, 0, 0, 1,
         ITEMF_GLOWS},
        {"bait.golden_fly", "Golden Fly", "Irresistible to rare fish.", ItemCategory::Misc, Ico::GoldenFly, 60, 150, 0, 0, 0, 2, ITEMF_GLOWS},
    };
    for (const Def& d : defs) RegisterDef(d);

    // Stand-in specimens for the museum displays (only when asked for, and only for categories nobody else fills).
    const char* env = std::getenv("VOXEL_MUSEUM_DEMO");
    const char* shop = std::getenv("VOXEL_SHOP_DEMO");
    if (!(env && *env) && !(shop && std::string(shop) == "museum")) return;
    auto has = [](ItemCategory c) {
        for (int i = 1; i < Items::Count(); ++i)
            if (Items::Get(static_cast<ItemId>(i)).category == c) return true;
        return false;
    };
    if (!has(ItemCategory::Fish))
    {
        static const Def fish[] = {
            {"fish.demo_koi", "Sunset Koi", "Scales like a summer evening.", ItemCategory::Fish, Ico::Fish0, 240, 0, 0, 0, 0, 2, DON},
            {"fish.demo_goldfish", "Goldfish", "Small, shy and shiny.", ItemCategory::Fish, Ico::Fish1, 40, 0, 0, 0, 0, 0, DON},
            {"fish.demo_trout", "Mossy Trout", "Camouflaged among the river stones.", ItemCategory::Fish, Ico::Fish2, 90, 0, 0, 0, 0, 1, DON},
            {"fish.demo_tang", "Blue Tang", "Always in a hurry.", ItemCategory::Fish, Ico::Fish3, 120, 0, 0, 0, 0, 1, DON},
            {"fish.demo_coral", "Coral Snapper", "A blushing reef dweller.", ItemCategory::Fish, Ico::Fish4, 160, 0, 0, 0, 0, 1, DON},
            {"fish.demo_jade", "Jade Carp", "Said to bring good luck.", ItemCategory::Fish, Ico::Fish5, 300, 0, 0, 0, 0, 3, DON},
        };
        for (const Def& d : fish) RegisterDef(d);
    }
    if (!has(ItemCategory::Bug))
    {
        static const Def bugs[] = {
            {"bug.demo_monarch", "Monarch Butterfly", "Orange wings, long journeys.", ItemCategory::Bug, Ico::Bug0, 60, 0, 0, 0, 0, 1, DON},
            {"bug.demo_morpho", "Blue Morpho", "Flashes like a piece of sky.", ItemCategory::Bug, Ico::Bug1, 140, 0, 0, 0, 0, 2, DON},
            {"bug.demo_sulphur", "Sulphur Butterfly", "Sunny and quick.", ItemCategory::Bug, Ico::Bug2, 30, 0, 0, 0, 0, 0, DON},
            {"bug.demo_orchid", "Orchid Moth", "Only flies at dusk.", ItemCategory::Bug, Ico::Bug3, 90, 0, 0, 0, 0, 1, DON},
        };
        for (const Def& d : bugs) RegisterDef(d);
    }
    if (!has(ItemCategory::Relic))
    {
        static const Def relics[] = {
            {"relic.demo_vase", "Ancient Vase", "Painted by hands long gone.", ItemCategory::Relic, Ico::RelicVase, 220, 0, 0, 0, 0, 2, DON},
            {"relic.demo_tablet", "Rune Tablet", "The glyphs still hum faintly.", ItemCategory::Relic, Ico::RelicTablet, 340, 0, 0, 0, 0, 3, DON},
            {"relic.demo_idol", "Golden Idol", "Heavy, warm and watching.", ItemCategory::Relic, Ico::RelicIdol, 500, 0, 0, 0, 0, 4, DON | ITEMF_GLOWS},
        };
        for (const Def& d : relics) RegisterDef(d);
    }
}
} // namespace Shops
