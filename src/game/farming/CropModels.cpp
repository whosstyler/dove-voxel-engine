#include "game/farming/CropModels.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>

#include "game/farming/FarmData.h"

namespace Farm
{
namespace
{
constexpr float kPi = 3.14159265f;
constexpr uint32_t kSoil = 0x5B3E26, kWood = 0x7A5230, kBark = 0x6E4A2C;

Vec3 Polar(float ang, float r, float y) { return Vec3(std::sin(ang) * r, y, std::cos(ang) * r); }
Vec3 Dir(float yaw, float pitch) { return Vec3(std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch)); }
} // namespace

// ------------------------------------------------------------------------------------------ ModelBuilder
float ModelBuilder::Rand()
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return static_cast<float>(rng & 0xFFFFFF) / 16777216.0f;
}

uint32_t ModelBuilder::Col(uint32_t rgb, float shade, float jitter)
{
    float r = static_cast<float>((rgb >> 16) & 255) / 255.0f, g = static_cast<float>((rgb >> 8) & 255) / 255.0f,
          bl = static_cast<float>(rgb & 255) / 255.0f;
    if (withered)
    {
        const float lum = 0.3f * r + 0.59f * g + 0.11f * bl;
        r = Lerp(r, 0.50f + lum * 0.26f, 0.82f);
        g = Lerp(g, 0.38f + lum * 0.20f, 0.82f);
        bl = Lerp(bl, 0.20f + lum * 0.10f, 0.82f);
        shade *= 0.92f;
    }
    const float f = shade * (1.0f + (Rand() * 2.0f - 1.0f) * jitter);
    return PackColor(r * f, g * f, bl * f);
}

ModelBox& ModelBuilder::Box(const Vec3& c, const Vec3& e0, const Vec3& e1, const Vec3& e2, uint32_t col, bool fine,
                            bool fruit, uint8_t flags, uint8_t emissive)
{
    ModelBox m;
    m.c[0] = c.x, m.c[1] = c.y, m.c[2] = c.z;
    m.e0[0] = e0.x, m.e0[1] = e0.y, m.e0[2] = e0.z;
    m.e1[0] = e1.x, m.e1[1] = e1.y, m.e1[2] = e1.z;
    m.e2[0] = e2.x, m.e2[1] = e2.y, m.e2[2] = e2.z;
    m.color = col;
    m.flags = flags;
    m.emissive = emissive;
    m.fine = fine;
    m.fruit = fruit;
    boxes.push_back(m);
    return boxes.back();
}

ModelBox& ModelBuilder::Cube(const Vec3& c, const Vec3& size, float yaw, uint32_t col, bool fine, bool fruit, uint8_t flags,
                             uint8_t emissive)
{
    const float cs = std::cos(yaw), sn = std::sin(yaw);
    return Box(c, Vec3(cs * size.x, 0, -sn * size.x), Vec3(0, size.y, 0), Vec3(sn * size.z, 0, cs * size.z), col, fine, fruit,
               flags, emissive);
}

ModelBox& ModelBuilder::Stem(const Vec3& a, const Vec3& b, float th, uint32_t col, bool fine, bool fruit)
{
    const Vec3 d = b - a;
    const float len = std::max(Length(d), 0.001f);
    const Vec3 dir = d / len;
    const Vec3 up = std::fabs(dir.y) > 0.95f ? Vec3(1, 0, 0) : Vec3(0, 1, 0);
    const Vec3 u = Normalize(Cross(dir, up));
    const Vec3 v = Cross(dir, u);
    return Box((a + b) * 0.5f, u * th, d, v * th, col, fine, fruit);
}

void ModelBuilder::Leaf(const Vec3& base, float yaw, float pitch, float len, float width, uint32_t col, bool fine,
                        float droop, float thickness)
{
    const Vec3 side(std::cos(yaw), 0, -std::sin(yaw));
    auto seg = [&](const Vec3& s, float p, float l, float w) {
        const Vec3 dir = Dir(yaw, p);
        const Vec3 n = Normalize(Cross(dir, side));
        Box(s + dir * (l * 0.5f), dir * l, n * thickness, side * w, col, fine);
        return s + dir * l;
    };
    if (droop <= 0.001f)
        seg(base, pitch, len, width);
    else
    {
        const Vec3 mid = seg(base, pitch, len * 0.6f, width);
        seg(mid, pitch - droop, len * 0.4f, width * 0.7f);
    }
}

void ModelBuilder::Blob(const Vec3& c, float r, uint32_t col, bool fine, bool fruit)
{
    Cube(c, Vec3(r * 1.9f, r * 1.7f, r * 1.9f), Rand() * 0.4f, col, fine, fruit);
    Cube(c + Vec3(0, r * 0.05f, 0), Vec3(r * 1.7f, r * 1.8f, r * 1.7f), kPi * 0.25f + Rand() * 0.3f, col, fine, fruit);
}

void ModelBuilder::Finish(CropModel& out)
{
    std::stable_partition(boxes.begin(), boxes.end(), [](const ModelBox& m) { return !m.fine; });
    out.coarseCount = 0;
    for (const ModelBox& m : boxes)
        if (!m.fine) ++out.coarseCount;
    float top = 0.05f, rad = 0.15f;
    for (const ModelBox& m : boxes)
    {
        top = std::max(top, m.c[1] + 0.5f * (std::fabs(m.e0[1]) + std::fabs(m.e1[1]) + std::fabs(m.e2[1])));
        const float rx = std::fabs(m.c[0]) + 0.5f * (std::fabs(m.e0[0]) + std::fabs(m.e1[0]) + std::fabs(m.e2[0]));
        const float rz = std::fabs(m.c[2]) + 0.5f * (std::fabs(m.e0[2]) + std::fabs(m.e1[2]) + std::fabs(m.e2[2]));
        rad = std::max(rad, std::max(rx, rz));
    }
    out.height = top;
    out.radius = std::min(rad, 0.6f);
    out.boxes = std::move(boxes);
}

