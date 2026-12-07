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
// Surface biomes, village building materials, furniture and monument blocks.

// Planks with a palette (same board layout as PaintPlanks).
void PaintPlanksP(Img& im, const Col (&pal)[4], uint32_t seed)
{
    Fill(im, [&](int x, int y) {
        int board = y / 8, ry = y % 8;
        int joint = static_cast<int>(Hash3(board, 0, seed) % 24) + 4;
        int xx = Wrap(x - joint, S);
        float shade = Rand01(board, xx >= 16 ? 1 : 0, seed + 1);
        float grain = VNoise(x + 0.5f, y + 0.5f, 3, 32, seed + 2 + board);
        Col c = StepRamp(pal, shade * 0.4f + grain * 0.45f + Rand01(x, y, seed + 3) * 0.15f, 6);
        if (ry == 7) c = Scale(c, 0.62f);
        else if (ry == 0) c = Scale(c, 1.06f);
        if (xx == 0) c = Scale(c, 0.66f);
        if ((xx == 2 || xx == S - 3) && (ry == 2 || ry == 5)) c = Scale(pal[0], 0.7f);
        return c;
    });
}

// Running-bond bricks: rows of rowH texels, bricks brickW wide, every other row offset by half a brick.
// Mortar is 1 px on the bottom/right edge; each brick gets its own tone and a light top-left rim.
void PaintBricksP(Img& im, const Col (&pal)[4], Col mortar, int rowH, int brickW, uint32_t seed, float noise = 0.25f)
{
    Fill(im, [&](int x, int y) {
        int row = y / rowH, ry = y % rowH;
        int xo = Wrap(x + ((row & 1) ? brickW / 2 : 0), S);
        int col = xo / brickW, rx = xo % brickW;
        if (ry == rowH - 1 || rx == brickW - 1) return Mix(mortar, Scale(mortar, 0.85f), Rand01(x, y, seed + 9));
        float tone = Rand01(col, row, seed);
        float t = tone * 0.5f + Fbm(x, y, seed + 1, 8) * noise + Rand01(x, y, seed + 2) * 0.2f + 0.1f;
        Col c = StepRamp(pal, t, 5);
        if (ry == 0 || rx == 0) c = Scale(c, 1.1f);
        else if (ry == rowH - 2 || rx == brickW - 2) c = Scale(c, 0.86f);
        return c;
    });
}

// Overlapping scalloped roof tiles in rows of 8 texels; the round bottom edge of each tile is shaded.
void PaintRoofP(Img& im, const Col (&pal)[5], uint32_t seed)
{
    Fill(im, [&](int x, int y) {
        int row = y / 8, ry = y % 8;
        int xo = Wrap(x + ((row & 1) ? 4 : 0), S);
        int tile = xo / 8;
        float u = (xo % 8 + 0.5f) / 8.0f - 0.5f;          // -0.5..0.5 across the tile
        float bottom = 6.6f - 2.6f * (4.0f * u * u);      // scalloped lower edge
        float tone = Rand01(tile, row, seed);
        float t = 0.75f - ry / 10.0f + tone * 0.25f + Rand01(x, y, seed + 1) * 0.12f - std::fabs(u) * 0.25f;
        Col c = StepRamp(pal, t, 6);
        if (ry > bottom) c = Scale(pal[0], 0.7f); // shadow cast on the row below
        else if (ry > bottom - 1.0f) c = Scale(c, 0.8f);
        if (std::fabs(u) > 0.44f && ry <= bottom) c = Scale(c, 0.82f);
        return c;
    });
}

void PaintJungleLogSide(Img& im)
{
    static const Col pal[] = {C(48, 38, 22), C(68, 54, 30), C(88, 70, 40), C(106, 86, 50), C(124, 102, 60)};
    PaintBark(im, pal, 1301);
    for (int y = 0; y < S; ++y)
        for (int x = 0; x < S; ++x)
            if (Fbm(x, y, 1302, 4) > 0.6f && Rand01(x, y, 1303) > 0.35f)
                im.Put(x, y, Mix(C(58, 104, 34), C(96, 146, 50), Rand01(x, y, 1304)));
}
void PaintJungleLeaves(Img& im)
{
    static const Col pal[] = {C(14, 70, 24), C(22, 96, 30), C(34, 124, 38), C(52, 150, 46), C(80, 176, 60)};
    PaintLeaves(im, pal, 1311, 0.28f, false);
}
const Col kJungleGrass[5] = {C(34, 104, 34), C(44, 126, 40), C(58, 148, 46), C(74, 168, 54), C(98, 186, 66)};
void PaintJungleGrassTop(Img& im) { PaintGrassTopPal(im, kJungleGrass, 1321, C(40, 160, 110), 0.04f); }
void PaintJungleGrassSide(Img& im) { PaintGrassSide(im, kJungleGrass); }

void PaintBamboo(Img& im)
{
    static const int xs[3] = {5, 15, 24};
    for (int b = 0; b < 3; ++b)
    {
        int x0 = xs[b], w = b == 1 ? 3 : 2;
        int nodeOff = (b * 3) % 8;
        for (int y = 0; y < S; ++y)
        {
            bool node = (y + nodeOff) % 8 == 0;
            for (int i = 0; i < w; ++i)
            {
                Col c = Mix(C(120, 176, 60), C(70, 128, 40), static_cast<float>(i) / w);
                c = Mix(c, C(150, 196, 84), Rand01(b, y, 1331) * 0.25f);
                if (node) c = Scale(c, 0.68f);
                im.Put(x0 + i, y, c);
            }
            if (node) im.Put(x0 + w, y, C(64, 104, 34));
        }
        // Slender leaves sprouting from a node.
        int ly = 8 - nodeOff + 8 * (b % 2) + 2;
        int dir = (b & 1) ? -1 : 1;
        for (int k = 0; k < 7; ++k)
        {
            Col c = Mix(C(60, 130, 44), C(132, 190, 70), k / 7.0f);
            int px = x0 + (dir > 0 ? w : -1) + dir * k, py = ly - k / 2;
            im.Put(px, py, c);
            if (k > 0 && k < 5) im.Put(px, py + 1, Scale(c, 0.8f));
        }
    }
}

void PaintPalmLogSide(Img& im)
{
    static const Col pal[] = {C(118, 92, 60), C(140, 112, 74), C(160, 130, 88), C(180, 150, 104), C(196, 168, 120)};
    Fill(im, [](int x, int y) {
        int ry = y % 4;
        int chev = (x + (y / 4) * 2) % 8;
        float t = 0.55f + Rand01(x, y, 1341) * 0.25f - ry * 0.12f + VNoise(x + 0.5f, y + 0.5f, 4, 8, 1342) * 0.2f;
        Col c = StepRamp(pal, t, 5);
        if (ry == 3 || (ry == 2 && (chev == 0 || chev == 7))) c = Scale(c, 0.68f); // ring scale edge
        return c;
    });
}
void PaintPalmLeaves(Img& im)
{
    static const Col pal[] = {C(46, 110, 30), C(68, 140, 36), C(96, 168, 44), C(128, 190, 56), C(160, 208, 80)};
    // Diagonal fronds: a dark rib with leaflets angled along it, gaps between fronds.
    for (int y = 0; y < S; ++y)
        for (int x = 0; x < S; ++x)
        {
            int d = Wrap(x + y, 8);                         // distance to the frond rib across the diagonal (tiles)
            int along = Wrap(x - y, S);
            bool leaflet = d >= 1 && d <= 4 && ((along + d) % 3 != 0);
            bool rib = d == 0;
            if (!leaflet && !rib)
            {
                im.Put(x, y, C(0, 0, 0), 0);
                continue;
            }
            float t = rib ? 0.15f : 0.35f + (4 - d) * 0.12f + Rand01(x, y, 1351) * 0.25f;
            Col c = StepRamp(pal, t, 6);
            if (Rand01(x, y, 1352) > 0.93f) c = C(196, 206, 96);
            im.Put(x, y, c);
        }
}

// Coral: bumpy polyps (Voronoi cells with bright centres and deep gaps).
void PaintCoral(Img& im, const Col (&pal)[5], uint32_t seed)
{
    Fill(im, [&](int x, int y) {
        Vor v = Voronoi(x + 0.5f, y + 0.5f, 6, seed);
        float centre = Clamp01(1.0f - v.f1 / 3.6f);
        float light = Clamp01(0.5f - (v.dx + v.dy) * 0.08f);
        float t = centre * 0.5f + light * 0.3f + Rand01(x, y, seed + 1) * 0.2f;
        Col c = StepRamp(pal, t, 6);
        if (v.f2 - v.f1 < 1.0f) c = Scale(pal[0], 0.7f);
        if (v.f1 < 0.9f) c = Mix(c, C(255, 250, 240), 0.35f); // polyp mouth highlight
        return c;
    });
}
void PaintCoralPink(Img& im)
{
    static const Col pal[] = {C(150, 50, 90), C(198, 80, 124), C(232, 116, 156), C(246, 156, 186), C(252, 196, 214)};
    PaintCoral(im, pal, 1361);
}
void PaintCoralOrange(Img& im)
{
    static const Col pal[] = {C(170, 70, 28), C(214, 106, 40), C(240, 142, 58), C(250, 178, 86), C(255, 210, 130)};
    PaintCoral(im, pal, 1371);
}
void PaintCoralBlue(Img& im)
{
    static const Col pal[] = {C(60, 56, 150), C(88, 90, 196), C(120, 128, 226), C(156, 166, 244), C(196, 204, 255)};
    PaintCoral(im, pal, 1381);
}

void PaintSeashells(Img& im)
{
    static const Col tints[4] = {C(250, 232, 210), C(248, 196, 176), C(244, 176, 196), C(236, 220, 186)};
    for (int n = 0; n < 6; ++n)
    {
        float cx = 4.0f + Rand01(n, 0, 1391) * 24.0f, cy = 4.0f + Rand01(n, 1, 1391) * 24.0f;
        Col base = tints[n % 4];
        if (n == 5) // small spiral shell
        {
            for (int y = -3; y <= 3; ++y)
                for (int x = -3; x <= 3; ++x)
                {
                    float r = std::sqrt(static_cast<float>(x * x + y * y));
                    if (r > 3.2f) continue;
                    float a = std::atan2(static_cast<float>(y), static_cast<float>(x));
                    float sp = std::fmod(r - a * 0.5f + 20.0f, 1.6f);
                    Col c = sp < 0.5f ? Scale(base, 0.7f) : base;
                    if (r > 2.5f) c = Scale(base, 0.62f);
                    im.Put(static_cast<int>(cx) + x, static_cast<int>(cy) + y, c);
                }
            continue;
        }
        // Scallop fan opening upwards: ribs radiate from the hinge at the bottom.
        float rad = 3.0f + Rand01(n, 2, 1391) * 1.6f;
        for (int y = -5; y <= 1; ++y)
            for (int x = -5; x <= 5; ++x)
            {
                float dx = x + 0.5f, dy = y + 0.5f;
                float r = std::sqrt(dx * dx + dy * dy);
                if (r > rad + 0.4f || dy > 0.8f || std::fabs(dx) > -dy * 1.4f + 1.4f) continue;
                float a = std::atan2(dx, -dy);
                Col c = Mix(base, Scale(base, 0.8f), static_cast<float>(static_cast<int>((a + 2.0f) * 4.0f) & 1));
                if (r > rad - 0.6f) c = Scale(base, 0.66f);
                im.Put(static_cast<int>(cx) + x, static_cast<int>(cy) + y, c);
            }
    }
}

