#pragma once
#include <vector>

#include "game/Particle.h"
#include "world/Block.h"
#include "world/Dimension.h"

class World;

// Everything the ambient particle effects react to, set once per frame by Game.
struct ParticleEnv
{
    float timeOfDay = 0.5f;   // 0..1 (0.5 noon, 0 midnight)
    float rain = 0.0f;        // 0..1 liquid rain
    float snowfall = 0.0f;    // 0..1 precipitation falling as snow
    float fog = 0.0f;         // 0..1 weather fog
    Vec3 wind{1.0f, 0.0f, 0.0f}; // horizontal unit direction
    float windStrength = 0.3f;   // 0..1 (storms ~1)
    float seasonPhase = 0.5f; // 0..4 (Calendar::SeasonPhase)
    Region region = Region::Plains; // at the player
    Dimension dimension = Dimension::Surface;
    Vec3 playerPos;           // feet
    Vec3 playerVel;           // for scattering leaves / petals as the player runs through
};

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
    // Inputs for the ambient life (fireflies at night, pollen by day, falling leaves, rain splashes,
    // per-biome effects). Call once per frame before Update.
    void SetEnvironment(const ParticleEnv& env)
    {
        m_env = env;
        m_timeOfDay = env.timeOfDay;
        m_rain = env.rain;
    }
    const ParticleEnv& Environment() const { return m_env; }
    // Generic burst for gameplay effects (hits, hearts, sparkles, smoke...): `count` particles of `type`
    // around pos, random directions with speeds up to `speed` (upBias added to vy), linear RGBA colour.
    void SpawnBurst(ParticleType type, const Vec3& pos, int count, const float color[4], float speed = 2.0f,
                    float size = 0.1f, float life = 0.8f, float upBias = 0.5f, float spread = 0.2f);
    // Single particle (callers fill every field).
    void Spawn(const Particle& p);
    const std::vector<Particle>& GetParticles() const { return m_particles; }

private:
    std::vector<Particle> m_particles;
    float m_scanTimer = 0.0f;
    std::vector<Vec3> m_mistEmitters;    // splash points at the base of waterfalls
    std::vector<Vec3> m_dropletEmitters; // points along falling water columns
    uint32_t m_rng = 0x12345678u;

    // ambient life
    void UpdateAmbient(const World& world, const Vec3& cameraPos, float dt);
    ParticleEnv m_env;
    float m_timeOfDay = 0.5f;
    float m_rain = 0.0f;
    float m_time = 0.0f;       // seconds since start (drives wandering / flutter)
    float m_night = 0.0f, m_day = 1.0f; // 0..1 darkness / daylight of the current time of day
    float m_leafTimer = 0.0f;
    float m_rainTimer = 0.0f;
    Vec3 m_camera;
    int m_nFirefly = 0, m_nLeaf = 0, m_nPollen = 0; // counted during the last integration pass
};
