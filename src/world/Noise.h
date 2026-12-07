#pragma once
#include <cstdint>

// ---------------------------------------------------------------------------------------------
// Deterministic, seeded coherent noise (simplex 2D/3D) plus fractal helpers and integer hashing.
// All functions are const and thread-safe once constructed.
// ---------------------------------------------------------------------------------------------

// 32-bit integer hash (good avalanche, cheap). Used for per-position random decisions.
inline uint32_t Hash32(uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7feb352dU;
    x ^= x >> 15;
    x *= 0x846ca68bU;
    x ^= x >> 16;
    return x;
}

inline uint32_t HashInts(uint32_t seed, int a, int b = 0, int c = 0)
{
    uint32_t h = Hash32(seed ^ 0x9E3779B9U);
    h = Hash32(h ^ (static_cast<uint32_t>(a) * 0x85EBCA77U));
    h = Hash32(h ^ (static_cast<uint32_t>(b) * 0xC2B2AE3DU));
    h = Hash32(h ^ (static_cast<uint32_t>(c) * 0x27D4EB2FU));
    return h;
}

// Uniform float in [0, 1) from a hash.
inline float Hash01(uint32_t h) { return static_cast<float>(h >> 8) * (1.0f / 16777216.0f); }

// Small deterministic PRNG (xorshift64*) for feature generation.
struct Rng
{
    uint64_t s;
    explicit Rng(uint64_t seed) : s(seed * 0x9E3779B97F4A7C15ULL + 0x632BE59BD9B4E019ULL)
    {
        if (s == 0) s = 1;
    }
    uint32_t Next()
    {
        s ^= s >> 12;
        s ^= s << 25;
        s ^= s >> 27;
        return static_cast<uint32_t>((s * 0x2545F4914F6CDD1DULL) >> 32);
    }
    float Float() { return static_cast<float>(Next() >> 8) * (1.0f / 16777216.0f); }
    // Inclusive range [lo, hi].
    int Range(int lo, int hi) { return lo + static_cast<int>(Next() % static_cast<uint32_t>(hi - lo + 1)); }
    bool Chance(float p) { return Float() < p; }
};

class Noise
{
public:
    explicit Noise(uint32_t seed = 0);

    // Simplex noise, roughly in [-1, 1].
    float Simplex2(float x, float y) const;
    float Simplex3(float x, float y, float z) const;

    // Fractal Brownian motion, normalised by the amplitude sum (values mostly within [-0.7, 0.7]).
    float Fbm2(float x, float y, int octaves, float lacunarity = 2.0f, float gain = 0.5f) const;
    float Fbm3(float x, float y, float z, int octaves, float lacunarity = 2.0f, float gain = 0.5f) const;

    // Ridged multifractal in [0, 1]: sharp crests (ridges) where the base noise crosses zero.
    float Ridged2(float x, float y, int octaves, float lacunarity = 2.0f, float gain = 0.5f) const;

    // Domain warp: offsets (x, y) by `amplitude` * fbm sampled at `frequency`.
    void Warp2(float& x, float& y, float amplitude, float frequency, int octaves) const;

private:
    uint8_t m_perm[512];
    uint8_t m_permMod12[512];
};
