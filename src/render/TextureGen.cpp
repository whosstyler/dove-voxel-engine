// Procedural block textures: every TextureId layer is painted on the CPU (value noise, Voronoi cells and small
// palettes, fully deterministic) at BLOCK_TEXTURE_SIZE^2, then uploaded as an immutable sRGB Texture2DArray with a
// full CPU-built mip chain. Mips are averaged in linear space; cutout layers keep their alpha-test coverage.
#include "render/TextureGen.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <mutex>
#include <vector>

#include "core/Log.h"
#include "world/Block.h"

namespace
{
constexpr int S = BLOCK_TEXTURE_SIZE;
constexpr int LAYER_COUNT = static_cast<int>(TextureId::Count);
constexpr int MIP_COUNT = 6; // 32,16,8,4,2,1
static_assert(BLOCK_TEXTURE_SIZE == 32, "mip count assumes 32x32 textures");

// ------------------------------------------------------------------------------------------------ colour helpers
// Colours are sRGB 0..255 floats while painting.
struct Col
{
    float r = 0, g = 0, b = 0;
};
Col C(float r, float g, float b) { return {r, g, b}; }
Col Mix(Col a, Col b, float t) { return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t}; }
Col Scale(Col a, float f) { return {a.r * f, a.g * f, a.b * f}; }
float Clamp01(float v) { return std::min(std::max(v, 0.0f), 1.0f); }
float Smooth(float t) { return t * t * (3.0f - 2.0f * t); }

// Piece-wise linear palette lookup, t in 0..1.
template <size_t N>
Col Ramp(const Col (&pal)[N], float t)
{
    t = Clamp01(t) * (N - 1);
    int i = std::min(static_cast<int>(t), static_cast<int>(N) - 2);
    return Mix(pal[i], pal[i + 1], t - i);
}
// Ramp with t quantised to `steps` flat tones (pixel-art look).
template <size_t N>
Col StepRamp(const Col (&pal)[N], float t, int steps)
{
    float q = std::floor(Clamp01(t) * (steps - 0.001f)) / static_cast<float>(steps - 1);
    return Ramp(pal, q);
}

// ------------------------------------------------------------------------------------------------ noise
uint32_t Hash3(int x, int y, uint32_t seed)
{
    uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u + seed * 2246822519u + 1013904223u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h = (h ^ (h >> 16)) * 2246822519u;
    return h ^ (h >> 13);
}
float Rand01(int x, int y, uint32_t seed) { return static_cast<float>(Hash3(x, y, seed) & 0xFFFFFF) / 16777216.0f; }
int Wrap(int v, int n) { return ((v % n) + n) % n; }

// Value noise on a cx x cy lattice that tiles over the 32x32 texture. (px, py) in texel units.
float VNoise(float px, float py, int cx, int cy, uint32_t seed)
{
    float u = px / S * cx, v = py / S * cy;
    int ix = static_cast<int>(std::floor(u)), iy = static_cast<int>(std::floor(v));
    float fx = Smooth(u - ix), fy = Smooth(v - iy);
    int x0 = Wrap(ix, cx), x1 = Wrap(ix + 1, cx), y0 = Wrap(iy, cy), y1 = Wrap(iy + 1, cy);
    float a = Rand01(x0, y0, seed), b = Rand01(x1, y0, seed), c = Rand01(x0, y1, seed), d = Rand01(x1, y1, seed);
    return (a + (b - a) * fx) + ((c + (d - c) * fx) - (a + (b - a) * fx)) * fy;
}

// Tileable fractal noise, roughly 0.15..0.85, centred on 0.5.
float Fbm(int x, int y, uint32_t seed, int baseCells = 4)
{
    float px = x + 0.5f, py = y + 0.5f;
    float v = 0.5f * VNoise(px, py, baseCells, baseCells, seed) + 0.27f * VNoise(px, py, baseCells * 2, baseCells * 2, seed + 7) +
              0.15f * VNoise(px, py, baseCells * 4, baseCells * 4, seed + 13) + 0.08f * VNoise(px, py, 32, 32, seed + 29);
    return v;
}
// Stretches the contrast of an fbm value around 0.5.
float Contrast(float n, float k) { return Clamp01((n - 0.5f) * k + 0.5f); }

struct Vor
{
    float f1 = 9, f2 = 9; // distance to nearest / second nearest feature point (texels)
    uint32_t id = 0;      // hash of the nearest cell
    float dx = 0, dy = 0; // offset from nearest feature point to the sample
};
// Tileable Voronoi (cells x cells feature points).
Vor Voronoi(float px, float py, int cells, uint32_t seed)
{
    float cs = static_cast<float>(S) / cells;
    int ci = static_cast<int>(std::floor(px / cs)), cj = static_cast<int>(std::floor(py / cs));
    Vor r;
    for (int j = -1; j <= 1; ++j)
        for (int i = -1; i <= 1; ++i)
        {
            int gx = ci + i, gy = cj + j;
            int wx = Wrap(gx, cells), wy = Wrap(gy, cells);
            float fx = (gx + 0.15f + 0.7f * Rand01(wx, wy, seed)) * cs;
            float fy = (gy + 0.15f + 0.7f * Rand01(wx, wy, seed + 101)) * cs;
            float dx = px - fx, dy = py - fy;
            float d = std::sqrt(dx * dx + dy * dy);
            if (d < r.f1)
            {
                r.f2 = r.f1;
                r.f1 = d;
                r.id = Hash3(wx, wy, seed + 55);
                r.dx = dx;
                r.dy = dy;
            }
            else if (d < r.f2)
                r.f2 = d;
        }
    return r;
}

// ------------------------------------------------------------------------------------------------ image
struct Img
{
    uint8_t px[S * S * 4] = {};
    void Put(int x, int y, Col c, int a = 255)
    {
        if (x < 0 || y < 0 || x >= S || y >= S) return;
        uint8_t* p = px + (y * S + x) * 4;
        p[0] = static_cast<uint8_t>(std::lround(std::min(std::max(c.r, 0.0f), 255.0f)));
        p[1] = static_cast<uint8_t>(std::lround(std::min(std::max(c.g, 0.0f), 255.0f)));
        p[2] = static_cast<uint8_t>(std::lround(std::min(std::max(c.b, 0.0f), 255.0f)));
        p[3] = static_cast<uint8_t>(a);
    }
    Col Get(int x, int y) const
    {
        const uint8_t* p = px + (Wrap(y, S) * S + Wrap(x, S)) * 4;
        return {static_cast<float>(p[0]), static_cast<float>(p[1]), static_cast<float>(p[2])};
    }
    int Alpha(int x, int y) const { return px[(y * S + x) * 4 + 3]; }
};

// Calls fn(x, y) -> Col for every texel (opaque).
template <class F>
void Fill(Img& im, F fn)
{
    for (int y = 0; y < S; ++y)
        for (int x = 0; x < S; ++x) im.Put(x, y, fn(x, y));
}

// ------------------------------------------------------------------------------------------------ base materials
Col StoneColor(int x, int y, uint32_t seed = 1)
{
    static const Col pal[] = {C(98, 98, 101), C(113, 113, 116), C(127, 127, 130), C(141, 141, 143), C(156, 156, 158)};
    float n = Contrast(Fbm(x, y, seed, 4), 2.2f);
    float f = Rand01(x, y, seed + 2);
    float t = n * 0.72f + f * 0.28f;
    Col c = StepRamp(pal, t, 6);
    // Thin darker cracks along a noise iso-line.
    float r = Fbm(x, y, seed + 40, 4);
    if (std::fabs(r - 0.5f) < 0.016f) c = Scale(c, 0.78f);
    // A few light flecks.
    if (Rand01(x, y, seed + 9) > 0.975f) c = Mix(c, C(185, 185, 188), 0.6f);
    return c;
}

Col DirtColor(int x, int y, uint32_t seed = 3)
{
    static const Col pal[] = {C(95, 66, 44), C(113, 79, 52), C(130, 92, 61), C(146, 105, 70)};
    float n = Contrast(Fbm(x, y, seed, 4), 2.0f);
    float f = Rand01(x, y, seed + 1);
    Col c = StepRamp(pal, n * 0.65f + f * 0.35f, 5);
    // Small pebbles.
    float pb = Rand01(x / 2, y / 2, seed + 5);
    if (pb > 0.93f) c = Mix(c, Rand01(x, y, seed + 6) > 0.5f ? C(150, 140, 130) : C(80, 56, 38), 0.55f);
    return c;
}

Col GrassColorP(const Col (&pal)[5], int x, int y, uint32_t seed)
{
    float n = Contrast(Fbm(x, y, seed, 4), 2.0f);
    float f = Rand01(x, y, seed + 1);
    // Vertical blade-like streaks.
    float streak = Rand01(x, y / 3, seed + 3);
    float t = n * 0.55f + f * 0.25f + streak * 0.2f;
    Col c = StepRamp(pal, t, 6);
    if (Rand01(x, y, seed + 8) > 0.985f) c = Mix(c, C(168, 205, 90), 0.7f); // dry yellow tips
    return c;
}
Col GrassColor(int x, int y, uint32_t seed = 5)
{
    static const Col pal[] = {C(62, 112, 36), C(78, 133, 42), C(94, 152, 50), C(112, 170, 58), C(130, 186, 70)};
    return GrassColorP(pal, x, y, seed);
}