void PaintDeadBush(Img& im)
{
    // Recursive-ish twigs: a few branches from the base that fork once.
    for (int b = 0; b < 5; ++b)
    {
        float a = (b - 2) * 0.42f + (Rand01(b, 0, 1401) - 0.5f) * 0.25f;
        float len = 12.0f + Rand01(b, 1, 1401) * 10.0f;
        float x = 16.0f, y = 31.0f;
        for (float t = 0.0f; t < len; t += 0.5f)
        {
            x += std::sin(a) * 0.5f;
            y -= std::cos(a) * 0.5f;
            Col c = Mix(C(92, 70, 48), C(150, 124, 92), t / len);
            im.Put(static_cast<int>(x), static_cast<int>(y), c);
            if (t < 3.0f) im.Put(static_cast<int>(x) + 1, static_cast<int>(y), Scale(c, 0.8f));
            if (std::fabs(t - len * 0.55f) < 0.3f) // fork
            {
                float fa = a + ((b & 1) ? 0.7f : -0.7f), fx = x, fy = y;
                for (float k = 0.0f; k < len * 0.4f; k += 0.5f)
                {
                    fx += std::sin(fa) * 0.5f;
                    fy -= std::cos(fa) * 0.5f;
                    im.Put(static_cast<int>(fx), static_cast<int>(fy), Mix(C(110, 86, 60), C(164, 138, 104), k / len));
                }
            }
        }
    }
}

void PaintPowderSnow(Img& im)
{
    static const Col pal[] = {C(226, 230, 248), C(238, 242, 254), C(246, 249, 255), C(252, 253, 255)};
    Fill(im, [](int x, int y) {
        float n = Contrast(Fbm(x, y, 1411, 3), 1.4f);
        Col c = StepRamp(pal, n * 0.75f + Rand01(x, y, 1412) * 0.25f, 5);
        if (Fbm(x, y, 1413, 4) < 0.36f) c = Mix(c, C(214, 214, 246), 0.4f); // soft lavender hollows
        if (Rand01(x, y, 1414) > 0.98f) c = C(255, 255, 255);
        if (Rand01(x, y, 1415) > 0.993f) c = C(196, 230, 255); // sparkle
        return c;
    });
}
void PaintPackedIce(Img& im)
{
    static const Col pal[] = {C(108, 150, 214), C(126, 168, 226), C(146, 186, 236), C(170, 206, 244)};
    Fill(im, [](int x, int y) {
        float n = Contrast(Fbm(x, y, 1421, 4), 1.6f);
        Col c = StepRamp(pal, n * 0.7f + Rand01(x, y, 1422) * 0.3f, 5);
        Vor v = Voronoi(x + 0.5f, y + 0.5f, 4, 1423);
        if (v.f2 - v.f1 < 0.7f) c = Mix(c, C(214, 236, 255), 0.6f); // pale fracture lines
        if (Rand01(x / 2, y / 2, 1424) > 0.96f) c = Mix(c, C(230, 244, 255), 0.5f); // bubbles
        return c;
    });
}

void PaintChiseledSandstone(Img& im)
{
    PaintSandstoneSide(im);
    const Col carve = C(150, 128, 82), hi = C(236, 224, 184);
    for (int y = 0; y < S; ++y)
        for (int x = 0; x < S; ++x)
        {
            int e = std::min(std::min(x, S - 1 - x), std::min(y, S - 1 - y));
            float dx = x + 0.5f - 16.0f, dy = y + 0.5f - 16.0f;
            float r = std::sqrt(dx * dx + dy * dy);
            bool frame = e == 2;
            bool ring = std::fabs(r - 7.5f) < 0.6f;
            bool eye = std::fabs(dx) < 4.5f && std::fabs(dy) < 2.0f - std::fabs(dx) * 0.3f;
            bool pupil = r < 1.3f;
            float a = std::atan2(dy, dx);
            bool ray = r > 9.0f && r < 12.0f && std::fabs(std::remainder(a, 3.14159f / 4.0f)) < 0.12f;
            if (frame || ring || ray || (eye && !pupil)) im.Put(x, y, carve);
            else if (e == 3 || std::fabs(r - 8.5f) < 0.5f) im.Put(x, y, Mix(im.Get(x, y), hi, 0.5f));
            if (pupil) im.Put(x, y, C(120, 96, 56));
        }
}
void PaintSandstoneBricks(Img& im)
{
    static const Col pal[] = {C(198, 178, 126), C(210, 192, 140), C(220, 204, 154), C(230, 216, 170)};
    PaintBricksP(im, pal, C(160, 140, 96), 8, 16, 1431, 0.15f);
}

void PaintMangroveRoots(Img& im)
{
    for (int y = 0; y < S; ++y)
        for (int x = 0; x < S; ++x) im.Put(x, y, C(0, 0, 0), 0);
    // Thick wavy root strands in two diagonal directions.
    for (int r = 0; r < 6; ++r)
    {
        bool dirA = r < 3;
        float off = r % 3 * 10.7f + Rand01(r, 0, 1441) * 4.0f;
        for (int t = 0; t < S; ++t)
        {
            float wob = std::sin(t * 0.35f + r) * 1.6f;
            int x = Wrap(static_cast<int>(off + (dirA ? t : -t) * 0.6f + wob), S), y = t;
            for (int w = -1; w <= 1; ++w)
            {
                Col c = Mix(C(118, 66, 44), C(84, 46, 32), (w + 1) / 2.0f);
                c = Mix(c, C(146, 92, 62), Rand01(x + w, y, 1442) * 0.3f);
                im.Put(Wrap(x + w, S), y, c);
            }
        }
    }
}

void PaintGlowWorms(Img& im)
{
    for (int k = 0; k < 7; ++k)
    {
        int x = 2 + k * 4 + static_cast<int>(Rand01(k, 0, 1451) * 3.0f);
        int len = 8 + static_cast<int>(Rand01(k, 1, 1451) * 20.0f);
        for (int y = 0; y < len; ++y) im.Put(x, y, C(30, 46, 54));
        // Glowing droplet: bright core, softer rim.
        for (int dy = -1; dy <= 2; ++dy)
            for (int dx = -1; dx <= 1; ++dx)
            {
                bool core = dx == 0 && (dy == 0 || dy == 1);
                if (!core && (std::abs(dx) + std::abs(dy - 0) > 2 || dy == 2)) continue;
                im.Put(x + dx, len + dy, core ? C(200, 250, 255) : C(70, 170, 220));
            }
        if (Rand01(k, 2, 1451) > 0.5f) im.Put(x, len / 2, C(90, 190, 230)); // a smaller bead on the thread
    }
}

void PaintCopperOre(Img& im)
{
    static const Col pal[] = {C(150, 80, 40), C(206, 120, 62), C(240, 164, 100)};
    PaintOre(im, pal, 1461, 8);
    for (int y = 0; y < S; ++y) // verdigris specks around the copper
        for (int x = 0; x < S; ++x)
            if (Rand01(x, y, 1462) > 0.975f) im.Put(x, y, C(84, 170, 150));
}
void PaintGoldOre(Img& im)
{
    static const Col pal[] = {C(196, 138, 24), C(240, 196, 52), C(255, 240, 140)};
    PaintOre(im, pal, 1471, 7);
}

void PaintStoneBricks(Img& im)
{
    static const Col pal[] = {C(108, 108, 112), C(122, 122, 126), C(136, 136, 140), C(150, 150, 154)};
    PaintBricksP(im, pal, C(78, 78, 82), 8, 16, 1481, 0.3f);
    for (int y = 0; y < S; ++y)
        for (int x = 0; x < S; ++x)
            if (std::fabs(Fbm(x, y, 1482, 4) - 0.5f) < 0.012f) im.Put(x, y, Scale(im.Get(x, y), 0.8f));
}
void PaintBricks(Img& im)
{
    static const Col pal[] = {C(150, 64, 48), C(170, 78, 58), C(186, 94, 68), C(200, 110, 80)};
    PaintBricksP(im, pal, C(196, 184, 168), 8, 12, 1491, 0.2f);
}
void PaintPlaster(Img& im)
{
    static const Col pal[] = {C(222, 210, 188), C(230, 220, 200), C(238, 230, 212), C(244, 238, 222)};
    Fill(im, [](int x, int y) {
        float n = Contrast(Fbm(x, y, 1501, 3), 1.3f);
        Col c = StepRamp(pal, n * 0.8f + Rand01(x, y, 1502) * 0.2f, 5);
        if (std::fabs(Fbm(x, y, 1503, 2) - 0.5f) < 0.01f && y > 10) c = Scale(c, 0.88f); // hairline crack
        return c;
    });
}
void PaintDarkPlanks(Img& im)
{
    static const Col pal[] = {C(70, 48, 30), C(84, 58, 36), C(98, 68, 42), C(112, 80, 50)};
    PaintPlanksP(im, pal, 1511);
}
void PaintCherryPlanks(Img& im)
{
    static const Col pal[] = {C(196, 128, 120), C(212, 146, 136), C(224, 164, 152), C(236, 182, 170)};
    PaintPlanksP(im, pal, 1521);
}
void PaintThatch(Img& im)
{
    static const Col pal[] = {C(150, 112, 44), C(178, 138, 56), C(202, 162, 70), C(222, 186, 92), C(236, 208, 120)};
    Fill(im, [](int x, int y) {
        int row = y / 8, ry = y % 8;
        float strand = VNoise(x + 0.5f + row * 3.0f, y + 0.5f, 32, 2, 1531);
        float t = strand * 0.55f + Rand01(x, y, 1532) * 0.2f + (7 - ry) * 0.035f;
        Col c = StepRamp(pal, t, 6);
        if (ry == 7 || (ry == 6 && Rand01(x, row, 1533) > 0.5f)) c = Scale(c, 0.66f); // layer shadow
        return c;
    });
}
void PaintRoofRed(Img& im)
{
    static const Col pal[] = {C(120, 42, 32), C(156, 58, 40), C(184, 76, 50), C(206, 98, 64), C(224, 124, 84)};
    PaintRoofP(im, pal, 1541);
}
void PaintRoofBlue(Img& im)
{
    static const Col pal[] = {C(46, 62, 96), C(60, 82, 122), C(76, 102, 146), C(96, 124, 166), C(122, 150, 186)};
    PaintRoofP(im, pal, 1551);
}
void PaintRoofPink(Img& im)
{
    static const Col pal[] = {C(168, 82, 112), C(200, 108, 140), C(224, 136, 166), C(238, 164, 188), C(248, 194, 210)};
    PaintRoofP(im, pal, 1561);
}
void PaintPathTop(Img& im)
{
    static const Col pal[] = {C(142, 112, 74), C(158, 126, 84), C(172, 140, 96), C(186, 154, 108)};
    Fill(im, [](int x, int y) {
        float n = Contrast(Fbm(x, y, 1571, 4), 1.6f);
        Col c = StepRamp(pal, n * 0.6f + Rand01(x, y, 1572) * 0.4f, 5);
        if (Rand01(x / 2, y / 2, 1573) > 0.94f) c = Mix(c, C(176, 168, 156), 0.6f); // pebbles
        int e = std::min(std::min(x, S - 1 - x), std::min(y, S - 1 - y));
        if (e < 2 && Rand01(x, y, 1574) > 0.75f) c = Mix(c, C(96, 150, 54), 0.7f); // grass creeping in
        return c;
    });
}

