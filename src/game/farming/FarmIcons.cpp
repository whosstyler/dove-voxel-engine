#include "game/farming/FarmIcons.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace Farm
{
namespace
{
struct Rgb
{
    float r = 0, g = 0, b = 0;
};
constexpr Rgb RGB(float r, float g, float b) { return {r, g, b}; }
Rgb Hex(uint32_t c) { return RGB(static_cast<float>((c >> 16) & 255), static_cast<float>((c >> 8) & 255), static_cast<float>(c & 255)); }
Rgb Mix(Rgb a, Rgb b, float t) { return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t}; }
Rgb Mul(Rgb a, float f) { return {a.r * f, a.g * f, a.b * f}; }
Rgb Lit(Rgb a, float t) { return Mix(a, RGB(255, 255, 255), t); }
float Hash01(int x, int y, int s)
{
    uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u + static_cast<uint32_t>(s) * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return static_cast<float>(h & 0xFFFF) / 65535.0f;
}

struct Spec
{
    IconShape shape = IconShape::Round;
    Rgb a, b, c;
    bool glow = false;
};

// 16x16 canvas: role 0 empty, 1 shaded (bevel), 2 flat (kept as painted), 3 outline.
struct Canvas
{
    static constexpr int N = 16;
    uint8_t role[N * N] = {};
    Rgb col[N * N];

    static bool In(int x, int y) { return x >= 0 && y >= 0 && x < N && y < N; }
    bool Solid(int x, int y) const { return In(x, y) && role[y * N + x] != 0; }
    void Put(int x, int y, Rgb c, uint8_t r = 1)
    {
        if (!In(x, y)) return;
        role[y * N + x] = r;
        col[y * N + x] = c;
    }
    void Clear(int x, int y)
    {
        if (In(x, y)) role[y * N + x] = 0;
    }
    template <class F>
    void Fill(F inside, Rgb c, uint8_t r = 1)
    {
        for (int y = 0; y < N; ++y)
            for (int x = 0; x < N; ++x)
                if (inside(x + 0.5f, y + 0.5f)) Put(x, y, c, r);
    }
    // Fill with a per-pixel colour function.
    template <class F, class G>
    void FillC(F inside, G colour, uint8_t r = 1)
    {
        for (int y = 0; y < N; ++y)
            for (int x = 0; x < N; ++x)
                if (inside(x + 0.5f, y + 0.5f)) Put(x, y, colour(x + 0.5f, y + 0.5f), r);
    }
    void Disc(float cx, float cy, float rad, Rgb c, uint8_t r = 1)
    {
        Fill([&](float px, float py) { return (px - cx) * (px - cx) + (py - cy) * (py - cy) <= rad * rad; }, c, r);
    }
    void Ellipse(float cx, float cy, float rx, float ry, Rgb c, uint8_t r = 1)
    {
        Fill([&](float px, float py) {
            float dx = (px - cx) / rx, dy = (py - cy) / ry;
            return dx * dx + dy * dy <= 1.0f;
        }, c, r);
    }
    void Rect(int x0, int y0, int x1, int y1, Rgb c, uint8_t r = 1) // end exclusive
    {
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x) Put(x, y, c, r);
    }
    void Line(float x0, float y0, float x1, float y1, Rgb c, uint8_t r = 1)
    {
        int n = static_cast<int>(std::max(std::fabs(x1 - x0), std::fabs(y1 - y0)) * 2.0f) + 1;
        for (int i = 0; i <= n; ++i)
        {
            float t = static_cast<float>(i) / static_cast<float>(n);
            Put(static_cast<int>(std::floor(x0 + (x1 - x0) * t)), static_cast<int>(std::floor(y0 + (y1 - y0) * t)), c, r);
        }
    }
    // Convex polygon (either winding).
    void Poly(const std::pair<float, float>* v, int n, Rgb c, uint8_t r = 1)
    {
        Fill([&](float px, float py) {
            bool pos = false, neg = false;
            for (int i = 0; i < n; ++i)
            {
                const auto& a = v[i];
                const auto& b = v[(i + 1) % n];
                float cr = (b.first - a.first) * (py - a.second) - (b.second - a.second) * (px - a.first);
                if (cr > 0) pos = true;
                if (cr < 0) neg = true;
            }
            return !(pos && neg);
        }, c, r);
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
                        oc[y * N + x] = Mix(Mul(col[(y + dy[d]) * N + x + dx[d]], 0.3f), RGB(30, 18, 30), 0.5f);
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
};

struct P2 : std::pair<float, float>
{
    constexpr P2(float x, float y) : std::pair<float, float>(x, y) {}
};

void DrawShape(Canvas& c, const Spec& s)
{
    const Rgb a = s.a, b = s.b, k = s.c;
    const Rgb dark = Mul(a, 0.55f);
    auto I = [](float v) { return static_cast<int>(std::floor(v)); };
    switch (s.shape)
    {
    case IconShape::Round:
        c.Disc(8, 9.5f, 5.2f, a);
        c.Put(5, 8, b, 2); c.Put(6, 7, b, 2); c.Put(5, 9, b, 2); c.Put(6, 8, Lit(b, 0.3f), 2);
        c.Line(8, 4.5f, 8.6f, 2.2f, Mul(k, 0.55f));
        c.Ellipse(10.8f, 3.4f, 2.4f, 1.2f, k);
        break;
    case IconShape::Berry:
        c.Ellipse(8, 4.6f, 4.5f, 2.0f, k);
        for (const P2& p : {P2{5.3f, 10.4f}, P2{10.7f, 10.4f}, P2{8.0f, 7.4f}, P2{8.0f, 12.6f}})
        {
            c.Disc(p.first, p.second, 2.7f, a);
            c.Put(I(p.first) - 1, I(p.second) - 1, b, 2);
        }
        break;
    case IconShape::Leafy:
        c.Ellipse(8, 9, 6.6f, 5.6f, a);
        c.Ellipse(8, 9.4f, 4.6f, 3.9f, b);
        c.Ellipse(8, 9.8f, 2.4f, 2.1f, Lit(b, 0.3f));
        c.Line(8, 14, 8, 8, k, 2);
        c.Line(8, 12, 5, 9, k, 2);
        c.Line(8, 12, 11, 9, k, 2);
        break;
    case IconShape::Root:
    {
        const P2 body[] = {{4.2f, 6.4f}, {11.8f, 6.4f}, {8.0f, 15.4f}};
        c.Poly(body, 3, a);
        c.Line(5.5f, 8.5f, 9.3f, 11.5f, Mul(a, 0.8f), 2);
        c.Line(7.5f, 7.5f, 10.5f, 9.8f, Mul(a, 0.85f), 2);
        c.Put(6, 7, k, 2);
        c.Put(5, 7, k, 2);
        c.Line(8, 6, 4.5f, 1, b);
        c.Line(8, 6, 8, 0.5f, Lit(b, 0.15f));
        c.Line(8, 6, 11.5f, 1, b);
        c.Rect(6, 5, 10, 7, Mul(b, 0.8f));
        break;
    }
    case IconShape::Bulb:
        c.Disc(8, 10.2f, 4.9f, a);
        c.Line(8, 14, 8.5f, 15.6f, Lit(a, 0.2f));
        c.Put(6, 8, k, 2); c.Put(5, 9, k, 2); c.Put(6, 9, Lit(k, 0.4f), 2);
        c.Line(8, 5.6f, 5, 1.2f, b);
        c.Line(8, 5.6f, 8, 0.5f, Lit(b, 0.15f));
        c.Line(8, 5.6f, 11, 1.2f, b);
        break;
    case IconShape::Tuber:
        c.Ellipse(8, 9.2f, 6.2f, 4.8f, a);
        c.Ellipse(11.2f, 7.2f, 2.6f, 2.0f, a);
        for (const P2& p : {P2{5.0f, 10.0f}, P2{9.0f, 11.0f}, P2{11.0f, 8.0f}, P2{7.0f, 7.0f}, P2{12.0f, 11.0f}}) c.Put(I(p.first), I(p.second), b, 2);
        c.Put(4, 8, k, 2); c.Put(5, 7, k, 2); c.Put(6, 7, k, 2);
        break;
    case IconShape::Ear:
        c.Line(8, 15.5f, 8, 5.5f, k);
        for (int i = 0; i < 5; ++i)
        {
            float y = 3.6f + i * 2.0f;
            c.Ellipse(6.0f, y + 0.6f, 1.5f, 1.2f, i % 2 ? a : b);
            c.Ellipse(10.0f, y + 0.6f, 1.5f, 1.2f, i % 2 ? b : a);
        }
        c.Ellipse(8, 2.8f, 1.3f, 1.8f, a);
        c.Line(6, 3, 5, 0.2f, b, 2);
        c.Line(10, 3, 11, 0.2f, b, 2);
        c.Line(8, 1.5f, 8, 0, b, 2);
        break;
    case IconShape::Corn:
    {
        c.Ellipse(8, 6.4f, 3.3f, 5.6f, a);
        for (int y = 2; y < 11; ++y)
            for (int x = 5; x < 11; ++x)
                if (c.Solid(x, y) && ((x + y) % 2 == 0)) c.col[y * 16 + x] = Lit(a, 0.18f);
        const P2 l[] = {{2.5f, 6.0f}, {8.2f, 15.6f}, {8.6f, 7.5f}};
        const P2 r[] = {{13.5f, 6.0f}, {7.8f, 15.6f}, {7.4f, 7.5f}};
        c.Poly(l, 3, b);
        c.Poly(r, 3, k);
        c.Line(8, 15, 8, 9, Mul(b, 0.7f), 2);
        break;
    }
    case IconShape::Gourd:
        c.Ellipse(8, 10, 6.6f, 5.0f, a);
        c.Line(8, 5.2f, 8, 14.8f, b, 2);
        c.Line(5.0f, 6.2f, 4.2f, 13.4f, b, 2);
        c.Line(11.0f, 6.2f, 11.8f, 13.4f, b, 2);
        c.Fill([&](float px, float py) { return px > 4 && px < 6.5f && py > 7 && py < 9; }, Lit(a, 0.3f), 2);
        c.Line(8, 5.2f, 8, 2.2f, k);
        c.Put(9, 2, k); c.Put(10, 3, Lit(k, 0.2f));
        break;
    case IconShape::Grapes:
        for (const P2& p : {P2{5.2f, 6.6f}, P2{8.0f, 6.0f}, P2{10.8f, 6.6f}, P2{6.6f, 9.2f}, P2{9.4f, 9.2f}, P2{8.0f, 12.0f}, P2{4.6f, 9.4f}, P2{11.4f, 9.4f}})
        {
            c.Disc(p.first, p.second, 1.75f, a);
            c.Put(I(p.first) - 1, I(p.second) - 1, b, 2);
        }
        c.Line(8, 5, 8, 2, Mul(k, 0.6f));
        c.Ellipse(10.8f, 3.2f, 2.8f, 1.5f, k);
        break;
    case IconShape::Pepper:
        for (int i = 0; i <= 10; ++i)
        {
            float t = static_cast<float>(i) / 10.0f;
            c.Disc(7.0f + 3.2f * t * t - 1.0f * t, 5.5f + 9.5f * t, 2.9f * (1.0f - t) + 0.7f, a);
        }
        c.Put(5, 7, b, 2); c.Put(5, 8, b, 2); c.Put(6, 6, b, 2);
        c.Ellipse(7, 4, 2.6f, 1.3f, Mul(k, 0.85f));
        c.Line(7, 3.5f, 9.2f, 1.2f, k);
        break;
    case IconShape::Sunflower:
        for (int i = 0; i < 12; ++i)
        {
            float an = static_cast<float>(i) * 0.5236f;
            c.Ellipse(8 + std::cos(an) * 4.6f, 7 + std::sin(an) * 4.6f, 1.9f, 1.9f, i % 2 ? a : Lit(a, 0.12f));
        }
        c.Disc(8, 7, 3.2f, b);
        for (const P2& p : {P2{7, 6}, P2{9, 7}, P2{8, 8}, P2{6, 8}, P2{9, 5}}) c.Put(I(p.first), I(p.second), Lit(b, 0.25f), 2);
        c.Line(8, 12, 8, 15.5f, k);
        c.Ellipse(10.4f, 14, 2.2f, 1.0f, k);
        break;
    case IconShape::Bloom:
        for (int i = 0; i < 5; ++i)
        {
            float an = static_cast<float>(i) * 1.2566f - 1.5708f;
            c.Disc(8 + std::cos(an) * 3.2f, 6 + std::sin(an) * 3.2f, 2.4f, a);
        }
        c.Disc(8, 6, 1.7f, b);
        c.Line(8, 9, 8, 15.5f, k);
        c.Ellipse(10.6f, 12.4f, 2.4f, 1.1f, k);
        c.Ellipse(5.6f, 13.6f, 2.0f, 0.9f, k);
        break;
    case IconShape::Tulip:
    {
        c.Line(8, 9, 8, 15.5f, k);
        c.Ellipse(10.8f, 13, 2.6f, 1.1f, k);
        c.Ellipse(5.4f, 12, 2.4f, 1.0f, k);
        c.Ellipse(8, 6.6f, 4.0f, 4.4f, a);
        c.Fill([&](float px, float py) { return py < 4.2f && std::fabs(px - 8) < 1.6f + (4.2f - py) * 0.0f && std::fabs(px - 8) > 0.6f; }, a, 1);
        c.Line(8, 3, 8, 9.5f, b, 2);
        c.Line(5.5f, 3.4f, 5.8f, 7, b, 2);
        c.Line(10.5f, 3.4f, 10.2f, 7, b, 2);
        c.Clear(8, 2);
        break;
    }
    case IconShape::Seeds:
        c.Rect(3, 2, 13, 15, b);
        c.Rect(3, 2, 13, 3, Mul(b, 0.8f), 2);
        c.Rect(3, 3, 13, 8, a);
        c.Rect(5, 4, 11, 7, Lit(a, 0.4f), 2);
        c.Disc(8, 5.5f, 1.4f, Mul(a, 0.8f), 2);
        for (const P2& p : {P2{6, 10}, P2{9, 10}, P2{7, 12}, P2{10, 12}, P2{8, 13.4f}}) c.Put(I(p.first), I(p.second), k, 2);
        c.Line(3, 14.5f, 13, 14.5f, Mul(b, 0.75f), 2);
        break;
    case IconShape::Mushroom:
        c.Rect(6, 8, 10, 14, b);
        c.Ellipse(8, 13.4f, 2.6f, 1.6f, b);
        c.Fill([&](float px, float py) {
            float dx = (px - 8) / 6.4f, dy = (py - 8.6f) / 5.2f;
            return dx * dx + dy * dy <= 1.0f && py <= 9.0f;
        }, a);
        for (const P2& p : {P2{5, 6}, P2{8, 4}, P2{10, 6}, P2{7, 7}, P2{11, 8}, P2{4, 8}}) c.Put(I(p.first), I(p.second), k, 2);
        break;
    case IconShape::Herb:
        c.Line(8, 15.5f, 8, 3, k);
        c.Ellipse(8, 3, 1.4f, 2.4f, a);
        for (int i = 0; i < 3; ++i)
        {
            float y = 5.5f + i * 3.2f;
            c.Ellipse(5.4f, y, 2.7f, 1.3f, i % 2 ? a : b);
            c.Ellipse(10.6f, y + 1.4f, 2.7f, 1.3f, i % 2 ? b : a);
        }
        break;
    case IconShape::Shell:
        c.FillC([&](float px, float py) {
            float dx = px - 8, dy = py - 13.5f;
            if (dy > 0.8f) return false;
            float r = std::sqrt(dx * dx + dy * dy);
            float an = std::atan2(-dy, dx);
            return r <= 7.2f + 0.7f * std::cos(an * 8.0f);
        }, [&](float px, float py) {
            float r = std::sqrt((px - 8) * (px - 8) + (py - 13.5f) * (py - 13.5f));
            return Mix(b, a, std::min(1.0f, r / 7.0f));
        });
        for (int i = -3; i <= 3; ++i) c.Line(8, 13, 8 + i * 1.9f, 13 - 6.3f + std::fabs(static_cast<float>(i)) * 0.9f, k, 2);
        c.Rect(6, 13, 10, 15, Mul(a, 0.8f));
        break;
    case IconShape::Starfish:
        c.FillC([&](float px, float py) {
            float dx = px - 8, dy = py - 8.8f;
            float r = std::sqrt(dx * dx + dy * dy), an = std::atan2(dy, dx) + 1.5708f;
            return r <= 2.8f + 4.8f * std::pow(std::fabs(std::cos(2.5f * an)), 3.0f);
        }, [&](float px, float py) { return Mix(a, b, 0.5f - (py - 8.8f) * 0.06f - (px - 8) * 0.03f); });
        for (int i = 0; i < 5; ++i)
        {
            float an = static_cast<float>(i) * 1.2566f - 1.5708f;
            c.Put(I(8 + std::cos(an) * 3.4f), I(8.8f + std::sin(an) * 3.4f), k, 2);
            c.Put(I(8 + std::cos(an) * 5.4f), I(8.8f + std::sin(an) * 5.4f), k, 2);
        }
        c.Put(7, 8, Lit(b, 0.4f), 2);
        break;
    case IconShape::Crystal:
    {
        const P2 mid[] = {{8, 0.8f}, {11.4f, 4.5f}, {11.4f, 14.6f}, {4.6f, 14.6f}, {4.6f, 4.5f}};
        const P2 left[] = {{3.2f, 6.4f}, {5.6f, 8.4f}, {5.6f, 14.6f}, {1.4f, 14.6f}, {1.4f, 8.4f}};
        const P2 right[] = {{12.8f, 7.4f}, {14.8f, 9.8f}, {14.8f, 14.6f}, {10.6f, 14.6f}, {10.6f, 9.6f}};
        c.Poly(left, 5, Mul(a, 0.85f));
        c.Poly(right, 5, Mul(a, 0.8f));
        c.Poly(mid, 5, a);
        c.Fill([&](float px, float py) { return px >= 4.6f && px < 7.0f && py > 4 && py < 14.6f; }, b, 2);
        c.Fill([&](float px, float py) { return px > 9.2f && px < 11.4f && py > 5 && py < 14.6f; }, k, 2);
        c.Put(7, 3, Lit(b, 0.7f), 2); c.Put(6, 5, Lit(b, 0.7f), 2); c.Put(6, 6, Lit(b, 0.5f), 2);
        break;
    }
    case IconShape::Cone:
        c.Ellipse(8, 9, 4.4f, 6.4f, a);
        for (int y = 3; y < 15; ++y)
            for (int x = 3; x < 13; ++x)
                if (c.Solid(x, y))
                {
                    int row = (y - 3) / 2;
                    int px = (x + (row & 1)) % 3;
                    if (px == 0) c.col[y * 16 + x] = Mul(k, 1.0f);
                    else if (px == 1 && y % 2 == 0) c.col[y * 16 + x] = b;
                }
        c.Line(8, 2.6f, 8, 0.6f, Mul(a, 0.6f));
        break;
    case IconShape::Acorn:
        c.Fill([&](float px, float py) {
            float dx = (px - 8) / 4.2f, dy = (py - 9.8f) / 4.2f;
            if (dx * dx + dy * dy <= 1.0f) return true;
            return py > 12 && std::fabs(px - 8) < (15.8f - py) * 1.1f;
        }, a);
        c.Ellipse(8, 6.6f, 5.0f, 2.8f, b);
        c.Line(8, 4.2f, 8.4f, 1.8f, Mul(b, 0.6f));
        c.Put(5, 10, k, 2); c.Put(5, 11, k, 2); c.Put(6, 12, k, 2);
        for (int x = 4; x < 12; x += 2) c.Put(x, 6, Mul(b, 0.75f), 2);
        break;
    case IconShape::Leaf:
        c.FillC([&](float px, float py) {
            float dx = px - 8.5f, dy = py - 7.5f;
            float u = (dx - dy) * 0.7071f, v = (dx + dy) * 0.7071f;
            if (std::fabs(u) > 6.8f) return false;
            return std::fabs(v) <= 3.9f * std::sqrt(1.0f - (u / 6.8f) * (u / 6.8f)) + 0.2f * std::fabs(std::sin(u * 2.2f));
        }, [&](float px, float py) {
            float v = ((px - 8.5f) + (py - 7.5f)) * 0.7071f;
            return Mix(a, b, std::max(0.0f, std::min(1.0f, 0.5f - v * 0.12f)) * 0.4f);
        });
        c.Line(3.4f, 12.6f, 13.2f, 2.8f, k, 2);
        c.Line(8, 8, 8, 4.2f, Mix(k, a, 0.5f), 2);
        c.Line(8, 8, 11.8f, 8, Mix(k, a, 0.5f), 2);
        c.Line(5.4f, 10.6f, 5.4f, 7.4f, Mix(k, a, 0.5f), 2);
        c.Line(5.4f, 10.6f, 8.4f, 10.6f, Mix(k, a, 0.5f), 2);
        c.Line(3.4f, 12.6f, 2, 14.2f, k, 2);
        break;
    case IconShape::Pad:
        c.Ellipse(7.5f, 10.8f, 5.3f, 4.6f, a);
        c.Ellipse(10, 5.2f, 3.0f, 3.2f, Mul(a, 1.1f));
        c.Disc(10, 2.2f, 1.7f, b);
        c.Put(9, 1, Lit(b, 0.4f), 2);
        for (int y = 2; y < 16; ++y)
            for (int x = 1; x < 14; ++x)
                if (c.Solid(x, y) && c.role[y * 16 + x] == 1 && Hash01(x, y, 5) > 0.84f) c.Put(x, y, k, 2);
        break;
    case IconShape::Shoot:
    {
        const P2 body[] = {{8, 0.8f}, {12.4f, 14.4f}, {3.6f, 14.4f}};
        c.Poly(body, 3, a);
        c.Fill([&](float px, float py) { return py > 3 && py < 14.4f && px > 4.0f && px < 7.0f && px < 8 - (py - 0.8f) * 0.1f && (px - 8) * (px - 8) < (py - 0.8f) * (py - 0.8f) * 0.1f; }, b, 2);
        for (float y : {5.0f, 8.0f, 11.0f}) c.Line(8 - (y - 0.8f) * 0.32f, y, 8 + (y - 0.8f) * 0.32f, y, k, 2);
        c.Rect(4, 14, 12, 15, Mul(k, 0.8f));
        break;
    }
    case IconShape::Reed:
        c.Line(8, 15.5f, 6, 6, a);
        c.Line(8, 15.5f, 12.5f, 7, a);
        c.Line(8, 15.5f, 3.5f, 9.5f, Mul(a, 1.1f));
        c.Line(8, 15.5f, 8, 3, a);
        c.Ellipse(8, 5.6f, 1.9f, 3.6f, b);
        c.Put(7, 4, k, 2); c.Put(7, 5, k, 2);
        c.Line(8, 2, 8, 0.4f, Lit(a, 0.2f));
        break;
    case IconShape::Coin:
        c.Disc(8, 8, 6.3f, a);
        c.Disc(8, 8, 4.7f, dark, 2);
        c.Disc(8, 8, 4.0f, Mix(a, b, 0.2f), 2);
        for (const P2& p : {P2{8, 5}, P2{8, 6}, P2{8, 7}, P2{8, 8}, P2{8, 9}, P2{8, 10}, P2{6, 8}, P2{7, 8}, P2{9, 8}, P2{10, 8}}) c.Put(I(p.first), I(p.second), Mul(k, 1.0f), 2);
        c.Put(5, 4, b, 2); c.Put(6, 3, b, 2); c.Put(4, 5, b, 2);
        break;
    case IconShape::Fossil:
        c.Ellipse(8, 8, 6.6f, 6.0f, a);
        for (float t = 0.2f; t < 12.0f; t += 0.18f)
        {
            float r = 0.4f + t * 0.42f;
            c.Put(I(8 + std::cos(t) * r * 0.95f), I(8 + std::sin(t) * r * 0.95f), k, 2);
        }
        c.Put(5, 4, b, 2); c.Put(4, 5, b, 2); c.Put(11, 11, Mul(k, 1.2f), 2);
        break;
    case IconShape::Amber:
        c.Ellipse(8, 8.6f, 6.2f, 5.2f, a);
        c.Ellipse(11, 6, 3, 2.5f, a);
        c.Put(5, 6, b, 2); c.Put(6, 5, b, 2); c.Put(6, 6, b, 2); c.Put(11, 4, b, 2);
        c.Ellipse(9, 9.4f, 1.6f, 1.1f, k, 2);
        c.Put(8, 8, k, 2); c.Put(10, 8, k, 2); c.Put(8, 11, k, 2); c.Put(10, 11, k, 2); c.Put(7, 10, k, 2);
        break;
    case IconShape::Compass:
        c.Rect(7, 0, 9, 2, k);
        c.Disc(8, 8.6f, 6.3f, a);
        c.Disc(8, 8.6f, 4.9f, b, 2);
        c.Line(8, 8.6f, 10.6f, 4.8f, RGB(210, 50, 40), 2);
        c.Line(8, 8.6f, 5.6f, 12.2f, Lit(k, 0.55f), 2);
        c.Put(8, 5, k, 2); c.Put(8, 12, k, 2); c.Put(4, 8, k, 2); c.Put(12, 8, k, 2);
        c.Put(8, 8, Lit(a, 0.4f), 2);
        break;
    case IconShape::Shard:
    {
        const P2 big[] = {{8, 0.5f}, {12.4f, 6}, {10.4f, 15}, {5.6f, 15}, {3.6f, 6}};
        const P2 small[] = {{13, 6.5f}, {15, 10}, {14, 15}, {11.5f, 15}, {11.5f, 9.5f}};
        c.Poly(small, 5, Mul(a, 0.8f));
        c.Poly(big, 5, a);
        c.Fill([&](float px, float py) { return px < 8 && py > 2 && py < 15 && px > 3.8f + (py < 6 ? (6 - py) * 0.5f : 0); }, b, 2);
        c.Fill([&](float px, float py) { return px > 9.8f && py > 6 && py < 15 && px < 12.2f - (py - 6) * 0.2f; }, k, 2);
        c.Put(7, 4, Lit(b, 0.8f), 2); c.Put(6, 6, Lit(b, 0.6f), 2); c.Put(7, 5, Lit(b, 0.6f), 2);
        break;
    }
    case IconShape::Tablet:
        c.Rect(3, 2, 13, 15, a);
        c.Clear(12, 2); c.Clear(11, 2); c.Clear(12, 3); c.Clear(3, 14); c.Clear(3, 13); c.Clear(4, 14);
        c.Rect(4, 3, 11, 4, b, 2);
        for (int row = 0; row < 4; ++row)
            for (int col = 0; col < 3; ++col)
            {
                int x = 4 + col * 3, y = 5 + row * 2 + (row > 1 ? 1 : 0);
                if (Hash01(col, row, 9) > 0.45f) c.Rect(x, y, x + 2, y + 1, k, 2);
                else c.Put(x + 1, y, k, 2);
            }
        break;
    case IconShape::Arrowhead:
    {
        const P2 head[] = {{8, 0.6f}, {13.2f, 10.4f}, {2.8f, 10.4f}};
        c.Rect(7, 10, 10, 15, Mul(a, 0.8f));
        c.Poly(head, 3, a);
        c.Fill([&](float px, float py) { return px < 8 && py > 3 && py < 10 && px > 8 - (py - 0.6f) * 0.28f; }, b, 2);
        c.Fill([&](float px, float py) { return px > 9 && py > 5 && py < 10 && px < 8 + (py - 0.6f) * 0.2f; }, k, 2);
        c.Clear(8, 10); c.Clear(4, 10);
        c.Put(7, 12, k, 2); c.Put(8, 13, k, 2);
        break;
    }
    case IconShape::Mirror:
        c.Rect(7, 10, 10, 15, a);
        c.Disc(8, 6.2f, 5.7f, a);
        c.Disc(8, 6.2f, 4.2f, b, 2);
        c.Line(5.5f, 4.2f, 7.5f, 3.2f, Lit(b, 0.8f), 2);
        c.Put(5, 6, Lit(b, 0.6f), 2);
        c.Put(8, 13, k, 2); c.Put(8, 11, k, 2);
        break;
    case IconShape::Comb:
        c.Rect(2, 3, 14, 7, a);
        for (int x = 3; x < 14; x += 3) c.Put(x, 5, b, 2);
        c.Rect(2, 3, 14, 4, Lit(a, 0.25f), 2);
        for (int x = 3; x < 14; x += 2) c.Rect(x, 7, x + 1, 14 - static_cast<int>(Hash01(x, 1, 3) * 1.4f), a);
        c.Put(3, 5, k, 2); c.Put(13, 5, k, 2);
        break;
    case IconShape::Idol:
        c.Rect(3, 13, 13, 15, k);
        c.Poly(std::array<P2, 4>{P2{5.4f, 7.4f}, P2{10.6f, 7.4f}, P2{12, 13.2f}, P2{4, 13.2f}}.data(), 4, a);
        c.Disc(8, 4.4f, 3.0f, a);
        c.Put(7, 4, k, 2); c.Put(9, 4, k, 2); c.Put(8, 6, k, 2);
        c.Put(6, 3, b, 2); c.Put(6, 4, b, 2);
        c.Rect(6, 9, 10, 10, b, 2);
        break;
    case IconShape::Pearls:
        for (int i = 0; i <= 8; ++i)
        {
            float t = static_cast<float>(i) / 8.0f;
            float x = 2.5f + 11.0f * t, y = 3.6f + 9.0f * (1.0f - (2 * t - 1) * (2 * t - 1));
            c.Disc(x, y, 1.75f, a);
            c.Put(I(x) - 1, I(y) - 1, k, 2);
        }
        c.Put(2, 3, b, 2); c.Put(13, 3, b, 2);
        break;
    case IconShape::Rune:
        c.Ellipse(8, 8, 5.6f, 6.9f, a);
        c.Line(8, 4, 8, 12, b, 2);
        c.Line(8, 6, 11, 3.8f, b, 2);
        c.Line(8, 9, 11, 7, b, 2);
        c.Line(8, 11, 5.4f, 13, b, 2);
        c.Line(5, 5, 6, 8, k, 2);
        c.Put(10, 11, k, 2); c.Put(11, 12, k, 2);
        break;
    case IconShape::MusicBox:
        c.Rect(2, 6, 14, 14, a);
        c.Rect(2, 3, 14, 6, Lit(a, 0.12f));
        c.Rect(2, 6, 14, 7, k, 2);
        c.Rect(2, 13, 14, 14, k, 2);
        c.Disc(8, 10, 1.6f, b, 2);
        c.Put(8, 10, k, 2);
        c.Line(14, 9, 15.5f, 9, b, 2);
        c.Put(4, 4, b, 2); c.Put(5, 3, b, 2); c.Put(5, 4, b, 2);
        break;
    case IconShape::Vase:
        c.FillC([&](float px, float py) {
            if (py < 1.0f || py > 15.0f) return false;
            float w = py < 3 ? 3.0f : 2.2f + 4.2f * std::sin(3.14159f * (py - 3.0f) / 12.0f);
            return std::fabs(px - 8) <= w;
        }, [&](float px, float py) { return (py > 7 && py < 11 && (static_cast<int>(px) + static_cast<int>(py)) % 2 == 0) ? b : a; });
        c.Rect(5, 1, 11, 2, Lit(a, 0.2f), 2);
        c.Line(5, 8, 11, 8, k, 2);
        c.Line(5, 11, 11, 11, k, 2);
        c.Put(6, 5, Lit(a, 0.4f), 2);
        break;
    case IconShape::Tooth:
    {
        const P2 body[] = {{4, 2}, {12, 2}, {12.2f, 8}, {8, 15.2f}, {3.8f, 8}};
        c.Poly(body, 5, a);
        c.Fill([&](float px, float py) { return px > 4.6f && px < 6.6f && py > 3 && py < 9; }, b, 2);
        c.Line(9, 4, 8, 8, k, 2);
        c.Line(8, 8, 9, 10, k, 2);
        c.Rect(4, 2, 12, 4, Mul(a, 0.8f));
        break;
    }
    case IconShape::StarChart:
        c.Rect(3, 3, 13, 13, a);
        c.Rect(2, 1, 14, 3, Mul(a, 0.7f));
        c.Rect(2, 13, 14, 15, Mul(a, 0.7f));
        c.Line(5, 5.5f, 8, 7.5f, b, 2);
        c.Line(8, 7.5f, 11, 5.5f, b, 2);
        c.Line(8, 7.5f, 7, 10.5f, b, 2);
        c.Line(7, 10.5f, 10.5f, 11.5f, b, 2);
        for (const P2& p : {P2{5, 5}, P2{8, 7}, P2{11, 5}, P2{7, 10}, P2{10, 11}}) c.Put(I(p.first), I(p.second), k, 2);
        break;
    case IconShape::Count: break;
    }
}

void Paint(const Spec& s, uint32_t* rgba, int size)
{
    Canvas c;
    DrawShape(c, s);
    if (s.glow)
    {
        for (int y = 0; y < Canvas::N; ++y)
            for (int x = 0; x < Canvas::N; ++x)
                if (c.role[y * 16 + x] == 1 && Hash01(x, y, 91) > 0.86f) c.col[y * 16 + x] = Lit(c.col[y * 16 + x], 0.75f), c.role[y * 16 + x] = 2;
    }
    c.Finish();
    if (s.glow) // little four-point twinkle in the top-right corner
    {
        const Rgb w = RGB(255, 255, 240);
        for (int i = -1; i <= 1; ++i)
        {
            if (!c.Solid(13 + i, 2)) c.Put(13 + i, 2, i == 0 ? w : Mix(w, s.b, 0.4f), 2);
            if (!c.Solid(13, 2 + i)) c.Put(13, 2 + i, i == 0 ? w : Mix(w, s.b, 0.4f), 2);
        }
    }
    c.ToRgba(rgba, size);
}

Spec g_specs[FARM_ICON_SLOTS];
int g_used = 0;

template <int I>
void Thunk(uint32_t* rgba, int size)
{
    Paint(g_specs[I], rgba, size);
}

template <int... Is>
constexpr std::array<IconFn, sizeof...(Is)> MakeTable(std::integer_sequence<int, Is...>)
{
    return {&Thunk<Is>...};
}
const std::array<IconFn, FARM_ICON_SLOTS> kThunks = MakeTable(std::make_integer_sequence<int, FARM_ICON_SLOTS>{});
} // namespace

IconFn MakeFarmIcon(IconShape shape, uint32_t c1, uint32_t c2, uint32_t c3, bool glow)
{
    if (g_used >= FARM_ICON_SLOTS) return nullptr;
    g_specs[g_used] = Spec{shape, Hex(c1), Hex(c2), Hex(c3), glow};
    return kThunks[g_used++];
}
} // namespace Farm