Col SandColor(int x, int y, uint32_t seed = 7)
{
    static const Col pal[] = {C(205, 190, 140), C(214, 200, 152), C(222, 210, 164), C(230, 219, 178)};
    float n = Contrast(Fbm(x, y, seed, 4), 1.8f);
    float f = Rand01(x, y, seed + 1);
    Col c = StepRamp(pal, n * 0.5f + f * 0.5f, 6);
    if (Rand01(x, y, seed + 4) > 0.97f) c = Scale(c, 0.9f);
    return c;
}

// ------------------------------------------------------------------------------------------------ painters
void PaintStone(Img& im) { Fill(im, [](int x, int y) { return StoneColor(x, y); }); }
void PaintDirt(Img& im) { Fill(im, [](int x, int y) { return DirtColor(x, y); }); }
void PaintGrassTop(Img& im) { Fill(im, [](int x, int y) { return GrassColor(x, y); }); }

// Green overhang along the top with a ragged drip edge over a dirt body.
void PaintGrassSide(Img& im, const Col (&pal)[5])
{
    for (int y = 0; y < S; ++y)
        for (int x = 0; x < S; ++x)
        {
            // Depth of the grass cap in this column: base 5 rows + noise, with occasional long drips.
            float col = VNoise(x + 0.5f, 0.5f, 16, 1, 21);
            int depth = 5 + static_cast<int>(col * 4.0f);
            if (Rand01(x, 0, 22) > 0.8f) depth += 3;
            if (Rand01(x / 2, 1, 23) > 0.85f) depth += 2;
            Col c;
            if (y < depth)
            {
                c = GrassColorP(pal, x, y, 5);
                if (y == depth - 1) c = Scale(c, 0.78f); // shaded lip
            }
            else
            {
                c = DirtColor(x, y);
                if (y == depth) c = Scale(c, 0.82f); // shadow under the overhang
            }
            im.Put(x, y, c);
        }
}

void PaintGrassSide(Img& im)
{
    static const Col pal[] = {C(62, 112, 36), C(78, 133, 42), C(94, 152, 50), C(112, 170, 58), C(130, 186, 70)};
    PaintGrassSide(im, pal);
}

void PaintSand(Img& im) { Fill(im, [](int x, int y) { return SandColor(x, y); }); }

void PaintGravel(Img& im)
{
    static const Col pal[] = {C(96, 92, 90), C(122, 117, 113), C(146, 140, 135), C(170, 163, 156)};
    Fill(im, [](int x, int y) {
        Vor v = Voronoi(x + 0.5f, y + 0.5f, 7, 31);
        float shade = (v.id & 0xFFFF) / 65535.0f;
        // Light from the top-left: pebbles are lighter towards that side.
        float light = Clamp01(0.5f - (v.dx + v.dy) * 0.07f);
        float t = shade * 0.55f + light * 0.3f + Rand01(x, y, 33) * 0.15f;
        Col c = StepRamp(pal, t, 6);
        // Tint some pebbles brown / blue-grey.
        if ((v.id >> 20) % 5 == 0) c = Mix(c, C(140, 112, 86), 0.45f);
        else if ((v.id >> 20) % 5 == 1) c = Mix(c, C(110, 120, 135), 0.35f);
        float edge = v.f2 - v.f1;
        if (edge < 0.9f) c = Scale(c, 0.62f);
        return c;
    });
}

void PaintWater(Img& im)
{
    static const Col pal[] = {C(52, 110, 205), C(66, 130, 220), C(92, 160, 235), C(140, 195, 245)};
    Fill(im, [](int x, int y) {
        float n = Contrast(Fbm(x, y, 61, 4), 2.0f);
        float w = std::sin((x + y * 0.5f) * 0.6f + n * 4.0f) * 0.5f + 0.5f;
        return StepRamp(pal, n * 0.6f + w * 0.4f, 6);
    });
}

// Vertical bark furrows. dark/light select the species palette.
void PaintBark(Img& im, const Col (&pal)[5], uint32_t seed)
{
    Fill(im, [&](int x, int y) {
        float stripes = VNoise(x + 0.5f, y + 0.5f, 16, 3, seed);
        float mid = VNoise(x + 0.5f, y + 0.5f, 8, 6, seed + 3);
        float fine = Rand01(x, y, seed + 5);
        float t = stripes * 0.55f + mid * 0.25f + fine * 0.2f;
        Col c = StepRamp(pal, Contrast(t, 1.9f), 6);
        // Deep furrows.
        float furrow = VNoise(x + 0.5f, y + 0.5f, 11, 2, seed + 9);
        if (furrow < 0.22f) c = Scale(c, 0.68f);
        return c;
    });
}
void PaintOakLogSide(Img& im)
{
    static const Col pal[] = {C(52, 38, 22), C(74, 55, 31), C(96, 72, 42), C(116, 88, 52), C(134, 103, 62)};
    PaintBark(im, pal, 41);
}
void PaintSpruceLogSide(Img& im)
{
    static const Col pal[] = {C(36, 25, 15), C(52, 36, 21), C(68, 47, 27), C(84, 59, 34), C(98, 70, 40)};
    PaintBark(im, pal, 43);
}

void PaintLogTop(Img& im, const Col (&wood)[4], const Col (&bark)[3])
{
    Fill(im, [&](int x, int y) {
        float dx = x + 0.5f - 16.0f, dy = y + 0.5f - 16.0f;
        float edge = std::max(std::fabs(dx), std::fabs(dy));
        float wob = (Fbm(x, y, 71, 4) - 0.5f) * 2.0f;
        if (edge > 13.2f + wob * 0.4f) return StepRamp(bark, Fbm(x, y, 72, 8) * 0.6f + Rand01(x, y, 73) * 0.4f, 4);
        float r = std::sqrt(dx * dx + dy * dy) + wob * 1.6f;
        float ring = std::sin(r * 1.35f) * 0.5f + 0.5f;
        float t = ring * 0.6f + Rand01(x, y, 74) * 0.25f + 0.15f * Fbm(x, y, 75, 8);
        Col c = StepRamp(wood, t, 5);
        if (r < 1.2f) c = Scale(c, 0.78f); // heartwood dot
        return c;
    });
}
void PaintOakLogTop(Img& im)
{
    static const Col wood[] = {C(150, 115, 66), C(172, 136, 80), C(190, 153, 94), C(205, 168, 108)};
    static const Col bark[] = {C(58, 42, 24), C(84, 62, 36), C(106, 80, 48)};
    PaintLogTop(im, wood, bark);
}

// Leaves: clumpy holes with a leaf-vein texture. Hole pixels have alpha 0.
// strands: long vertical clumps (hanging willow fronds) instead of round ones.
void PaintLeaves(Img& im, const Col (&pal)[5], uint32_t seed, float holeThreshold, bool needles, bool strands = false)
{
    for (int y = 0; y < S; ++y)
        for (int x = 0; x < S; ++x)
        {
            float clump = strands ? VNoise(x + 0.5f, y + 0.5f, 16, 2, seed) * 0.6f + VNoise(x + 0.5f, y + 0.5f, 32, 4, seed + 2) * 0.4f
                                  : VNoise(x + 0.5f, y + 0.5f, 8, 8, seed) * 0.6f + VNoise(x + 0.5f, y + 0.5f, 16, 16, seed + 2) * 0.4f;
            float f = Rand01(x, y, seed + 4);
            bool hole = clump + (f - 0.5f) * 0.28f < holeThreshold;
            if (hole)
            {
                im.Put(x, y, C(0, 0, 0), 0);
                continue;
            }
            float t;
            if (needles)
            {
                // Short diagonal needle strokes.
                float d = std::fmod(static_cast<float>(x + y * 2 + Hash3(x / 4, y / 3, seed) % 5), 5.0f);
                t = (d < 1.2f ? 0.95f : 0.4f) * 0.5f + VNoise(x + 0.5f, y + 0.5f, 8, 8, seed + 6) * 0.35f + f * 0.15f;
            }
            else
            {
                float n = VNoise(x + 0.5f, y + 0.5f, 8, 8, seed + 6);
                t = n * 0.55f + f * 0.3f + 0.15f * VNoise(x + 0.5f, y + 0.5f, 16, 16, seed + 8);
            }
            Col c = StepRamp(pal, Contrast(t, 1.7f), 6);
            // Darken pixels bordering a hole: gives clumps depth.
            im.Put(x, y, c);
        }
    // Edge shading pass: pixels next to a hole get darker, those on the top-left edge lighter.
    Img src = im;
    for (int y = 0; y < S; ++y)
        for (int x = 0; x < S; ++x)
        {
            if (src.Alpha(x, y) == 0) continue;
            bool below = src.Alpha(x, Wrap(y + 1, S)) == 0;
            bool right = src.Alpha(Wrap(x + 1, S), y) == 0;
            bool above = src.Alpha(x, Wrap(y - 1, S)) == 0;
            if (below || right) im.Put(x, y, Scale(src.Get(x, y), 0.72f));
            else if (above) im.Put(x, y, Scale(src.Get(x, y), 1.12f));
        }
}
void PaintOakLeaves(Img& im)
{
    static const Col pal[] = {C(28, 74, 22), C(40, 98, 28), C(54, 124, 34), C(72, 148, 42), C(94, 170, 54)};
    PaintLeaves(im, pal, 81, 0.34f, false);
}
void PaintBirchLeaves(Img& im)
{
    static const Col pal[] = {C(62, 110, 34), C(84, 138, 40), C(106, 162, 48), C(130, 184, 60), C(158, 204, 78)};
    PaintLeaves(im, pal, 91, 0.35f, false);
}
void PaintSpruceLeaves(Img& im)
{
    static const Col pal[] = {C(20, 52, 34), C(28, 70, 42), C(38, 90, 52), C(52, 110, 62), C(70, 132, 76)};
    PaintLeaves(im, pal, 101, 0.30f, true);
}