// Warm oak used by furniture sprites.
Col FurnitureWood(int x, int y, uint32_t seed, float shade = 0.5f)
{
    static const Col pal[] = {C(112, 80, 44), C(140, 104, 60), C(166, 126, 74), C(188, 148, 90)};
    return StepRamp(pal, shade * 0.6f + VNoise(x + 0.5f, y + 0.5f, 3, 16, seed) * 0.3f + Rand01(x, y, seed + 1) * 0.1f, 5);
}
// Draws an outlined wooden rectangle [x0,x1]x[y0,y1] (inclusive).
void WoodRect(Img& im, int x0, int y0, int x1, int y1, uint32_t seed, float shade = 0.5f)
{
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x)
        {
            Col c = FurnitureWood(x, y, seed, shade);
            if (y == y0 || x == x0) c = Scale(c, 1.1f);
            if (y == y1 || x == x1) c = Scale(c, 0.62f);
            im.Put(x, y, c);
        }
}

void PaintFenceSide(Img& im)
{
    WoodRect(im, 0, 7, 31, 10, 1581, 0.55f);
    WoodRect(im, 0, 19, 31, 22, 1582, 0.5f);
    WoodRect(im, 13, 0, 18, 31, 1583, 0.6f);
}
void PaintFenceTop(Img& im)
{
    static const Col wood[] = {C(150, 115, 66), C(172, 136, 80), C(190, 153, 94), C(205, 168, 108)};
    for (int y = 13; y <= 18; ++y)
        for (int x = 13; x <= 18; ++x)
        {
            Col c = StepRamp(wood, Rand01(x, y, 1591), 4);
            if (x == 13 || y == 13 || x == 18 || y == 18) c = C(96, 70, 40);
            im.Put(x, y, c);
        }
}

void PaintLantern(Img& im)
{
    const Col iron = C(28, 24, 22), ironHi = C(48, 42, 38);
    for (int y = 0; y < 8; ++y) im.Put(15 + (y & 1), y, iron); // chain
    for (int x = 13; x <= 18; ++x) im.Put(x, 8, ironHi);     // ring
    for (int y = 9; y <= 11; ++y)
        for (int x = 10 + (11 - y); x <= 21 - (11 - y); ++x) im.Put(x, y, y == 9 ? ironHi : iron); // cap
    for (int y = 12; y <= 25; ++y)
        for (int x = 10; x <= 21; ++x)
        {
            bool frame = x == 10 || x == 21 || x == 15 || x == 16 || y == 12 || y == 25;
            if (frame)
            {
                im.Put(x, y, iron);
                continue;
            }
            float dx = x + 0.5f - 16.0f, dy = y + 0.5f - 19.0f;
            float r = std::sqrt(dx * dx * 1.6f + dy * dy);
            Col glass = Mix(C(255, 236, 150), C(230, 130, 40), Clamp01(r / 7.0f));
            im.Put(x, y, glass);
        }
    for (int x = 11; x <= 20; ++x) im.Put(x, 26, iron); // base
    for (int x = 13; x <= 18; ++x) im.Put(x, 27, ironHi);
}
void PaintPaperLantern(Img& im)
{
    Fill(im, [](int x, int y) {
        float dx = x + 0.5f - 16.0f, dy = y + 0.5f - 16.0f;
        float r = std::sqrt(dx * dx + dy * dy) / 16.0f;
        Col c = Mix(C(255, 214, 140), C(226, 96, 58), Clamp01(r * 1.1f));
        c = Mix(c, Scale(c, 0.9f), Rand01(x, y, 1601) * 0.4f);
        if (y % 6 == 2) c = Scale(c, 0.72f); // bamboo ribs
        if (y < 3 || y > 28) c = C(70, 34, 24); // dark caps
        return c;
    });
}

