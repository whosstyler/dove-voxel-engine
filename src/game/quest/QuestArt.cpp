#include "game/quest/QuestArt.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace quest
{
namespace
{
float Hash01(int x, int y, int s)
{
    uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u +
                 static_cast<uint32_t>(s) * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return static_cast<float>(h & 0xFFFF) / 65535.0f;
}
float Clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

struct Col
{
    float r, g, b;
};
constexpr Col Hex(uint32_t rgb)
{
    return {static_cast<float>((rgb >> 16) & 255) / 255.0f, static_cast<float>((rgb >> 8) & 255) / 255.0f,
            static_cast<float>(rgb & 255) / 255.0f};
}

// Float RGBA canvas with "over" blending and anti-aliased signed-distance shapes.
struct Canvas
{
    int w, h;
    std::vector<float> px; // straight rgba
    Canvas(int W, int H) : w(W), h(H), px(static_cast<size_t>(W * H * 4), 0.0f) {}

    void Blend(int x, int y, Col c, float a)
    {
        if (x < 0 || y < 0 || x >= w || y >= h || a <= 0.0f) return;
        float* p = &px[static_cast<size_t>((y * w + x) * 4)];
        const float da = p[3], oa = a + da * (1.0f - a);
        if (oa <= 0.0f) return;
        p[0] = (c.r * a + p[0] * da * (1.0f - a)) / oa;
        p[1] = (c.g * a + p[1] * da * (1.0f - a)) / oa;
        p[2] = (c.b * a + p[2] * da * (1.0f - a)) / oa;
        p[3] = oa;
    }
    // Fills where sdf < 0 (pixel units) with a 1 px soft edge.
    template <class F> void Fill(F&& sdf, Col c, float alpha = 1.0f)
    {
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
            {
                const float d = sdf(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f);
                Blend(x, y, c, Clamp01(0.5f - d) * alpha);
            }
    }
    // Ink stroke along the zero line of sdf.
    template <class F> void Stroke(F&& sdf, Col c, float width, float alpha = 1.0f)
    {
        Fill([&](float x, float y) { return std::fabs(sdf(x, y)) - width * 0.5f; }, c, alpha);
    }
    UiImage ToImage() const
    {
        UiImage img;
        img.width = w, img.height = h;
        img.pixels.resize(static_cast<size_t>(w * h));
        for (int i = 0; i < w * h; ++i)
        {
            auto ch = [](float v) { return static_cast<uint32_t>(Clamp01(v) * 255.0f + 0.5f); };
            const float* p = &px[static_cast<size_t>(i * 4)];
            img.pixels[static_cast<size_t>(i)] = ch(p[0]) | (ch(p[1]) << 8) | (ch(p[2]) << 16) | (ch(p[3]) << 24);
        }
        img.version = 1;
        return img;
    }
};

// ---- SDF primitives (pixel units) ----
float Circle(float x, float y, float cx, float cy, float r) { return std::hypot(x - cx, y - cy) - r; }
float Ellipse(float x, float y, float cx, float cy, float rx, float ry, float rot = 0.0f)
{
    const float c = std::cos(rot), s = std::sin(rot);
    const float dx = x - cx, dy = y - cy;
    const float u = (dx * c + dy * s) / rx, v = (-dx * s + dy * c) / ry;
    return (std::sqrt(u * u + v * v) - 1.0f) * std::min(rx, ry);
}
float Segment(float x, float y, float ax, float ay, float bx, float by, float r)
{
    const float px = x - ax, py = y - ay, dx = bx - ax, dy = by - ay;
    const float t = Clamp01((px * dx + py * dy) / std::max(1e-4f, dx * dx + dy * dy));
    return std::hypot(px - dx * t, py - dy * t) - r;
}
float Box(float x, float y, float cx, float cy, float hw, float hh, float r = 0.0f, float rot = 0.0f)
{
    const float c = std::cos(rot), s = std::sin(rot);
    const float dx = x - cx, dy = y - cy;
    const float u = std::fabs(dx * c + dy * s) - hw + r, v = std::fabs(-dx * s + dy * c) - hh + r;
    return std::hypot(std::max(u, 0.0f), std::max(v, 0.0f)) + std::min(std::max(u, v), 0.0f) - r;
}
// Convex polygon (clockwise or counter-clockwise), approximate distance.
float Poly(float x, float y, const float (*v)[2], int n)
{
    float area = 0.0f;
    for (int i = 0; i < n; ++i)
    {
        const int j = (i + 1) % n;
        area += v[i][0] * v[j][1] - v[j][0] * v[i][1];
    }
    const float sgn = area > 0 ? 1.0f : -1.0f;
    float d = -1e9f;
    for (int i = 0; i < n; ++i)
    {
        const int j = (i + 1) % n;
        const float ex = v[j][0] - v[i][0], ey = v[j][1] - v[i][1];
        const float len = std::max(1e-4f, std::hypot(ex, ey));
        const float nx = ey / len * sgn, ny = -ex / len * sgn; // outward normal
        d = std::max(d, (x - v[i][0]) * nx + (y - v[i][1]) * ny);
    }
    return d;
}
float Heart(float x, float y, float cx, float cy, float s)
{
    const float l = Circle(x, y, cx - 0.42f * s, cy - 0.2f * s, 0.5f * s);
    const float r = Circle(x, y, cx + 0.42f * s, cy - 0.2f * s, 0.5f * s);
    const float tri[3][2] = {{cx - 0.88f * s, cy + 0.0f * s}, {cx + 0.88f * s, cy + 0.0f * s}, {cx, cy + 0.95f * s}};
    const float t = Poly(x, y, tri, 3);
    const float top = Box(x, y, cx, cy - 0.05f * s, 0.6f * s, 0.25f * s);
    return std::min(std::min(l, r), std::min(t, top));
}
float Star(float x, float y, float cx, float cy, float ro, float ri)
{
    const float dx = x - cx, dy = y - cy;
    const float a = std::atan2(dx, -dy); // 0 = up
    const float seg = 6.2831853f / 5.0f;
    float m = std::fmod(a + 6.2831853f, seg) / seg; // 0..1 within a point
    const float t = std::fabs(m * 2.0f - 1.0f);    // 1 at the tips, 0 between
    const float r = ri + (ro - ri) * t * t;
    return (std::hypot(dx, dy) - r) * 0.8f;
}

const Col kInk = Hex(0x4A2E1C);

// Doodle = watercolour wash (offset by a pixel, slightly mottled) + ink outline.
template <class F> void Doodle2(Canvas& c, F&& sdf, Col wash, float stroke = 1.3f)
{
    c.Fill([&](float x, float y) { return sdf(x - 1.0f, y - 0.8f) + (Hash01(static_cast<int>(x), static_cast<int>(y), 3) - 0.5f) * 0.6f; },
           wash, 0.85f);
    c.Stroke(sdf, kInk, stroke);
}

UiImage MakeDoodle(Doodle d)
{
    Canvas c(32, 32);
    switch (d)
    {
    case Doodle::Fish:
    {
        auto body = [](float x, float y) {
            const float tail[3][2] = {{20.5f, 16.0f}, {28.0f, 10.0f}, {28.0f, 22.0f}};
            return std::min(Ellipse(x, y, 14.0f, 16.0f, 9.5f, 6.0f), Poly(x, y, tail, 3));
        };
        Doodle2(c, body, Hex(0x8CC8F0));
        c.Fill([](float x, float y) { return Circle(x, y, 9.0f, 14.5f, 1.4f); }, kInk);
        c.Stroke([](float x, float y) { return Segment(x, y, 15.0f, 12.0f, 16.0f, 20.0f, 0.0f); }, kInk, 0.9f, 0.8f);
        c.Fill([](float x, float y) { return Circle(x, y, 4.0f, 8.0f, 1.2f); }, Hex(0xBFE6FF), 0.9f);
        c.Stroke([](float x, float y) { return Circle(x, y, 4.0f, 8.0f, 1.2f); }, kInk, 0.7f);
        c.Stroke([](float x, float y) { return Circle(x, y, 6.0f, 4.0f, 1.7f); }, kInk, 0.7f);
        break;
    }
    case Doodle::Bug:
    {
        for (int i = 0; i < 3; ++i)
        {
            const float yy = 14.0f + static_cast<float>(i) * 4.0f;
            c.Stroke([=](float x, float y) { return Segment(x, y, 9.0f, yy, 23.0f, yy, 0.0f); }, kInk, 1.0f);
            c.Stroke([=](float x, float y) { return Segment(x, y, 9.0f, yy, 6.0f, yy + 2.0f, 0.0f); }, kInk, 1.0f);
            c.Stroke([=](float x, float y) { return Segment(x, y, 23.0f, yy, 26.0f, yy + 2.0f, 0.0f); }, kInk, 1.0f);
        }
        Doodle2(c, [](float x, float y) { return Circle(x, y, 16.0f, 9.0f, 3.8f); }, Hex(0x5A4A4A));
        Doodle2(c, [](float x, float y) { return Ellipse(x, y, 16.0f, 18.0f, 8.0f, 8.5f); }, Hex(0xF06A5A));
        c.Stroke([](float x, float y) { return Segment(x, y, 16.0f, 10.5f, 16.0f, 26.0f, 0.0f); }, kInk, 1.0f);
        const float spots[4][2] = {{12.0f, 15.5f}, {20.0f, 15.5f}, {12.5f, 21.0f}, {19.5f, 21.0f}};
        for (const auto& s : spots) c.Fill([&](float x, float y) { return Circle(x, y, s[0], s[1], 1.6f); }, kInk);
        c.Stroke([](float x, float y) { return Segment(x, y, 14.5f, 6.0f, 12.0f, 2.5f, 0.0f); }, kInk, 0.9f);
        c.Stroke([](float x, float y) { return Segment(x, y, 17.5f, 6.0f, 20.0f, 2.5f, 0.0f); }, kInk, 0.9f);
        c.Fill([](float x, float y) { return Circle(x, y, 13.0f, 14.0f, 1.0f); }, Hex(0xFFFFFF), 0.8f);
        break;
    }
    case Doodle::Sprout:
    {
        Doodle2(c, [](float x, float y) { return Ellipse(x, y, 16.0f, 27.0f, 10.0f, 3.5f); }, Hex(0xB07A50));
        c.Stroke([](float x, float y) { return Segment(x, y, 16.0f, 25.0f, 16.0f, 13.0f, 0.0f); }, Hex(0x3F7A33), 1.6f);
        Doodle2(c, [](float x, float y) { return Ellipse(x, y, 10.5f, 12.0f, 6.0f, 3.0f, 0.5f); }, Hex(0x8FD08A));
        Doodle2(c, [](float x, float y) { return Ellipse(x, y, 21.5f, 9.5f, 6.5f, 3.2f, -0.6f); }, Hex(0xA8DD8A));
        c.Stroke([](float x, float y) { return Segment(x, y, 15.5f, 14.5f, 7.0f, 10.0f, 0.0f); }, kInk, 0.8f, 0.7f);
        c.Stroke([](float x, float y) { return Segment(x, y, 16.5f, 13.0f, 26.0f, 6.5f, 0.0f); }, kInk, 0.8f, 0.7f);
        break;
    }
    case Doodle::Pot:
    {
        for (int i = 0; i < 3; ++i)
        {
            const float x0 = 11.0f + static_cast<float>(i) * 5.0f;
            c.Stroke([=](float x, float y) {
                return Segment(x, y, x0 + std::sin(y * 0.6f) * 1.2f, 3.0f, x0 + std::sin(y * 0.6f) * 1.2f, 10.0f, 0.0f);
            }, Hex(0x9A8A7A), 1.0f, 0.8f);
        }
        Doodle2(c, [](float x, float y) { return Box(x, y, 16.0f, 20.0f, 9.0f, 6.5f, 3.0f); }, Hex(0xE8A060));
        Doodle2(c, [](float x, float y) { return Box(x, y, 16.0f, 13.0f, 10.5f, 1.6f, 1.5f); }, Hex(0xC87840));
        c.Stroke([](float x, float y) { return Circle(x, y, 5.0f, 18.0f, 2.2f); }, kInk, 1.2f);
        c.Stroke([](float x, float y) { return Circle(x, y, 27.0f, 18.0f, 2.2f); }, kInk, 1.2f);
        c.Fill([](float x, float y) { return Ellipse(x, y, 12.0f, 18.0f, 1.5f, 3.0f); }, Hex(0xFFE0B0), 0.7f);
        break;
    }
    case Doodle::Hammer:
    {
        Doodle2(c, [](float x, float y) { return Segment(x, y, 9.0f, 27.0f, 19.0f, 12.0f, 1.8f); }, Hex(0xC08850));
        Doodle2(c, [](float x, float y) { return Box(x, y, 19.5f, 10.0f, 8.0f, 3.8f, 1.2f, 0.59f); }, Hex(0xA8B0BC));
        c.Fill([](float x, float y) { return Box(x, y, 17.0f, 7.5f, 4.0f, 0.8f, 0.5f, 0.59f); }, Hex(0xFFFFFF), 0.7f);
        break;
    }
    case Doodle::Pickaxe:
    {
        Doodle2(c, [](float x, float y) { return Segment(x, y, 16.0f, 9.0f, 13.0f, 29.0f, 1.7f); }, Hex(0xC08850));
        Doodle2(c, [](float x, float y) {
            return std::max(std::fabs(Circle(x, y, 16.0f, 26.0f, 17.0f)) - 2.4f, y - 15.0f); // top arc of a ring
        }, Hex(0x9AA8BA));
        break;
    }
    case Doodle::Axe:
    {
        Doodle2(c, [](float x, float y) { return Segment(x, y, 10.0f, 28.0f, 18.0f, 5.0f, 1.7f); }, Hex(0xC08850));
        Doodle2(c, [](float x, float y) {
            return std::max(Ellipse(x, y, 19.0f, 11.0f, 8.0f, 7.0f, 0.33f), -(x - 15.5f - (y - 11.0f) * -0.35f));
        }, Hex(0xB8C0CC));
        c.Fill([](float x, float y) { return Segment(x, y, 24.0f, 7.5f, 25.0f, 13.0f, 0.6f); }, Hex(0xFFFFFF), 0.7f);
        break;
    }
    case Doodle::Parcel:
    {
        Doodle2(c, [](float x, float y) { return Box(x, y, 16.0f, 19.0f, 11.0f, 8.0f, 1.0f); }, Hex(0xD9A86C));
        c.Stroke([](float x, float y) { return Segment(x, y, 16.0f, 11.0f, 16.0f, 27.0f, 0.0f); }, Hex(0xE8675A), 1.6f);
        c.Stroke([](float x, float y) { return Segment(x, y, 5.0f, 19.0f, 27.0f, 19.0f, 0.0f); }, Hex(0xE8675A), 1.6f);
        Doodle2(c, [](float x, float y) { return Ellipse(x, y, 12.5f, 8.5f, 3.5f, 2.3f, 0.3f); }, Hex(0xF08A78), 1.0f);
        Doodle2(c, [](float x, float y) { return Ellipse(x, y, 19.5f, 8.5f, 3.5f, 2.3f, -0.3f); }, Hex(0xF08A78), 1.0f);
        c.Fill([](float x, float y) { return Circle(x, y, 16.0f, 10.0f, 1.6f); }, Hex(0xC8483A));
        break;
    }
    case Doodle::Heart:
        Doodle2(c, [](float x, float y) { return Heart(x, y, 16.0f, 15.0f, 11.0f); }, Hex(0xF4869A));
        c.Fill([](float x, float y) { return Ellipse(x, y, 10.5f, 11.0f, 2.2f, 1.4f, -0.6f); }, Hex(0xFFFFFF), 0.8f);
        break;
    case Doodle::Star:
        Doodle2(c, [](float x, float y) { return Star(x, y, 16.0f, 17.0f, 13.0f, 6.0f); }, Hex(0xFBD86A));
        c.Fill([](float x, float y) { return Circle(x, y, 13.0f, 14.0f, 1.3f); }, Hex(0xFFFFFF), 0.8f);
        c.Stroke([](float x, float y) { return Segment(x, y, 27.0f, 4.0f, 27.0f, 8.0f, 0.0f); }, kInk, 0.8f);
        c.Stroke([](float x, float y) { return Segment(x, y, 25.0f, 6.0f, 29.0f, 6.0f, 0.0f); }, kInk, 0.8f);
        break;
    case Doodle::Paw:
        Doodle2(c, [](float x, float y) { return Ellipse(x, y, 16.0f, 21.0f, 7.0f, 5.5f); }, Hex(0xE8B890));
        Doodle2(c, [](float x, float y) { return Ellipse(x, y, 7.5f, 13.5f, 2.6f, 3.2f, -0.4f); }, Hex(0xF4A6B5), 1.1f);
        Doodle2(c, [](float x, float y) { return Ellipse(x, y, 12.5f, 8.5f, 2.6f, 3.4f, -0.15f); }, Hex(0xF4A6B5), 1.1f);
        Doodle2(c, [](float x, float y) { return Ellipse(x, y, 19.5f, 8.5f, 2.6f, 3.4f, 0.15f); }, Hex(0xF4A6B5), 1.1f);
        Doodle2(c, [](float x, float y) { return Ellipse(x, y, 24.5f, 13.5f, 2.6f, 3.2f, 0.4f); }, Hex(0xF4A6B5), 1.1f);
        break;
    case Doodle::Sword:
        Doodle2(c, [](float x, float y) { return Segment(x, y, 12.0f, 20.0f, 26.0f, 6.0f, 2.2f); }, Hex(0xC8D4E0));
        Doodle2(c, [](float x, float y) { return Segment(x, y, 7.0f, 15.0f, 17.0f, 25.0f, 1.5f); }, Hex(0xD9A84A));
        Doodle2(c, [](float x, float y) { return Segment(x, y, 6.0f, 26.0f, 11.0f, 21.0f, 1.6f); }, Hex(0x8A5A32));
        c.Fill([](float x, float y) { return Circle(x, y, 5.0f, 27.0f, 1.8f); }, Hex(0xE8675A));
        c.Stroke([](float x, float y) { return Segment(x, y, 14.0f, 18.0f, 24.0f, 8.0f, 0.0f); }, Hex(0xFFFFFF), 0.7f, 0.8f);
        break;
    case Doodle::Leaf:
        Doodle2(c, [](float x, float y) { return Ellipse(x, y, 16.0f, 15.0f, 11.5f, 6.5f, -0.75f); }, Hex(0x9ED38A));
        c.Stroke([](float x, float y) { return Segment(x, y, 7.0f, 25.0f, 24.0f, 7.0f, 0.0f); }, kInk, 1.0f);
        for (int i = 0; i < 3; ++i)
        {
            const float t = 11.0f + static_cast<float>(i) * 4.0f;
            c.Stroke([=](float x, float y) { return Segment(x, y, t, 32.0f - t - 4.0f, t - 1.0f, 32.0f - t - 9.0f, 0.0f); }, kInk, 0.7f, 0.8f);
            c.Stroke([=](float x, float y) { return Segment(x, y, t, 32.0f - t - 4.0f, t + 5.0f, 32.0f - t - 3.0f, 0.0f); }, kInk, 0.7f, 0.8f);
        }
        break;
    case Doodle::Scroll:
        Doodle2(c, [](float x, float y) { return Box(x, y, 16.0f, 16.0f, 9.0f, 10.5f, 1.0f); }, Hex(0xF6E3BF));
        Doodle2(c, [](float x, float y) { return Segment(x, y, 6.0f, 5.5f, 26.0f, 5.5f, 2.2f); }, Hex(0xE0C08A), 1.1f);
        Doodle2(c, [](float x, float y) { return Segment(x, y, 6.0f, 26.5f, 26.0f, 26.5f, 2.2f); }, Hex(0xE0C08A), 1.1f);
        for (int i = 0; i < 4; ++i)
        {
            const float yy = 11.0f + static_cast<float>(i) * 3.6f;
            const float x1 = i == 3 ? 17.0f : 22.0f;
            c.Stroke([=](float x, float y) { return Segment(x, y, 10.0f, yy, x1, yy, 0.0f); }, kInk, 0.8f, 0.7f);
        }
        break;
    case Doodle::Compass:
    {
        Doodle2(c, [](float x, float y) { return Circle(x, y, 16.0f, 16.0f, 12.0f); }, Hex(0xFBE29A));
        c.Stroke([](float x, float y) { return Circle(x, y, 16.0f, 16.0f, 9.0f); }, kInk, 0.7f, 0.7f);
        const float n[3][2] = {{16.0f, 6.0f}, {19.0f, 16.0f}, {13.0f, 16.0f}};
        const float s[3][2] = {{16.0f, 26.0f}, {13.0f, 16.0f}, {19.0f, 16.0f}};
        c.Fill([&](float x, float y) { return Poly(x, y, n, 3); }, Hex(0xE8675A));
        c.Fill([&](float x, float y) { return Poly(x, y, s, 3); }, Hex(0x7AA8D8));
        c.Fill([](float x, float y) { return Circle(x, y, 16.0f, 16.0f, 1.5f); }, kInk);
        break;
    }
    case Doodle::Gem:
    default:
    {
        const float g[6][2] = {{9.0f, 9.0f}, {23.0f, 9.0f}, {28.0f, 14.0f}, {16.0f, 28.0f}, {4.0f, 14.0f}, {4.0f, 14.0f}};
        Doodle2(c, [&](float x, float y) { return Poly(x, y, g, 5); }, Hex(0xC9B6F0));
        c.Stroke([](float x, float y) { return Segment(x, y, 4.0f, 14.0f, 28.0f, 14.0f, 0.0f); }, kInk, 0.8f);
        c.Stroke([](float x, float y) { return Segment(x, y, 12.0f, 9.0f, 16.0f, 28.0f, 0.0f); }, kInk, 0.7f, 0.8f);
        c.Stroke([](float x, float y) { return Segment(x, y, 20.0f, 9.0f, 16.0f, 28.0f, 0.0f); }, kInk, 0.7f, 0.8f);
        c.Fill([](float x, float y) { return Ellipse(x, y, 11.0f, 11.5f, 2.2f, 1.0f); }, Hex(0xFFFFFF), 0.9f);
        break;
    }
    }
    return c.ToImage();
}

// ---- 5x7 stamp font (only the letters the stamps need) ----
const uint8_t* Glyph(char ch)
{
    static const uint8_t A[7] = {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11};
    static const uint8_t D[7] = {0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E};
    static const uint8_t E[7] = {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F};
    static const uint8_t K[7] = {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11};
    static const uint8_t N[7] = {0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11};
    static const uint8_t O[7] = {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E};
    static const uint8_t T[7] = {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04};
    static const uint8_t W[7] = {0x11, 0x11, 0x11, 0x15, 0x15, 0x1B, 0x11};
    static const uint8_t SP[7] = {};
    switch (ch)
    {
    case 'A': return A;
    case 'D': return D;
    case 'E': return E;
    case 'K': return K;
    case 'N': return N;
    case 'O': return O;
    case 'T': return T;
    case 'W': return W;
    default: return SP;
    }
}

UiImage MakeStamp(const char* word, int seed)
{
    const int W = 80, H = 32;
    Canvas c(W, H);
    const Col white{1.0f, 1.0f, 1.0f};
    c.Stroke([](float x, float y) { return Box(x, y, 40.0f, 16.0f, 37.0f, 13.0f, 5.0f); }, white, 2.4f);
    c.Stroke([](float x, float y) { return Box(x, y, 40.0f, 16.0f, 33.0f, 9.5f, 3.0f); }, white, 0.9f);
    const int n = static_cast<int>(std::char_traits<char>::length(word));
    const int gw = 10, gap = 2, tw = n * gw + (n - 1) * gap;
    int x0 = (W - tw) / 2;
    const int y0 = (H - 14) / 2;
    for (int i = 0; i < n; ++i, x0 += gw + gap)
    {
        const uint8_t* g = Glyph(word[i]);
        for (int gy = 0; gy < 7; ++gy)
            for (int gx = 0; gx < 5; ++gx)
                if (g[gy] & (0x10 >> gx))
                    for (int sy = 0; sy < 2; ++sy)
                        for (int sx = 0; sx < 2; ++sx) c.Blend(x0 + gx * 2 + sx, y0 + gy * 2 + sy, white, 1.0f);
    }
    // Rubber-stamp grain: knock out speckles.
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x)
        {
            float* p = &c.px[static_cast<size_t>((y * W + x) * 4)];
            const float h = Hash01(x, y, seed);
            p[3] *= h < 0.12f ? 0.15f : 0.75f + 0.25f * Hash01(x / 3, y / 3, seed + 1);
        }
    return c.ToImage();
}

UiImage MakeCork()
{
    const int N = 96;
    UiImage img;
    img.width = img.height = N;
    img.pixels.resize(static_cast<size_t>(N * N));
    auto wrapHash = [&](int x, int y, int s) { return Hash01((x % N + N) % N, (y % N + N) % N, s); };
    for (int y = 0; y < N; ++y)
        for (int x = 0; x < N; ++x)
        {
            // Base tone with soft blotches (tileable value noise from 3 octaves of wrapped cells).
            float v = 0.0f, amp = 0.5f;
            for (int o = 0; o < 3; ++o)
            {
                const int cell = 24 >> o;
                const int cx = x / cell, cy = y / cell, cells = N / cell;
                const float fx = static_cast<float>(x % cell) / static_cast<float>(cell);
                const float fy = static_cast<float>(y % cell) / static_cast<float>(cell);
                auto h = [&](int i, int j) { return Hash01(((cx + i) % cells), ((cy + j) % cells), 10 + o); };
                const float sx = fx * fx * (3 - 2 * fx), sy = fy * fy * (3 - 2 * fy);
                const float a = h(0, 0) + (h(1, 0) - h(0, 0)) * sx;
                const float b = h(0, 1) + (h(1, 1) - h(0, 1)) * sx;
                v += (a + (b - a) * sy) * amp;
                amp *= 0.5f;
            }
            Col base = Hex(0xC8925A);
            const Col dark = Hex(0x8E5E34), light = Hex(0xE2B47A);
            float t = v * 1.15f - 0.1f;
            Col col{base.r + (light.r - base.r) * (t - 0.5f) * 1.2f, base.g + (light.g - base.g) * (t - 0.5f) * 1.2f,
                    base.b + (light.b - base.b) * (t - 0.5f) * 1.2f};
            // Granules: dark specks and bright flecks.
            const float g = wrapHash(x, y, 21);
            if (g < 0.10f) col = {col.r * 0.72f + dark.r * 0.1f, col.g * 0.72f + dark.g * 0.1f, col.b * 0.72f + dark.b * 0.1f};
            else if (g > 0.95f) col = {col.r * 1.12f, col.g * 1.1f, col.b * 1.06f};
            if (wrapHash(x / 2, y / 2, 33) < 0.05f) col = {col.r * 0.8f, col.g * 0.78f, col.b * 0.76f};
            auto ch = [](float f) { return static_cast<uint32_t>(Clamp01(f) * 255.0f + 0.5f); };
            img.pixels[static_cast<size_t>(y * N + x)] = ch(col.r) | (ch(col.g) << 8) | (ch(col.b) << 16) | 0xFF000000u;
        }
    img.version = 1;
    return img;
}

UiImage MakeEnvelope()
{
    Canvas c(48, 34);
    const Col paper = Hex(0xFFF3DA);
    c.Fill([](float x, float y) { return Box(x, y, 24.0f, 17.0f, 22.0f, 15.0f, 2.0f); }, paper);
    // Back-flap shading: lower V a touch darker.
    c.Fill([](float x, float y) {
        const float v[3][2] = {{2.0f, 32.0f}, {24.0f, 17.0f}, {46.0f, 32.0f}};
        return Poly(x, y, v, 3);
    }, Hex(0xF2DDB4), 0.9f);
    c.Fill([](float x, float y) {
        const float v[3][2] = {{2.0f, 2.5f}, {46.0f, 2.5f}, {24.0f, 21.0f}};
        return Poly(x, y, v, 3);
    }, Hex(0xFAE8C6));
    c.Stroke([](float x, float y) { return Box(x, y, 24.0f, 17.0f, 22.0f, 15.0f, 2.0f); }, kInk, 1.2f);
    c.Stroke([](float x, float y) { return Segment(x, y, 2.5f, 3.0f, 24.0f, 21.0f, 0.0f); }, kInk, 1.0f);
    c.Stroke([](float x, float y) { return Segment(x, y, 45.5f, 3.0f, 24.0f, 21.0f, 0.0f); }, kInk, 1.0f);
    // Wax seal with a heart.
    c.Fill([](float x, float y) {
        const float a = std::atan2(y - 20.0f, x - 24.0f);
        return Circle(x, y, 24.0f, 20.0f, 5.6f + 0.5f * std::sin(a * 7.0f));
    }, Hex(0xC8443A));
    c.Fill([](float x, float y) { return Heart(x, y, 24.0f, 19.5f, 2.6f); }, Hex(0xF07A6A));
    c.Fill([](float x, float y) { return Circle(x, y, 22.0f, 17.5f, 1.0f); }, Hex(0xFFB0A0), 0.8f);
    return c.ToImage();
}

// ---- Heartstone icons: a pixel-art heart gem (16x16 grid, nearest-scaled) ----
const uint32_t kStoneColors[7] = {0xFFB347, 0xF0787A, 0x7FE3F0, 0x7BD66B, 0xFF7A3A, 0xB58CFF, 0xBFE6FF};

void PaintStone(uint32_t* rgba, int size, int index)
{
    constexpr int N = 16;
    const Col base = Hex(kStoneColors[index]);
    uint32_t grid[N * N] = {};
    bool inside[N * N] = {};
    for (int y = 0; y < N; ++y)
        for (int x = 0; x < N; ++x)
        {
            const float fx = static_cast<float>(x) + 0.5f, fy = static_cast<float>(y) + 0.5f;
            float d = Heart(fx, fy, 8.0f, 7.2f, 6.4f);
            if (index == 0) d = std::max(d, (fx - 9.5f) + (fy - 3.0f) * 0.35f); // the shard: a broken half
            inside[y * N + x] = d < 0.0f;
        }
    auto pack = [](Col c, float a) {
        auto ch = [](float f) { return static_cast<uint32_t>(Clamp01(f) * 255.0f + 0.5f); };
        return ch(c.r) | (ch(c.g) << 8) | (ch(c.b) << 16) | (ch(a) << 24);
    };
    for (int y = 0; y < N; ++y)
        for (int x = 0; x < N; ++x)
        {
            const int i = y * N + x;
            if (inside[i])
            {
                // Facet shading: light top-left, deep bottom-right, a bright inner core.
                float k = 1.15f - 0.045f * static_cast<float>(x + y);
                const float core = std::hypot(static_cast<float>(x) - 7.0f, static_cast<float>(y) - 7.5f);
                k += core < 2.5f ? 0.35f : 0.0f;
                Col c{base.r * k, base.g * k, base.b * k};
                if ((x == 4 && y == 4) || (x == 5 && y == 4) || (x == 4 && y == 5)) c = {1.0f, 1.0f, 0.97f};
                grid[i] = pack(c, 1.0f);
            }
            else
            {
                bool edge = false;
                const int dx[4] = {0, -1, 1, 0}, dy[4] = {-1, 0, 0, 1};
                for (int d = 0; d < 4; ++d)
                {
                    const int nx = x + dx[d], ny = y + dy[d];
                    if (nx >= 0 && ny >= 0 && nx < N && ny < N && inside[ny * N + nx]) edge = true;
                }
                if (edge) grid[i] = pack({base.r * 0.3f, base.g * 0.22f, base.b * 0.3f}, 1.0f);
                else
                {
                    // soft halo
                    const float hd = Heart(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f, 8.0f, 7.2f, 6.4f);
                    if (hd < 2.2f) grid[i] = pack(base, 0.28f * (1.0f - hd / 2.2f));
                }
            }
        }
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x)
            rgba[y * size + x] = grid[std::min(N - 1, y * N / size) * N + std::min(N - 1, x * N / size)];
}
template <int I> void PaintStoneT(uint32_t* rgba, int size) { PaintStone(rgba, size, I); }
} // namespace

