#pragma once
#include <vector>

#include "game/Entity.h"
#include "game/wildlife/aquatic/AquaticCommon.h"

namespace aqua
{
// One fish of a school (not an entity: schools are simulated and drawn as groups).
struct Fish
{
    Vec3 pos, vel;
    float phase = 0.0f; // tail-wag phase
    float scale = 1.0f;
    float yaw = 0.0f, pitch = 0.0f;
    uint8_t tint = 128; // per-fish brightness variation
};

struct School
{
    int kind = 0;
    std::vector<Fish> fish;
    Vec3 home, centroid, goal;       // home: last known water point near the school
    float goalTimer = 0.0f;
    float surfaceY = 0.0f, floorY = 0.0f; // water column at home
    float radius = 2.0f;             // spread of the fish around the centroid
    float scareTime = 0.0f;
    Vec3 scareFrom;
    float accum = 0.0f;              // time since the last simulation step
    int period = 1, skip = 0;        // simulate every `period` frames (distance LOD)
    float lastT = 0.0f;              // game time of the last step (for draw extrapolation)
};

// Boids-style fish schools with cohesion / alignment / separation, steering that keeps every fish inside
// open water, scatter on splashes, distance-based update rates and draw LOD.
class FishSchools
{
public:
    void Clear();
    // Tries to create one school in water around the player. force: debug spawn (closer, looser rules).
    bool TrySpawn(GameContext& ctx, Rng& rng, bool force);
    void Update(GameContext& ctx, float dt);
    void Collect(const GameContext& ctx, RenderList& out) const;
    // Fish within radius of `from` flee for `seconds`.
    void Scatter(const Vec3& from, float radius, float seconds);
    int FishCount() const { return m_totalFish; }
    int SchoolCount() const { return static_cast<int>(m_schools.size()); }

private:
    void Step(School& s, const World& w, float dt);
    void PickGoal(School& s, const World& w);
    std::vector<School> m_schools;
    int m_totalFish = 0;
    Rng m_rng{0xA11CE5u};
};
} // namespace aqua
