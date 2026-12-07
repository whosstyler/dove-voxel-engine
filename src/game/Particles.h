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
    // Inputs for the ambient life (fireflies at night, pollen by day, falling leaves, rain splashes).
    // timeOfDay 0..1 (0.5 noon, 0 midnight), rain 0..1. Defaults: noon, dry. Call once per frame.
    void SetEnvironment(float timeOfDay, float rain)
    {
        m_timeOfDay = timeOfDay;
        m_rain = rain;
    }
    const std::vector<Particle>& GetParticles() const { return m_particles; }

private:
    std::vector<Particle> m_particles;
    float m_scanTimer = 0.0f;
    std::vector<Vec3> m_mistEmitters;    // splash points at the base of waterfalls
    std::vector<Vec3> m_dropletEmitters; // points along falling water columns
    uint32_t m_rng = 0x12345678u;

    // ambient life
    void UpdateAmbient(const World& world, const Vec3& cameraPos, float dt);
    float m_timeOfDay = 0.5f;
    float m_rain = 0.0f;
    float m_time = 0.0f;       // seconds since start (drives wandering / flutter)
    float m_night = 0.0f, m_day = 1.0f; // 0..1 darkness / daylight of the current time of day
    float m_leafTimer = 0.0f;
    float m_rainTimer = 0.0f;
    Vec3 m_camera;
    int m_nFirefly = 0, m_nLeaf = 0, m_nPollen = 0; // counted during the last integration pass
};
