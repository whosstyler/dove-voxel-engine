#include "world/Noise.h"

#include <cmath>

namespace
{
const float GRAD3[12][3] = {{1, 1, 0}, {-1, 1, 0}, {1, -1, 0}, {-1, -1, 0}, {1, 0, 1}, {-1, 0, 1},
                            {1, 0, -1}, {-1, 0, -1}, {0, 1, 1}, {0, -1, 1}, {0, 1, -1}, {0, -1, -1}};

inline int FastFloor(float v)
{
    int i = static_cast<int>(v);
    return (v < static_cast<float>(i)) ? i - 1 : i;
}

// Per-octave offsets decorrelate the octaves (otherwise all octaves share the lattice origin).
constexpr float OCT_OFF_X = 37.13f;
constexpr float OCT_OFF_Y = -21.71f;
constexpr float OCT_OFF_Z = 11.37f;
} // namespace

Noise::Noise(uint32_t seed)
{
    uint8_t p[256];
    for (int i = 0; i < 256; ++i) p[i] = static_cast<uint8_t>(i);
    Rng rng(static_cast<uint64_t>(seed) * 2654435761ULL + 12345);
    for (int i = 255; i > 0; --i)
    {
        int j = static_cast<int>(rng.Next() % static_cast<uint32_t>(i + 1));
        uint8_t t = p[i];
        p[i] = p[j];
        p[j] = t;
    }
    for (int i = 0; i < 512; ++i)
    {
        m_perm[i] = p[i & 255];
        m_permMod12[i] = static_cast<uint8_t>(m_perm[i] % 12);
    }
}

float Noise::Simplex2(float xin, float yin) const
{
    constexpr float F2 = 0.366025403784f; // 0.5 * (sqrt(3) - 1)
    constexpr float G2 = 0.211324865405f; // (3 - sqrt(3)) / 6

    float s = (xin + yin) * F2;
    int i = FastFloor(xin + s);
    int j = FastFloor(yin + s);
    float t = static_cast<float>(i + j) * G2;
    float x0 = xin - (static_cast<float>(i) - t);
    float y0 = yin - (static_cast<float>(j) - t);

    int i1 = x0 > y0 ? 1 : 0;
    int j1 = 1 - i1;
    float x1 = x0 - static_cast<float>(i1) + G2;
    float y1 = y0 - static_cast<float>(j1) + G2;
    float x2 = x0 - 1.0f + 2.0f * G2;
    float y2 = y0 - 1.0f + 2.0f * G2;

    int ii = i & 255;
    int jj = j & 255;
    float n = 0.0f;

    float t0 = 0.5f - x0 * x0 - y0 * y0;
    if (t0 > 0.0f)
    {
        const float* g = GRAD3[m_permMod12[ii + m_perm[jj]]];
        t0 *= t0;
        n += t0 * t0 * (g[0] * x0 + g[1] * y0);
    }
    float t1 = 0.5f - x1 * x1 - y1 * y1;
    if (t1 > 0.0f)
    {
        const float* g = GRAD3[m_permMod12[ii + i1 + m_perm[jj + j1]]];
        t1 *= t1;
        n += t1 * t1 * (g[0] * x1 + g[1] * y1);
    }
    float t2 = 0.5f - x2 * x2 - y2 * y2;
    if (t2 > 0.0f)
    {
        const float* g = GRAD3[m_permMod12[ii + 1 + m_perm[jj + 1]]];
        t2 *= t2;
        n += t2 * t2 * (g[0] * x2 + g[1] * y2);
    }
    return 70.0f * n;
}