void PaintSnow(Img& im)
{
    static const Col pal[] = {C(222, 232, 246), C(234, 242, 252), C(244, 249, 255), C(252, 254, 255)};
    Fill(im, [](int x, int y) {
        float n = Contrast(Fbm(x, y, 111, 4), 1.8f);
        float f = Rand01(x, y, 112);
        Col c = StepRamp(pal, n * 0.6f + f * 0.4f, 6);
        if (Rand01(x, y, 113) > 0.985f) c = C(255, 255, 255);
        return c;
    });
}

void PaintSnowyGrassSide(Img& im)
{
    static const Col snow[] = {C(226, 235, 247), C(238, 245, 253), C(250, 253, 255)};
    for (int y = 0; y < S; ++y)
        for (int x = 0; x < S; ++x)
        {
            float col = VNoise(x + 0.5f, 0.5f, 16, 1, 121);
            int depth = 6 + static_cast<int>(col * 4.0f);
            if (Rand01(x, 0, 122) > 0.78f) depth += 3;
            if (Rand01(x / 2, 1, 123) > 0.85f) depth += 2;
            Col c;
            if (y < depth)
            {
                c = StepRamp(snow, Fbm(x, y, 124, 4) * 0.6f + Rand01(x, y, 125) * 0.4f, 4);
                if (y == depth - 1) c = Scale(c, 0.84f);
            }
            else
            {
                c = DirtColor(x, y);
                if (y == depth) c = Scale(c, 0.78f);
            }
            im.Put(x, y, c);
        }
}

void PaintIce(Img& im)
{
    static const Col pal[] = {C(120, 176, 236), C(142, 196, 246), C(166, 214, 252), C(198, 232, 255)};
    Fill(im, [](int x, int y) {
        float n = Contrast(Fbm(x, y, 131, 4), 1.8f);
        // Diagonal frosty streaks and hairline cracks.
        float streak = std::sin((x * 0.9f - y * 0.9f) * 0.55f + n * 3.0f) * 0.5f + 0.5f;
        Col c = StepRamp(pal, n * 0.55f + streak * 0.35f + Rand01(x, y, 132) * 0.1f, 6);
        float crack = Fbm(x, y, 133, 4);
        if (std::fabs(crack - 0.5f) < 0.012f) c = Mix(c, C(235, 247, 255), 0.8f);
        return c;
    });
}

void PaintSandstoneSide(Img& im)
{
    static const Col pal[] = {C(196, 178, 128), C(208, 191, 141), C(218, 203, 154), C(226, 212, 166)};
    Fill(im, [](int x, int y) {
        float band = VNoise(x + 0.5f, y + 0.5f, 3, 12, 141); // horizontal strata
        float f = Rand01(x, y, 142);
        Col c = StepRamp(pal, band * 0.6f + f * 0.25f + Fbm(x, y, 143, 8) * 0.15f, 6);
        // Dark strata lines.
        if (VNoise(x + 0.5f, y + 0.5f, 2, 10, 144) < 0.18f) c = Scale(c, 0.86f);
        return c;
    });
}
void PaintSandstoneTop(Img& im)
{
    static const Col pal[] = {C(212, 196, 146), C(220, 205, 156), C(228, 214, 168), C(234, 222, 180)};
    Fill(im, [](int x, int y) {
        float n = Fbm(x, y, 151, 4);
        Col c = StepRamp(pal, n * 0.6f + Rand01(x, y, 152) * 0.4f, 6);
        int e = std::min(std::min(x, S - 1 - x), std::min(y, S - 1 - y));
        if (e == 0) c = Scale(c, 0.88f);
        else if (e == 1) c = Scale(c, 1.03f);
        return c;
    });
}

void PaintClay(Img& im)
{
    static const Col pal[] = {C(148, 154, 168), C(158, 164, 178), C(168, 174, 188), C(176, 182, 196)};
    Fill(im, [](int x, int y) {
        float n = Contrast(Fbm(x, y, 161, 4), 1.6f);
        Col c = StepRamp(pal, n * 0.8f + Rand01(x, y, 162) * 0.2f, 6);
        if (Rand01(x, y, 163) > 0.985f) c = Scale(c, 0.9f);
        return c;
    });
}

void PaintCobblestone(Img& im)
{
    static const Col pal[] = {C(88, 88, 90), C(108, 108, 110), C(128, 128, 130), C(148, 148, 150), C(166, 166, 168)};
    Fill(im, [](int x, int y) {
        // 5x5 stones; distort the sample position a little so they are not perfect Voronoi polygons.
        float wx = x + 0.5f + (Fbm(x, y, 171, 4) - 0.5f) * 3.0f;
        float wy = y + 0.5f + (Fbm(x, y, 172, 4) - 0.5f) * 3.0f;
        Vor v = Voronoi(wx, wy, 5, 173);
        float edge = v.f2 - v.f1;
        if (edge < 0.85f) return C(62, 62, 64) ; // mortar
        float shade = (v.id & 0xFFFF) / 65535.0f;
        // Rounded-stone shading: lighter top-left, darker bottom-right near the rim.
        float rim = Clamp01(1.0f - edge / 3.0f);
        float light = -(v.dx + v.dy) * 0.05f * rim;
        float t = shade * 0.5f + 0.25f + light + (Rand01(x, y, 174) - 0.5f) * 0.18f;
        Col c = StepRamp(pal, t, 7);
        if (edge < 1.7f) c = Scale(c, 0.85f);
        return c;
    });
}

void PaintPlanks(Img& im)
{
    static const Col pal[] = {C(142, 108, 60), C(158, 122, 70), C(172, 136, 80), C(186, 150, 92)};
    Fill(im, [](int x, int y) {
        int board = y / 8;
        int ry = y % 8;
        // Each board is offset horizontally so the end joints are staggered.
        int joint = static_cast<int>(Hash3(board, 0, 181) % 24) + 4;
        int xx = Wrap(x - joint, S);
        float shade = Rand01(board, xx >= 16 ? 1 : 0, 182);
        float grain = VNoise(x + 0.5f, y + 0.5f, 3, 32, 183 + board);
        Col c = StepRamp(pal, shade * 0.4f + grain * 0.45f + Rand01(x, y, 184) * 0.15f, 6);
        if (ry == 7) c = Scale(c, 0.62f);       // gap between boards
        else if (ry == 0) c = Scale(c, 1.06f);
        if (xx == 0) c = Scale(c, 0.66f); // end joint
        // Nails near the joints.
        if ((xx == 2 || xx == S - 3) && (ry == 2 || ry == 5)) c = C(96, 76, 52);
        return c;
    });
}

void PaintGlass(Img& im)
{
    for (int y = 0; y < S; ++y)
        for (int x = 0; x < S; ++x)
        {
            int e = std::min(std::min(x, S - 1 - x), std::min(y, S - 1 - y));
            if (e == 0) im.Put(x, y, C(176, 214, 226));
            else if (e == 1) im.Put(x, y, C(206, 232, 240));
            else
            {
                int d = (x + y) % 16; // diagonal highlight streaks
                bool streak = (d == 3 || d == 4) && x > 4 && y > 4 && x < S - 5 && y < S - 5;
                bool streak2 = (d == 9) && x > 9 && y > 9 && x < S - 10 && y < S - 10 && ((x / 3) & 1) == 0;
                if (streak) im.Put(x, y, C(236, 248, 252));
                else if (streak2) im.Put(x, y, C(210, 232, 242));
                else im.Put(x, y, C(200, 230, 240), 0);
            }
        }
}

// ---- sprites ----
void PaintBlade(Img& im, float x0, int height, float lean, float bend, Col dark, Col light, int width)
{
    for (int k = 0; k < height; ++k)
    {
        float tt = static_cast<float>(k) / std::max(height - 1, 1);
        float cx = x0 + lean * k + bend * tt * tt * height;
        int y = S - 1 - k;
        Col c = Mix(dark, light, std::pow(tt, 0.8f));
        int w = (width > 1 && tt < 0.55f) ? 2 : 1;
        for (int i = 0; i < w; ++i) im.Put(static_cast<int>(std::floor(cx)) + i, y, i == 1 ? Scale(c, 0.85f) : c);
    }
}

