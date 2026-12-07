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
    Pollen = 5,  // tiny sunlit dust/pollen mote, faint, catches forward-scattered sunlight
    // ---- life-sim particles (types 6+: the renderer gives each its own look; see shaders/particles.hlsl) ----
    Snow = 6,      // soft round snowflake, drifts and sways
    Petal = 7,     // cherry petal: lit, tumbling, pink; settles and floats on water
    Sand = 8,      // blowing sand grain / streak
    Spray = 9,     // sea spray / foam puff (like Mist but whiter, smaller)
    Seed = 10,     // dandelion seed: tiny bright fluff with a stem, floats on the wind
    Spore = 11,    // glowing swamp/cave spore (emissive, slow)
    Bubble = 12,   // rising bubble (water, swamp): ring-like, refractive highlight
    Ember = 13,    // hot glowing ember (magma, campfires): emissive, rises, flickers
    Breath = 14,   // breath puff in the cold: small fading mist
    Sparkle = 15,  // star-shaped glint (snow drifts, crystals, magic, rare finds): emissive, twinkles
    DustMote = 16, // dust in light shafts (only visible when sunlit)
    HitSpark = 17, // combat impact spark: emissive, stretched along velocity, very short
    Heart = 18,    // friendship heart (rises and pops): unlit, pink
    Smoke = 19,    // dark soft puff (chimneys, fires, magma vents)
    Glow = 20,     // generic soft emissive orb (magic, wisps, crystal motes); colour = emission
    Tumbleweed = 21 // desert tumbleweed: a rolling, bouncing ball of twigs (size = diameter); simulated by ParticleSystem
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