void PaintBedSide(Img& im)
{
    Fill(im, [](int x, int y) {
        if (y >= 22) // wooden frame
        {
            Col c = FurnitureWood(x, y, 1611, 0.35f);
            if (y == 22) c = Scale(c, 1.12f);
            if ((x < 3 || x > 28) && y >= 22) c = Scale(c, 0.8f);
            return c;
        }
        if (y < 4) return Mix(C(244, 240, 232), C(220, 214, 204), Rand01(x, y, 1612) * 0.5f); // sheet
        Col q = Mix(C(198, 70, 78), C(174, 52, 64), Rand01(x / 4, y / 4, 1613));
        if ((x + y / 3) % 8 == 0) q = Scale(q, 0.85f); // quilting stitches
        if (y == 21) q = Scale(q, 0.7f);
        return q;
    });
}
void PaintBedTop(Img& im)
{
    static const Col patch[3] = {C(204, 76, 84), C(232, 140, 140), C(240, 220, 196)};
    Fill(im, [](int x, int y) {
        if (y < 9)
        {
            Col p = Mix(C(250, 248, 242), C(222, 218, 210), Rand01(x, y, 1621) * 0.4f);
            if (y == 0 || y == 8 || x < 3 || x > 28) p = Scale(p, 0.86f);
            return p;
        }
        int px = x / 8, py = (y - 9) / 8;
        Col c = patch[Hash3(px, py, 1622) % 3];
        c = Mix(c, Scale(c, 0.9f), Rand01(x, y, 1623));
        if (x % 8 == 0 || (y - 9) % 8 == 0) c = Scale(c, 0.8f);
        if (y == 9) c = Scale(c, 0.7f);
        return c;
    });
}
void PaintTableSide(Img& im)
{
    WoodRect(im, 0, 0, 31, 5, 1631, 0.6f);
    WoodRect(im, 2, 6, 5, 31, 1632, 0.45f);
    WoodRect(im, 26, 6, 29, 31, 1633, 0.45f);
}
void PaintBookshelf(Img& im)
{
    static const Col books[6] = {C(150, 60, 56), C(66, 96, 140), C(84, 128, 74), C(196, 160, 80), C(120, 76, 130), C(176, 110, 70)};
    Fill(im, [](int x, int y) {
        bool frame = y < 2 || y > 29 || (y >= 15 && y <= 16) || x < 2 || x > 29;
        if (frame) return FurnitureWood(x, y, 1641, 0.45f);
        int shelf = y < 15 ? 0 : 1;
        int top = shelf == 0 ? 2 : 17, bottom = shelf == 0 ? 14 : 29;
        // Book index from x with varied widths.
        int bx = (x - 2) / 3 + shelf * 7;
        uint32_t h = Hash3(bx, shelf, 1642);
        int bookTop = top + static_cast<int>(h % 4);
        if (y < bookTop) return Scale(FurnitureWood(x, y, 1643, 0.2f), 0.55f); // back of the shelf
        Col c = books[(h >> 8) % 6];
        if ((x - 2) % 3 == 2) c = Scale(c, 0.7f);
        if (y == bookTop + 2 || y == bottom - 2) c = Mix(c, C(230, 210, 150), 0.5f); // gilt bands
        return c;
    });
}
void PaintTaskBoard(Img& im)
{
    WoodRect(im, 5, 18, 8, 31, 1651, 0.4f);
    WoodRect(im, 23, 18, 26, 31, 1652, 0.4f);
    for (int y = 0; y <= 21; ++y)
        for (int x = 0; x < S; ++x)
        {
            bool frame = y < 2 || y > 19 || x < 2 || x > 29;
            Col c = frame ? FurnitureWood(x, y, 1653, 0.5f)
                          : Mix(C(176, 132, 84), C(150, 108, 64), Rand01(x, y, 1654) * 0.7f); // cork
            if (frame && (y == 21 || x == 31)) c = Scale(c, 0.6f);
            im.Put(x, y, c);
        }
    const int notes[4][2] = {{4, 4}, {16, 3}, {9, 11}, {21, 11}};
    for (int n = 0; n < 4; ++n)
    {
        int nx = notes[n][0], ny = notes[n][1];
        Col paper = n % 2 ? C(250, 238, 190) : C(246, 244, 232);
        for (int y = 0; y < 7; ++y)
            for (int x = 0; x < 8; ++x)
            {
                Col c = paper;
                if (y >= 2 && y % 2 == 0 && x >= 1 && x <= 6 - (y == 6 ? 2 : 0)) c = C(120, 110, 100); // text
                if (x == 7 || y == 6) c = Scale(paper, 0.85f);
                im.Put(nx + x, ny + y, c);
            }
        im.Put(nx + 3, ny, C(210, 40, 40));
        im.Put(nx + 4, ny, C(170, 24, 30));
    }
}
void PaintChestSide(Img& im)
{
    static const Col pal[] = {C(64, 40, 24), C(80, 52, 30), C(96, 64, 38), C(110, 76, 46)};
    PaintPlanksP(im, pal, 1661);
    const Col gold = C(214, 170, 64), goldDark = C(150, 110, 36);
    for (int y = 0; y < S; ++y)
        for (int x = 0; x < S; ++x)
        {
            bool band = x < 3 || x > 28 || y == 11 || y == 12;
            bool lock = x >= 13 && x <= 18 && y >= 9 && y <= 17;
            if (band) im.Put(x, y, (x == 2 || x == 29 || y == 12) ? goldDark : gold);
            if (lock) im.Put(x, y, (x == 13 || y == 9) ? C(250, 220, 120) : (x == 18 || y == 17) ? goldDark : gold);
        }
    im.Put(15, 13, C(30, 20, 14));
    im.Put(16, 13, C(30, 20, 14));
    im.Put(15, 14, C(30, 20, 14));
}
void PaintMailbox(Img& im)
{
    WoodRect(im, 14, 14, 17, 31, 1671, 0.4f);
    for (int y = 4; y <= 14; ++y)
        for (int x = 7; x <= 24; ++x)
        {
            float dy = std::max(0.0f, 8.0f - y);
            if (x < 7 + dy * 0.6f && y < 8) continue;
            if (x > 24 - dy * 0.6f && y < 8) continue;
            Col c = Mix(C(110, 160, 220), C(70, 116, 186), Clamp01((x - 7) / 18.0f + (y - 4) / 20.0f));
            if (y == 14 || x == 24) c = Scale(c, 0.7f);
            if (y == 4 || x == 7) c = Scale(c, 1.12f);
            if (x == 9 && y > 8 && y < 13) c = C(40, 60, 100); // slot
            im.Put(x, y, c);
        }
    for (int y = 1; y <= 9; ++y) im.Put(25, y, C(80, 80, 84)); // flag pole
    for (int y = 1; y <= 4; ++y)
        for (int x = 26; x <= 29; ++x) im.Put(x, y, y == 4 ? C(170, 30, 34) : C(222, 52, 48));
}
void PaintBarrelSide(Img& im)
{
    Fill(im, [](int x, int y) {
        int stave = x / 5;
        Col c = FurnitureWood(x, y, 1681 + stave, 0.3f + Rand01(stave, 0, 1682) * 0.5f);
        if (x % 5 == 4) c = Scale(c, 0.6f);
        float bulge = 1.0f - std::fabs(y + 0.5f - 16.0f) / 32.0f;
        c = Scale(c, 0.8f + 0.25f * bulge);
        if (y == 5 || y == 6 || y == 25 || y == 26) c = (y == 5 || y == 25) ? C(84, 84, 90) : C(52, 52, 58); // hoops
        return c;
    });
}
void PaintHaySide(Img& im)
{
    static const Col pal[] = {C(170, 132, 40), C(196, 158, 52), C(218, 182, 70), C(234, 204, 96), C(244, 222, 130)};
    Fill(im, [](int x, int y) {
        float strand = VNoise(x + 0.5f, y + 0.5f, 4, 32, 1691);
        Col c = StepRamp(pal, strand * 0.6f + Rand01(x, y, 1692) * 0.4f, 6);
        if ((x >= 7 && x <= 8) || (x >= 23 && x <= 24)) c = x % 2 ? Scale(C(150, 96, 40), 0.8f) : C(150, 96, 40); // twine
        return c;
    });
}
void PaintBenchSide(Img& im)
{
    WoodRect(im, 2, 0, 4, 31, 1701, 0.4f);
    WoodRect(im, 27, 0, 29, 31, 1702, 0.4f);
    WoodRect(im, 0, 2, 31, 5, 1703, 0.6f);
    WoodRect(im, 0, 10, 31, 14, 1704, 0.65f);
}
void PaintAwning(Img& im)
{
    Fill(im, [](int x, int y) {
        bool red = (x / 4) % 2 == 0;
        Col c = red ? C(206, 72, 66) : C(244, 232, 210);
        c = Mix(c, Scale(c, 0.9f), Rand01(x, y, 1711));
        if (y > 26)
        {
            float u = (x % 8 + 0.5f) / 8.0f - 0.5f;
            if (y > 29 - 4.0f * u * u * 4.0f) c = Scale(c, 0.6f);
        }
        return c;
    });
}
void PaintMarble(Img& im)
{
    static const Col pal[] = {C(222, 220, 216), C(232, 230, 226), C(240, 238, 236), C(248, 247, 245)};
    Fill(im, [](int x, int y) {
        float n = Fbm(x, y, 1721, 3);
        Col c = StepRamp(pal, n * 0.6f + Rand01(x, y, 1722) * 0.4f, 5);
        float vein = std::fabs(std::sin((x * 0.4f + y * 0.25f) + Fbm(x, y, 1723, 4) * 9.0f));
        if (vein < 0.08f) c = Mix(c, C(160, 160, 168), 0.6f);
        return c;
    });
}
void PaintPillarSide(Img& im)
{
    Fill(im, [](int x, int y) {
        Col c = Mix(C(234, 232, 228), C(246, 245, 242), Rand01(x, y, 1731));
        if (y < 4 || y > 27)
        {
            if (y == 3 || y == 28) c = Scale(c, 0.78f);
            if (y == 0 || y == 31) c = Scale(c, 0.9f);
            return c;
        }
        int f = x % 4;
        if (f == 0) c = Scale(c, 0.82f);
        else if (f == 1) c = Scale(c, 1.02f);
        else if (f == 3) c = Scale(c, 0.92f);
        return c;
    });
}
void PaintAncientBricks(Img& im)
{
    static const Col pal[] = {C(84, 104, 102), C(98, 120, 116), C(112, 134, 128), C(128, 148, 140)};
    PaintBricksP(im, pal, C(56, 66, 66), 16, 16, 1741, 0.3f);
    for (int y = 0; y < S; ++y)
        for (int x = 0; x < S; ++x)
        {
            int ry = y % 16, rx = Wrap(x + ((y / 16) & 1 ? 8 : 0), S) % 16;
            bool glyph = (ry == 7 || ry == 8) && rx > 3 && rx < 12 && ((rx / 2) & 1); // carved band
            if (glyph) im.Put(x, y, Scale(im.Get(x, y), 0.74f));
            if (Rand01(x, y, 1742) > 0.97f && Fbm(x, y, 1743, 4) > 0.55f) im.Put(x, y, C(80, 120, 60)); // moss
        }
}
void PaintRuneStone(Img& im)
{
    Fill(im, [](int x, int y) {
        float n = Fbm(x, y, 1751, 4);
        return Mix(C(22, 26, 38), C(44, 50, 66), n);
    });
    // Runes: short strokes on a 4x4 grid of glyph cells.
    for (int gy = 0; gy < 4; ++gy)
        for (int gx = 0; gx < 4; ++gx)
        {
            uint32_t h = Hash3(gx, gy, 1752);
            int ox = gx * 8 + 2, oy = gy * 8 + 2;
            for (int s = 0; s < 3; ++s)
            {
                int kind = (h >> (s * 4)) % 4;
                for (int i = 0; i < 4; ++i)
                {
                    int px = ox + (kind == 0 ? i : kind == 1 ? 0 : kind == 2 ? i : 3);
                    int py = oy + (kind == 0 ? s : kind == 1 ? i : kind == 2 ? i : i);
                    im.Put(px, py, i == 0 ? C(200, 250, 255) : C(90, 200, 230));
                }
            }
        }
}
void PaintLoreTablet(Img& im)
{
    Fill(im, [](int x, int y) {
        int e = std::min(std::min(x, S - 1 - x), std::min(y, S - 1 - y));
        Col c = Mix(C(150, 150, 140), C(176, 174, 162), Fbm(x, y, 1761, 4));
        if (e < 3) c = Scale(c, e == 0 ? 0.7f : 1.1f);
        else if (e == 3) c = Scale(c, 0.75f);
        else if (y > 12 && (y % 4 == 1) && x > 5 && x < 26 && Rand01(x, y, 1762) > 0.3f) c = Scale(c, 0.62f); // glyph rows
        return c;
    });
    for (int y = 4; y <= 11; ++y) // gold sun
        for (int x = 11; x <= 20; ++x)
        {
            float dx = x + 0.5f - 16.0f, dy = y + 0.5f - 8.0f;
            float r = std::sqrt(dx * dx + dy * dy);
            if (r < 2.2f) im.Put(x, y, C(246, 206, 90));
            else if (r < 4.0f && ((x + y) & 1)) im.Put(x, y, C(212, 164, 56));
        }
}
void PaintSpireCrystal(Img& im)
{
    static const Col pal[] = {C(80, 110, 170), C(110, 150, 206), C(150, 190, 230), C(190, 210, 245), C(220, 214, 255)};
    Fill(im, [](int x, int y) {
        Vor v = Voronoi(x + 0.5f, y + 0.5f, 4, 1771);
        float light = Clamp01(0.5f - (v.dx * 0.6f + v.dy) * 0.06f);
        float t = ((v.id & 0xFFFF) / 65535.0f) * 0.45f + light * 0.45f + Rand01(x, y, 1772) * 0.1f;
        Col c = StepRamp(pal, t, 6);
        if (v.f2 - v.f1 < 0.8f) c = Mix(c, C(240, 240, 255), 0.6f);
        if ((v.id >> 16) % 3 == 0) c = Mix(c, C(200, 150, 240), 0.25f); // lavender facets
        return c;
    });
}
void PaintRedLacquer(Img& im)
{
    Fill(im, [](int x, int y) {
        float grain = VNoise(x + 0.5f, y + 0.5f, 16, 2, 1781);
        Col c = Mix(C(176, 40, 30), C(214, 64, 42), grain * 0.7f + Rand01(x, y, 1782) * 0.3f);
        int e = std::min(std::min(x, S - 1 - x), std::min(y, S - 1 - y));
        if (e == 0) c = Scale(c, 0.62f);
        if ((x + y) % 23 == 0 && e > 2) c = Mix(c, C(255, 160, 130), 0.4f); // gloss
        return c;
    });
}
void PaintRiftStone(Img& im)
{
    Fill(im, [](int x, int y) {
        Col c = Mix(C(14, 8, 24), C(36, 22, 52), Fbm(x, y, 1791, 4));
        Vor v = Voronoi(x + 0.5f, y + 0.5f, 5, 1792);
        if (v.f2 - v.f1 < 0.7f) c = Mix(C(210, 90, 230), C(140, 60, 200), Rand01(x, y, 1793));
        if (Rand01(x, y, 1794) > 0.988f) c = C(236, 220, 255); // stars
        return c;
    });
}

// ================================================================================================ Underworld painters
// Emissive layers (crystals, glow plants, lava, runes...) are added to the lit colour as albedo * 4 by the terrain
// shader, so their base pixels stay dark and only the features meant to glow are bright.

// Ore blobs over any base material (PaintOre always uses plain stone).
template <class F>
void PaintOreOn(Img& im, F base, const Col (&pal)[3], uint32_t seed, int blobs, float radius = 2.2f)
{
    Fill(im, base);
    for (int b = 0; b < blobs; ++b)
    {
        float cx = 2.0f + Rand01(b, 0, seed) * 28.0f, cy = 2.0f + Rand01(b, 1, seed) * 28.0f;
        float rad = radius + Rand01(b, 2, seed) * 1.6f;
        for (int y = 0; y < S; ++y)
            for (int x = 0; x < S; ++x)
            {
                float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
                // angular (diamond-ish) chunks read as crystals rather than round pebbles
                float r = (std::fabs(dx) + std::fabs(dy)) * 0.8f + (Rand01(x, y, seed + 7) - 0.5f) * 1.2f;
                if (r >= rad) continue;
                float t = Clamp01(0.5f - (dx + dy) * 0.14f + (Rand01(x, y, seed + 8) - 0.5f) * 0.4f);
                Col c = t < 0.35f ? pal[0] : (t < 0.7f ? pal[1] : pal[2]);
                if (r > rad - 0.9f) c = Scale(c, 0.7f);
                im.Put(x, y, c);
            }
    }
}

Col ShaleColor(int x, int y, uint32_t seed = 601)
{
    static const Col pal[] = {C(44, 48, 62), C(54, 59, 75), C(64, 70, 88), C(76, 82, 102), C(90, 96, 118)};
    // horizontal strata, gently warped
    float warp = (Fbm(x, y, seed, 2) - 0.5f) * 6.0f;
    float band = 0.5f + 0.5f * std::sin((y + warp) * 0.8f);
    float t = band * 0.45f + Contrast(Fbm(x, y, seed + 3, 4), 1.8f) * 0.35f + Rand01(x, y, seed + 5) * 0.2f;
    Col c = StepRamp(pal, t, 6);
    if (std::fabs(Fbm(x, y, seed + 9, 4) - 0.5f) < 0.014f) c = Scale(c, 0.7f);
    return c;
}
void PaintShale(Img& im) { Fill(im, [](int x, int y) { return ShaleColor(x, y); }); }