void PaintTallGrassP(Img& im, Col darkA, Col darkB, Col lightA, Col lightB)
{
    for (int b = 0; b < 11; ++b)
    {
        float x0 = 2.0f + b * 2.7f + (Rand01(b, 0, 201) - 0.5f) * 1.5f;
        int h = 12 + static_cast<int>(Rand01(b, 1, 201) * 17.0f);
        float lean = (Rand01(b, 2, 201) - 0.5f) * 0.45f;
        float bend = (Rand01(b, 3, 201) - 0.5f) * 0.05f;
        float v = Rand01(b, 4, 201);
        Col dark = Mix(darkA, darkB, v);
        Col light = Mix(lightA, lightB, v);
        PaintBlade(im, x0, h, lean, bend, dark, light, b % 2 + 1);
    }
}
void PaintTallGrass(Img& im) { PaintTallGrassP(im, C(34, 80, 26), C(46, 100, 30), C(104, 168, 52), C(146, 196, 70)); }

// lobes/radius shape the head: few wide lobes = poppy, many thin ones = daisy.
void PaintFlower(Img& im, Col petalDark, Col petalLight, Col centre, uint32_t seed, float lobes = 5.0f, float radius = 5.4f,
                 float amp = 1.1f, float centreR = 2.1f)
{
    // A few grass blades at the base.
    for (int b = 0; b < 5; ++b)
        PaintBlade(im, 5.0f + b * 5.5f, 5 + static_cast<int>(Rand01(b, 0, seed) * 6.0f), (Rand01(b, 1, seed) - 0.5f) * 0.4f, 0.0f,
                   C(36, 84, 28), C(100, 160, 52), 1);
    // Stem (2 px wide) with two leaves.
    for (int y = 12; y < S; ++y)
    {
        im.Put(15, y, C(52, 118, 38));
        im.Put(16, y, C(38, 92, 30));
    }
    for (int i = 0; i < 5; ++i)
    {
        im.Put(14 - i, 24 - i / 2 - (i > 2 ? 1 : 0), Mix(C(60, 130, 40), C(90, 165, 52), i / 4.0f));
        im.Put(17 + i, 20 - i / 2 - (i > 2 ? 1 : 0), Mix(C(60, 130, 40), C(90, 165, 52), i / 4.0f));
        im.Put(14 - i, 25 - i / 2 - (i > 2 ? 1 : 0), C(34, 86, 28));
        im.Put(17 + i, 21 - i / 2 - (i > 2 ? 1 : 0), C(34, 86, 28));
    }
    // Flower head: petals around a centre.
    const float cx = 16.0f, cy = 8.0f;
    for (int y = 0; y < 18; ++y)
        for (int x = 8; x < 24; ++x)
        {
            float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
            float r = std::sqrt(dx * dx + dy * dy);
            float ang = std::atan2(dy, dx);
            float petal = radius + amp * std::cos(ang * lobes + 0.4f);
            if (r > petal) continue;
            if (r < centreR)
                im.Put(x, y, Mix(centre, Scale(centre, 0.8f), Rand01(x, y, seed + 5)));
            else
            {
                float t = Clamp01((r - 2.0f) / 4.0f);
                Col c = Mix(petalLight, petalDark, t * 0.8f + 0.2f * Rand01(x, y, seed + 6));
                if (r > petal - 1.0f) c = Scale(c, 0.78f); // outline
                im.Put(x, y, c);
            }
        }
}
void PaintFlowerRed(Img& im) { PaintFlower(im, C(160, 18, 28), C(240, 70, 62), C(250, 214, 70), 211); }
void PaintFlowerYellow(Img& im) { PaintFlower(im, C(230, 160, 20), C(255, 232, 70), C(184, 98, 24), 221); }

void PaintCactusSide(Img& im)
{
    static const Col pal[] = {C(18, 92, 32), C(28, 112, 40), C(40, 132, 50), C(54, 150, 62)};
    Fill(im, [](int x, int y) {
        int e = std::min(x, S - 1 - x);
        float n = VNoise(x + 0.5f, y + 0.5f, 16, 4, 231) * 0.5f + Rand01(x, y, 232) * 0.35f + 0.15f;
        Col c = StepRamp(pal, n, 5);
        if (e == 0) c = Scale(c, 0.55f);
        else if (e == 1) c = Scale(c, 0.8f);
        // Vertical rib every 8 px.
        if (x % 8 == 4) c = Scale(c, 0.82f);
        // Spines: pale dot with a shadow pixel, on a staggered grid.
        int gx = x % 8, gy = y % 8;
        bool stagger = ((y / 8) & 1) != 0;
        if (e > 1)
        {
            if (gx == (stagger ? 6 : 2) && gy == 3) c = C(214, 226, 170);
            else if (gx == (stagger ? 6 : 2) && gy == 4) c = Scale(c, 0.6f);
            else if (gx == (stagger ? 7 : 3) && gy == 3) c = Mix(c, C(214, 226, 170), 0.45f);
        }
        return c;
    });
}
void PaintCactusTop(Img& im)
{
    static const Col pal[] = {C(30, 110, 40), C(44, 132, 52), C(60, 154, 66)};
    Fill(im, [](int x, int y) {
        int e = std::min(std::min(x, S - 1 - x), std::min(y, S - 1 - y));
        float n = Fbm(x, y, 241, 4) * 0.6f + Rand01(x, y, 242) * 0.4f;
        Col c = StepRamp(pal, n, 4);
        if (e <= 1) c = C(16, 80, 28);
        else if (e <= 3) c = Scale(c, 0.78f);
        // Inner plus-shaped groove.
        if ((std::abs(x - 16) <= 0 || std::abs(x - 15) <= 0 || std::abs(y - 16) <= 0 || std::abs(y - 15) <= 0) && e > 3 && e < 12)
            c = Scale(c, 0.78f);
        if ((x % 8 == 4 || x % 8 == 3) && (y % 8 == 4) && e > 3) c = C(200, 215, 150);
        return c;
    });
}

void PaintBirchLogSide(Img& im)
{
    static const Col pal[] = {C(176, 174, 166), C(196, 194, 186), C(214, 212, 204), C(228, 226, 218)};
    Fill(im, [](int x, int y) {
        float n = VNoise(x + 0.5f, y + 0.5f, 4, 16, 251) * 0.5f + Rand01(x, y, 252) * 0.3f + 0.2f * Fbm(x, y, 253, 8);
        Col c = StepRamp(pal, n, 5);
        // Dark horizontal lenticels / peeling marks.
        int row = y;
        for (int k = 0; k < 3; ++k)
        {
            uint32_t h = Hash3(row, k, 254);
            int len = 2 + static_cast<int>(h % 6);
            int start = static_cast<int>((h >> 8) % S);
            bool present = ((h >> 20) % 100) < 24;
            if (present && Wrap(x - start, S) < len)
            {
                float d = 0.18f + 0.35f * Rand01(x, y, 255);
                c = Mix(c, C(34, 32, 30), 0.85f - d * 0.4f);
            }
        }
        return c;
    });
}

// Stone with blobs of ore. blob[] is the ore palette.
void PaintOre(Img& im, const Col (&pal)[3], uint32_t seed, int blobs)
{
    Fill(im, [](int x, int y) { return StoneColor(x, y, 1); });
    for (int b = 0; b < blobs; ++b)
    {
        float cx = 2.0f + Rand01(b, 0, seed) * 28.0f, cy = 2.0f + Rand01(b, 1, seed) * 28.0f;
        float rad = 2.2f + Rand01(b, 2, seed) * 1.6f;
        for (int y = 0; y < S; ++y)
            for (int x = 0; x < S; ++x)
            {
                float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
                float wob = (Rand01(x, y, seed + 7) - 0.5f) * 1.4f;
                float r = std::sqrt(dx * dx * 1.0f + dy * dy * 1.25f) + wob;
                if (r < rad)
                {
                    float t = Clamp01(0.5f - (dx + dy) * 0.12f + (Rand01(x, y, seed + 8) - 0.5f) * 0.5f);
                    Col c = t < 0.35f ? pal[0] : (t < 0.7f ? pal[1] : pal[2]);
                    if (r > rad - 0.9f) c = Mix(c, Scale(c, 0.6f), 0.5f);
                    im.Put(x, y, c);
                }
            }
    }
}
void PaintCoalOre(Img& im)
{
    static const Col pal[] = {C(24, 24, 26), C(44, 44, 48), C(70, 70, 76)};
    PaintOre(im, pal, 261, 9);
}
void PaintIronOre(Img& im)
{
    static const Col pal[] = {C(176, 132, 104), C(206, 164, 134), C(228, 192, 164)};
    PaintOre(im, pal, 271, 9);
}

void PaintBedrock(Img& im)
{
    static const Col pal[] = {C(24, 24, 26), C(42, 42, 45), C(62, 62, 66), C(88, 88, 92), C(110, 110, 114)};
    Fill(im, [](int x, int y) {
        Vor v = Voronoi(x + 0.5f, y + 0.5f, 8, 281);
        float shade = (v.id & 0xFFFF) / 65535.0f;
        float t = shade * 0.6f + Rand01(x, y, 282) * 0.4f;
        Col c = StepRamp(pal, t * t * 1.3f, 6);
        if (v.f2 - v.f1 < 0.8f) c = Scale(c, 0.55f);
        return c;
    });
}

