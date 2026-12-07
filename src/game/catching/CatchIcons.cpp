// Procedural pixel-art icons for every fish and bug (16x16 logical sprites, outlined and shaded, scaled
// nearest-neighbour to the requested size), plus the registration of the fish.* / bug.* items.
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <utility>

#include "core/MathTypes.h"
#include "game/catching/CatchTables.h"

namespace Catch
{
namespace
{
constexpr int G = 16; // logical sprite size

uint32_t Mix(uint32_t a, uint32_t b, float t)
{
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    auto ch = [&](int s) {
        const float x = static_cast<float>((a >> s) & 255u), y = static_cast<float>((b >> s) & 255u);
        return static_cast<uint32_t>(x + (y - x) * t + 0.5f) << s;
    };
    return ch(0) | ch(8) | ch(16) | ch(24);
}
uint32_t Shade(uint32_t c, float f)
{
    auto ch = [&](int s) {
        float v = static_cast<float>((c >> s) & 255u) * f;
        return static_cast<uint32_t>(v < 0 ? 0 : v > 255 ? 255 : v) << s;
    };
    return ch(0) | ch(8) | ch(16) | (c & 0xFF000000u);
}
uint32_t WithAlpha(uint32_t c, int a) { return (c & 0x00FFFFFFu) | (static_cast<uint32_t>(a) << 24); }
uint32_t Hash(int x, int y, int salt = 0)
{
    uint32_t h = static_cast<uint32_t>(x * 73856093) ^ static_cast<uint32_t>(y * 19349663) ^ static_cast<uint32_t>(salt * 83492791);
    h ^= h >> 13;
    h *= 0x5bd1e995u;
    h ^= h >> 15;
    return h;
}

struct Canvas
{
    uint32_t px[G * G] = {};
    bool In(int x, int y) const { return x >= 0 && y >= 0 && x < G && y < G; }
    void Set(int x, int y, uint32_t c)
    {
        if (In(x, y)) px[y * G + x] = c;
    }
    uint32_t Get(int x, int y) const { return In(x, y) ? px[y * G + x] : 0u; }
    bool Solid(int x, int y) const { return (Get(x, y) >> 24) > 100; }
    // Ellipse fill; fn(x, y, nd) returns the colour or 0 to skip.
    template <class F> void Ellipse(float cx, float cy, float rx, float ry, F&& fn)
    {
        for (int y = 0; y < G; ++y)
            for (int x = 0; x < G; ++x)
            {
                const float dx = (static_cast<float>(x) + 0.5f - cx) / rx, dy = (static_cast<float>(y) + 0.5f - cy) / ry;
                const float d2 = dx * dx + dy * dy;
                if (d2 > 1.0f) continue;
                const uint32_t c = fn(x, y, std::sqrt(d2));
                if (c) Set(x, y, c);
            }
    }
    void Line(float x0, float y0, float x1, float y1, uint32_t c)
    {
        const int n = static_cast<int>(std::max(std::fabs(x1 - x0), std::fabs(y1 - y0)) * 2.0f) + 1;
        for (int i = 0; i <= n; ++i)
        {
            const float t = static_cast<float>(i) / static_cast<float>(n);
            Set(static_cast<int>(std::floor(x0 + (x1 - x0) * t)), static_cast<int>(std::floor(y0 + (y1 - y0) * t)), c);
        }
    }
    // Dark rim around the opaque pixels (drawn into empty pixels only).
    void Outline(uint32_t base)
    {
        uint32_t out[G * G];
        for (int i = 0; i < G * G; ++i) out[i] = px[i];
        for (int y = 0; y < G; ++y)
            for (int x = 0; x < G; ++x)
            {
                if (Solid(x, y)) continue;
                uint32_t nb = 0;
                const int dx[4] = {1, -1, 0, 0}, dy[4] = {0, 0, 1, -1};
                for (int k = 0; k < 4 && !nb; ++k)
                    if (Solid(x + dx[k], y + dy[k])) nb = Get(x + dx[k], y + dy[k]);
                if (nb) out[y * G + x] = WithAlpha(Shade(Mix(nb, base, 0.55f), 0.42f), 235);
            }
        for (int i = 0; i < G * G; ++i) px[i] = out[i];
    }
    // Soft halo of `c` around the sprite (glowing creatures).
    void Halo(uint32_t c)
    {
        uint32_t out[G * G];
        for (int i = 0; i < G * G; ++i) out[i] = px[i];
        for (int y = 0; y < G; ++y)
            for (int x = 0; x < G; ++x)
            {
                if ((px[y * G + x] >> 24) != 0) continue;
                int best = 9;
                for (int dy = -2; dy <= 2; ++dy)
                    for (int dx = -2; dx <= 2; ++dx)
                        if (Solid(x + dx, y + dy)) best = std::min(best, std::abs(dx) + std::abs(dy));
                if (best <= 2) out[y * G + x] = WithAlpha(c, best == 1 ? 90 : 42);
                else if (best <= 3) out[y * G + x] = WithAlpha(c, 20);
            }
        for (int i = 0; i < G * G; ++i) px[i] = out[i];
    }
    void Blit(uint32_t* dst, int size) const
    {
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x) dst[y * size + x] = px[(y * G / size) * G + (x * G / size)];
    }
};

// =============================================================================================
// Fish
// =============================================================================================
void PaintFish(const FishDef& f, uint32_t* rgba, int size)
{
    Canvas c;
    const uint32_t body = f.body, belly = f.belly, fin = f.fin, acc = f.accent;
    const float sx = 1.0f;
    (void)sx;
    float cx = 8.6f, cy = 8.2f, rx = 5.2f, ry = 3.3f;
    float eyeX = 11.3f, eyeY = 7.3f;
    int salt = static_cast<int>(f.price);

    auto bodyColor = [&](int x, int y, float nd) -> uint32_t {
        const float ty = (static_cast<float>(y) + 0.5f - (cy - ry)) / (2.0f * ry); // 0 top .. 1 bottom
        uint32_t col = Mix(Shade(body, 1.14f), body, SmoothStep(0.0f, 0.45f, ty));
        col = Mix(col, belly, SmoothStep(0.5f, 0.85f, ty));
        if (nd > 0.86f && ty > 0.5f) col = Shade(col, 0.88f);
        const float fx = static_cast<float>(x) + 0.5f;
        switch (f.pattern)
        {
        case FishPattern::Stripes:
            if ((x % 3) == 0 && fx > 4.5f && fx < cx + rx * 0.45f && ty < 0.78f) col = Mix(col, acc, 0.7f);
            break;
        case FishPattern::Spots:
            if (Hash(x, y, salt) % 6 == 0 && fx < cx + rx * 0.5f && ty < 0.75f) col = Mix(col, acc, 0.85f);
            break;
        case FishPattern::Band:
            if ((x == 7 || x == 8) && ty < 0.9f) col = Mix(col, acc, 0.85f);
            else if (f.shape == FishShape::Tall && x == 4 && ty < 0.9f) col = Mix(col, acc, 0.7f);
            break;
        case FishPattern::Belly:
            if (ty > 0.56f) col = Mix(col, belly, 0.9f);
            else if (ty > 0.46f) col = Mix(col, acc, 0.7f);
            break;
        case FishPattern::Speckle:
            if (Hash(x, y, salt) % 5 == 0) col = Mix(col, acc, 0.6f);
            break;
        default: break;
        }
        return WithAlpha(col, 255);
    };

    switch (f.shape)
    {
    case FishShape::Std:
    case FishShape::Tall:
    {
        const bool tall = f.shape == FishShape::Tall;
        if (tall) cx = 8.4f, cy = 8.0f, rx = 4.5f, ry = 4.9f, eyeX = 10.8f, eyeY = 6.4f;
        // tail fan
        const uint32_t tailCol = fin;
        for (int y = 0; y < G; ++y)
            for (int x = 0; x < G; ++x)
            {
                const float fx = static_cast<float>(x) + 0.5f, fy = static_cast<float>(y) + 0.5f;
                if (fx < cx - rx + 1.2f && fx > 0.8f)
                {
                    const float half = 0.7f + (cx - rx + 1.6f - fx) * (tall ? 0.8f : 1.0f);
                    if (std::fabs(fy - cy) <= half && fx < cx - rx + 1.6f)
                        c.Set(x, y, WithAlpha((x + y) % 2 == 0 ? tailCol : Shade(tailCol, 0.9f), 255));
                }
            }
        // fins (dorsal, pelvic, anal)
        for (int x = 0; x < G; ++x)
        {
            const float fx = static_cast<float>(x) + 0.5f;
            const float dxn = (fx - cx) / rx;
            if (std::fabs(dxn) >= 1.0f) continue;
            const float topY = cy - ry * std::sqrt(1.0f - dxn * dxn), botY = cy + ry * std::sqrt(1.0f - dxn * dxn);
            const float dorsal = (tall ? 3.0f : 2.2f) * Saturate(1.0f - std::fabs(fx - (cx - 0.5f)) / (tall ? 3.2f : 2.8f));
            for (int y = 0; y < G; ++y)
            {
                const float fy = static_cast<float>(y) + 0.5f;
                if (fy < topY && fy > topY - dorsal) c.Set(x, y, WithAlpha(Shade(fin, 1.05f), 255));
                const float anal = (tall ? 2.6f : 1.6f) * Saturate(1.0f - std::fabs(fx - (cx - 1.5f)) / 2.2f);
                if (fy > botY && fy < botY + anal) c.Set(x, y, WithAlpha(Shade(fin, 0.92f), 255));
            }
        }
        c.Ellipse(cx, cy, rx, ry, bodyColor);
        // pectoral fin + gill
        c.Set(static_cast<int>(cx + 1.3f), static_cast<int>(cy + 0.6f), WithAlpha(Shade(fin, 0.9f), 255));
        c.Set(static_cast<int>(cx + 0.3f), static_cast<int>(cy + 1.1f), WithAlpha(Shade(fin, 0.8f), 255));
        c.Set(static_cast<int>(cx + rx * 0.45f), static_cast<int>(cy - 0.5f), WithAlpha(Shade(body, 0.7f), 255));
        break;
    }
    case FishShape::Round:
    {
        cx = 9.0f, cy = 8.2f, rx = 4.9f, ry = 4.6f, eyeX = 11.6f, eyeY = 6.8f;
        for (int y = 0; y < G; ++y)
            for (int x = 0; x < G; ++x)
            {
                const float fx = static_cast<float>(x) + 0.5f, fy = static_cast<float>(y) + 0.5f;
                if (fx > 1.4f && fx < 4.8f && std::fabs(fy - cy) <= 0.8f + (4.8f - fx) * 0.55f) c.Set(x, y, WithAlpha(fin, 255));
            }
        c.Ellipse(cx, cy, rx, ry, bodyColor);
        // little spikes around the rim when it is a puffer (accent colour) + fins
        if (f.rarity >= 2 && f.pattern == FishPattern::Spots)
            for (int y = 0; y < G; ++y)
                for (int x = 0; x < G; ++x)
                {
                    const float dx = static_cast<float>(x) + 0.5f - cx, dy = static_cast<float>(y) + 0.5f - cy;
                    const float d = std::sqrt(dx * dx + dy * dy);
                    if (d > 4.3f && d <= 5.3f && Hash(x, y, 3) % 3 == 0 && !c.Solid(x, y)) c.Set(x, y, WithAlpha(Shade(acc, 0.9f), 255));
                }
        c.Set(9, 9, WithAlpha(fin, 255)), c.Set(8, 9, WithAlpha(fin, 255));
        c.Set(11, 11, WithAlpha(Shade(fin, 0.85f), 255));
        break;
    }
    case FishShape::Long:
    {
        eyeX = 13.2f, eyeY = 6.0f;
        for (int x = 0; x < 15; ++x)
        {
            const float fx = static_cast<float>(x) + 0.5f;
            const float yc = 8.2f + 1.8f * std::sin((fx - 1.0f) * 0.62f);
            float th = fx < 3.5f ? 0.7f + fx * 0.25f : fx > 12.0f ? 2.0f - (fx - 12.0f) * 0.2f : 1.9f;
            if (x <= 1) th = 0.6f;
            for (int y = 0; y < G; ++y)
            {
                const float fy = static_cast<float>(y) + 0.5f;
                const float d = (fy - yc) / th;
                if (d < -1.0f - 0.0f && d > -1.0f - 1.2f / th && x > 2 && x < 13)
                    c.Set(x, y, WithAlpha(Shade(fin, 1.05f), 255)); // dorsal ridge
                if (std::fabs(d) <= 1.0f)
                {
                    const float ty = (d + 1.0f) * 0.5f;
                    uint32_t col = Mix(Shade(body, 1.14f), body, SmoothStep(0.0f, 0.5f, ty));
                    col = Mix(col, belly, SmoothStep(0.55f, 0.9f, ty));
                    if (f.pattern == FishPattern::Stripes && (x % 3) == 0 && ty < 0.8f) col = Mix(col, acc, 0.75f);
                    if (f.pattern == FishPattern::Spots && Hash(x, y, salt) % 5 == 0 && ty < 0.7f) col = Mix(col, acc, 0.8f);
                    if (f.pattern == FishPattern::Speckle && Hash(x, y, salt) % 4 == 0) col = Mix(col, acc, 0.6f);
                    if (f.pattern == FishPattern::Band && (x == 6 || x == 7 || x == 10)) col = Mix(col, acc, 0.5f);
                    if (f.pattern == FishPattern::Belly && ty > 0.6f) col = Mix(col, belly, 0.9f);
                    c.Set(x, y, WithAlpha(col, 255));
                }
            }
        }
        // tail flick and a pointed snout
        c.Set(0, 6, WithAlpha(fin, 255)), c.Set(0, 10, WithAlpha(fin, 255)), c.Set(1, 7, WithAlpha(fin, 255));
        c.Set(15, 7, WithAlpha(Shade(body, 1.0f), 255)), c.Set(14, 7, WithAlpha(body, 255));
        if (f.rarity >= 4)
        {
            c.Line(15.0f, 6.8f, 15.9f, 5.0f, WithAlpha(acc, 255)); // sword
        }
        break;
    }
    case FishShape::Flat:
    {
        cx = 9.0f, cy = 8.0f;
        for (int y = 0; y < G; ++y)
            for (int x = 0; x < G; ++x)
            {
                const float dx = std::fabs(static_cast<float>(x) + 0.5f - cx) / 6.4f, dy = std::fabs(static_cast<float>(y) + 0.5f - cy) / 4.8f;
                if (dx + dy * 0.95f <= 1.0f && dx * dx + dy * dy <= 1.35f)
                {
                    const float ty = (static_cast<float>(y) + 0.5f - (cy - 4.8f)) / 9.6f;
                    uint32_t col = Mix(Shade(body, 1.12f), Shade(body, 0.92f), ty);
                    if (Hash(x, y, salt) % 6 == 0) col = Mix(col, acc, 0.7f);
                    c.Set(x, y, WithAlpha(col, 255));
                }
            }
        c.Line(2.5f, 8.0f, 0.2f, 8.4f, WithAlpha(Shade(body, 0.8f), 255));
        c.Line(2.5f, 8.5f, 0.2f, 9.0f, WithAlpha(Shade(body, 0.75f), 255));
        eyeX = 12.5f, eyeY = 6.5f;
        c.Set(12, 9, WithAlpha(0xFF1C1814u, 255));
        break;
    }
    case FishShape::Jelly:
    {
        cx = 8.0f, cy = 6.6f;
        c.Ellipse(cx, cy, 5.0f, 4.4f, [&](int x, int y, float nd) -> uint32_t {
            if (static_cast<float>(y) + 0.5f > cy + 1.2f) return 0;
            uint32_t col = Mix(Shade(body, 1.18f), body, nd);
            if (nd > 0.8f) col = Mix(col, belly, 0.4f);
            if (Hash(x, y, salt) % 7 == 0) col = Mix(col, acc, 0.6f);
            return WithAlpha(col, 235);
        });
        for (int t = 0; t < 5; ++t)
        {
            const int x0 = 4 + t * 2;
            for (int y = 8; y < 14; ++y)
                c.Set(x0 + ((y / 2 + t) % 2), y, WithAlpha(Mix(fin, acc, (y - 8) / 6.0f), static_cast<int>(240 - (y - 8) * 20)));
        }
        c.Set(6, 5, WithAlpha(0xFFFFFFFFu, 255)), c.Set(5, 4, WithAlpha(0xFFFFFFFFu, 230));
        eyeX = -10;
        break;
    }
    case FishShape::Angler:
    {
        cx = 8.6f, cy = 9.2f, rx = 4.7f, ry = 4.2f, eyeX = 11.0f, eyeY = 7.6f;
        for (int y = 0; y < G; ++y)
            for (int x = 0; x < G; ++x)
            {
                const float fx = static_cast<float>(x) + 0.5f, fy = static_cast<float>(y) + 0.5f;
                if (fx > 1.4f && fx < 4.6f && std::fabs(fy - cy) <= 0.8f + (4.6f - fx) * 0.7f) c.Set(x, y, WithAlpha(fin, 255));
            }
        c.Ellipse(cx, cy, rx, ry, bodyColor);
        // jaw and teeth
        c.Line(13.0f, 10.0f, 9.5f, 11.8f, WithAlpha(Shade(body, 0.45f), 255));
        for (int i = 0; i < 3; ++i) c.Set(10 + i, 10, WithAlpha(0xFFE8F0F8u, 255));
        // lure
        c.Line(11.5f, 5.2f, 12.5f, 2.6f, WithAlpha(Shade(body, 0.8f), 255));
        c.Line(12.5f, 2.6f, 14.0f, 2.2f, WithAlpha(Shade(body, 0.8f), 255));
        c.Set(14, 2, WithAlpha(acc, 255)), c.Set(14, 1, WithAlpha(0xFFFFFFFFu, 255));
        break;
    }
    }
    // eye
    if (eyeX > 0)
    {
        const int ex = static_cast<int>(eyeX), ey = static_cast<int>(eyeY);
        if (std::strstr(f.key, "blind") != nullptr) {} // cave blindfish: no visible eye
        else
        {
            c.Set(ex, ey, WithAlpha(0xFF181420u, 255));
            if (f.shape != FishShape::Flat) c.Set(ex - 1, ey - 1, WithAlpha(Mix(belly, 0xFFFFFFFFu, 0.6f), 255));
        }
    }
    c.Outline(body);
    if (f.glow) c.Halo(acc);
    c.Blit(rgba, size);
}

// =============================================================================================
// Bugs
// =============================================================================================
void WingPair(Canvas& c, float cx, float cy, float rx, float ry, uint32_t main, uint32_t inner, uint32_t edge, int salt, bool spots)
{
    for (int side = 0; side < 2; ++side)
    {
        const float px = side == 0 ? cx : 16.0f - cx;
        c.Ellipse(px, cy, rx, ry, [&](int x, int y, float nd) -> uint32_t {
            uint32_t col = Mix(inner, main, SmoothStep(0.0f, 0.65f, nd));
            if (nd > 0.78f) col = Mix(col, edge, 0.85f);
            if (spots && nd > 0.4f && nd < 0.65f && Hash(x < 8 ? x : 15 - x, y, salt) % 4 == 0) col = Mix(col, 0xFFFFFFFFu, 0.7f);
            return WithAlpha(col, 255);
        });
    }
}

void PaintBug(const BugDef& b, uint32_t* rgba, int size)
{
    Canvas c;
    const uint32_t c1 = b.c1, c2 = b.c2, c3 = b.c3;
    const int salt = b.price;
    const uint32_t dark = Rgb(0x2A2018);
    switch (b.art)
    {
    case BugArt::Butterfly:
    case BugArt::Moth:
    {
        const bool moth = b.art == BugArt::Moth;
        const bool tails = b.size >= 1.1f && !moth;
        WingPair(c, moth ? 4.4f : 4.1f, moth ? 6.0f : 5.4f, moth ? 4.0f : 3.7f, moth ? 3.4f : 3.5f, c1, c2, c3, salt, !moth);
        WingPair(c, moth ? 5.0f : 5.2f, moth ? 10.8f : 10.8f, moth ? 3.0f : 2.8f, moth ? 2.8f : 2.7f, Mix(c1, c2, 0.3f), c2, c3, salt + 1, false);
        if (tails || (moth && b.size >= 1.2f))
        {
            c.Line(4.0f, 12.5f, 3.2f, 15.5f, WithAlpha(c3, 255));
            c.Line(12.0f, 12.5f, 12.8f, 15.5f, WithAlpha(c3, 255));
            c.Set(3, 14, WithAlpha(c1, 255)), c.Set(12, 14, WithAlpha(c1, 255));
        }
        if (moth) // eyespots
        {
            c.Set(3, 5, WithAlpha(c3, 255)), c.Set(12, 5, WithAlpha(c3, 255));
            c.Set(3, 10, WithAlpha(Mix(c3, 0xFFFFFFFFu, 0.5f), 255)), c.Set(12, 10, WithAlpha(Mix(c3, 0xFFFFFFFFu, 0.5f), 255));
        }
        for (int y = 4; y <= 13; ++y)
            c.Set(7, y, WithAlpha(y < 6 ? Shade(dark, 1.3f) : dark, 255)), c.Set(8, y, WithAlpha(y < 6 ? Shade(dark, 1.3f) : dark, 255));
        c.Line(7.0f, 4.0f, 5.0f, 0.6f, WithAlpha(dark, 255));
        c.Line(8.5f, 4.0f, 10.5f, 0.6f, WithAlpha(dark, 255));
        break;
    }
    case BugArt::Dragonfly:
    case BugArt::Damselfly:
    {
        const bool damsel = b.art == BugArt::Damselfly;
        const uint32_t wing = WithAlpha(Mix(0xFFFFFFFFu, c3, 0.35f), 170);
        for (int side = 0; side < 2; ++side)
        {
            const float s = side == 0 ? -1.0f : 1.0f;
            const float ex = 8.0f + s * (damsel ? 4.6f : 6.8f);
            c.Line(8.0f + s * 0.5f, damsel ? 5.0f : 5.4f, ex, damsel ? 3.2f : 3.0f, wing);
            c.Line(8.0f + s * 0.5f, damsel ? 5.0f : 5.4f, ex, damsel ? 4.2f : 4.2f, wing);
            c.Line(8.0f + s * 0.5f, damsel ? 6.4f : 6.6f, ex, damsel ? 6.4f : 7.2f, wing);
            c.Line(8.0f + s * 0.5f, damsel ? 6.4f : 6.6f, ex, damsel ? 7.5f : 8.4f, wing);
            c.Set(static_cast<int>(ex), damsel ? 3 : 2, WithAlpha(Shade(c2, 0.9f), 255));
        }
        for (int y = 3; y <= (damsel ? 15 : 14); ++y)
        {
            uint32_t col = (y > 7 && (y % 3) == 0) ? c2 : c1;
            if (y <= 4) col = Shade(c1, 1.15f);
            c.Set(7, y, WithAlpha(col, 255));
            if (y <= 6 || !damsel) c.Set(8, y, WithAlpha(Shade(col, 0.88f), 255));
        }
        c.Set(6, 3, WithAlpha(c2, 255)), c.Set(9, 3, WithAlpha(c2, 255)), c.Set(6, 4, WithAlpha(Shade(c2, 0.8f), 255)),
            c.Set(9, 4, WithAlpha(Shade(c2, 0.8f), 255));
        break;
    }
    case BugArt::Beetle:
    case BugArt::Stag:
    case BugArt::Scarab:
    {
        const bool stag = b.art == BugArt::Stag;
        c.Ellipse(8.0f, 9.4f, 4.0f, 4.9f, [&](int x, int y, float nd) -> uint32_t {
            const float lx = (static_cast<float>(x) + 0.5f - 8.0f), ly = (static_cast<float>(y) + 0.5f - 9.4f);
            uint32_t col = Mix(Shade(c2, 1.5f), c1, SmoothStep(0.0f, 0.9f, nd * 0.7f + (lx + ly) * 0.07f + 0.25f));
            if (std::fabs(lx) < 0.6f) col = Shade(col, 0.55f);
            if (b.art == BugArt::Scarab && (y % 3) == 0 && nd > 0.3f) col = Mix(col, c3, 0.5f);
            if (b.glow && std::fabs(lx) < 0.6f) col = Mix(col, c3, 0.9f);
            if (b.glow && Hash(x, y, salt) % 5 == 0) col = Mix(col, c3, 0.8f);
            return WithAlpha(col, 255);
        });
        c.Set(5, 7, WithAlpha(Mix(c1, 0xFFFFFFFFu, 0.55f), 255)), c.Set(5, 8, WithAlpha(Mix(c1, 0xFFFFFFFFu, 0.3f), 255));
        c.Ellipse(8.0f, 4.1f, 2.1f, 1.6f, [&](int, int, float) -> uint32_t { return WithAlpha(Shade(c1, 0.7f), 255); });
        for (int s = 0; s < 3; ++s)
        {
            const float yy = 7.5f + static_cast<float>(s) * 2.3f;
            c.Line(4.2f, yy, 1.8f, yy + (s - 1) * 1.1f + 0.2f, WithAlpha(Shade(dark, 1.1f), 255));
            c.Line(11.8f, yy, 14.2f, yy + (s - 1) * 1.1f + 0.2f, WithAlpha(Shade(dark, 1.1f), 255));
        }
        if (stag)
        {
            const bool horn = b.size > 1.1f;
            if (horn) c.Line(8.0f, 3.4f, 8.0f, 0.2f, WithAlpha(c3, 255));
            else
            {
                c.Line(6.3f, 3.4f, 4.6f, 0.4f, WithAlpha(c3, 255)), c.Line(9.7f, 3.4f, 11.4f, 0.4f, WithAlpha(c3, 255));
                c.Set(5, 2, WithAlpha(c3, 255)), c.Set(10, 2, WithAlpha(c3, 255));
            }
        }
        else
        {
            c.Line(7.0f, 2.6f, 6.0f, 1.0f, WithAlpha(dark, 255)), c.Line(9.0f, 2.6f, 10.0f, 1.0f, WithAlpha(dark, 255));
        }
        break;
    }
    case BugArt::Ladybug:
    {
        c.Ellipse(8.0f, 9.0f, 4.7f, 5.0f, [&](int x, int y, float nd) -> uint32_t {
            const float lx = static_cast<float>(x) + 0.5f - 8.0f, ly = static_cast<float>(y) + 0.5f - 9.0f;
            uint32_t col = Mix(Shade(c1, 1.3f), c1, nd);
            if (std::fabs(lx) < 0.55f) col = Shade(dark, 1.2f);
            const bool spot = (std::fabs(std::fabs(lx) - 2.4f) < 0.9f && std::fabs(ly + 1.4f) < 0.9f) ||
                              (std::fabs(std::fabs(lx) - 2.6f) < 0.9f && std::fabs(ly - 1.8f) < 0.9f) ||
                              (std::fabs(std::fabs(lx) - 1.0f) < 0.6f && std::fabs(ly - 3.4f) < 0.6f);
            if (spot) col = c2;
            return WithAlpha(col, 255);
        });
        c.Ellipse(8.0f, 4.0f, 2.6f, 1.9f, [&](int, int, float) -> uint32_t { return WithAlpha(dark, 255); });
        c.Set(6, 3, WithAlpha(0xFFFFFFFFu, 255)), c.Set(9, 3, WithAlpha(0xFFFFFFFFu, 255));
        c.Line(6.6f, 2.4f, 5.4f, 0.6f, WithAlpha(dark, 255)), c.Line(9.4f, 2.4f, 10.6f, 0.6f, WithAlpha(dark, 255));
        break;
    }
    case BugArt::Grasshopper:
    case BugArt::Cricket:
    case BugArt::Flea:
    {
        const bool flea = b.art == BugArt::Flea, cricket = b.art == BugArt::Cricket;
        const float bh = flea ? 1.6f : 2.0f;
        c.Ellipse(flea ? 8.0f : 7.5f, 8.4f, flea ? 3.0f : 5.2f, bh, [&](int x, int y, float nd) -> uint32_t {
            const float ty = (static_cast<float>(y) + 0.5f - 8.4f) / bh;
            uint32_t col = Mix(Shade(c1, 1.2f), c1, nd * 0.5f + (ty > 0 ? 0.5f : 0.0f));
            if (!flea && ty < -0.3f && x < 10) col = Mix(col, c2, 0.5f); // folded wings
            return WithAlpha(col, 255);
        });
        c.Ellipse(flea ? 11.0f : 12.2f, 7.6f, flea ? 1.6f : 2.1f, flea ? 1.5f : 1.9f, [&](int, int, float nd) -> uint32_t {
            return WithAlpha(Mix(Shade(c1, 1.15f), Shade(c1, 0.9f), nd), 255);
        });
        c.Set(flea ? 11 : 13, 7, WithAlpha(0xFF181420u, 255));
        // hind leg
        c.Line(flea ? 6.0f : 5.0f, 9.2f, flea ? 3.0f : 2.4f, 5.4f, WithAlpha(Shade(c1, 0.85f), 255));
        c.Line(flea ? 3.0f : 2.4f, 5.4f, flea ? 1.5f : 0.6f, 12.4f, WithAlpha(Shade(c1, 0.75f), 255));
        c.Line(8.0f, 9.8f, 7.6f, 12.8f, WithAlpha(Shade(c1, 0.7f), 255));
        c.Line(10.0f, 9.6f, 10.6f, 12.6f, WithAlpha(Shade(c1, 0.7f), 255));
        const float al = cricket ? 3.2f : 2.4f;
        c.Line(13.4f, 6.6f, 14.8f, 6.6f - al, WithAlpha(Shade(dark, 1.2f), 255));
        if (flea) c.Set(5, 5, WithAlpha(c3, 255)), c.Set(13, 11, WithAlpha(c3, 255)), c.Set(3, 12, WithAlpha(c3, 255));
        break;
    }
    case BugArt::Mantis:
    {
        for (int y = 5; y <= 14; ++y)
        {
            c.Set(7, y, WithAlpha(y > 9 ? Mix(c1, c2, 0.4f) : c1, 255));
            c.Set(8, y, WithAlpha(Shade(y > 9 ? Mix(c1, c2, 0.4f) : c1, 0.85f), 255));
        }
        for (int y = 9; y <= 14; ++y) c.Set(6, y, WithAlpha(c2, 220)), c.Set(9, y, WithAlpha(Shade(c2, 0.9f), 220));
        c.Ellipse(8.0f, 3.6f, 2.4f, 1.9f, [&](int, int, float nd) -> uint32_t { return WithAlpha(Mix(Shade(c1, 1.2f), c1, nd), 255); });
        c.Set(6, 3, WithAlpha(0xFF181420u, 255)), c.Set(9, 3, WithAlpha(0xFF181420u, 255));
        c.Line(6.4f, 6.0f, 4.2f, 3.2f, WithAlpha(Shade(c1, 0.8f), 255)), c.Line(4.2f, 3.2f, 5.4f, 1.6f, WithAlpha(Shade(c3, 1.2f), 255));
        c.Line(9.6f, 6.0f, 11.8f, 3.2f, WithAlpha(Shade(c1, 0.8f), 255)), c.Line(11.8f, 3.2f, 10.6f, 1.6f, WithAlpha(Shade(c3, 1.2f), 255));
        c.Line(6.0f, 9.0f, 3.4f, 11.5f, WithAlpha(c3, 255)), c.Line(10.0f, 9.0f, 12.6f, 11.5f, WithAlpha(c3, 255));
        break;
    }
    case BugArt::Firefly:
    {
        const uint32_t wing = Mix(c1, 0xFF404048u, 0.4f);
        c.Ellipse(5.2f, 7.4f, 2.0f, 4.0f, [&](int, int, float nd) -> uint32_t { return WithAlpha(Shade(wing, 1.0f + (1.0f - nd) * 0.4f), 255); });
        c.Ellipse(10.8f, 7.4f, 2.0f, 4.0f, [&](int, int, float nd) -> uint32_t { return WithAlpha(Shade(wing, 1.0f + (1.0f - nd) * 0.4f), 255); });
        c.Ellipse(8.0f, 6.4f, 1.5f, 3.6f, [&](int, int, float nd) -> uint32_t { return WithAlpha(Shade(c1, 1.4f - nd * 0.3f), 255); });
        c.Ellipse(8.0f, 11.2f, 2.2f, 2.8f, [&](int, int, float nd) -> uint32_t { return WithAlpha(Mix(0xFFFFFFFFu, c2, nd * 1.1f), 255); });
        c.Ellipse(8.0f, 2.8f, 1.7f, 1.3f, [&](int, int, float) -> uint32_t { return WithAlpha(Rgb(0xE06A50), 255); });
        c.Line(7.4f, 1.8f, 6.0f, 0.2f, WithAlpha(dark, 255)), c.Line(8.6f, 1.8f, 10.0f, 0.2f, WithAlpha(dark, 255));
        break;
    }
    case BugArt::Cicada:
    {
        const uint32_t wing = WithAlpha(Mix(0xFFFFFFFFu, c3, 0.35f), 185);
        for (int side = 0; side < 2; ++side)
        {
            const float px = side == 0 ? 4.6f : 11.4f;
            c.Ellipse(px, 9.6f, 2.5f, 5.6f, [&](int x, int y, float nd) -> uint32_t {
                if (nd > 0.88f || (x == (side == 0 ? 4 : 11) && y > 6)) return WithAlpha(Mix(wing, c1, 0.6f), 230);
                return wing;
            });
        }
        c.Ellipse(8.0f, 8.2f, 2.2f, 4.6f, [&](int, int y, float nd) -> uint32_t {
            return WithAlpha(Mix(Shade(c1, 1.3f), c2, nd * 0.6f + (y > 9 ? 0.3f : 0.0f)), 255);
        });
        c.Ellipse(8.0f, 3.4f, 3.0f, 1.6f, [&](int, int, float nd) -> uint32_t { return WithAlpha(Mix(Shade(c1, 1.1f), c2, nd), 255); });
        c.Set(5, 3, WithAlpha(Rgb(0xE05048), 255)), c.Set(10, 3, WithAlpha(Rgb(0xE05048), 255));
        break;
    }
    case BugArt::Snail:
    {
        c.Ellipse(8.0f, 12.0f, 7.0f, 2.0f, [&](int x, int, float nd) -> uint32_t {
            if (x > 14) return 0;
            return WithAlpha(Mix(Shade(c2, 1.1f), c3, nd * 0.7f), 255);
        });
        c.Ellipse(14.0f, 10.0f, 1.6f, 2.6f, [&](int, int, float) -> uint32_t { return WithAlpha(c2, 255); });
        c.Line(14.6f, 8.0f, 14.9f, 5.4f, WithAlpha(Shade(c2, 0.8f), 255)), c.Line(13.4f, 8.0f, 12.6f, 5.6f, WithAlpha(Shade(c2, 0.8f), 255));
        c.Set(14, 5, WithAlpha(dark, 255)), c.Set(12, 5, WithAlpha(dark, 255));
        c.Ellipse(7.0f, 7.6f, 4.8f, 4.6f, [&](int x, int y, float nd) -> uint32_t {
            const float dx = static_cast<float>(x) + 0.5f - 7.0f, dy = static_cast<float>(y) + 0.5f - 7.6f;
            const float ang = std::atan2(dy, dx), r = std::sqrt(dx * dx + dy * dy);
            const float sp = std::fmod(r * 0.9f + ang * 0.5f + 20.0f, 2.0f);
            uint32_t col = Mix(Shade(c1, 1.25f), Shade(c1, 0.85f), nd);
            if (sp < 0.45f) col = Shade(col, 0.62f);
            return WithAlpha(col, 255);
        });
        break;
    }
    case BugArt::Bee:
    {
        const uint32_t wing = WithAlpha(Mix(0xFFFFFFFFu, c3, 0.3f), 190);
        c.Ellipse(4.8f, 6.2f, 3.0f, 2.0f, [&](int, int, float) -> uint32_t { return wing; });
        c.Ellipse(11.2f, 6.2f, 3.0f, 2.0f, [&](int, int, float) -> uint32_t { return wing; });
        c.Ellipse(8.0f, 9.6f, 3.1f, 4.4f, [&](int, int y, float nd) -> uint32_t {
            const uint32_t col = ((y / 2) % 2 == 0) ? c1 : c2;
            return WithAlpha(Shade(col, 1.2f - nd * 0.35f), 255);
        });
        c.Ellipse(8.0f, 5.0f, 2.3f, 1.9f, [&](int, int, float nd) -> uint32_t { return WithAlpha(Shade(Mix(c1, c2, 0.5f), 1.2f - nd * 0.4f), 255); });
        c.Set(6, 5, WithAlpha(0xFF181420u, 255)), c.Set(9, 5, WithAlpha(0xFF181420u, 255));
        c.Set(8, 14, WithAlpha(dark, 255));
        c.Line(7.0f, 3.4f, 6.0f, 1.4f, WithAlpha(dark, 255)), c.Line(9.0f, 3.4f, 10.0f, 1.4f, WithAlpha(dark, 255));
        break;
    }
    case BugArt::Skater:
    {
        c.Line(8.0f, 4.5f, 8.0f, 11.5f, WithAlpha(c1, 255));
        c.Line(7.0f, 4.5f, 7.0f, 11.0f, WithAlpha(Shade(c1, 0.85f), 255));
        c.Set(7, 3, WithAlpha(c2, 255)), c.Set(8, 3, WithAlpha(c2, 255));
        for (int s = -1; s <= 1; s += 2)
        {
            const float fs = static_cast<float>(s);
            c.Line(8.0f, 5.5f, 8.0f + fs * 6.5f, 3.0f, WithAlpha(c2, 255));
            c.Line(8.0f, 7.5f, 8.0f + fs * 7.0f, 9.0f, WithAlpha(c2, 255));
            c.Line(8.0f, 10.5f, 8.0f + fs * 5.5f, 14.2f, WithAlpha(c2, 255));
            c.Set(static_cast<int>(8.0f + fs * 6.5f - (s < 0 ? 0.0f : 0.5f)), 3, WithAlpha(c3, 200));
            c.Set(static_cast<int>(8.0f + fs * 7.0f - (s < 0 ? 0.0f : 0.5f)), 9, WithAlpha(c3, 200));
            c.Set(static_cast<int>(8.0f + fs * 5.5f - (s < 0 ? 0.0f : 0.5f)), 14, WithAlpha(c3, 200));
        }
        break;
    }
    case BugArt::Glowworm:
    {
        for (int y = 0; y < 6; ++y) c.Set(8, y, WithAlpha(Mix(c3, 0xFFFFFFFFu, 0.4f), 210));
        for (int i = 0; i < 6; ++i)
        {
            const float yy = 6.0f + static_cast<float>(i) * 1.6f, xx = 8.0f + std::sin(static_cast<float>(i) * 0.9f) * 1.5f;
            const float rr = i == 0 ? 1.7f : i == 5 ? 1.5f : 1.9f;
            c.Ellipse(xx, yy + 1.0f, rr, 1.2f, [&](int, int, float nd) -> uint32_t {
                const uint32_t col = i >= 3 ? Mix(0xFFFFFFFFu, c2, nd * 0.9f) : Mix(c1, c2, 0.3f + nd * 0.2f);
                return WithAlpha(col, 255);
            });
        }
        break;
    }
    }
    c.Outline(c1);
    if (b.glow) c.Halo(b.art == BugArt::Firefly || b.art == BugArt::Glowworm ? c2 : c3);
    c.Blit(rgba, size);
}

template <int K> void FishIconFn(uint32_t* rgba, int size)
{
    if (K < FishCount()) PaintFish(FishTableMutable()[K], rgba, size);
}
template <int K> void BugIconFn(uint32_t* rgba, int size)
{
    if (K < BugCount()) PaintBug(BugTableMutable()[K], rgba, size);
}
using IconFn = void (*)(uint32_t*, int);
template <int... I> constexpr std::array<IconFn, sizeof...(I)> MakeFish(std::integer_sequence<int, I...>)
{
    return {&FishIconFn<I>...};
}
template <int... I> constexpr std::array<IconFn, sizeof...(I)> MakeBug(std::integer_sequence<int, I...>)
{
    return {&BugIconFn<I>...};
}
constexpr auto kFishFns = MakeFish(std::make_integer_sequence<int, FISH_MAX>{});
constexpr auto kBugFns = MakeBug(std::make_integer_sequence<int, BUG_MAX>{});

std::string Join(const char* desc, const char* extra)
{
    return std::string(desc) + " " + extra;
}
} // namespace