// Faceted crystal: flat-toned Voronoi facets, bright facet edges and a few glints.
void PaintCrystal(Img& im, const Col (&pal)[5], uint32_t seed)
{
    Fill(im, [&](int x, int y) {
        Vor v = Voronoi(x + 0.5f, y + 0.5f, 4, seed);
        float facet = (v.id & 0xFFFF) / 65535.0f;
        float grad = Clamp01(0.5f + (v.dx - v.dy) * 0.06f); // light from the top-left inside each facet
        float t = facet * 0.55f + grad * 0.3f + Rand01(x, y, seed + 1) * 0.15f;
        Col c = StepRamp(pal, t * 0.8f, 5);
        float edge = v.f2 - v.f1;
        if (edge < 0.9f) c = Mix(c, pal[4], 0.75f);
        else if (edge < 1.8f) c = Mix(c, pal[3], 0.3f);
        if (Rand01(x, y, seed + 2) > 0.985f) c = Mix(pal[4], C(255, 255, 255), 0.6f);
        return c;
    });
}
void PaintCrystalCyan(Img& im)
{
    static const Col pal[] = {C(10, 56, 78), C(20, 98, 124), C(40, 150, 170), C(90, 205, 215), C(190, 250, 250)};
    PaintCrystal(im, pal, 611);
}
void PaintCrystalViolet(Img& im)
{
    static const Col pal[] = {C(40, 16, 82), C(70, 34, 128), C(110, 64, 176), C(160, 112, 220), C(226, 196, 255)};
    PaintCrystal(im, pal, 621);
}
void PaintCrystalPink(Img& im)
{
    static const Col pal[] = {C(80, 18, 60), C(128, 40, 100), C(180, 76, 146), C(226, 130, 192), C(255, 214, 240)};
    PaintCrystal(im, pal, 631);
}

// A cluster of pointed shards growing from the bottom edge.
void PaintCrystalShard(Img& im)
{
    const Col tones[3][2] = {{C(30, 120, 150), C(170, 250, 255)}, {C(84, 44, 150), C(214, 180, 255)}, {C(150, 50, 120), C(255, 190, 230)}};
    for (int s = 0; s < 6; ++s)
    {
        float cx = 5.0f + s * 4.4f + (Rand01(s, 0, 641) - 0.5f) * 2.0f;
        int h = 9 + static_cast<int>(Rand01(s, 1, 641) * 18.0f);
        float lean = (Rand01(s, 2, 641) - 0.5f) * 0.5f;
        float halfW = 1.2f + Rand01(s, 3, 641) * 1.6f;
        const Col* tone = tones[Hash3(s, 4, 641) % 3];
        for (int k = 0; k < h; ++k)
        {
            float tt = static_cast<float>(k) / h;
            float w = halfW * (tt < 0.75f ? 1.0f : (1.0f - tt) / 0.25f);
            float mx = cx + lean * k;
            int y = S - 1 - k;
            for (int x = static_cast<int>(std::floor(mx - w)); x <= static_cast<int>(std::floor(mx + w)); ++x)
            {
                float side = (x + 0.5f - mx) / std::max(w, 0.5f); // -1 left .. 1 right
                Col c = Mix(tone[0], tone[1], Clamp01(0.25f + tt * 0.45f - side * 0.3f));
                if (std::fabs(side) < 0.25f) c = Mix(c, tone[1], 0.5f); // central ridge highlight
                im.Put(x, y, c);
            }
        }
    }
}

void PaintAmethyst(Img& im)
{
    static const Col pal[] = {C(62, 36, 104), C(88, 56, 140), C(118, 80, 172), C(150, 112, 204), C(196, 168, 236)};
    PaintCrystal(im, pal, 651);
}

Col CalciteColor(int x, int y, uint32_t seed = 661)
{
    static const Col pal[] = {C(196, 198, 200), C(210, 212, 212), C(222, 223, 222), C(234, 234, 232)};
    Col c = StepRamp(pal, Contrast(Fbm(x, y, seed, 4), 1.6f) * 0.7f + Rand01(x, y, seed + 1) * 0.3f, 5);
    if (Rand01(x, y, seed + 2) > 0.96f) c = Scale(c, 0.86f);
    return c;
}
void PaintCalcite(Img& im) { Fill(im, [](int x, int y) { return CalciteColor(x, y); }); }

// Dark moss over shale with luminous lichen specks (emissive: only the specks glow).
void PaintGlowMoss(Img& im)
{
    // the emissive pass adds albedo * 4 over the whole texture, so the moss itself must stay very dark
    static const Col moss[] = {C(7, 14, 15), C(10, 19, 19), C(13, 25, 24), C(17, 31, 29)};
    Fill(im, [&](int x, int y) {
        Col c = StepRamp(moss, Fbm(x, y, 671, 4) * 0.7f + Rand01(x, y, 672) * 0.3f, 4);
        Vor v = Voronoi(x + 0.5f, y + 0.5f, 6, 673);
        if (v.f1 < 0.85f && (v.id & 3) != 0) c = (v.id & 4) ? C(110, 240, 200) : C(64, 186, 220);
        else if (v.f1 < 1.5f && (v.id & 3) != 0) c = Mix(c, C(26, 96, 90), 0.4f);
        return c;
    });
}

void PaintCrystalOre(Img& im)
{
    static const Col pal[] = {C(40, 150, 180), C(100, 220, 235), C(200, 255, 255)};
    PaintOreOn(im, [](int x, int y) { return ShaleColor(x, y); }, pal, 681, 6);
}
void PaintMoonstoneOre(Img& im)
{
    static const Col pal[] = {C(150, 166, 196), C(198, 210, 232), C(240, 244, 255)};
    PaintOreOn(im, [](int x, int y) { return ShaleColor(x, y, 691); }, pal, 692, 7, 2.0f);
}

// ---- lost jungle ----
const Col kJungleMoss[5] = {C(18, 66, 56), C(24, 84, 66), C(32, 104, 78), C(44, 124, 88), C(62, 146, 100)};
void PaintJungleMossTop(Img& im)
{
    Fill(im, [](int x, int y) {
        Col c = GrassColorP(kJungleMoss, x, y, 701);
        if (Rand01(x, y, 702) > 0.985f) c = C(120, 230, 200); // dew-like luminous glints
        return c;
    });
}
void PaintJungleMossSide(Img& im) { PaintGrassSide(im, kJungleMoss); }

// Hanging glow vines: dark strands with luminous berries.
void PaintGlowVines(Img& im)
{
    for (int b = 0; b < 7; ++b)
    {
        float x0 = 3.0f + b * 4.2f + (Rand01(b, 0, 711) - 0.5f) * 1.6f;
        bool full = Rand01(b, 1, 711) > 0.4f;
        int len = full ? S : 10 + static_cast<int>(Rand01(b, 2, 711) * 16.0f);
        float ph = Rand01(b, 3, 711) * 6.28f;
        for (int y = 0; y < len; ++y)
        {
            float env = Clamp01(static_cast<float>(std::min(y, S - 1 - y)) / 4.0f);
            int x = static_cast<int>(std::lround(x0 + std::sin(y * 0.4f + ph) * 1.1f * env));
            Col c = Mix(C(14, 44, 36), C(26, 70, 52), Rand01(b, y, 712));
            im.Put(x, y, c);
            if (y % 5 == 2 || (y == len - 1 && !full)) // glowing berry
            {
                Col g = (b & 1) ? C(110, 250, 220) : C(170, 240, 120);
                im.Put(x, y, g);
                im.Put(x + 1, y, Scale(g, 0.75f));
                im.Put(x, y + 1, Scale(g, 0.6f));
            }
        }
    }
}

void PaintGlowFlower(Img& im)
{
    PaintFlower(im, C(40, 120, 150), C(140, 255, 240), C(255, 120, 220), 721, 6.0f, 5.6f, 1.3f, 2.0f);
}

void PaintMushroomStem(Img& im)
{
    static const Col pal[] = {C(176, 170, 150), C(194, 188, 168), C(210, 204, 184), C(224, 220, 202)};
    Fill(im, [](int x, int y) {
        float fibre = VNoise(x + 0.5f, y * 0.15f + 0.5f, 16, 2, 731); // vertical fibres
        Col c = StepRamp(pal, fibre * 0.7f + Rand01(x, y, 732) * 0.3f, 5);
        if (Rand01(x, y / 4, 733) > 0.93f) c = Scale(c, 0.85f);
        return c;
    });
}

// Glowing mushroom cap: dark velvety base with luminous spots and a bright rim gradient.
void PaintGlowCap(Img& im, Col dark, Col mid, Col spot, uint32_t seed)
{
    Fill(im, [&](int x, int y) {
        Col c = Mix(dark, mid, Fbm(x, y, seed, 4) * 0.8f + Rand01(x, y, seed + 1) * 0.2f);
        Vor v = Voronoi(x + 0.5f, y + 0.5f, 4, seed + 2);
        float r = 1.6f + 1.6f * ((v.id >> 4) & 0xFF) / 255.0f;
        if (v.f1 < r) c = Mix(spot, Scale(spot, 0.75f), v.f1 / r);
        else if (v.f1 < r + 0.8f) c = Mix(c, spot, 0.3f);
        return c;
    });
}
void PaintGlowCapBlue(Img& im) { PaintGlowCap(im, C(12, 30, 70), C(26, 64, 120), C(120, 220, 255), 741); }
void PaintGlowCapPink(Img& im) { PaintGlowCap(im, C(60, 14, 50), C(110, 34, 96), C(255, 150, 230), 751); }

// Twisted ancient root bark with moss in the grooves.
void PaintRootSide(Img& im)
{
    static const Col pal[] = {C(52, 40, 32), C(68, 52, 40), C(86, 66, 50), C(104, 82, 62), C(122, 98, 76)};
    Fill(im, [](int x, int y) {
        float twist = x + y * 0.35f + std::sin(y * 0.3f) * 1.5f; // diagonal, twisting grain
        float g = VNoise(twist + 0.5f, y * 0.2f + 0.5f, 8, 2, 761);
        Col c = StepRamp(pal, g * 0.7f + Rand01(x, y, 762) * 0.3f, 5);
        if (g < 0.3f && Rand01(x, y, 763) > 0.4f) c = Mix(c, C(40, 90, 60), 0.6f);
        return c;
    });
}

void PaintGlowJungleLeaves(Img& im)
{
    static const Col pal[] = {C(12, 50, 44), C(18, 70, 56), C(26, 92, 66), C(38, 114, 78), C(56, 140, 92)};
    PaintLeaves(im, pal, 771, 0.32f, false);
    for (int y = 0; y < S; ++y) // a few bioluminescent leaf tips
        for (int x = 0; x < S; ++x)
            if (im.Alpha(x, y) > 0 && Rand01(x, y, 772) > 0.985f) im.Put(x, y, C(120, 240, 200));
}

void PaintJadeOre(Img& im)
{
    static const Col pal[] = {C(30, 120, 80), C(60, 170, 110), C(150, 230, 170)};
    PaintOreOn(im, [](int x, int y) { return StoneColor(x, y, 781); }, pal, 782, 7);
}