void PaintGlowstone(Img& im)
{
    static const Col pal[] = {C(150, 92, 30), C(206, 140, 52), C(242, 184, 84), C(255, 222, 132), C(255, 242, 190)};
    Fill(im, [](int x, int y) {
        Vor v = Voronoi(x + 0.5f, y + 0.5f, 6, 291);
        float centre = Clamp01(1.0f - v.f1 / 4.2f);
        float shade = (v.id & 0xFFFF) / 65535.0f;
        float t = centre * 0.62f + shade * 0.25f + Rand01(x, y, 292) * 0.13f;
        Col c = StepRamp(pal, t, 7);
        if (v.f2 - v.f1 < 0.9f) c = Mix(c, C(120, 70, 24), 0.55f);
        return c;
    });
}

void PaintMossyStone(Img& im)
{
    static const Col moss[] = {C(48, 86, 34), C(64, 110, 40), C(84, 134, 48), C(104, 154, 58)};
    Fill(im, [&](int x, int y) {
        Col c = StoneColor(x, y, 301);
        float m = Fbm(x, y, 302, 4) + (Rand01(x, y, 303) - 0.5f) * 0.18f;
        if (m > 0.52f)
        {
            float t = Clamp01((m - 0.52f) * 4.0f);
            Col g = StepRamp(moss, Rand01(x, y, 304) * 0.6f + t * 0.4f, 4);
            c = Mix(c, g, t > 0.12f ? 1.0f : 0.5f);
        }
        return c;
    });
}

// ================================================================================================ round 2
void PaintCherryLeaves(Img& im)
{
    static const Col pal[] = {C(190, 92, 138), C(220, 126, 168), C(240, 156, 192), C(250, 188, 214), C(255, 218, 232)};
    PaintLeaves(im, pal, 311, 0.30f, false);
}
void PaintMapleLeavesOrange(Img& im)
{
    static const Col pal[] = {C(150, 56, 14), C(188, 84, 18), C(222, 116, 26), C(240, 148, 40), C(250, 180, 70)};
    PaintLeaves(im, pal, 321, 0.33f, false);
}
void PaintMapleLeavesRed(Img& im)
{
    static const Col pal[] = {C(100, 16, 20), C(140, 28, 26), C(176, 44, 30), C(206, 66, 36), C(230, 96, 48)};
    PaintLeaves(im, pal, 322, 0.33f, false);
}
void PaintMapleLeavesYellow(Img& im)
{
    static const Col pal[] = {C(170, 120, 18), C(204, 156, 28), C(228, 186, 44), C(244, 210, 72), C(252, 230, 112)};
    PaintLeaves(im, pal, 323, 0.33f, false);
}
void PaintWillowLeaves(Img& im)
{
    static const Col pal[] = {C(52, 96, 38), C(74, 120, 46), C(100, 146, 54), C(130, 170, 66), C(160, 192, 86)};
    PaintLeaves(im, pal, 331, 0.40f, false, true);
}
void PaintAcaciaLeaves(Img& im)
{
    static const Col pal[] = {C(70, 114, 30), C(92, 140, 34), C(118, 166, 42), C(146, 188, 54), C(178, 206, 76)};
    PaintLeaves(im, pal, 341, 0.36f, false);
}

void PaintCherryLogSide(Img& im)
{
    static const Col pal[] = {C(62, 42, 42), C(88, 60, 58), C(112, 80, 74), C(136, 102, 92), C(156, 122, 110)};
    PaintBark(im, pal, 351);
    // Pale horizontal lenticels, like real cherry bark.
    for (int y = 0; y < S; ++y)
    {
        uint32_t h = Hash3(y, 0, 352);
        if (h % 100 >= 24) continue;
        int len = 3 + static_cast<int>((h >> 8) % 5), start = static_cast<int>((h >> 16) % S);
        for (int i = 0; i < len; ++i) im.Put(Wrap(start + i, S), y, Mix(C(176, 140, 130), C(210, 176, 166), Rand01(i, y, 353)));
    }
}
void PaintCherryLogTop(Img& im)
{
    static const Col wood[] = {C(206, 140, 130), C(222, 160, 150), C(234, 180, 170), C(244, 198, 190)};
    static const Col bark[] = {C(78, 54, 54), C(104, 76, 72), C(128, 96, 90)};
    PaintLogTop(im, wood, bark);
}
void PaintAcaciaLogSide(Img& im)
{
    static const Col pal[] = {C(74, 66, 60), C(100, 90, 82), C(124, 112, 100), C(146, 132, 118), C(164, 150, 134)};
    PaintBark(im, pal, 361);
}
void PaintOakLogSideH(Img& im)
{
    Img t;
    PaintOakLogSide(t);
    for (int y = 0; y < S; ++y)
        for (int x = 0; x < S; ++x) im.Put(x, y, t.Get(y, x));
}

// Hanging strands: some reach the bottom edge (so stacked vines connect), others end in a tip.
void PaintVines(Img& im)
{
    for (int b = 0; b < 8; ++b)
    {
        float x0 = 2.0f + b * 3.8f + (Rand01(b, 0, 371) - 0.5f) * 1.6f;
        bool full = Rand01(b, 1, 371) > 0.45f;
        int len = full ? S : 9 + static_cast<int>(Rand01(b, 2, 371) * 18.0f);
        float ph = Rand01(b, 3, 371) * 6.28f;
        for (int y = 0; y < len; ++y)
        {
            float env = Clamp01(static_cast<float>(std::min(y, S - 1 - y)) / 4.0f); // wobble fades at the block edges
            int x = static_cast<int>(std::lround(x0 + std::sin(y * 0.42f + ph) * 1.1f * env));
            Col c = Mix(C(40, 86, 30), C(88, 148, 50), Rand01(b, y, 372) * 0.55f + ((y % 7) < 3 ? 0.3f : 0.0f));
            if (y == len - 1 && !full) c = C(130, 188, 74); // fresh tip
            im.Put(x, y, c);
            im.Put(x + 1, y, Scale(c, 0.72f));
            if (y % 6 == 3 && y > 2 && y < len - 2) // a small leaf pair
            {
                int side = ((y / 6 + b) & 1) ? 1 : -1;
                Col lc = Mix(C(60, 120, 40), C(112, 170, 62), Rand01(b, y, 373));
                im.Put(x + (side > 0 ? 2 : -1), y, lc);
                im.Put(x + (side > 0 ? 3 : -2), y + 1, Scale(lc, 0.85f));
                im.Put(x + (side > 0 ? 2 : -1), y + 1, Scale(lc, 0.75f));
            }
        }
    }
}

void PaintLilyPad(Img& im)
{
    static const Col pal[] = {C(22, 78, 28), C(32, 102, 38), C(46, 126, 48), C(66, 150, 60), C(90, 172, 76)};
    for (int y = 0; y < S; ++y)
        for (int x = 0; x < S; ++x)
        {
            float dx = x + 0.5f - 16.0f, dy = y + 0.5f - 16.0f;
            float r = std::sqrt(dx * dx + dy * dy);
            float ang = std::atan2(dy, dx);
            float wob = (Fbm(x, y, 381, 4) - 0.5f) * 2.0f;
            float da = std::fabs(std::remainder(ang - 0.7f, 6.2831853f));
            bool notch = r > 1.0f && da < 0.17f + 0.02f * wob;
            if (r > 13.6f + wob * 0.8f || notch)
            {
                im.Put(x, y, C(0, 0, 0), 0);
                continue;
            }
            float t = Fbm(x, y, 382, 4) * 0.55f + Rand01(x, y, 383) * 0.15f + (1.0f - r / 14.0f) * 0.35f;
            Col c = StepRamp(pal, Contrast(t, 1.4f), 5);
            float vein = std::fabs(std::remainder(ang * 6.0f / 3.14159f, 1.0f));
            if (vein < 0.07f && r > 2.0f) c = Scale(c, 1.12f);
            if (r > 12.2f) c = Scale(c, 0.78f);
            im.Put(x, y, c);
        }
}

