#pragma once
#include <vector>

#include "game/Particle.h"
#include "world/Block.h"
#include "world/Dimension.h"

class World;
struct AmbientSpawner;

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

// Extra inputs of the weather and the camera that ParticleEnv has no room for. Set by Game::ComputeEnvironment
// (SetEnvironment does not touch them).
struct ParticleWeatherExtras
{
    float fog = 0.0f;       // 0..1 weather fog density (fog banks, snow haze, sandstorm)
    float sandstorm = 0.0f; // 0..1 blowing sand
    float cold = 0.0f;      // 0..1 the air is freezing (snow regions, winter): the player's breath shows
    Vec3 look{0.0f, 0.0f, 1.0f}; // unit camera forward: ambient spawning favours what is in view
};

class ParticleSystem
{
public:
    ParticleSystem();
    // Simulates particles and spawns ambient effects near the camera: waterfall mist and splashes
    // where falling water lands, plus droplets along falling water columns, and the biome / weather /
    // dimension signature effects (see AmbientSpawner in Particles.cpp).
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
    void SetWeatherExtras(const ParticleWeatherExtras& e) { m_ext = e; }
    const ParticleEnv& Environment() const { return m_env; }
    // Generic burst for gameplay effects (hits, hearts, sparkles, smoke...): `count` particles of `type`
    // around pos, random directions with speeds up to `speed` (upBias added to vy), linear RGBA colour.
    void SpawnBurst(ParticleType type, const Vec3& pos, int count, const float color[4], float speed = 2.0f,
                    float size = 0.1f, float life = 0.8f, float upBias = 0.5f, float spread = 0.2f);
    // Single particle (callers fill every field). When the pool (MAX_PARTICLES) is full the oldest slot is reused.
    void Spawn(const Particle& p);
    const std::vector<Particle>& GetParticles() const { return m_particles; }

    static constexpr size_t MAX_PARTICLES = 8000;

private:
    friend struct AmbientSpawner;

    // Fixed-capacity pool: reserved once, particles are compacted in place during integration (no erase from
    // the front, no reallocation). Once full, Push recycles slots round-robin.
    std::vector<Particle> m_particles;
    size_t m_cursor = 0;
    void Push(const Particle& p);

    float m_scanTimer = 0.0f;
    std::vector<Vec3> m_mistEmitters;    // splash points at the base of waterfalls
    std::vector<Vec3> m_dropletEmitters; // points along falling water columns
    uint32_t m_rng = 0x12345678u;

    // ambient life
    void UpdateAmbient(const World& world, const Vec3& cameraPos, float dt);
    ParticleEnv m_env;
    ParticleWeatherExtras m_ext;
    float m_timeOfDay = 0.5f;
    float m_rain = 0.0f;
    float m_time = 0.0f;       // seconds since start (drives wandering / flutter)
    float m_night = 0.0f, m_day = 1.0f; // 0..1 darkness / daylight of the current time of day
    float m_rainTimer = 0.0f;
    float m_breathTimer = 1.0f;
    Vec3 m_camera;
    static constexpr int COUNT_SLOTS = 32;
    int m_count[COUNT_SLOTS] = {}; // live particles per effect class, counted during the last integration pass
    float m_acc[40] = {};          // fractional spawn accumulators, one per effect
};