Col AncientStoneColor(int x, int y, uint32_t seed)
{
    static const Col pal[] = {C(96, 104, 86), C(112, 120, 98), C(128, 134, 110), C(144, 148, 122)};
    Col c = StepRamp(pal, Contrast(Fbm(x, y, seed, 4), 1.8f) * 0.65f + Rand01(x, y, seed + 1) * 0.35f, 5);
    float m = Fbm(x, y, seed + 2, 4);
    if (m > 0.6f) c = Mix(c, C(58, 100, 60), Clamp01((m - 0.6f) * 6.0f)); // moss creeping over old stone
    return c;
}
void PaintAncientBrick(Img& im)
{
    Fill(im, [](int x, int y) {
        int row = y / 8;
        int bx = (x + (row & 1) * 8) % 16;
        bool mortar = (y % 8) == 7 || bx == 15;
        Col c = AncientStoneColor(x, y, 791);
        c = Scale(c, 0.9f + 0.2f * Rand01((x + (row & 1) * 8) / 16, row, 792)); // per-brick tone
        if (mortar) c = Rand01(x, y, 793) > 0.5f ? C(52, 70, 46) : C(62, 64, 54);
        else if ((y % 8) == 0 || bx == 0) c = Scale(c, 1.1f);
        return c;
    });
}
void PaintAncientTile(Img& im)
{
    Fill(im, [](int x, int y) {
        int tx = x % 16, ty = y % 16;
        Col c = AncientStoneColor(x, y, 801);
        c = Scale(c, 0.92f + 0.16f * Rand01(x / 16, y / 16, 802));
        if (tx == 0 || ty == 0) c = C(60, 66, 54);
        else if (tx == 1 || ty == 1) c = Scale(c, 1.12f);
        else if (tx == 15 || ty == 15) c = Scale(c, 0.8f);
        else if ((tx == 4 || tx == 11) && ty > 3 && ty < 12) c = Scale(c, 0.85f); // carved inner frame
        else if ((ty == 4 || ty == 11) && tx > 3 && tx < 12) c = Scale(c, 0.85f);
        return c;
    });
}
void PaintAncientPillar(Img& im)
{
    Fill(im, [](int x, int y) {
        Col c = AncientStoneColor(x, y, 821);
        int f = x % 8; // fluting
        if (f == 0) c = Scale(c, 0.7f);
        else if (f == 1) c = Scale(c, 0.85f);
        else if (f == 4) c = Scale(c, 1.12f);
        if (y < 3 || y > S - 4) c = Scale(AncientStoneColor(x, y, 822), y == 2 || y == S - 3 ? 0.75f : 1.05f); // capital / base
        return c;
    });
}

// ---- magma depths ----
void PaintBasaltSide(Img& im)
{
    static const Col pal[] = {C(36, 36, 40), C(46, 46, 50), C(56, 56, 60), C(68, 68, 72), C(82, 82, 86)};
    Fill(im, [](int x, int y) {
        float col = VNoise(x + 0.5f, y * 0.1f + 0.5f, 8, 1, 831); // vertical columns
        Col c = StepRamp(pal, col * 0.6f + Rand01(x, y, 832) * 0.4f, 5);
        if (x % 8 == 0) c = Scale(c, 0.65f);
        if (y % 11 == 0 && Rand01(x / 8, y, 833) > 0.5f) c = Scale(c, 0.75f);
        return c;
    });
}
void PaintBasaltTop(Img& im)
{
    static const Col pal[] = {C(40, 40, 44), C(52, 52, 56), C(64, 64, 68), C(78, 78, 82)};
    Fill(im, [](int x, int y) {
        Vor v = Voronoi(x + 0.5f, y + 0.5f, 3, 841);
        Col c = StepRamp(pal, ((v.id & 0xFF) / 255.0f) * 0.5f + Rand01(x, y, 842) * 0.3f + Clamp01(1.0f - v.f1 / 8.0f) * 0.2f, 4);
        if (v.f2 - v.f1 < 1.0f) c = C(24, 24, 27);
        return c;
    });
}
Col BlackstoneColor(int x, int y, uint32_t seed = 851)
{
    static const Col pal[] = {C(24, 22, 28), C(32, 30, 36), C(42, 39, 46), C(52, 48, 56), C(64, 60, 68)};
    Col c = StepRamp(pal, Contrast(Fbm(x, y, seed, 4), 2.0f) * 0.6f + Rand01(x, y, seed + 1) * 0.4f, 5);
    if (std::fabs(Fbm(x, y, seed + 2, 4) - 0.5f) < 0.018f) c = C(16, 14, 18);
    return c;
}
void PaintBlackstone(Img& im) { Fill(im, [](int x, int y) { return BlackstoneColor(x, y); }); }

// Molten rock: bright cracks between darker crusted plates.
void PaintLava(Img& im)
{
    static const Col pal[] = {C(120, 22, 4), C(180, 50, 8), C(230, 96, 16), C(255, 156, 34), C(255, 220, 90)};
    Fill(im, [](int x, int y) {
        Vor v = Voronoi(x + 0.5f, y + 0.5f, 4, 861);
        float crack = Clamp01(1.0f - (v.f2 - v.f1) / 3.0f);
        float t = 0.3f * Fbm(x, y, 862, 4) + 0.7f * crack + (Rand01(x, y, 863) - 0.5f) * 0.12f;
        return StepRamp(pal, t, 7);
    });
}
// Cooling rock with glowing orange veins (emissive: the rock is nearly black).
void PaintMagmaRock(Img& im)
{
    Fill(im, [](int x, int y) {
        Col c = Scale(BlackstoneColor(x, y, 871), 0.4f); // dark: the emissive pass lights the whole texture
        float v = std::fabs(Fbm(x, y, 872, 3) - 0.5f);
        float v2 = std::fabs(Fbm(x, y, 873, 4) - 0.5f);
        if (v < 0.03f) c = Mix(C(255, 180, 60), C(220, 80, 10), v / 0.03f);
        else if (v2 < 0.018f) c = C(170, 46, 8);
        else if (v < 0.06f) c = Mix(c, C(90, 20, 4), 0.6f);
        return c;
    });
}
void PaintObsidian(Img& im)
{
    static const Col pal[] = {C(14, 10, 24), C(22, 16, 36), C(32, 22, 52), C(46, 32, 72)};
    Fill(im, [](int x, int y) {
        Col c = StepRamp(pal, Contrast(Fbm(x, y, 881, 4), 2.2f) * 0.8f + Rand01(x, y, 882) * 0.2f, 5);
        if (Rand01(x, y, 883) > 0.975f) c = C(120, 90, 170); // glassy glints
        return c;
    });
}
void PaintAsh(Img& im)
{
    static const Col pal[] = {C(84, 80, 80), C(98, 94, 93), C(112, 108, 106), C(126, 122, 119)};
    Fill(im, [](int x, int y) {
        Col c = StepRamp(pal, Fbm(x, y, 891, 4) * 0.5f + Rand01(x, y, 892) * 0.5f, 5);
        if (Rand01(x, y, 893) > 0.98f) c = C(150, 70, 30); // a cooling cinder
        return c;
    });
}
void PaintEmberVentTop(Img& im)
{
    Fill(im, [](int x, int y) {
        float dx = x + 0.5f - 16.0f, dy = y + 0.5f - 16.0f;
        float r = std::sqrt(dx * dx + dy * dy) + (Rand01(x, y, 901) - 0.5f) * 1.5f;
        Col c = Scale(BlackstoneColor(x, y, 902), 0.4f);
        if (r < 4.0f) c = Mix(C(255, 220, 110), C(255, 120, 20), r / 4.0f);
        else if (r < 6.5f) c = Mix(C(200, 60, 8), c, (r - 4.0f) / 2.5f);
        else if (r < 9.0f && Rand01(x, y, 903) > 0.85f) c = C(130, 30, 6);
        return c;
    });
}
void PaintMagmiteOre(Img& im)
{
    static const Col pal[] = {C(170, 30, 20), C(240, 90, 40), C(255, 190, 110)};
    PaintOreOn(im, [](int x, int y) { return BlackstoneColor(x, y, 911); }, pal, 912, 7);
}

// ---- dream realm ----
Col StarSandColor(int x, int y, uint32_t seed = 921)
{
    static const Col pal[] = {C(176, 160, 210), C(188, 172, 220), C(200, 186, 230), C(212, 200, 238)};
    Col c = StepRamp(pal, Fbm(x, y, seed, 4) * 0.5f + Rand01(x, y, seed + 1) * 0.5f, 6);
    if (Rand01(x, y, seed + 2) > 0.975f) c = C(255, 246, 210); // star grains
    return c;
}
void PaintStarSand(Img& im) { Fill(im, [](int x, int y) { return StarSandColor(x, y); }); }
const Col kDreamGrass[5] = {C(170, 120, 196), C(188, 138, 210), C(206, 158, 222), C(220, 178, 232), C(234, 200, 242)};
void PaintDreamGrassTop(Img& im)
{
    Fill(im, [](int x, int y) {
        Col c = GrassColorP(kDreamGrass, x, y, 931);
        if (Rand01(x, y, 932) > 0.982f) c = C(170, 240, 230); // mint sparkles
        return c;
    });
}
void PaintDreamGrassSide(Img& im)
{
    for (int y = 0; y < S; ++y)
        for (int x = 0; x < S; ++x)
        {
            int depth = 5 + static_cast<int>(VNoise(x + 0.5f, 0.5f, 16, 1, 941) * 4.0f) + (Rand01(x, 0, 942) > 0.8f ? 3 : 0);
            Col c = y < depth ? GrassColorP(kDreamGrass, x, y, 931) : StarSandColor(x, y);
            if (y == depth - 1) c = Scale(c, 0.8f);
            else if (y == depth) c = Scale(c, 0.85f);
            im.Put(x, y, c);
        }
}
Col DreamStoneColor(int x, int y, uint32_t seed = 951)
{
    static const Col pal[] = {C(104, 96, 136), C(118, 110, 150), C(132, 124, 164), C(148, 140, 178), C(164, 156, 192)};
    float warp = (Fbm(x, y, seed, 2) - 0.5f) * 8.0f;
    float band = 0.5f + 0.5f * std::sin((y + warp) * 0.5f);
    return StepRamp(pal, band * 0.4f + Contrast(Fbm(x, y, seed + 1, 4), 1.6f) * 0.4f + Rand01(x, y, seed + 2) * 0.2f, 6);
}
void PaintDreamStone(Img& im) { Fill(im, [](int x, int y) { return DreamStoneColor(x, y); }); }
void PaintNebulaCrystal(Img& im)
{
    static const Col pal[] = {C(30, 16, 70), C(60, 30, 120), C(120, 50, 160), C(190, 90, 200), C(255, 190, 240)};
    PaintCrystal(im, pal, 961);
    for (int y = 0; y < S; ++y) // tiny stars inside
        for (int x = 0; x < S; ++x)
            if (Rand01(x, y, 962) > 0.988f) im.Put(x, y, C(255, 250, 220));
}
void PaintMoonwoodSide(Img& im)
{
    static const Col pal[] = {C(168, 172, 196), C(186, 190, 210), C(202, 206, 224), C(220, 224, 238)};
    Fill(im, [](int x, int y) {
        float g = VNoise(x + 0.5f, y * 0.12f + 0.5f, 16, 2, 971);
        Col c = StepRamp(pal, g * 0.6f + Rand01(x, y, 972) * 0.4f, 5);
        if (Rand01(x / 3, y, 973) > 0.94f) c = C(120, 126, 160); // dark bark lines
        return c;
    });
}
void PaintDreamLeaves(Img& im)
{
    // emissive: moderately dark pastel so the glow stays soft
    static const Col pal[] = {C(70, 46, 100), C(96, 64, 130), C(124, 86, 156), C(150, 110, 178), C(178, 140, 200)};
    PaintLeaves(im, pal, 981, 0.36f, false);
    for (int y = 0; y < S; ++y)
        for (int x = 0; x < S; ++x)
            if (im.Alpha(x, y) > 0 && Rand01(x, y, 982) > 0.975f) im.Put(x, y, C(150, 230, 220));
}
void PaintDreamFlower(Img& im)
{
    PaintFlower(im, C(90, 120, 200), C(200, 230, 255), C(255, 230, 140), 991, 5.0f, 5.0f, 1.4f, 1.8f);
}
void PaintStarlightOre(Img& im)
{
    static const Col pal[] = {C(220, 180, 80), C(255, 226, 140), C(255, 252, 220)};
    PaintOreOn(im, [](int x, int y) { return DreamStoneColor(x, y, 1001); }, pal, 1002, 6, 2.6f);
}

