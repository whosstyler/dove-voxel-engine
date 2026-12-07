// Procedural pixel-art icons: tiny canvas with discs / polygons / outlines, painted once per sprite.
#include "ui/UiSprites.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>

#include "ui/Widgets.h"

using UiColor::Rgb;

namespace
{
struct Pt
{
    float x, y;
};

struct Canvas
{
    static constexpr int N = 16;
    uint32_t px[N * N] = {};

    void Set(int x, int y, uint32_t c)
    {
        if (x >= 0 && y >= 0 && x < N && y < N) px[y * N + x] = c;
    }
    uint32_t Get(int x, int y) const { return (x >= 0 && y >= 0 && x < N && y < N) ? px[y * N + x] : 0u; }
    void Disc(float cx, float cy, float r, uint32_t c)
    {
        for (int y = 0; y < N; ++y)
            for (int x = 0; x < N; ++x)
            {
                const float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
                if (dx * dx + dy * dy <= r * r) Set(x, y, c);
            }
    }
    void Box(float x0, float y0, float x1, float y1, uint32_t c)
    {
        for (int y = 0; y < N; ++y)
            for (int x = 0; x < N; ++x)
                if (x + 0.5f >= x0 && x + 0.5f <= x1 && y + 0.5f >= y0 && y + 0.5f <= y1) Set(x, y, c);
    }
    void Poly(std::initializer_list<Pt> pts, uint32_t c)
    {
        const std::vector<Pt> p(pts);
        for (int y = 0; y < N; ++y)
            for (int x = 0; x < N; ++x)
            {
                const float fx = x + 0.5f, fy = y + 0.5f;
                bool in = false;
                for (size_t i = 0, j = p.size() - 1; i < p.size(); j = i++)
                    if ((p[i].y > fy) != (p[j].y > fy) &&
                        fx < (p[j].x - p[i].x) * (fy - p[i].y) / (p[j].y - p[i].y) + p[i].x)
                        in = !in;
                if (in) Set(x, y, c);
            }
    }
    void Line(float x0, float y0, float x1, float y1, uint32_t c)
    {
        const int steps = static_cast<int>(std::max(std::fabs(x1 - x0), std::fabs(y1 - y0)) * 2.0f) + 1;
        for (int i = 0; i <= steps; ++i)
        {
            const float t = static_cast<float>(i) / static_cast<float>(steps);
            Set(static_cast<int>(x0 + (x1 - x0) * t), static_cast<int>(y0 + (y1 - y0) * t), c);
        }
    }
    // Vertical shading: rows below `fromRow` are darkened by `amount`.
    void ShadeBelow(int fromRow, float f)
    {
        for (int y = fromRow; y < N; ++y)
            for (int x = 0; x < N; ++x)
                if ((px[y * N + x] >> 24) != 0) px[y * N + x] = UiColor::Shade(px[y * N + x], f);
    }
    void Outline(uint32_t c)
    {
        uint32_t out[N * N];
        std::copy(px, px + N * N, out);
        for (int y = 0; y < N; ++y)
            for (int x = 0; x < N; ++x)
            {
                if ((px[y * N + x] >> 24) != 0) continue;
                if ((Get(x + 1, y) >> 24) || (Get(x - 1, y) >> 24) || (Get(x, y + 1) >> 24) || (Get(x, y - 1) >> 24))
                    out[y * N + x] = c;
            }
        std::copy(out, out + N * N, px);
    }
};

void Heart(Canvas& c, uint32_t fill, uint32_t hi, uint32_t outline, bool shade)
{
    c.Disc(5.3f, 5.8f, 3.6f, fill);
    c.Disc(10.7f, 5.8f, 3.6f, fill);
    c.Poly({{1.9f, 6.6f}, {14.1f, 6.6f}, {8.0f, 13.6f}}, fill);
    if (shade) c.ShadeBelow(10, 0.82f);
    if (hi) c.Box(3.0f, 3.0f, 5.0f, 4.0f, hi), c.Set(3, 5, hi);
    c.Outline(outline);
}

void Cloud(Canvas& c, float oy, uint32_t fill, uint32_t shade, uint32_t outline)
{
    c.Disc(5.0f, 9.0f + oy, 3.2f, fill);
    c.Disc(9.2f, 7.0f + oy, 4.0f, fill);
    c.Disc(12.0f, 9.6f + oy, 2.8f, fill);
    c.Box(4.5f, 9.0f + oy, 12.5f, 12.4f + oy, fill);
    for (int y = 0; y < Canvas::N; ++y)
        if (y >= static_cast<int>(10.5f + oy))
            for (int x = 0; x < Canvas::N; ++x)
                if ((c.px[y * Canvas::N + x] >> 24) != 0) c.px[y * Canvas::N + x] = shade;
    c.Outline(outline);
}

void Marker(Canvas& c, uint32_t bg, uint32_t line)
{
    c.Disc(8.0f, 8.0f, 7.6f, line);
    c.Disc(8.0f, 8.0f, 6.5f, bg);
    c.Box(3.5f, 2.5f, 12.5f, 3.4f, UiColor::Mix(bg, 0xFFFFFFFFu, 0.25f)); // soft highlight band at the top
    for (int x = 0; x < Canvas::N; ++x)                                   // keep the band inside the disc
        for (int y = 0; y < 4; ++y)
        {
            const float dx = x + 0.5f - 8.0f, dy = y + 0.5f - 8.0f;
            if (dx * dx + dy * dy > 6.5f * 6.5f) c.Set(x, y, dx * dx + dy * dy <= 7.6f * 7.6f ? line : 0u);
        }
}

std::unique_ptr<UiImage> Build(UiSprite s)
{
    Canvas c;
    const uint32_t white = Rgb(0xFFFFFF), dark = Rgb(0x3A2418);
    switch (s)
    {
    case UiSprite::HeartFull: Heart(c, Rgb(0xF2506A), Rgb(0xFFC2CC), Rgb(0x5E1B2A), true); break;
    case UiSprite::HeartEmpty: Heart(c, Rgb(0x6A5650), 0, Rgb(0x2A1B14), false); break;
    case UiSprite::Bolt:
        c.Poly({{9.5f, 0.8f}, {3.5f, 9.0f}, {7.3f, 9.0f}, {5.8f, 15.0f}, {12.5f, 6.4f}, {8.6f, 6.4f}, {11.0f, 0.8f}},
               Rgb(0xA6E86A));
        c.ShadeBelow(9, 0.85f);
        c.Outline(Rgb(0x2C5A1E));
        break;
    case UiSprite::Coin:
        c.Disc(8.0f, 8.0f, 6.6f, Rgb(0xFFD248));
        c.Disc(8.0f, 8.0f, 4.7f, Rgb(0xE5A423));
        c.Disc(8.0f, 8.0f, 3.7f, Rgb(0xFFD248));
        c.Box(7.0f, 5.5f, 9.0f, 10.5f, Rgb(0xE5A423));
        c.Set(4, 4, white), c.Set(5, 3, white);
        c.Outline(Rgb(0x7A5210));
        break;
    case UiSprite::Sun:
        for (int i = 0; i < 8; ++i)
        {
            const float a = static_cast<float>(i) * 0.785398f;
            c.Line(8.0f + std::cos(a) * 5.6f, 8.0f + std::sin(a) * 5.6f, 8.0f + std::cos(a) * 7.4f,
                   8.0f + std::sin(a) * 7.4f, Rgb(0xFFB02E));
        }
        c.Disc(8.0f, 8.0f, 4.4f, Rgb(0xFFDE55));
        c.Disc(7.0f, 7.0f, 2.0f, Rgb(0xFFF1A0));
        break;
    case UiSprite::Moon:
        c.Disc(8.0f, 8.0f, 6.3f, Rgb(0xF6EEC4));
        for (int y = 0; y < 16; ++y)
            for (int x = 0; x < 16; ++x)
            {
                const float dx = x + 0.5f - 11.2f, dy = y + 0.5f - 6.0f;
                if (dx * dx + dy * dy <= 5.4f * 5.4f) c.Set(x, y, 0u);
            }
        c.Set(5, 9, Rgb(0xD9CE9A)), c.Set(6, 11, Rgb(0xD9CE9A));
        c.Outline(Rgb(0x4A4A78));
        break;
    case UiSprite::Cloud: Cloud(c, 0.0f, Rgb(0xF4F7FB), Rgb(0xC6D3E4), Rgb(0x4A5870)); break;
    case UiSprite::Rain:
        Cloud(c, -2.5f, Rgb(0xDCE5F0), Rgb(0xA9B9CF), Rgb(0x44546E));
        for (int i = 0; i < 3; ++i) c.Line(4.5f + static_cast<float>(i) * 3.5f, 11.0f + static_cast<float>(i % 2), 3.5f + static_cast<float>(i) * 3.5f, 14.0f + static_cast<float>(i % 2), Rgb(0x4FA3F5));
        break;
    case UiSprite::Storm:
        Cloud(c, -2.5f, Rgb(0x9AA6BA), Rgb(0x6F7B92), Rgb(0x2E3850));
        c.Poly({{8.8f, 9.2f}, {5.8f, 13.2f}, {7.6f, 13.2f}, {6.8f, 16.0f}, {10.6f, 11.6f}, {8.6f, 11.6f}, {9.8f, 9.2f}}, Rgb(0xFFE14D));
        break;
    case UiSprite::Snow:
        Cloud(c, -2.5f, Rgb(0xF4F7FB), Rgb(0xC6D3E4), Rgb(0x4A5870));
        for (const Pt& p : {Pt{4, 12}, Pt{8, 14}, Pt{12, 12}, Pt{6, 15}, Pt{10, 10.5f}})
            c.Set(static_cast<int>(p.x), static_cast<int>(p.y), Rgb(0xFFFFFF)), c.Set(static_cast<int>(p.x) + 1, static_cast<int>(p.y), Rgb(0xBFE3FF));
        break;
    case UiSprite::Fog:
        c.Box(2.0f, 3.0f, 12.5f, 4.6f, Rgb(0xD5DEE8));
        c.Box(4.0f, 6.6f, 14.0f, 8.2f, Rgb(0xC3CFDC));
        c.Box(2.0f, 10.2f, 11.5f, 11.8f, Rgb(0xD5DEE8));
        c.Box(5.0f, 13.4f, 13.5f, 15.0f, Rgb(0xC3CFDC));
        break;
    case UiSprite::Arrow:
        c.Poly({{8.0f, 0.8f}, {13.8f, 14.2f}, {8.0f, 10.8f}, {2.2f, 14.2f}}, Rgb(0xFFF3D2));
        c.Poly({{8.0f, 0.8f}, {8.0f, 10.8f}, {2.2f, 14.2f}}, Rgb(0xF2CD8E));
        c.Outline(dark);
        break;
    case UiSprite::MarkHome:
    case UiSprite::MarkVillage:
        Marker(c, s == UiSprite::MarkHome ? Rgb(0x6DBE6A) : Rgb(0xF2994A), s == UiSprite::MarkHome ? Rgb(0x2F6A2C) : Rgb(0x8A4A14));
        c.Poly({{8.0f, 3.4f}, {12.6f, 7.6f}, {3.4f, 7.6f}}, white);
        c.Box(4.8f, 7.6f, 11.2f, 12.2f, white);
        c.Box(7.2f, 9.2f, 8.8f, 12.2f, s == UiSprite::MarkHome ? Rgb(0x6DBE6A) : Rgb(0xF2994A));
        break;
    case UiSprite::MarkTemple:
    case UiSprite::Museum:
        Marker(c, Rgb(0xA783E6), Rgb(0x4F3590));
        c.Poly({{8.0f, 3.2f}, {12.8f, 6.0f}, {3.2f, 6.0f}}, white);
        c.Box(4.2f, 6.8f, 5.6f, 11.0f, white), c.Box(7.3f, 6.8f, 8.7f, 11.0f, white), c.Box(10.4f, 6.8f, 11.8f, 11.0f, white);
        c.Box(3.4f, 11.4f, 12.6f, 12.6f, white);
        break;
    case UiSprite::MarkTree:
        Marker(c, Rgb(0x58B368), Rgb(0x21653A));
        c.Disc(8.0f, 6.4f, 3.5f, white);
        c.Box(7.2f, 8.0f, 8.8f, 12.6f, Rgb(0x8A5A32));
        break;
    case UiSprite::MarkCrystal:
        Marker(c, Rgb(0x58C6E8), Rgb(0x1F6A8A));
        c.Poly({{8.0f, 2.8f}, {11.6f, 7.4f}, {8.0f, 13.2f}, {4.4f, 7.4f}}, white);
        c.Poly({{8.0f, 2.8f}, {8.0f, 13.2f}, {4.4f, 7.4f}}, Rgb(0xC9F1FF));
        break;
    case UiSprite::MarkTower:
        Marker(c, Rgb(0x9AA3B5), Rgb(0x4A5468));
        c.Box(5.6f, 6.0f, 10.4f, 13.0f, white);
        c.Box(5.0f, 3.6f, 6.4f, 6.0f, white), c.Box(7.3f, 3.6f, 8.7f, 6.0f, white), c.Box(9.6f, 3.6f, 11.0f, 6.0f, white);
        c.Box(7.3f, 9.4f, 8.7f, 13.0f, Rgb(0x9AA3B5));
        break;
    case UiSprite::MarkStar:
        Marker(c, Rgb(0xF4C43C), Rgb(0x9A6E12));
        c.Poly({{8.0f, 2.6f}, {9.5f, 6.3f}, {13.4f, 6.5f}, {10.3f, 8.9f}, {11.4f, 12.8f}, {8.0f, 10.6f}, {4.6f, 12.8f}, {5.7f, 8.9f}, {2.6f, 6.5f}, {6.5f, 6.3f}}, white);
        break;
    case UiSprite::MarkDungeon:
        Marker(c, Rgb(0xC9584C), Rgb(0x6A241E));
        c.Box(5.0f, 7.0f, 11.0f, 13.0f, white);
        c.Disc(8.0f, 7.0f, 3.0f, white);
        c.Box(7.0f, 9.0f, 9.0f, 13.0f, Rgb(0xC9584C));
        c.Disc(8.0f, 9.0f, 1.0f, Rgb(0xC9584C));
        break;
    case UiSprite::MarkRift:
        Marker(c, Rgb(0x7A5CD6), Rgb(0x34227A));
        c.Disc(8.0f, 8.0f, 4.4f, white);
        c.Disc(8.0f, 8.0f, 3.2f, Rgb(0x7A5CD6));
        c.Disc(8.0f, 8.0f, 1.8f, white);
        break;
    case UiSprite::MarkCamp:
        Marker(c, Rgb(0xD9A25A), Rgb(0x7A4C18));
        c.Poly({{8.0f, 3.4f}, {12.8f, 12.6f}, {3.2f, 12.6f}}, white);
        c.Poly({{8.0f, 8.0f}, {10.0f, 12.6f}, {6.0f, 12.6f}}, Rgb(0xD9A25A));
        break;
    case UiSprite::Check:
        c.Disc(8.0f, 8.0f, 7.0f, Rgb(0x6DBE6A));
        c.Disc(8.0f, 8.0f, 5.9f, Rgb(0x8FD98A));
        c.Line(4.5f, 8.5f, 7.0f, 11.0f, white), c.Line(5.5f, 8.5f, 7.0f, 10.0f, white);
        c.Line(7.0f, 11.0f, 12.0f, 5.0f, white), c.Line(7.0f, 10.0f, 11.5f, 5.0f, white);
        c.Outline(Rgb(0x2F6A2C));
        break;
    default: break;
    }
    auto img = std::make_unique<UiImage>();
    img->width = img->height = Canvas::N;
    img->pixels.assign(c.px, c.px + Canvas::N * Canvas::N);
    img->version = 1;
    return img;
}
} // namespace

const UiImage* UiSpriteImage(UiSprite s)
{
    static std::array<std::unique_ptr<UiImage>, static_cast<size_t>(UiSprite::Count)> cache;
    const size_t i = std::min(static_cast<size_t>(s), cache.size() - 1);
    if (!cache[i]) cache[i] = Build(static_cast<UiSprite>(i));
    return cache[i].get();
}

UiSprite UiMarkerFor(StructureType t)
{
    switch (t)
    {
    case StructureType::Village: return UiSprite::MarkVillage;
    case StructureType::PlayerHome: return UiSprite::MarkHome;
    case StructureType::Temple:
    case StructureType::AncientCity: return UiSprite::MarkTemple;
    case StructureType::GiantTree: return UiSprite::MarkTree;
    case StructureType::CrystalSpire: return UiSprite::MarkCrystal;
    case StructureType::RuinedTower:
    case StructureType::Lighthouse: return UiSprite::MarkTower;
    case StructureType::Dungeon:
    case StructureType::DungeonEntrance: return UiSprite::MarkDungeon;
    case StructureType::Rift: return UiSprite::MarkRift;
    case StructureType::Camp: return UiSprite::MarkCamp;
    default: return UiSprite::MarkStar;
    }
}