void RegisterFishItems()
{
    static_assert(FISH_MAX >= 48, "fish table slots");
    FishDef* t = FishTableMutable();
    for (int i = 0; i < FishCount() && i < FISH_MAX; ++i)
    {
        FishDef& f = t[i];
        const ItemId existing = Items::Find(f.key);
        if (existing != ITEM_NONE)
        {
            f.item = existing; // someone else registered the key first: share it
            continue;
        }
        ItemDef d;
        d.key = f.key;
        d.name = f.name;
        char extra[96];
        std::snprintf(extra, sizeof extra, "(%d-%d cm)", static_cast<int>(f.sizeMin), static_cast<int>(f.sizeMax));
        d.description = Join(f.desc, extra);
        d.category = ItemCategory::Fish;
        d.maxStack = 99;
        d.sellPrice = f.price;
        d.buyPrice = 0;
        d.paintIcon = kFishFns[i];
        d.iconColor = f.body;
        d.seasons = f.seasons;
        d.rarity = f.rarity;
        d.flags = ITEMF_DONATABLE | ITEMF_GIFTABLE | (f.glow ? ITEMF_GLOWS : 0u);
        f.item = Items::Register(d);
    }
}

void RegisterBugItems()
{
    static_assert(BUG_MAX >= 36, "bug table slots");
    BugDef* t = BugTableMutable();
    for (int i = 0; i < BugCount() && i < BUG_MAX; ++i)
    {
        BugDef& b = t[i];
        const ItemId existing = Items::Find(b.key);
        if (existing != ITEM_NONE)
        {
            b.item = existing;
            continue;
        }
        ItemDef d;
        d.key = b.key;
        d.name = b.name;
        d.description = b.desc;
        d.category = ItemCategory::Bug;
        d.maxStack = 99;
        d.sellPrice = b.price;
        d.paintIcon = kBugFns[i];
        d.iconColor = b.c1;
        d.seasons = b.seasons;
        d.rarity = b.rarity;
        d.flags = ITEMF_DONATABLE | ITEMF_GIFTABLE | (b.glow ? ITEMF_GLOWS : 0u);
        b.item = Items::Register(d);
    }
}
} // namespace Catch