// ------------------------------------------------------------------------------------------ crop recipes
namespace
{
struct Ctx
{
    ModelBuilder& b;
    const CropDef& c;
    int s;
    uint32_t L(float shade = 1.0f, float jit = 0.06f) { return b.Col(c.leaf, shade, jit); }
    uint32_t L2(float shade = 1.0f, float jit = 0.06f) { return b.Col(c.leaf2, shade, jit); }
    uint32_t F(float shade = 1.0f, float jit = 0.05f) { return b.Col(c.fruit, shade, jit); }
    uint32_t F2(float shade = 1.0f, float jit = 0.05f) { return b.Col(c.fruit2, shade, jit); }
    uint32_t FL(float shade = 1.0f, float jit = 0.04f) { return b.Col(c.flower, shade, jit); }
};

void Sprout(Ctx& x)
{
    ModelBuilder& b = x.b;
    b.Cube(Vec3(0, 0.02f, 0), Vec3(0.40f, 0.04f, 0.38f), b.Rand() * 3.0f, b.Col(kSoil, 0.85f, 0.04f));
    b.Stem(Vec3(0, 0.03f, 0), Vec3(0.01f, 0.13f, 0), 0.025f, x.L());
    b.Leaf(Vec3(0, 0.12f, 0), 0.4f, 0.55f, 0.1f, 0.06f, x.L2(1.1f));
    b.Leaf(Vec3(0, 0.12f, 0), 0.4f + kPi, 0.5f, 0.1f, 0.06f, x.L2(1.0f));
}

void Rosette(Ctx& x)
{
    ModelBuilder& b = x.b;
    const bool kale = x.c.variant == 1;
    const int n = 4 + 2 * x.s;
    const float lenMax = 0.11f + 0.05f * static_cast<float>(x.s);
    for (int i = 0; i < n; ++i)
    {
        const float t = (static_cast<float>(i) + 0.5f) / static_cast<float>(n);
        const float yaw = static_cast<float>(i) * 2.39996f;
        const float pitch = (kale ? 1.3f : 1.15f) - 0.78f * t;
        const float len = lenMax * (0.5f + 0.5f * t);
        const float wid = len * (kale ? 0.6f : 0.85f);
        const Vec3 base = Polar(yaw, 0.015f + 0.03f * t, 0.03f);
        b.Leaf(base, yaw, pitch, len, wid, t < 0.5f ? x.L2(0.95f + 0.2f * (1.0f - t)) : x.L(0.95f + 0.2f * (1.0f - t)), false,
               t > 0.45f ? 0.5f : 0.0f);
        if (kale && x.s >= 3 && (i & 1)) b.Leaf(base + Dir(yaw, pitch) * (len * 0.5f), yaw + 0.9f, pitch - 0.2f, len * 0.4f, wid * 0.7f, x.L(1.1f), true);
    }
    if (x.s >= 4)
    {
        if (!kale) b.Blob(Vec3(0, 0.1f, 0), 0.085f, x.F(1.08f));
        else
            for (int i = 0; i < 4; ++i)
                b.Leaf(Polar(i * 1.6f, 0.02f, 0.05f), i * 1.6f, 1.3f, 0.2f, 0.09f, x.L2(1.1f), true, 0.7f);
    }
}

void RootCrop(Ctx& x)
{
    ModelBuilder& b = x.b;
    const int v = x.c.variant;
    const int nf = 2 + x.s;
    const float g = 0.12f + 0.075f * static_cast<float>(x.s);
    if (v == 2 && x.s >= 3) b.Cube(Vec3(0, 0.025f, 0), Vec3(0.36f, 0.06f, 0.32f), b.Rand() * 3.0f, b.Col(kSoil, 0.95f, 0.04f));
    for (int i = 0; i < nf; ++i)
    {
        const float ang = static_cast<float>(i) * 2.4f + b.Rand() * 0.3f;
        const float p = 1.0f + b.Rand(-0.2f, 0.15f);
        const Vec3 a(0, 0.03f, 0);
        const float len = g * (v == 0 ? 1.15f : v == 2 ? 0.95f : 1.0f) * b.Rand(0.85f, 1.1f);
        const Vec3 tip = a + Dir(ang, p) * len;
        const Vec3 mid = a + Dir(ang, p) * (len * 0.55f);
        b.Stem(a, tip, v == 0 ? 0.014f : 0.02f, x.L(0.95f));
        if (v == 0)
        {
            for (int k = -1; k <= 1; ++k) b.Leaf(tip, ang + static_cast<float>(k) * 0.7f, p - 0.15f, 0.09f, 0.045f, x.L2(1.05f), true, 0.2f);
            b.Leaf(mid, ang + 1.3f, p - 0.1f, 0.08f, 0.04f, x.L2(), true);
            b.Leaf(mid, ang - 1.3f, p - 0.1f, 0.08f, 0.04f, x.L2(), true);
        }
        else if (v == 2)
        {
            b.Leaf(mid, ang + 0.9f, p - 0.1f, 0.13f, 0.09f, x.L2(), false, 0.3f);
            b.Leaf(mid, ang - 0.9f, p - 0.1f, 0.13f, 0.09f, x.L(), false, 0.3f);
            b.Leaf(tip, ang, p - 0.2f, 0.14f, 0.1f, x.L2(1.05f), false, 0.4f);
            if (x.s == 3) b.Cube(tip + Vec3(0, 0.03f, 0), Vec3(0.04f, 0.04f, 0.04f), ang, b.Col(0xF4F0FF), true);
        }
        else
            b.Leaf(mid, ang, p * 0.55f, 0.1f + 0.03f * static_cast<float>(x.s), 0.07f + 0.015f * static_cast<float>(x.s), x.L2(1.0f), false, 0.55f);
    }
    if (x.s >= 3)
    {
        const float cs = x.s == 3 ? 0.65f : 1.0f;
        switch (v)
        {
        case 0:
            b.Cube(Vec3(0, 0.015f, 0), Vec3(0.09f + 0.06f * cs, 0.05f, 0.09f + 0.06f * cs), b.Rand() * 3, x.F(), false, true);
            b.Cube(Vec3(0, 0.04f, 0), Vec3(0.05f * cs + 0.03f, 0.02f, 0.05f * cs + 0.03f), b.Rand() * 3, x.F2(1.0f), false, true);
            break;
        case 1:
            b.Blob(Vec3(0, 0.045f * cs + 0.01f, 0), 0.055f + 0.025f * cs, x.F(), false, true);
            b.Cube(Vec3(0, 0.012f, 0), Vec3(0.05f, 0.03f, 0.05f), 0, x.F2(0.95f), false, true);
            break;
        case 2:
            if (x.s == 4)
                for (int k = 0; k < 3; ++k)
                    b.Cube(Polar(k * 2.1f + 0.4f, 0.12f, 0.04f), Vec3(0.11f, 0.07f, 0.08f), k * 1.3f, x.F(0.95f + 0.1f * static_cast<float>(k)), false, true);
            break;
        default:
            b.Blob(Vec3(0, 0.06f * cs + 0.01f, 0), 0.06f + 0.03f * cs, x.F(), false, true);
            b.Cube(Vec3(0, 0.1f * cs + 0.04f, 0), Vec3(0.09f + 0.05f * cs, 0.03f, 0.09f + 0.05f * cs), 0.3f, x.F2(), false, true);
            break;
        }
    }
}

struct BushP
{
    float H, R;
    int blobs, nFruit;
    float fw, fh;
    bool hang;
};
const BushP kBush[6] = {
    {0.22f, 0.20f, 4, 6, 0.06f, 0.06f, false},   // strawberry
    {0.55f, 0.28f, 6, 16, 0.055f, 0.055f, false}, // blueberry
    {0.50f, 0.24f, 5, 6, 0.045f, 0.13f, true},    // chili
    {0.60f, 0.26f, 5, 3, 0.09f, 0.17f, true},     // eggplant
    {0.16f, 0.28f, 6, 12, 0.05f, 0.05f, false},   // cranberry
    {0.45f, 0.26f, 6, 14, 0.055f, 0.055f, false}, // snowberry
};

void BushCrop(Ctx& x)
{
    ModelBuilder& b = x.b;
    const BushP& p = kBush[std::min(5, x.c.variant)];
    const float gf = std::array<float, 5>{0.0f, 0.45f, 0.7f, 0.95f, 1.0f}[x.s];
    const int nb = std::max(2, static_cast<int>(static_cast<float>(p.blobs) * gf + 0.5f));
    for (int i = 0; i < nb; ++i)
    {
        const float ang = static_cast<float>(i) * 2.4f;
        const float rr = i == 0 ? 0.0f : p.R * gf * 0.55f * b.Rand(0.6f, 1.0f);
        const float br = p.R * 0.55f * gf * b.Rand(0.85f, 1.1f);
        const float y = br * 0.8f + static_cast<float>(i % 3) * p.H * gf * 0.22f;
        b.Blob(Polar(ang, rr, y), br, (i & 1) ? x.L2(1.0f) : x.L(1.0f));
    }
    if (x.s < 3) return;
    const int n = p.nFruit;
    if (x.s == 3)
    {
        for (int k = 0; k < n / 2; ++k)
        {
            const float ang = b.Rand() * 2.0f * kPi;
            b.Cube(Polar(ang, p.R * gf * b.Rand(0.45f, 0.95f), p.H * gf * b.Rand(0.3f, 0.85f)), Vec3(0.04f, 0.04f, 0.04f), ang, x.FL(1.05f), true);
        }
        for (int k = 0; k < n / 2; ++k)
        {
            const float ang = b.Rand() * 2.0f * kPi;
            const float rad = p.R * gf * b.Rand(0.5f, 0.9f);
            b.Cube(Polar(ang, rad, p.H * gf * b.Rand(0.2f, 0.6f)), Vec3(p.fw * 0.7f, p.fh * 0.7f, p.fw * 0.7f), ang, b.Col(0x86B85A, 1.0f, 0.08f), false, true);
        }
        return;
    }
    const uint8_t glow = x.c.variant == 5 ? 40 : 0;
    for (int k = 0; k < n; ++k)
    {
        const float ang = b.Rand() * 2.0f * kPi;
        const float rad = p.R * gf * b.Rand(0.5f, 0.95f);
        float y = p.hang ? p.H * b.Rand(0.22f, 0.5f) : p.H * b.Rand(0.15f, 0.75f);
        if (x.c.variant == 0 || x.c.variant == 4) y = b.Rand(0.04f, 0.13f);
        const Vec3 pos = Polar(ang, rad, y);
        const uint32_t col = k % 3 == 0 ? x.F2(1.0f) : x.F(1.0f);
        if (x.c.variant == 0) // strawberry: broad top, narrow tip
        {
            b.Cube(pos, Vec3(p.fw, p.fh * 0.6f, p.fw), ang, col, false, true);
            b.Cube(pos - Vec3(0, p.fh * 0.45f, 0), Vec3(p.fw * 0.55f, p.fh * 0.45f, p.fw * 0.55f), ang, col, false, true);
            b.Cube(pos + Vec3(0, p.fh * 0.38f, 0), Vec3(p.fw * 0.8f, 0.02f, p.fw * 0.8f), ang, x.L(1.1f), true);
        }
        else if (p.hang)
        {
            b.Cube(pos, Vec3(p.fw, p.fh, p.fw), ang, col, false, true);
            if (x.c.variant == 3) b.Cube(pos + Vec3(0, p.fh * 0.5f, 0), Vec3(p.fw * 0.8f, 0.03f, p.fw * 0.8f), ang, x.L(0.9f), true);
            else b.Cube(pos + Vec3(0, p.fh * 0.5f, 0), Vec3(p.fw * 1.3f, 0.025f, p.fw * 1.3f), ang, x.L(0.9f), true);
            if (x.c.variant == 3) b.Cube(pos - Vec3(0, p.fh * 0.3f, 0), Vec3(p.fw * 1.2f, p.fh * 0.5f, p.fw * 1.2f), ang, x.F(1.05f), false, true);
        }
        else
            b.Cube(pos, Vec3(p.fw, p.fh, p.fw), ang + 0.4f, col, false, true, glow ? static_cast<uint8_t>(BOX_EMISSIVE) : uint8_t(0), glow);
    }
}

void TomatoCrop(Ctx& x)
{
    ModelBuilder& b = x.b;
    const float H = std::array<float, 5>{0.0f, 0.3f, 0.55f, 0.8f, 0.95f}[x.s];
    b.Stem(Vec3(0, 0, 0), Vec3(0, H, 0), 0.035f, b.Col(kWood));
    const int nb = x.s * 2;
    for (int i = 0; i < nb; ++i)
    {
        const float y = 0.08f + (H - 0.1f) * (static_cast<float>(i) + 0.5f) / static_cast<float>(nb);
        const float side = (i & 1) ? 0.08f : -0.08f;
        b.Blob(Vec3(side, y, static_cast<float>(i % 3 - 1) * 0.05f), 0.085f + 0.012f * static_cast<float>(x.s), (i & 1) ? x.L2() : x.L());
        b.Leaf(Vec3(0, y, 0), static_cast<float>(i) * 2.2f, 0.4f, 0.16f, 0.1f, x.L2(1.1f), true, 0.5f);
    }
    if (x.s == 3)
    {
        for (int k = 0; k < 4; ++k)
            b.Cube(Polar(k * 1.7f, 0.13f, 0.2f + 0.15f * static_cast<float>(k)), Vec3(0.04f, 0.04f, 0.04f), 0, x.FL(1.1f), true);
        for (int k = 0; k < 3; ++k)
            b.Cube(Polar(k * 2.3f + 0.5f, 0.14f, 0.18f + 0.18f * static_cast<float>(k)), Vec3(0.07f, 0.07f, 0.07f), k * 0.7f, b.Col(0x7DB24E, 1.0f, 0.08f), false, true);
    }
    else if (x.s == 4)
    {
        for (int k = 0; k < 6; ++k)
        {
            const Vec3 p = Polar(k * 2.1f + 0.3f, 0.14f, 0.16f + 0.115f * static_cast<float>(k));
            b.Cube(p, Vec3(0.105f, 0.095f, 0.105f), k * 0.7f, k % 3 == 0 ? x.F2(1.0f) : x.F(1.0f), false, true);
            b.Cube(p + Vec3(0, 0.05f, 0), Vec3(0.07f, 0.02f, 0.07f), k * 0.9f, x.L(0.9f), true);
        }
    }
}

void CornCrop(Ctx& x)
{
    ModelBuilder& b = x.b;
    const float H = std::array<float, 5>{0.0f, 0.3f, 0.7f, 1.1f, 1.5f}[x.s];
    const Vec3 sp[2] = {Vec3(0.12f, 0, -0.08f), Vec3(-0.12f, 0, 0.09f)};
    for (int k = 0; k < 2; ++k)
    {
        const float hk = H * (k ? 0.88f : 1.0f);
        b.Stem(sp[k], sp[k] + Vec3(0, hk, 0), 0.06f, x.L(0.95f));
        const int nl = 2 + x.s * 2;
        for (int i = 0; i < nl; ++i)
        {
            const float f = (static_cast<float>(i) + 1.0f) / static_cast<float>(nl + 1);
            const float yaw = static_cast<float>(i) * 2.9f + static_cast<float>(k) * 1.7f;
            b.Leaf(sp[k] + Vec3(0, hk * (0.1f + 0.8f * f), 0), yaw, 0.65f - 0.4f * f, 0.2f + 0.2f * (1.0f - f) + 0.05f * static_cast<float>(x.s), 0.1f, (i & 1) ? x.L2() : x.L(), false, 0.7f);
        }
        if (x.s >= 3) // tassel
            for (int t = -1; t <= 1; ++t)
                b.Stem(sp[k] + Vec3(0, hk, 0), sp[k] + Vec3(0, hk, 0) + Dir(static_cast<float>(t) * 1.3f + 0.5f, 1.0f) * 0.2f, 0.018f, x.b.Col(x.c.flower), true);
        if (x.s >= 4)
            for (int e = 0; e < 1 + k; ++e)
            {
                const float ang = 1.2f + static_cast<float>(e) * 2.9f + static_cast<float>(k);
                const Vec3 a = sp[k] + Polar(ang, 0.05f, hk * (0.5f + 0.1f * static_cast<float>(e)));
                const Vec3 bb = a + Polar(ang, 0.05f, 0.0f) + Vec3(0, 0.17f, 0);
                b.Stem(a, a + (bb - a) * 0.7f, 0.085f, x.L2(0.9f));
                b.Stem(a + (bb - a) * 0.7f, bb, 0.07f, x.F(1.0f), false, true);
                b.Stem(a + (bb - a) * 0.95f, bb + (bb - a) * 0.08f, 0.04f, x.F2(1.05f), true, true);
            }
    }
}

void WheatCrop(Ctx& x)
{
    ModelBuilder& b = x.b;
    const int n = std::array<int, 5>{0, 6, 10, 14, 18}[x.s];
    const float H = std::array<float, 5>{0.0f, 0.2f, 0.45f, 0.75f, 1.0f}[x.s];
    b.Cube(Vec3(0, 0.02f, 0), Vec3(0.4f, 0.04f, 0.38f), b.Rand() * 3.0f, b.Col(kSoil, 0.85f, 0.04f));
    for (int i = 0; i < n; ++i)
    {
        const float ang = static_cast<float>(i) * 2.4f;
        const float rad = 0.04f + 0.34f * std::sqrt((static_cast<float>(i) + 0.5f) / static_cast<float>(n));
        const Vec3 base = Polar(ang, rad, 0.02f);
        const float h = H * b.Rand(0.85f, 1.12f);
        const Vec3 top = base + Vec3(b.Rand(-0.04f, 0.04f), h, b.Rand(-0.04f, 0.04f));
        const uint32_t stemCol = x.s >= 4 ? b.Col(x.c.leaf2, 1.05f) : x.L(1.0f);
        b.Stem(base, top, 0.022f, stemCol);
        if (x.s <= 2)
            b.Leaf(base + Vec3(0, h * 0.4f, 0), ang, 1.1f, 0.12f + 0.1f * static_cast<float>(x.s), 0.035f, x.L2(1.0f), true, 0.5f);
        else
        {
            b.Leaf(base + Vec3(0, h * 0.35f, 0), ang + 0.5f, 0.9f, 0.2f, 0.035f, x.L2(1.0f), true, 0.6f);
            const uint32_t earCol = x.s == 3 ? b.Col(x.c.leaf2, 1.0f, 0.05f) : x.F(1.0f);
            b.Cube(top + Vec3(0, 0.07f, 0), Vec3(0.05f, 0.16f, 0.05f), ang, earCol, false, true);
            if (x.s >= 4)
            {
                b.Stem(top + Vec3(0.01f, 0.12f, 0), top + Vec3(0.02f, 0.26f, 0.01f), 0.01f, x.F2(1.0f), true, true);
                b.Stem(top + Vec3(-0.01f, 0.12f, 0), top + Vec3(-0.03f, 0.25f, -0.01f), 0.01f, x.F2(0.95f), true, true);
            }
        }
    }
}

void SunflowerCrop(Ctx& x)
{
    ModelBuilder& b = x.b;
    const float H = std::array<float, 5>{0.0f, 0.35f, 0.8f, 1.3f, 1.6f}[x.s];
    const float th = x.s >= 3 ? 0.07f : 0.05f;
    b.Stem(Vec3(0, 0, 0), Vec3(0, H, 0), th, x.L(0.95f));
    for (int i = 0; i < 2 * x.s; ++i)
    {
        const float f = (static_cast<float>(i) + 1.0f) / static_cast<float>(2 * x.s + 1);
        b.Leaf(Vec3(0, H * (0.12f + 0.7f * f), 0), static_cast<float>(i) * 2.5f, 0.45f, 0.14f + 0.07f * static_cast<float>(x.s) * (1.0f - 0.5f * f), 0.12f + 0.04f * static_cast<float>(x.s), (i & 1) ? x.L2() : x.L(), false, 0.7f);
    }
    if (x.s == 3)
    {
        b.Cube(Vec3(0.02f, H + 0.05f, 0), Vec3(0.14f, 0.12f, 0.14f), 0.3f, x.L(0.9f));
        for (int i = 0; i < 4; ++i) b.Leaf(Vec3(0.02f, H + 0.08f, 0), i * 1.57f, 0.7f, 0.1f, 0.05f, x.L2(1.1f), true);
        b.Cube(Vec3(0.02f, H + 0.12f, 0), Vec3(0.06f, 0.05f, 0.06f), 0, x.FL(1.0f), true);
    }
    else if (x.s == 4)
    {
        const Vec3 n = Normalize(Vec3(0.92f, 0.36f, 0.0f));
        const Vec3 u = Normalize(Cross(n, Vec3(0, 1, 0)));
        const Vec3 v = Cross(n, u);
        const Vec3 c = Vec3(0.06f, H + 0.05f, 0);
        b.Box(c, u * 0.3f, n * 0.07f, v * 0.3f, x.F2(1.0f), false, true);
        b.Box(c + n * 0.015f, u * 0.2f, n * 0.07f, v * 0.2f, x.F2(0.7f), false, true);
        b.Box(c - n * 0.045f, u * 0.14f, n * 0.05f, v * 0.14f, b.Col(x.c.leaf, 0.9f), false);
        for (int k = 0; k < 12; ++k)
        {
            const float a = static_cast<float>(k) * kPi / 6.0f;
            const Vec3 d = u * std::cos(a) + v * std::sin(a);
            const Vec3 t = Cross(n, d);
            b.Box(c + d * 0.2f, d * 0.14f, n * 0.025f, t * 0.085f, x.F(k % 2 ? 1.0f : 0.92f), false, true);
        }
        for (int k = 0; k < 12; ++k)
        {
            const float a = (static_cast<float>(k) + 0.5f) * kPi / 6.0f;
            const Vec3 d = u * std::cos(a) + v * std::sin(a);
            const Vec3 t = Cross(n, d);
            b.Box(c + d * 0.17f + n * 0.012f, d * 0.1f, n * 0.02f, t * 0.07f, x.FL(1.0f), true, true);
        }
    }
}

void GourdCrop(Ctx& x)
{
    ModelBuilder& b = x.b;
    const float gs = std::array<float, 5>{0.0f, 0.4f, 0.7f, 1.0f, 1.0f}[x.s];
    const int nv = 2 + (x.s >= 2) + (x.s >= 3);
    b.Cube(Vec3(0, 0.02f, 0), Vec3(0.2f, 0.04f, 0.2f), b.Rand() * 3, b.Col(kSoil, 0.85f, 0.04f));
    for (int i = 0; i < nv; ++i)
    {
        const float ang = static_cast<float>(i) * (2.0f * kPi / static_cast<float>(nv)) + 0.6f;
        const Vec3 p0(0, 0.04f, 0);
        const Vec3 p1 = Polar(ang, 0.28f * gs, 0.035f);
        const Vec3 p2 = Polar(ang + 0.5f, 0.46f * gs, 0.035f);
        b.Stem(p0, p1, 0.026f, x.L(0.9f));
        b.Stem(p1, p2, 0.022f, x.L(0.9f));
        const float lw = 0.15f + 0.07f * gs;
        b.Leaf(p1 + Vec3(0, 0.02f, 0), ang + 1.2f, 0.25f, lw * 1.3f, lw, x.L2(1.0f), false, 0.4f);
        b.Leaf(p2 + Vec3(0, 0.02f, 0), ang - 0.8f, 0.25f, lw * 1.3f, lw, x.L(1.0f), false, 0.4f);
        b.Leaf(p0 + Vec3(0, 0.1f, 0), ang + 2.4f, 0.7f, lw * 1.2f, lw * 0.9f, x.L2(1.05f), false, 0.7f);
        if (x.s == 3 && i < 2) b.Cube(p2 + Vec3(0, 0.05f, 0), Vec3(0.06f, 0.07f, 0.06f), ang, x.FL(1.1f), true);
    }
    if (x.s == 3)
    {
        const bool mel = x.c.variant == 1;
        b.Cube(Polar(0.5f, 0.2f, 0.06f), Vec3(mel ? 0.14f : 0.12f, 0.1f, 0.12f), 0.5f, b.Col(mel ? x.c.fruit : 0x8CB65A, 0.9f, 0.05f), false, true);
    }
    else if (x.s == 4)
    {
        const bool mel = x.c.variant == 1;
        const Vec3 c(0.0f, 0.0f, 0.0f);
        const float wx = mel ? 0.44f : 0.36f, wy = mel ? 0.27f : 0.28f, wz = mel ? 0.30f : 0.36f;
        for (int k = 0; k < 3; ++k)
        {
            const bool stripe = k == 1;
            const float grow = stripe ? 0.025f : 0.0f;
            b.Cube(c + Vec3(0, wy * 0.5f + 0.01f, 0), Vec3(wx + grow, wy * (stripe ? 0.97f : 1.0f), wz + grow), 0.5f + static_cast<float>(k) * kPi / 6.0f,
                   stripe ? x.F2(1.0f, 0.02f) : x.F(1.0f, 0.02f), false, true);
        }
        b.Cube(c + Vec3(0, wy * 1.0f + 0.01f, 0), Vec3(wx * 0.55f, 0.02f, wz * 0.55f), 0.5f, x.F(0.85f), false, true);
        if (mel) b.Cube(c + Vec3(wx * 0.5f, wy * 0.45f, 0), Vec3(0.03f, 0.03f, 0.03f), 0.5f, b.Col(0xD8C060), true);
        b.Stem(c + Vec3(0, wy + 0.01f, 0), c + Vec3(0.02f, wy + 0.08f, 0.01f), 0.055f, b.Col(mel ? x.c.leaf : kBark, 0.9f), false, true);
        b.Stem(c + Vec3(0.02f, wy + 0.08f, 0.01f), c + Vec3(0.07f, wy + 0.11f, 0.02f), 0.04f, b.Col(mel ? x.c.leaf : kBark, 1.0f), true, true);
    }
}

void FlowerCrop(Ctx& x)
{
    ModelBuilder& b = x.b;
    const bool lily = x.c.variant == 1;
    const int nc = x.s == 1 ? 1 : x.s == 2 ? 2 : 3;
    const float H = std::array<float, 5>{0.0f, 0.22f, 0.32f, 0.42f, 0.5f}[x.s];
    b.Cube(Vec3(0, 0.02f, 0), Vec3(0.34f, 0.04f, 0.34f), b.Rand() * 3, b.Col(kSoil, 0.85f, 0.04f));
    for (int k = 0; k < nc; ++k)
    {
        const float ang = static_cast<float>(k) * 2.4f + 0.5f;
        const Vec3 base = Polar(ang, k == 0 && nc == 1 ? 0.0f : 0.14f, 0.03f);
        const float h = H * b.Rand(0.85f, 1.1f);
        const Vec3 top = base + Vec3(b.Rand(-0.02f, 0.02f), h, b.Rand(-0.02f, 0.02f));
        b.Stem(base, top, 0.024f, x.L(0.95f));
        for (int l = 0; l < 2; ++l)
            b.Leaf(base, ang + static_cast<float>(l) * kPi + 0.5f, lily ? 0.9f : 1.15f, (lily ? 0.17f : 0.2f) * (0.45f + 0.15f * static_cast<float>(x.s)), 0.06f, l ? x.L2() : x.L(1.05f), false, 0.4f);
        if (x.s == 3)
            b.Cube(top + Vec3(0, 0.03f, 0), Vec3(0.05f, 0.09f, 0.05f), ang, b.Col(lily ? x.c.fruit : x.c.leaf2, 0.95f), false, true,
                   lily ? static_cast<uint8_t>(BOX_EMISSIVE) : uint8_t(0), lily ? uint8_t(50) : uint8_t(0));
        else if (x.s >= 4)
        {
            if (!lily) // tulip cup
            {
                b.Cube(top + Vec3(0, 0.02f, 0), Vec3(0.085f, 0.07f, 0.085f), ang, x.F(0.95f), false, true);
                b.Cube(top + Vec3(0, 0.075f, 0), Vec3(0.12f, 0.07f, 0.12f), ang, x.F(1.0f), false, true);
                b.Cube(top + Vec3(0, 0.1f, 0), Vec3(0.06f, 0.05f, 0.06f), ang + 0.4f, x.F2(1.0f), false, true);
                b.Cube(top + Vec3(0, 0.125f, 0), Vec3(0.025f, 0.03f, 0.025f), ang, x.FL(1.0f), true);
            }
            else // frost lily: a star of glowing petals
            {
                const size_t first = b.boxes.size();
                for (int p = 0; p < 6; ++p)
                    b.Leaf(top, ang + static_cast<float>(p) * kPi / 3.0f, 0.75f, 0.14f, 0.065f, x.F(p % 2 ? 1.0f : 0.9f, 0.02f), false, 0.3f, 0.02f);
                for (size_t i = first; i < b.boxes.size(); ++i)
                {
                    b.boxes[i].flags = BOX_EMISSIVE;
                    b.boxes[i].emissive = 70;
                    b.boxes[i].fruit = true;
                }
                b.Cube(top + Vec3(0, 0.02f, 0), Vec3(0.045f, 0.06f, 0.045f), 0, b.Col(x.c.flower), false, true, BOX_EMISSIVE, 230);
            }
        }
    }
}

void TrellisCrop(Ctx& x)
{
    ModelBuilder& b = x.b;
    const float TH = 1.5f;
    for (int sgn = -1; sgn <= 1; sgn += 2)
        b.Stem(Vec3(0.46f * static_cast<float>(sgn), 0, 0), Vec3(0.46f * static_cast<float>(sgn), TH, 0), 0.06f, b.Col(kWood, 0.95f));
    b.Stem(Vec3(-0.5f, TH, 0), Vec3(0.5f, TH, 0), 0.05f, b.Col(kWood, 1.0f));
    b.Stem(Vec3(-0.46f, TH * 0.6f, 0), Vec3(0.46f, TH * 0.6f, 0), 0.025f, b.Col(kWood, 1.05f), true);
    const float reach = std::array<float, 5>{0.0f, 0.4f, 0.9f, 1.5f, 1.5f}[x.s];
    for (int k = 0; k < 2; ++k)
    {
        const float xs = k ? 0.22f : -0.22f;
        b.Stem(Vec3(xs, 0, 0), Vec3(xs * 1.15f, reach, 0), 0.04f, x.L(0.85f));
        const int nl = 2 + x.s * 3;
        for (int i = 0; i < nl; ++i)
        {
            const float f = (static_cast<float>(i) + 0.5f) / static_cast<float>(nl);
            b.Leaf(Vec3(xs * (1.0f + 0.15f * f), reach * f, 0), static_cast<float>(i) * 1.9f + static_cast<float>(k), 0.5f, 0.16f, 0.14f, (i & 1) ? x.L2() : x.L(), true, 0.5f);
        }
    }
    if (x.s >= 3)
    {
        for (int i = 0; i < 5; ++i)
            b.Blob(Vec3(-0.4f + 0.2f * static_cast<float>(i), TH - 0.06f, 0.0f), 0.13f, (i & 1) ? x.L2() : x.L());
        const int n = 4;
        for (int i = 0; i < n; ++i)
        {
            const float cx = -0.33f + 0.22f * static_cast<float>(i);
            const float z = (i & 1) ? 0.04f : -0.04f;
            const uint32_t col = x.s == 3 ? b.Col(0x9CC060, 1.0f, 0.05f) : x.F(1.0f, 0.04f);
            b.Cube(Vec3(cx, 1.33f, z), Vec3(0.15f, 0.1f, 0.15f), 0.2f * static_cast<float>(i), col, false, true);
            b.Cube(Vec3(cx, 1.24f, z), Vec3(0.12f, 0.1f, 0.12f), 0.5f, x.s == 3 ? col : x.F(0.95f, 0.04f), false, true);
            b.Cube(Vec3(cx, 1.15f, z), Vec3(0.08f, 0.1f, 0.08f), 0.9f, x.s == 3 ? col : x.F2(0.95f, 0.04f), false, true);
            b.Cube(Vec3(cx, 1.08f, z), Vec3(0.04f, 0.06f, 0.04f), 0.3f, x.s == 3 ? col : x.F(0.9f), false, true);
            b.Cube(Vec3(cx - 0.03f, 1.3f, z - 0.05f), Vec3(0.03f, 0.03f, 0.03f), 0, x.s == 3 ? col : x.F2(1.15f), true, true);
        }
    }
}

void TreeCrop(Ctx& x)
{
    ModelBuilder& b = x.b;
    const int v = x.c.variant;
    const uint32_t bark = kBark;
    if (x.s == 0)
    {
        b.Stem(Vec3(0, 0, 0), Vec3(0, 0.38f, 0), 0.045f, b.Col(bark));
        for (int i = 0; i < 4; ++i) b.Leaf(Vec3(0, 0.3f, 0), static_cast<float>(i) * 1.6f, 0.6f, 0.14f, 0.09f, (i & 1) ? x.L2() : x.L(), false, 0.3f);
        return;
    }
    const float trunkH = std::array<float, 5>{0.0f, 0.8f, 1.2f, 1.5f, 1.5f}[x.s];
    const float trunkW = std::array<float, 5>{0.0f, 0.09f, 0.13f, 0.17f, 0.17f}[x.s];
    b.Stem(Vec3(0, 0, 0), Vec3(0, trunkH, 0), trunkW, b.Col(bark, 0.95f));
    b.Cube(Vec3(0, 0.04f, 0), Vec3(trunkW * 1.5f, 0.1f, trunkW * 1.5f), 0.4f, b.Col(bark, 0.85f));
    if (x.s >= 3)
    {
        b.Stem(Vec3(0, trunkH - 0.3f, 0), Vec3(0.35f, trunkH + 0.25f, 0.05f), 0.07f, b.Col(bark, 1.05f));
        b.Stem(Vec3(0, trunkH - 0.2f, 0), Vec3(-0.3f, trunkH + 0.3f, -0.12f), 0.065f, b.Col(bark, 1.0f));
    }
    struct Bl { float x, y, z, r; };
    std::vector<Bl> blobs;
    switch (x.s)
    {
    case 1: blobs = {{0, 1.0f, 0, 0.34f}, {0.15f, 0.8f, 0.1f, 0.22f}, {-0.14f, 0.85f, -0.1f, 0.22f}}; break;
    case 2: blobs = {{0, 1.55f, 0, 0.5f}, {0.3f, 1.25f, 0.1f, 0.34f}, {-0.3f, 1.3f, -0.1f, 0.34f}, {0.05f, 1.15f, -0.3f, 0.3f}}; break;
    default:
        blobs = {{0, 2.05f, 0, 0.62f},     {0.45f, 1.75f, 0.1f, 0.48f},   {-0.45f, 1.8f, -0.1f, 0.5f},  {0.1f, 1.7f, 0.45f, 0.46f},
                 {-0.1f, 1.65f, -0.45f, 0.46f}, {0.35f, 2.2f, -0.3f, 0.4f}, {-0.3f, 2.2f, 0.3f, 0.4f}};
        break;
    }
    const bool blossom = x.s == 3 && v != 0;
    for (size_t i = 0; i < blobs.size(); ++i)
    {
        const Bl& bl = blobs[i];
        uint32_t col = (i & 1) ? x.L2(1.0f, 0.07f) : x.L(1.0f, 0.07f);
        if (blossom) col = b.Col(x.c.flower, 0.95f + 0.1f * static_cast<float>(i & 1), 0.06f);
        b.Blob(Vec3(bl.x, bl.y, bl.z), bl.r, col);
    }
    if (x.s >= 3)
    {
        // leaves peeking out below the blossom / fruit
        if (blossom)
            for (size_t i = 0; i < blobs.size(); i += 2) b.Blob(Vec3(blobs[i].x * 1.1f, blobs[i].y - blobs[i].r * 0.55f, blobs[i].z * 1.1f), blobs[i].r * 0.6f, x.L(0.95f));
        const int nWhite = (x.s == 3 && v == 0) ? 10 : 0;
        for (int k = 0; k < nWhite; ++k)
        {
            const Bl& bl = blobs[static_cast<size_t>(k) % blobs.size()];
            const float a = b.Rand() * 2 * kPi;
            b.Cube(Vec3(bl.x, bl.y, bl.z) + Polar(a, bl.r * 0.95f, b.Rand(-0.3f, 0.5f) * bl.r), Vec3(0.07f, 0.07f, 0.07f), a, b.Col(x.c.flower, 1.0f, 0.03f), true);
        }
        if (x.s == 4)
        {
            for (int k = 0; k < 11; ++k)
            {
                const Bl& bl = blobs[static_cast<size_t>(k) % blobs.size()];
                const float a = b.Rand() * 2 * kPi;
                const Vec3 p = Vec3(bl.x, bl.y, bl.z) + Polar(a, bl.r * 0.92f, -bl.r * b.Rand(0.15f, 0.6f));
                b.Cube(p, Vec3(0.13f, 0.12f, 0.13f), a, k % 4 == 0 ? x.F2(1.0f) : x.F(1.0f), false, true);
                b.Cube(p + Vec3(0, 0.07f, 0), Vec3(0.03f, 0.04f, 0.03f), a, b.Col(bark), true);
            }
        }
    }
}

void Build(ModelBuilder& b, const CropDef& c, int stage)
{
    Ctx x{b, c, stage};
    if (c.kind != ModelKind::Tree && stage == 0)
    {
        Sprout(x);
        return;
    }
    switch (c.kind)
    {
    case ModelKind::Rosette: Rosette(x); break;
    case ModelKind::Root: RootCrop(x); break;
    case ModelKind::Bush: BushCrop(x); break;
    case ModelKind::Tomato: TomatoCrop(x); break;
    case ModelKind::Corn: CornCrop(x); break;
    case ModelKind::Wheat: WheatCrop(x); break;
    case ModelKind::Sunflower: SunflowerCrop(x); break;
    case ModelKind::Gourd: GourdCrop(x); break;
    case ModelKind::Flower: FlowerCrop(x); break;
    case ModelKind::Trellis: TrellisCrop(x); break;
    case ModelKind::Tree: TreeCrop(x); break;
    }
}
} // namespace

const CropModel& GetCropModel(int cropIdx, int stage, bool withered)
{
    static std::map<int, CropModel> cache;
    stage = std::max(0, std::min(CROP_STAGES - 1, stage));
    const std::vector<CropDef>& defs = Crops();
    if (cropIdx < 0 || cropIdx >= static_cast<int>(defs.size())) cropIdx = 0;
    const int key = (cropIdx * CROP_STAGES + stage) * 2 + (withered ? 1 : 0);
    auto it = cache.find(key);
    if (it != cache.end()) return it->second;
    ModelBuilder b(static_cast<uint32_t>(key) + 7u);
    b.withered = withered;
    Build(b, defs[static_cast<size_t>(cropIdx)], stage);
    CropModel m;
    b.Finish(m);
    return cache.emplace(key, std::move(m)).first->second;
}
} // namespace Farm