// Reed stalks. top: shorter stalks crowned with cattails. Stalks are straight and keep their x so stacked blocks join.
void PaintReeds(Img& im, bool top)
{
    static const int xs[] = {5, 12, 19, 26};
    static const int tops[] = {4, 10, 2, 13};
    static const Col pal[] = {C(78, 124, 44), C(104, 150, 56), C(134, 176, 70), C(162, 196, 92)};
    for (int b = 0; b < 4; ++b)
    {
        int x0 = xs[b] + static_cast<int>(Rand01(b, 0, 391) * 2.0f);
        int y0 = top ? tops[b] : 0;
        for (int y = y0; y < S; ++y)
        {
            Col c = StepRamp(pal, Rand01(b, y / 3, 392) * 0.7f + 0.25f, 4);
            if (y % 11 == 5) c = Scale(c, 0.7f); // node
            im.Put(x0, y, c);
            im.Put(x0 + 1, y, Scale(c, 0.74f));
        }
        // A long leaf blade leaning away from the stalk.
        int dir = (b & 1) ? 1 : -1;
        int by = top ? 20 + b : 8 + b * 5;
        for (int k = 0; k < 11; ++k)
        {
            int bx = x0 + dir * (1 + k / 2), byy = by - k;
            Col c = Mix(C(70, 116, 40), C(150, 190, 80), k / 11.0f);
            im.Put(bx, byy, c);
            if (k < 7) im.Put(bx - dir, byy, Scale(c, 0.8f));
        }
        if (top && (b == 0 || b == 2)) // cattail
        {
            for (int k = 0; k < 9; ++k)
                for (int w = 0; w < 3; ++w)
                {
                    int px = x0 - 1 + w + 0, py = y0 + 1 + k;
                    bool rim = w != 1 || k == 0 || k == 8;
                    im.Put(px, py, rim ? C(72, 42, 22) : Mix(C(104, 64, 32), C(138, 88, 44), Rand01(px, py, 393)));
                }
            im.Put(x0, y0, C(150, 132, 70));
        }
    }
}
void PaintReedsBody(Img& im) { PaintReeds(im, false); }
void PaintReedsTop(Img& im) { PaintReeds(im, true); }

void PaintFern(Img& im)
{
    const float bx = 16.0f, by = 31.0f;
    for (int f = 0; f < 7; ++f)
    {
        float a = (f - 3) * 0.40f + (Rand01(f, 0, 421) - 0.5f) * 0.2f; // angle from vertical
        float len = 13.0f + Rand01(f, 1, 421) * 9.0f + (f == 3 ? 3.0f : 0.0f);
        float curl = f == 3 ? 0.25f : (a >= 0 ? 0.85f : -0.85f);
        float x = bx, y = by;
        int leafIdx = 0;
        for (float t = 0.0f; t < len; t += 0.5f)
        {
            float u = t / len;
            float ang = a + curl * u;
            x += std::sin(ang) * 0.5f;
            y -= std::cos(ang) * 0.5f;
            im.Put(static_cast<int>(std::floor(x)), static_cast<int>(std::floor(y)), Mix(C(30, 90, 34), C(70, 134, 46), u));
            if (t >= 3.0f && static_cast<int>(t * 2.0f) % 3 == 0)
            {
                float ll = (1.0f - u) * 4.5f + 1.3f;
                for (int s = -1; s <= 1; s += 2)
                {
                    float la = ang + s * 1.15f;
                    for (float k = 1.0f; k <= ll; k += 0.5f)
                    {
                        Col c = Mix(Mix(C(34, 104, 38), C(88, 156, 54), u), C(120, 180, 70), k / ll * 0.5f);
                        im.Put(static_cast<int>(std::floor(x + std::sin(la) * k)), static_cast<int>(std::floor(y - std::cos(la) * k)),
                               (leafIdx & 1) ? Scale(c, 0.85f) : c);
                    }
                }
                ++leafIdx;
            }
        }
    }
}

void PaintBush(Img& im)
{
    static const Col pal[] = {C(24, 70, 30), C(36, 94, 38), C(50, 118, 44), C(70, 142, 52), C(94, 164, 64)};
    for (int y = 4; y < 31; ++y)
        for (int x = 1; x < 31; ++x)
        {
            float dx = (x + 0.5f - 16.0f) / 14.5f, dy = (y + 0.5f - 18.5f) / 13.5f;
            float r2 = dx * dx + dy * dy;
            float wob = (Rand01(x, y, 431) - 0.5f) * 0.28f + (Fbm(x, y, 432, 4) - 0.5f) * 0.4f;
            if (r2 + wob > 1.0f) continue;
            if (r2 > 0.5f && Rand01(x, y, 433) < 0.14f) continue; // gaps between leaf clusters
            float t = Fbm(x, y, 434, 8) * 0.55f + Rand01(x, y, 435) * 0.2f + 0.35f - (dx + dy) * 0.18f;
            Col c = StepRamp(pal, Contrast(t, 1.5f), 6);
            if (r2 + wob > 0.82f) c = Scale(c, 0.78f);
            im.Put(x, y, c);
        }
    // Twigs and a few berries.
    for (int y = 27; y < S; ++y)
    {
        im.Put(15, y, C(70, 50, 30));
        im.Put(16, y, C(52, 36, 22));
    }
    for (int k = 0; k < 6; ++k)
    {
        int bx = 7 + static_cast<int>(Rand01(k, 0, 436) * 17.0f), by = 9 + static_cast<int>(Rand01(k, 1, 436) * 14.0f);
        im.Put(bx, by, C(214, 40, 56));
        im.Put(bx + 1, by, C(170, 24, 44));
        im.Put(bx, by + 1, C(150, 20, 40));
    }
}

// Mushroom cluster: a big and a small one. Cap = dome with a darker underside; spots optional.
void PaintMushrooms(Img& im, Col capDark, Col capLight, Col stemLight, Col stemDark, bool spots, uint32_t seed)
{
    struct M
    {
        int cx, capR, capH, stemH;
    };
    const M ms[] = {{11, 8, 8, 10}, {23, 5, 5, 6}};
    for (const M& m : ms)
    {
        const int base = S - 1;
        const int capBottom = base - m.stemH;
        const int capTop = capBottom - m.capH + 1;
        // Stem.
        for (int y = capBottom + 1; y <= base; ++y)
            for (int dx = -1; dx <= 0 + (m.capR > 6 ? 1 : 0); ++dx)
                im.Put(m.cx + dx, y, Mix(stemLight, stemDark, (dx + 1) / 3.0f + Rand01(m.cx + dx, y, seed) * 0.15f));
        for (int y = capTop; y <= capBottom; ++y)
        {
            float t = static_cast<float>(y - capTop) / std::max(m.capH - 1, 1);
            float w = m.capR * std::sqrt(std::max(0.0f, 1.0f - (1.0f - t) * (1.0f - t) * 0.92f));
            for (int dx = -m.capR; dx <= m.capR; ++dx)
            {
                if (std::fabs(dx + 0.5f) > w + 0.4f) continue;
                float side = (dx + 0.5f) / m.capR;
                Col c = Mix(capLight, capDark, Clamp01(t * 0.55f + (side + 1.0f) * 0.22f + Rand01(m.cx + dx, y, seed + 1) * 0.12f));
                if (y == capBottom) c = Scale(c, 0.62f); // underside
                else if (std::fabs(dx + 0.5f) > w - 0.6f) c = Scale(c, 0.82f);
                if (spots && y < capBottom && Rand01((m.cx + dx) / 2, y / 2, seed + 2) > 0.78f) c = C(244, 238, 222);
                im.Put(m.cx + dx, y, c);
            }
        }
    }
}
void PaintMushroomRed(Img& im) { PaintMushrooms(im, C(150, 22, 26), C(236, 62, 54), C(236, 228, 206), C(186, 176, 156), true, 441); }
void PaintMushroomBrown(Img& im) { PaintMushrooms(im, C(96, 62, 38), C(160, 112, 70), C(226, 214, 190), C(176, 162, 138), false, 451); }
void PaintGlowMushroom(Img& im)
{
    PaintMushrooms(im, C(26, 110, 190), C(120, 236, 255), C(190, 244, 255), C(96, 176, 224), false, 461);
    // Bright speckles.
    for (int y = 0; y < S; ++y)
        for (int x = 0; x < S; ++x)
            if (im.Alpha(x, y) > 0 && Rand01(x, y, 462) > 0.9f) im.Put(x, y, C(236, 255, 255));
}

void PaintCornflower(Img& im) { PaintFlower(im, C(30, 58, 186), C(116, 156, 252), C(36, 34, 100), 471, 8.0f, 4.7f, 0.9f, 1.8f); }
void PaintDaisy(Img& im) { PaintFlower(im, C(196, 198, 206), C(255, 255, 255), C(248, 196, 28), 481, 11.0f, 6.0f, 1.5f, 2.4f); }

void PaintAllium(Img& im)
{
    for (int b = 0; b < 4; ++b) // basal blades
        PaintBlade(im, 8.0f + b * 5.0f, 8 + static_cast<int>(Rand01(b, 0, 491) * 7.0f), (Rand01(b, 1, 491) - 0.5f) * 0.5f, 0.0f,
                   C(36, 90, 34), C(98, 156, 56), 1);
    for (int y = 12; y < S; ++y)
    {
        im.Put(15, y, C(66, 124, 46));
        im.Put(16, y, C(44, 98, 36));
    }
    // Ball of florets.
    for (int y = 0; y < 20; ++y)
        for (int x = 7; x < 25; ++x)
        {
            float dx = x + 0.5f - 16.0f, dy = y + 0.5f - 9.0f;
            float r = std::sqrt(dx * dx + dy * dy);
            float wob = (Rand01(x, y, 492) - 0.5f) * 1.8f;
            if (r > 8.2f + wob) continue;
            float lit = Clamp01(0.5f - (dx + dy) * 0.05f + (Rand01(x, y, 493) - 0.5f) * 0.55f);
            Col c = Mix(C(98, 50, 156), C(214, 160, 244), lit);
            if (Rand01(x, y, 494) > 0.9f) c = C(240, 226, 255);
            if (r > 7.0f + wob * 0.5f) c = Scale(c, 0.75f);
            im.Put(x, y, c);
        }
}