// ---- sky islands ----
void PaintCloud(Img& im)
{
    static const Col pal[] = {C(206, 214, 228), C(222, 228, 238), C(234, 238, 245), C(244, 246, 250)};
    Fill(im, [](int x, int y) {
        float puff = Fbm(x, y, 1011, 2) * 0.7f + Fbm(x, y, 1012, 4) * 0.3f;
        return Ramp(pal, Contrast(puff, 1.6f) * 0.85f + Rand01(x, y, 1013) * 0.15f); // soft, unquantised
    });
}
void PaintSkyglassOre(Img& im)
{
    static const Col pal[] = {C(90, 170, 230), C(150, 210, 250), C(225, 245, 255)};
    PaintOreOn(im, [](int x, int y) { return StoneColor(x, y, 1031); }, pal, 1032, 6, 2.4f);
}


// ================================================================================================ Gameplay painters

// Filled rectangle [x0, x1) x [y0, y1).
void GpRect(Img& im, int x0, int y0, int x1, int y1, Col c)
{
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) im.Put(x, y, c);
}
// Rectangle outline with a lit top-left and shaded bottom-right edge (pixel-art bevel).
void GpBevel(Img& im, int x0, int y0, int x1, int y1, Col light, Col dark)
{
    for (int x = x0; x < x1; ++x)
    {
        im.Put(x, y0, light);
        im.Put(x, y1 - 1, dark);
    }
    for (int y = y0; y < y1; ++y)
    {
        im.Put(x0, y, light);
        im.Put(x1 - 1, y, dark);
    }
}
void GpDisc(Img& im, float cx, float cy, float r, Col c)
{
    for (int y = static_cast<int>(cy - r) - 1; y <= static_cast<int>(cy + r) + 1; ++y)
        for (int x = static_cast<int>(cx - r) - 1; x <= static_cast<int>(cx + r) + 1; ++x)
        {
            float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
            if (dx * dx + dy * dy <= r * r) im.Put(x, y, c);
        }
}
void GpRing(Img& im, float cx, float cy, float r, float thick, Col c)
{
    for (int y = static_cast<int>(cy - r) - 1; y <= static_cast<int>(cy + r) + 1; ++y)
        for (int x = static_cast<int>(cx - r) - 1; x <= static_cast<int>(cx + r) + 1; ++x)
        {
            float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
            float d = std::sqrt(dx * dx + dy * dy);
            if (d <= r && d >= r - thick) im.Put(x, y, c);
        }
}
void GpLine(Img& im, float x0, float y0, float x1, float y1, Col c, int thick = 1)
{
    int n = static_cast<int>(std::max(std::fabs(x1 - x0), std::fabs(y1 - y0))) * 2 + 1;
    for (int i = 0; i <= n; ++i)
    {
        float t = static_cast<float>(i) / n;
        int x = static_cast<int>(std::floor(x0 + (x1 - x0) * t)), y = static_cast<int>(std::floor(y0 + (y1 - y0) * t));
        for (int j = 0; j < thick; ++j)
            for (int k = 0; k < thick; ++k) im.Put(x + j, y + k, c);
    }
}

// Furrowed soil: ridges and grooves along X. Wet soil is darker with a sheen in the grooves.
void PaintFarmlandBase(Img& im, bool wet)
{
    static const Col dry[] = {C(78, 52, 34), C(94, 64, 41), C(110, 76, 48), C(128, 92, 58)};
    static const Col moist[] = {C(34, 24, 19), C(46, 33, 25), C(58, 42, 32), C(72, 53, 41)};
    const uint32_t seed = wet ? 811 : 801;
    Fill(im, [&](int x, int y) {
        float n = Contrast(Fbm(x, y, seed, 4), 2.0f);
        float prof = 1.0f - std::fabs(static_cast<float>(y % 8) - 3.5f) / 3.5f; // 0 groove .. 1 ridge crest
        float t = n * 0.4f + prof * 0.5f + Rand01(x, y, seed + 1) * 0.1f;
        Col c = StepRamp(wet ? moist : dry, t, 6);
        if (Rand01(x / 2, y / 2, seed + 2) > 0.94f) c = Scale(c, 1.22f); // clods
        if (wet && prof < 0.35f && Rand01(x, y, seed + 3) > 0.55f) c = Mix(c, C(98, 120, 142), 0.38f); // puddled grooves
        if (wet && prof > 0.8f && Rand01(x, y, seed + 4) > 0.9f) c = Mix(c, C(150, 168, 184), 0.5f);   // glints
        return c;
    });
}
void PaintFarmlandTop(Img& im) { PaintFarmlandBase(im, false); }
void PaintFarmlandWetTop(Img& im) { PaintFarmlandBase(im, true); }

void PaintWorkbenchTop(Img& im)
{
    PaintPlanks(im);
    // Darker frame, lighter work mat, a hammer and a saw lying on it.
    for (int y = 0; y < S; ++y)
        for (int x = 0; x < S; ++x)
            if (x < 3 || y < 3 || x >= S - 3 || y >= S - 3) im.Put(x, y, Scale(im.Get(x, y), 0.62f));
    GpRect(im, 5, 5, 27, 27, C(92, 134, 98));
    for (int y = 5; y < 27; ++y)
        for (int x = 5; x < 27; ++x)
            if (((x - 5) % 4 == 0 || (y - 5) % 4 == 0) && Rand01(x, y, 821) > 0.3f) im.Put(x, y, C(106, 150, 112));
    GpBevel(im, 5, 5, 27, 27, C(60, 90, 66), C(130, 176, 136));
    GpLine(im, 9, 22, 19, 12, C(110, 72, 38), 2);
    GpRect(im, 17, 8, 24, 13, C(150, 154, 164));
    GpBevel(im, 17, 8, 24, 13, C(212, 216, 224), C(96, 100, 112));
    GpRect(im, 8, 8, 15, 11, C(176, 182, 192));
    GpBevel(im, 8, 8, 15, 11, C(232, 236, 242), C(110, 116, 128));
    for (int i = 0; i < 6; i += 2) im.Put(9 + i, 11, C(110, 116, 128));
}
void PaintWorkbenchSide(Img& im)
{
    PaintPlanks(im);
    for (int y = 0; y < S; ++y)
        for (int x = 0; x < S; ++x)
            if (y < 4) im.Put(x, y, Scale(im.Get(x, y), 0.66f));
    // A drawer with a brass knob and two hanging tools.
    GpRect(im, 6, 10, 26, 20, C(150, 112, 64));
    GpBevel(im, 6, 10, 26, 20, C(110, 78, 42), C(196, 156, 98));
    GpRect(im, 15, 14, 18, 17, C(222, 178, 70));
    GpLine(im, 6, 24, 6, 31, C(86, 60, 34), 2);
    GpLine(im, 24, 24, 24, 31, C(86, 60, 34), 2);
    GpRect(im, 5, 22, 9, 25, C(156, 160, 170));
}

void PaintFurnaceFront(Img& im)
{
    PaintCobblestone(im);
    GpRect(im, 8, 12, 24, 28, C(26, 22, 22));
    GpBevel(im, 7, 11, 25, 29, C(52, 50, 52), C(40, 38, 40));
    // Glowing coals and flames in the mouth.
    for (int y = 18; y < 28; ++y)
        for (int x = 9; x < 23; ++x)
        {
            float h = (28 - y) / 10.0f;
            float f = Fbm(x, y, 831, 8) * 1.2f - h * 0.55f;
            if (f > 0.34f) im.Put(x, y, f > 0.62f ? C(255, 214, 96) : (f > 0.48f ? C(250, 150, 40) : C(206, 80, 24)));
        }
    GpRect(im, 12, 6, 20, 9, C(34, 32, 36)); // vent slit
    GpRect(im, 13, 7, 19, 8, C(16, 14, 16));
}
void PaintFurnaceTop(Img& im)
{
    PaintCobblestone(im);
    GpRect(im, 9, 9, 23, 23, C(30, 26, 26));
    GpBevel(im, 8, 8, 24, 24, C(60, 58, 60), C(44, 42, 44));
    for (int y = 10; y < 22; ++y)
        for (int x = 10; x < 22; ++x)
            if (Fbm(x, y, 841, 6) > 0.56f) im.Put(x, y, C(60, 54, 52)); // soot
    GpRect(im, 14, 14, 18, 18, C(92, 40, 20));
}

void PaintStoveSide(Img& im)
{
    Fill(im, [](int x, int y) {
        Col c = C(226, 220, 206);
        if (y > 28) c = C(120, 114, 106); // plinth
        if (Rand01(x, y, 851) > 0.96f) c = Scale(c, 0.93f);
        return c;
    });
    GpBevel(im, 0, 0, S, S, C(246, 242, 232), C(168, 162, 150));
    GpRect(im, 5, 11, 27, 27, C(38, 36, 40));    // oven door
    GpBevel(im, 5, 11, 27, 27, C(70, 68, 72), C(24, 22, 26));
    GpRect(im, 8, 14, 24, 24, C(62, 66, 76));    // window
    for (int y = 14; y < 24; ++y)
        for (int x = 8; x < 24; ++x)
            if (y > 17) im.Put(x, y, Mix(C(240, 150, 56), C(150, 54, 22), Clamp01((x - 8) / 16.0f + Rand01(x, y, 852) * 0.2f)));
    GpLine(im, 7, 9, 25, 9, C(180, 176, 168), 1); // handle bar
    for (int i = 0; i < 4; ++i) GpDisc(im, 6.5f + i * 6.4f, 5.0f, 1.9f, C(196, 54, 48)); // knobs
}
void PaintStoveTop(Img& im)
{
    Fill(im, [](int x, int y) {
        Col c = C(44, 44, 50);
        if (Rand01(x, y, 861) > 0.93f) c = Scale(c, 1.3f);
        return c;
    });
    GpBevel(im, 0, 0, S, S, C(92, 92, 100), C(24, 24, 28));
    const float cx[4] = {9.0f, 23.0f, 9.0f, 23.0f}, cy[4] = {9.0f, 9.0f, 23.0f, 23.0f};
    for (int i = 0; i < 4; ++i)
    {
        GpRing(im, cx[i], cy[i], 6.2f, 1.0f, C(120, 122, 130));
        GpRing(im, cx[i], cy[i], 4.2f, 1.0f, C(86, 86, 94));
        GpRing(im, cx[i], cy[i], 2.2f, 1.0f, C(120, 122, 130));
    }
}