const UiImage* DoodleImage(Doodle d)
{
    static std::vector<UiImage> cache;
    if (cache.empty())
        for (int i = 0; i < static_cast<int>(Doodle::Count); ++i) cache.push_back(MakeDoodle(static_cast<Doodle>(i)));
    const int i = std::min(static_cast<int>(d), static_cast<int>(Doodle::Count) - 1);
    return &cache[static_cast<size_t>(i)];
}

const UiImage* CorkImage()
{
    static UiImage img = MakeCork();
    return &img;
}

const UiImage* StampImage(Stamp s)
{
    static UiImage taken = MakeStamp("TAKEN", 5), done = MakeStamp("DONE", 9), fresh = MakeStamp("NEW", 13);
    return s == Stamp::Taken ? &taken : s == Stamp::Done ? &done : &fresh;
}

const UiImage* EnvelopeImage()
{
    static UiImage img = MakeEnvelope();
    return &img;
}

IconPaintFn HeartstoneIcon(int index)
{
    static const IconPaintFn fns[7] = {&PaintStoneT<0>, &PaintStoneT<1>, &PaintStoneT<2>, &PaintStoneT<3>,
                                       &PaintStoneT<4>, &PaintStoneT<5>, &PaintStoneT<6>};
    return fns[std::clamp(index, 0, 6)];
}

uint32_t HeartstoneColor(int index) { return kStoneColors[std::clamp(index, 0, 6)]; }
} // namespace quest