void PaintTulip(Img& im)
{
    for (int b = 0; b < 3; ++b)
        PaintBlade(im, 9.0f + b * 6.0f, 6 + static_cast<int>(Rand01(b, 0, 501) * 5.0f), (Rand01(b, 1, 501) - 0.5f) * 0.4f, 0.0f,
                   C(36, 90, 34), C(98, 156, 56), 1);
    for (int y = 14; y < S; ++y)
    {
        im.Put(15, y, C(66, 124, 46));
        im.Put(16, y, C(44, 98, 36));
    }
    for (int i = 0; i < 8; ++i) // two long leaves
    {
        im.Put(14 - i, 27 - i, Mix(C(60, 130, 40), C(110, 172, 62), i / 7.0f));
        im.Put(13 - i, 27 - i, C(40, 100, 32));
        im.Put(17 + i, 24 - i, Mix(C(60, 130, 40), C(110, 172, 62), i / 7.0f));
        im.Put(18 + i, 24 - i, C(40, 100, 32));
    }
    // Cup with a notched rim.
    for (int y = 3; y <= 14; ++y)
    {
        float t = (y - 3) / 11.0f;
        float half = 2.0f + 3.2f * std::sin(std::min(t * 1.4f, 1.0f) * 1.57f) - t * t * 2.4f;
        for (int x = 8; x < 24; ++x)
        {
            float dx = x + 0.5f - 16.0f;
            if (std::fabs(dx) > half) continue;
            if (y <= 6 && std::fabs(dx) < 1.6f - (y - 3) * 0.4f) continue; // notch between petals
            Col c = Mix(C(255, 168, 204), C(204, 56, 124), Clamp01((dx + half) / (2.0f * half) * 0.8f + t * 0.3f));
            if (std::fabs(dx) > half - 0.9f) c = Scale(c, 0.78f);
            im.Put(x, y, c);
        }
    }
}

void PaintPinkPetals(Img& im)
{
    for (int n = 0; n < 22; ++n)
    {
        float cx = 3.0f + Rand01(n, 0, 511) * 26.0f, cy = 3.0f + Rand01(n, 1, 511) * 26.0f;
        float a = Rand01(n, 2, 511) * 3.14159f;
        float ca = std::cos(a), sa = std::sin(a);
        for (int y = static_cast<int>(cy) - 3; y <= static_cast<int>(cy) + 3; ++y)
            for (int x = static_cast<int>(cx) - 3; x <= static_cast<int>(cx) + 3; ++x)
            {
                float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
                float u = dx * ca + dy * sa, v = -dx * sa + dy * ca;
                float e = (u * u) / (3.2f * 3.2f) + (v * v) / (1.9f * 1.9f);
                if (e > 1.0f) continue;
                Col c = Mix(C(255, 200, 224), C(226, 108, 160), Clamp01(e * 0.8f + Rand01(n, 3, 511) * 0.25f));
                if (e > 0.7f) c = Scale(c, 0.86f);
                im.Put(x, y, c);
            }
    }
}

void PaintMud(Img& im)
{
    static const Col pal[] = {C(50, 38, 31), C(64, 48, 39), C(80, 61, 49), C(96, 75, 61)};
    Fill(im, [](int x, int y) {
        float n = Contrast(Fbm(x, y, 521, 4), 1.9f);
        Col c = StepRamp(pal, n * 0.7f + Rand01(x, y, 522) * 0.3f, 5);
        if (Fbm(x, y, 523, 8) > 0.64f) c = Mix(c, C(112, 104, 112), 0.35f); // wet sheen
        if (Rand01(x, y, 524) > 0.975f) c = Scale(c, 0.72f);
        return c;
    });
}

// Grass block variants: same blade pattern, different palette.
void PaintGrassTopPal(Img& im, const Col (&pal)[5], uint32_t seed, Col fleck, float fleckChance)
{
    Fill(im, [&](int x, int y) {
        Col c = GrassColorP(pal, x, y, seed);
        if (Rand01(x, y, seed + 50) > 1.0f - fleckChance) c = Mix(c, fleck, 0.8f);
        return c;
    });
}
const Col kAutumnGrass[5] = {C(104, 96, 32), C(130, 112, 36), C(156, 128, 40), C(180, 146, 46), C(202, 166, 58)};
const Col kDryGrass[5] = {C(118, 112, 48), C(142, 134, 56), C(166, 154, 64), C(190, 176, 76), C(210, 196, 96)};
const Col kSwampGrass[5] = {C(36, 64, 32), C(48, 82, 36), C(62, 98, 40), C(76, 114, 46), C(92, 130, 54)};
void PaintAutumnGrassTop(Img& im) { PaintGrassTopPal(im, kAutumnGrass, 5, C(214, 98, 28), 0.07f); }
void PaintAutumnGrassSide(Img& im) { PaintGrassSide(im, kAutumnGrass); }
void PaintDryGrassTop(Img& im) { PaintGrassTopPal(im, kDryGrass, 5, C(226, 206, 120), 0.04f); }
void PaintDryGrassSide(Img& im) { PaintGrassSide(im, kDryGrass); }
void PaintSwampGrassTop(Img& im) { PaintGrassTopPal(im, kSwampGrass, 5, C(52, 56, 30), 0.05f); }
void PaintSwampGrassSide(Img& im) { PaintGrassSide(im, kSwampGrass); }
void PaintDryTallGrass(Img& im) { PaintTallGrassP(im, C(112, 98, 42), C(132, 116, 48), C(206, 186, 92), C(236, 216, 128)); }

// ================================================================================================ Surface3 painters

// ================================================================================================ Underworld painters

// ================================================================================================ Gameplay painters

using Painter = void (*)(Img&);
Painter GetPainter(TextureId id)
{
    switch (id)
    {
    case TextureId::CherryLeaves: return PaintCherryLeaves;
    case TextureId::CherryLogSide: return PaintCherryLogSide;
    case TextureId::CherryLogTop: return PaintCherryLogTop;
    case TextureId::MapleLeavesOrange: return PaintMapleLeavesOrange;
    case TextureId::MapleLeavesRed: return PaintMapleLeavesRed;
    case TextureId::MapleLeavesYellow: return PaintMapleLeavesYellow;
    case TextureId::WillowLeaves: return PaintWillowLeaves;
    case TextureId::AcaciaLogSide: return PaintAcaciaLogSide;
    case TextureId::AcaciaLeaves: return PaintAcaciaLeaves;
    case TextureId::Vines: return PaintVines;
    case TextureId::LilyPad: return PaintLilyPad;
    case TextureId::Reeds: return PaintReedsBody;
    case TextureId::ReedsTop: return PaintReedsTop;
    case TextureId::Fern: return PaintFern;
    case TextureId::Bush: return PaintBush;
    case TextureId::MushroomRed: return PaintMushroomRed;
    case TextureId::MushroomBrown: return PaintMushroomBrown;
    case TextureId::GlowMushroom: return PaintGlowMushroom;
    case TextureId::Cornflower: return PaintCornflower;
    case TextureId::Daisy: return PaintDaisy;
    case TextureId::Allium: return PaintAllium;
    case TextureId::Tulip: return PaintTulip;
    case TextureId::PinkPetals: return PaintPinkPetals;
    case TextureId::Mud: return PaintMud;
    case TextureId::OakLogSideH: return PaintOakLogSideH;
    case TextureId::AutumnGrassTop: return PaintAutumnGrassTop;
    case TextureId::AutumnGrassSide: return PaintAutumnGrassSide;
    case TextureId::DryGrassTop: return PaintDryGrassTop;
    case TextureId::DryGrassSide: return PaintDryGrassSide;
    case TextureId::SwampGrassTop: return PaintSwampGrassTop;
    case TextureId::SwampGrassSide: return PaintSwampGrassSide;
    case TextureId::DryTallGrass: return PaintDryTallGrass;
    case TextureId::Stone: return PaintStone;
    case TextureId::Dirt: return PaintDirt;
    case TextureId::GrassTop: return PaintGrassTop;
    case TextureId::GrassSide: return PaintGrassSide;
    case TextureId::Sand: return PaintSand;
    case TextureId::Gravel: return PaintGravel;
    case TextureId::Water: return PaintWater;
    case TextureId::OakLogSide: return PaintOakLogSide;
    case TextureId::OakLogTop: return PaintOakLogTop;
    case TextureId::OakLeaves: return PaintOakLeaves;
    case TextureId::Snow: return PaintSnow;
    case TextureId::SnowyGrassSide: return PaintSnowyGrassSide;
    case TextureId::Ice: return PaintIce;
    case TextureId::Sandstone: return PaintSandstoneSide;
    case TextureId::SandstoneTop: return PaintSandstoneTop;
    case TextureId::Clay: return PaintClay;
    case TextureId::Cobblestone: return PaintCobblestone;
    case TextureId::Planks: return PaintPlanks;
    case TextureId::Glass: return PaintGlass;
    case TextureId::TallGrass: return PaintTallGrass;
    case TextureId::FlowerRed: return PaintFlowerRed;
    case TextureId::FlowerYellow: return PaintFlowerYellow;
    case TextureId::CactusSide: return PaintCactusSide;
    case TextureId::CactusTop: return PaintCactusTop;
    case TextureId::BirchLogSide: return PaintBirchLogSide;
    case TextureId::BirchLeaves: return PaintBirchLeaves;
    case TextureId::SpruceLogSide: return PaintSpruceLogSide;
    case TextureId::SpruceLeaves: return PaintSpruceLeaves;
    case TextureId::CoalOre: return PaintCoalOre;
    case TextureId::IronOre: return PaintIronOre;
    case TextureId::Bedrock: return PaintBedrock;
    case TextureId::Glowstone: return PaintGlowstone;
    case TextureId::MossyStone: return PaintMossyStone;

    // ---- Surface3 ----

    // ---- Underworld ----

    // ---- Gameplay ----

    default: return PaintStone;
    }
}

