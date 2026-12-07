#pragma once
#include <cstdint>

#include "core/MathTypes.h"

enum class ParticleType : uint8_t
{
    Mist = 0,    // large, soft, slowly expanding round puff (waterfall spray / mist)
    Droplet = 1, // small bright water droplet / splash, drawn slightly stretched along velocity
    Debris = 2,  // small opaque-ish square (block breaking), tinted by color
    Firefly = 3, // tiny emissive glowing point (night): colour is unlit emission, gets a soft bloom halo
    Leaf = 4,    // small falling leaf: lit, tumbling (renderer spins it using pos/life as a hash), tinted by color
    Pollen = 5   // tiny sunlit dust/pollen mote, faint, catches forward-scattered sunlight
};

// Drawn by the Renderer as camera-facing billboards in the transparent pass, lit by sun + ambient.
// Final alpha = color[3] * fade, where fade = smooth fade-in over the first 10% of life and fade-out
// over the last 30% (computed by the renderer from life/maxLife).
struct Particle
{
    Vec3 pos;
    Vec3 vel;
    float color[4] = {1, 1, 1, 1}; // linear RGB + alpha
    float size = 0.1f;            // world-space width in blocks
    float life = 0.0f;            // seconds remaining
    float maxLife = 1.0f;
    ParticleType type = ParticleType::Mist;
};
