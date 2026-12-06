#pragma once
#include <vector>

#include "game/Particle.h"
#include "world/Block.h"

class World;

class ParticleSystem
{
public:
    // Simulates particles and spawns ambient effects near the camera: waterfall mist and splashes
    // where falling water lands, plus droplets along falling water columns.
    void Update(const World& world, const Vec3& cameraPos, float dt);
    // Burst of debris tinted by the block's colour.
    void SpawnBlockBreak(int x, int y, int z, BlockId id);
    // Splash when the player enters water.
    void SpawnSplash(const Vec3& pos, float strength);
    const std::vector<Particle>& GetParticles() const { return m_particles; }

private:
    std::vector<Particle> m_particles;
    float m_scanTimer = 0.0f;
    std::vector<Vec3> m_mistEmitters;    // splash points at the base of waterfalls
    std::vector<Vec3> m_dropletEmitters; // points along falling water columns
    uint32_t m_rng = 0x12345678u;
};