// ------------------------------------------------------------------------------------------------ mip chain
float SrgbToLinear(float c) { return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); }
float LinearToSrgb(float c) { return c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f; }

struct LinearLevel
{
    int size = 0;
    std::vector<float> rgba; // linear rgb (not premultiplied) + alpha 0..1
};

// All painted layers with their mips (8-bit sRGB, ready for upload) and the average colours.
struct TextureSet
{
    std::vector<std::vector<uint8_t>> mips[LAYER_COUNT]; // [layer][mip] -> size*size*4 bytes
    float avg[LAYER_COUNT][3] = {};
};

void BuildLayer(int layer, TextureSet& set)
{
    Img img;
    GetPainter(static_cast<TextureId>(layer))(img);

    static float lut[256];
    static std::once_flag lutOnce;
    std::call_once(lutOnce, [] {
        for (int i = 0; i < 256; ++i) lut[i] = SrgbToLinear(i / 255.0f);
    });

    bool cutout = false;
    int coveredTexels = 0;
    for (int i = 0; i < S * S; ++i)
    {
        int a = img.px[i * 4 + 3];
        if (a < 255) cutout = true;
        if (a >= 128) ++coveredTexels;
    }
    float targetCoverage = static_cast<float>(coveredTexels) / (S * S);

    // Average linear colour of mip 0 over opaque-ish texels.
    {
        double sum[3] = {};
        int n = 0;
        for (int i = 0; i < S * S; ++i)
        {
            if (img.px[i * 4 + 3] < 128) continue;
            for (int c = 0; c < 3; ++c) sum[c] += lut[img.px[i * 4 + c]];
            ++n;
        }
        for (int c = 0; c < 3; ++c) set.avg[layer][c] = n > 0 ? static_cast<float>(sum[c] / n) : 0.5f;
    }

    LinearLevel cur;
    cur.size = S;
    cur.rgba.resize(S * S * 4);
    for (int i = 0; i < S * S; ++i)
    {
        for (int c = 0; c < 3; ++c) cur.rgba[i * 4 + c] = lut[img.px[i * 4 + c]];
        cur.rgba[i * 4 + 3] = cutout ? img.px[i * 4 + 3] / 255.0f : 1.0f;
    }

    for (int mip = 0; mip < MIP_COUNT; ++mip)
    {
        const int size = cur.size;
        // Alpha-test coverage preservation: scale alpha so the fraction of texels with alpha >= 0.5 stays
        // equal to the one of mip 0.
        float alphaScale = 1.0f;
        if (cutout && mip > 0)
        {
            std::vector<float> a(static_cast<size_t>(size) * size);
            for (size_t i = 0; i < a.size(); ++i) a[i] = cur.rgba[i * 4 + 3];
            std::sort(a.begin(), a.end(), std::greater<float>());
            int want = static_cast<int>(std::lround(targetCoverage * static_cast<float>(a.size())));
            if (want > 0 && want <= static_cast<int>(a.size()))
            {
                float t = a[want - 1];
                if (t > 1e-4f) alphaScale = std::min(0.5f / t, 8.0f);
            }
        }
        std::vector<uint8_t> bytes(static_cast<size_t>(size) * size * 4);
        for (int i = 0; i < size * size; ++i)
        {
            for (int c = 0; c < 3; ++c)
                bytes[i * 4 + c] = static_cast<uint8_t>(std::lround(Clamp01(LinearToSrgb(Clamp01(cur.rgba[i * 4 + c]))) * 255.0f));
            float a = cutout ? Clamp01(cur.rgba[i * 4 + 3] * alphaScale) : 1.0f;
            bytes[i * 4 + 3] = static_cast<uint8_t>(std::lround(a * 255.0f));
        }
        set.mips[layer].push_back(std::move(bytes));

        if (mip + 1 == MIP_COUNT) break;
        // Box filter 2x2 in linear space, colour weighted by alpha so transparent texels don't darken the result.
        LinearLevel next;
        next.size = size / 2;
        next.rgba.resize(static_cast<size_t>(next.size) * next.size * 4);
        for (int y = 0; y < next.size; ++y)
            for (int x = 0; x < next.size; ++x)
            {
                float rgb[3] = {0, 0, 0}, asum = 0, wsum = 0;
                for (int dy = 0; dy < 2; ++dy)
                    for (int dx = 0; dx < 2; ++dx)
                    {
                        const float* p = &cur.rgba[((y * 2 + dy) * size + (x * 2 + dx)) * 4];
                        float w = p[3];
                        for (int c = 0; c < 3; ++c) rgb[c] += p[c] * w;
                        wsum += w;
                        asum += p[3];
                    }
                float* o = &next.rgba[(y * next.size + x) * 4];
                for (int c = 0; c < 3; ++c)
                {
                    if (wsum > 1e-6f) o[c] = rgb[c] / wsum;
                    else
                    {
                        float s = 0;
                        for (int dy = 0; dy < 2; ++dy)
                            for (int dx = 0; dx < 2; ++dx) s += cur.rgba[((y * 2 + dy) * size + (x * 2 + dx)) * 4 + c];
                        o[c] = s * 0.25f;
                    }
                }
                o[3] = asum * 0.25f;
            }
        cur = std::move(next);
    }
}

const TextureSet& GetTextureSet()
{
    static TextureSet set;
    static std::once_flag once;
    std::call_once(once, [] {
        for (int i = 0; i < LAYER_COUNT; ++i) BuildLayer(i, set);
    });
    return set;
}
} // namespace

bool CreateBlockTextureArray(ID3D11Device* device, ID3D11DeviceContext* /*ctx*/, ID3D11ShaderResourceView** outSrv)
{
    *outSrv = nullptr;
    const TextureSet& set = GetTextureSet();

    D3D11_TEXTURE2D_DESC td = {};
    td.Width = S;
    td.Height = S;
    td.MipLevels = MIP_COUNT;
    td.ArraySize = LAYER_COUNT;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    // Subresource index = mip + layer * MipLevels.
    std::vector<D3D11_SUBRESOURCE_DATA> init(static_cast<size_t>(LAYER_COUNT) * MIP_COUNT);
    for (int layer = 0; layer < LAYER_COUNT; ++layer)
        for (int mip = 0; mip < MIP_COUNT; ++mip)
        {
            D3D11_SUBRESOURCE_DATA& d = init[static_cast<size_t>(layer) * MIP_COUNT + mip];
            d.pSysMem = set.mips[layer][mip].data();
            d.SysMemPitch = static_cast<UINT>((S >> mip) * 4);
        }

    ID3D11Texture2D* tex = nullptr;
    HRESULT hr = device->CreateTexture2D(&td, init.data(), &tex);
    if (FAILED(hr))
    {
        LogError("CreateBlockTextureArray: CreateTexture2D failed (0x%08X)", static_cast<unsigned>(hr));
        return false;
    }
    D3D11_SHADER_RESOURCE_VIEW_DESC sv = {};
    sv.Format = td.Format;
    sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
    sv.Texture2DArray.MostDetailedMip = 0;
    sv.Texture2DArray.MipLevels = MIP_COUNT;
    sv.Texture2DArray.FirstArraySlice = 0;
    sv.Texture2DArray.ArraySize = LAYER_COUNT;
    hr = device->CreateShaderResourceView(tex, &sv, outSrv);
    tex->Release();
    if (FAILED(hr))
    {
        LogError("CreateBlockTextureArray: CreateShaderResourceView failed (0x%08X)", static_cast<unsigned>(hr));
        *outSrv = nullptr;
        return false;
    }
    return true;
}

void GetTextureAverageColor(int textureLayer, float outRgb[3])
{
    if (textureLayer < 0 || textureLayer >= LAYER_COUNT)
    {
        outRgb[0] = outRgb[1] = outRgb[2] = 0.5f;
        return;
    }
    const TextureSet& set = GetTextureSet();
    for (int c = 0; c < 3; ++c) outRgb[c] = set.avg[textureLayer][c];
}