void PaintAnvilTop(Img& im)
{
    Fill(im, [](int x, int y) {
        Col c = C(66, 70, 82);
        float n = Fbm(x, y, 871, 6);
        c = Scale(c, 0.85f + n * 0.4f);
        if (Rand01(x, y, 872) > 0.95f) c = C(118, 124, 138);
        return c;
    });
    GpBevel(im, 0, 0, S, S, C(128, 134, 148), C(34, 36, 44));
    GpRect(im, 6, 6, 26, 26, C(86, 92, 106)); // worn working face
    GpBevel(im, 6, 6, 26, 26, C(150, 158, 172), C(52, 56, 66));
}
void PaintAnvilSide(Img& im)
{
    Fill(im, [](int x, int y) {
        Col c = C(58, 62, 74);
        float n = Fbm(x, y, 881, 6);
        c = Scale(c, 0.8f + n * 0.5f);
        if (y < 9) c = Scale(c, 1.3f);        // face edge catches light
        if (y > 22) c = Scale(c, 0.85f);      // foot
        if (Rand01(x, y, 882) > 0.96f) c = C(110, 116, 130);
        return c;
    });
    // Waist: dark indents left and right.
    for (int y = 10; y < 22; ++y)
        for (int x = 0; x < S; ++x)
            if (x < 6 || x >= S - 6) im.Put(x, y, Scale(im.Get(x, y), 0.55f));
    GpBevel(im, 0, 0, S, S, C(118, 124, 140), C(28, 30, 38));
}

void PaintLoomSide(Img& im)
{
    PaintPlanks(im);
    GpRect(im, 5, 4, 27, 28, C(46, 34, 24)); // dark opening
    for (int x = 6; x < 26; x += 2)
    {
        Col thread = ((x / 2) % 3 == 0) ? C(214, 96, 90) : (((x / 2) % 3 == 1) ? C(236, 222, 190) : C(112, 158, 200));
        GpLine(im, static_cast<float>(x), 5, static_cast<float>(x), 27, thread, 1);
    }
    for (int y = 16; y < 22; ++y) // woven cloth
        for (int x = 6; x < 26; ++x) im.Put(x, y, (x + y) % 2 ? C(214, 96, 90) : C(236, 200, 170));
    GpBevel(im, 4, 3, 28, 29, C(196, 156, 100), C(80, 56, 34));
}
void PaintLoomTop(Img& im)
{
    PaintPlanks(im);
    GpRect(im, 4, 12, 28, 20, C(214, 96, 90));
    for (int x = 4; x < 28; ++x)
        for (int y = 12; y < 20; ++y)
            if ((x / 3 + y / 2) % 2 == 0) im.Put(x, y, C(236, 222, 190));
    GpBevel(im, 4, 12, 28, 20, C(250, 240, 220), C(120, 54, 50));
}

void PaintStorageChestSide(Img& im)
{
    static const Col pal[] = {C(104, 66, 34), C(124, 80, 40), C(146, 96, 50), C(166, 112, 60)};
    Fill(im, [&](int x, int y) {
        int board = y / 8;
        float g = VNoise(x + 0.5f, y + 0.5f, 3, 32, 891 + board);
        Col c = StepRamp(pal, g * 0.7f + Rand01(x, y, 892) * 0.3f, 5);
        if (y % 8 == 7) c = Scale(c, 0.6f);
        return c;
    });
    // Iron bands and a gold latch.
    GpRect(im, 0, 12, S, 15, C(74, 78, 90));
    GpRect(im, 0, 12, S, 13, C(124, 130, 144));
    GpRect(im, 0, 0, 3, S, C(74, 78, 90));
    GpRect(im, S - 3, 0, S, S, C(74, 78, 90));
    GpRect(im, 0, 0, 1, S, C(124, 130, 144));
    GpRect(im, S - 3, 0, S - 2, S, C(124, 130, 144));
    GpRect(im, 13, 11, 19, 20, C(214, 170, 50));
    GpBevel(im, 13, 11, 19, 20, C(255, 230, 130), C(130, 94, 20));
    GpRect(im, 15, 14, 17, 17, C(52, 40, 20));
}
void PaintChestTop(Img& im)
{
    static const Col pal[] = {C(112, 72, 38), C(132, 86, 44), C(152, 102, 54), C(172, 118, 64)};
    Fill(im, [&](int x, int y) {
        float g = VNoise(x + 0.5f, y + 0.5f, 32, 3, 901);
        Col c = StepRamp(pal, g * 0.7f + Rand01(x, y, 902) * 0.3f, 5);
        if (x % 8 == 7) c = Scale(c, 0.62f);
        return c;
    });
    GpRect(im, 0, 0, S, 3, C(74, 78, 90));
    GpRect(im, 0, S - 3, S, S, C(74, 78, 90));
    GpRect(im, 0, 0, 3, S, C(74, 78, 90));
    GpRect(im, S - 3, 0, S, S, C(74, 78, 90));
    GpBevel(im, 0, 0, S, S, C(130, 136, 150), C(48, 50, 60));
}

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
    case TextureId::JungleLogSide: return PaintJungleLogSide;
    case TextureId::JungleLeaves: return PaintJungleLeaves;
    case TextureId::JungleGrassTop: return PaintJungleGrassTop;
    case TextureId::JungleGrassSide: return PaintJungleGrassSide;
    case TextureId::Bamboo: return PaintBamboo;
    case TextureId::PalmLogSide: return PaintPalmLogSide;
    case TextureId::PalmLeaves: return PaintPalmLeaves;
    case TextureId::CoralPink: return PaintCoralPink;
    case TextureId::CoralOrange: return PaintCoralOrange;
    case TextureId::CoralBlue: return PaintCoralBlue;
    case TextureId::Seashells: return PaintSeashells;
    case TextureId::DeadBush: return PaintDeadBush;
    case TextureId::PowderSnow: return PaintPowderSnow;
    case TextureId::PackedIce: return PaintPackedIce;
    case TextureId::ChiseledSandstone: return PaintChiseledSandstone;
    case TextureId::SandstoneBricks: return PaintSandstoneBricks;
    case TextureId::MangroveRoots: return PaintMangroveRoots;
    case TextureId::GlowWorms: return PaintGlowWorms;
    case TextureId::CopperOre: return PaintCopperOre;
    case TextureId::GoldOre: return PaintGoldOre;
    case TextureId::StoneBricks: return PaintStoneBricks;
    case TextureId::Bricks: return PaintBricks;
    case TextureId::Plaster: return PaintPlaster;
    case TextureId::DarkPlanks: return PaintDarkPlanks;
    case TextureId::CherryPlanks: return PaintCherryPlanks;
    case TextureId::Thatch: return PaintThatch;
    case TextureId::RoofRed: return PaintRoofRed;
    case TextureId::RoofBlue: return PaintRoofBlue;
    case TextureId::RoofPink: return PaintRoofPink;
    case TextureId::PathTop: return PaintPathTop;
    case TextureId::FenceSide: return PaintFenceSide;
    case TextureId::FenceTop: return PaintFenceTop;
    case TextureId::Lantern: return PaintLantern;
    case TextureId::PaperLantern: return PaintPaperLantern;
    case TextureId::BedSide: return PaintBedSide;
    case TextureId::BedTop: return PaintBedTop;
    case TextureId::TableSide: return PaintTableSide;
    case TextureId::Bookshelf: return PaintBookshelf;
    case TextureId::TaskBoard: return PaintTaskBoard;
    case TextureId::ChestSide: return PaintChestSide;
    case TextureId::Mailbox: return PaintMailbox;
    case TextureId::BarrelSide: return PaintBarrelSide;
    case TextureId::HaySide: return PaintHaySide;
    case TextureId::BenchSide: return PaintBenchSide;
    case TextureId::Awning: return PaintAwning;
    case TextureId::Marble: return PaintMarble;
    case TextureId::PillarSide: return PaintPillarSide;
    case TextureId::AncientBricks: return PaintAncientBricks;
    case TextureId::RuneStone: return PaintRuneStone;
    case TextureId::LoreTablet: return PaintLoreTablet;
    case TextureId::SpireCrystal: return PaintSpireCrystal;
    case TextureId::RedLacquer: return PaintRedLacquer;
    case TextureId::RiftStone: return PaintRiftStone;

    // ---- Underworld ----
    case TextureId::Shale: return PaintShale;
    case TextureId::CrystalCyan: return PaintCrystalCyan;
    case TextureId::CrystalViolet: return PaintCrystalViolet;
    case TextureId::CrystalPink: return PaintCrystalPink;
    case TextureId::CrystalShard: return PaintCrystalShard;
    case TextureId::Amethyst: return PaintAmethyst;
    case TextureId::Calcite: return PaintCalcite;
    case TextureId::GlowMoss: return PaintGlowMoss;
    case TextureId::CrystalOre: return PaintCrystalOre;
    case TextureId::MoonstoneOre: return PaintMoonstoneOre;
    case TextureId::JungleMossTop: return PaintJungleMossTop;
    case TextureId::JungleMossSide: return PaintJungleMossSide;
    case TextureId::GlowVines: return PaintGlowVines;
    case TextureId::GlowFlower: return PaintGlowFlower;
    case TextureId::MushroomStem: return PaintMushroomStem;
    case TextureId::GlowCapBlue: return PaintGlowCapBlue;
    case TextureId::GlowCapPink: return PaintGlowCapPink;
    case TextureId::RootSide: return PaintRootSide;
    case TextureId::GlowJungleLeaves: return PaintGlowJungleLeaves;
    case TextureId::JadeOre: return PaintJadeOre;
    case TextureId::AncientBrick: return PaintAncientBrick;
    case TextureId::AncientTile: return PaintAncientTile;
    case TextureId::AncientPillar: return PaintAncientPillar;
    case TextureId::BasaltSide: return PaintBasaltSide;
    case TextureId::BasaltTop: return PaintBasaltTop;
    case TextureId::Blackstone: return PaintBlackstone;
    case TextureId::Lava: return PaintLava;
    case TextureId::MagmaRock: return PaintMagmaRock;
    case TextureId::Obsidian: return PaintObsidian;
    case TextureId::Ash: return PaintAsh;
    case TextureId::EmberVentTop: return PaintEmberVentTop;
    case TextureId::MagmiteOre: return PaintMagmiteOre;
    case TextureId::StarSand: return PaintStarSand;
    case TextureId::DreamGrassTop: return PaintDreamGrassTop;
    case TextureId::DreamGrassSide: return PaintDreamGrassSide;
    case TextureId::DreamStone: return PaintDreamStone;
    case TextureId::NebulaCrystal: return PaintNebulaCrystal;
    case TextureId::MoonwoodSide: return PaintMoonwoodSide;
    case TextureId::DreamLeaves: return PaintDreamLeaves;
    case TextureId::DreamFlower: return PaintDreamFlower;
    case TextureId::StarlightOre: return PaintStarlightOre;
    case TextureId::Cloud: return PaintCloud;
    case TextureId::SkyglassOre: return PaintSkyglassOre;

    // ---- Gameplay ----
    case TextureId::FarmlandTop: return PaintFarmlandTop;
    case TextureId::FarmlandWetTop: return PaintFarmlandWetTop;
    case TextureId::WorkbenchTop: return PaintWorkbenchTop;
    case TextureId::WorkbenchSide: return PaintWorkbenchSide;
    case TextureId::FurnaceFront: return PaintFurnaceFront;
    case TextureId::FurnaceTop: return PaintFurnaceTop;
    case TextureId::StoveSide: return PaintStoveSide;
    case TextureId::StoveTop: return PaintStoveTop;
    case TextureId::AnvilTop: return PaintAnvilTop;
    case TextureId::AnvilSide: return PaintAnvilSide;
    case TextureId::LoomSide: return PaintLoomSide;
    case TextureId::LoomTop: return PaintLoomTop;
    case TextureId::StorageChestSide: return PaintStorageChestSide;
    case TextureId::ChestTop: return PaintChestTop;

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