float Noise::Simplex3(float xin, float yin, float zin) const
{
    constexpr float F3 = 1.0f / 3.0f;
    constexpr float G3 = 1.0f / 6.0f;

    float s = (xin + yin + zin) * F3;
    int i = FastFloor(xin + s);
    int j = FastFloor(yin + s);
    int k = FastFloor(zin + s);
    float t = static_cast<float>(i + j + k) * G3;
    float x0 = xin - (static_cast<float>(i) - t);
    float y0 = yin - (static_cast<float>(j) - t);
    float z0 = zin - (static_cast<float>(k) - t);

    int i1, j1, k1, i2, j2, k2;
    if (x0 >= y0)
    {
        if (y0 >= z0) { i1 = 1; j1 = 0; k1 = 0; i2 = 1; j2 = 1; k2 = 0; }
        else if (x0 >= z0) { i1 = 1; j1 = 0; k1 = 0; i2 = 1; j2 = 0; k2 = 1; }
        else { i1 = 0; j1 = 0; k1 = 1; i2 = 1; j2 = 0; k2 = 1; }
    }
    else
    {
        if (y0 < z0) { i1 = 0; j1 = 0; k1 = 1; i2 = 0; j2 = 1; k2 = 1; }
        else if (x0 < z0) { i1 = 0; j1 = 1; k1 = 0; i2 = 0; j2 = 1; k2 = 1; }
        else { i1 = 0; j1 = 1; k1 = 0; i2 = 1; j2 = 1; k2 = 0; }
    }

    float x1 = x0 - static_cast<float>(i1) + G3, y1 = y0 - static_cast<float>(j1) + G3, z1 = z0 - static_cast<float>(k1) + G3;
    float x2 = x0 - static_cast<float>(i2) + 2.0f * G3, y2 = y0 - static_cast<float>(j2) + 2.0f * G3,
          z2 = z0 - static_cast<float>(k2) + 2.0f * G3;
    float x3 = x0 - 1.0f + 3.0f * G3, y3 = y0 - 1.0f + 3.0f * G3, z3 = z0 - 1.0f + 3.0f * G3;

    int ii = i & 255, jj = j & 255, kk = k & 255;
    float n = 0.0f;

    auto corner = [&](float cx, float cy, float cz, int gi) {
        float tt = 0.6f - cx * cx - cy * cy - cz * cz;
        if (tt <= 0.0f) return;
        const float* g = GRAD3[gi];
        tt *= tt;
        n += tt * tt * (g[0] * cx + g[1] * cy + g[2] * cz);
    };
    corner(x0, y0, z0, m_permMod12[ii + m_perm[jj + m_perm[kk]]]);
    corner(x1, y1, z1, m_permMod12[ii + i1 + m_perm[jj + j1 + m_perm[kk + k1]]]);
    corner(x2, y2, z2, m_permMod12[ii + i2 + m_perm[jj + j2 + m_perm[kk + k2]]]);
    corner(x3, y3, z3, m_permMod12[ii + 1 + m_perm[jj + 1 + m_perm[kk + 1]]]);
    return 32.0f * n;
}

float Noise::Fbm2(float x, float y, int octaves, float lacunarity, float gain) const
{
    float sum = 0.0f, amp = 1.0f, freq = 1.0f, norm = 0.0f;
    for (int o = 0; o < octaves; ++o)
    {
        float fo = static_cast<float>(o);
        sum += amp * Simplex2(x * freq + fo * OCT_OFF_X, y * freq + fo * OCT_OFF_Y);
        norm += amp;
        amp *= gain;
        freq *= lacunarity;
    }
    return sum / norm;
}

float Noise::Fbm3(float x, float y, float z, int octaves, float lacunarity, float gain) const
{
    float sum = 0.0f, amp = 1.0f, freq = 1.0f, norm = 0.0f;
    for (int o = 0; o < octaves; ++o)
    {
        float fo = static_cast<float>(o);
        sum += amp * Simplex3(x * freq + fo * OCT_OFF_X, y * freq + fo * OCT_OFF_Y, z * freq + fo * OCT_OFF_Z);
        norm += amp;
        amp *= gain;
        freq *= lacunarity;
    }
    return sum / norm;
}

float Noise::Ridged2(float x, float y, int octaves, float lacunarity, float gain) const
{
    float sum = 0.0f, amp = 1.0f, freq = 1.0f, norm = 0.0f, weight = 1.0f;
    for (int o = 0; o < octaves; ++o)
    {
        float fo = static_cast<float>(o);
        float n = 1.0f - std::fabs(Simplex2(x * freq + fo * OCT_OFF_X, y * freq + fo * OCT_OFF_Y));
        n *= n;
        n *= weight;
        weight = n * 2.0f;
        if (weight > 1.0f) weight = 1.0f;
        sum += n * amp;
        norm += amp;
        amp *= gain;
        freq *= lacunarity;
    }
    return sum / norm;
}

void Noise::Warp2(float& x, float& y, float amplitude, float frequency, int octaves) const
{
    float wx = Fbm2(x * frequency, y * frequency, octaves);
    float wy = Fbm2(x * frequency + 173.3f, y * frequency - 91.7f, octaves);
    x += wx * amplitude;
    y += wy * amplitude;
}
