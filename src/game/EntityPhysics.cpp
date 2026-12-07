#include "game/EntityPhysics.h"

#include <cmath>

#include "world/World.h"

namespace
{
constexpr float EPS = 1e-3f;

bool MoveAxis(const World& world, Vec3& pos, int axis, float delta, float hw, float h)
{
    if (delta == 0.0f) return false;
    float* c = axis == 0 ? &pos.x : axis == 1 ? &pos.y : &pos.z;
    float lo = axis == 1 ? 0.0f : hw;
    float hi = axis == 1 ? h : hw;
    float old = *c;
    *c = old + delta;
    if (!BodyCollides(world, pos, hw, h)) return false;
    if (delta > 0.0f) *c = std::floor(*c + hi) - hi - EPS;
    else *c = std::floor(*c - lo) + 1.0f + lo + EPS;
    if ((delta > 0.0f && *c < old) || (delta < 0.0f && *c > old)) *c = old;
    if (BodyCollides(world, pos, hw, h)) *c = old;
    return true;
}
} // namespace

bool IsSolidBlockAt(const World& world, int x, int y, int z)
{
    if (y < 0) return true;
    if (!world.IsBlockLoaded(x, z)) return true;
    return GetBlockInfo(world.GetBlock(x, y, z)).solid;
}

bool IsWaterAt(const World& world, int x, int y, int z) { return world.GetBlock(x, y, z) == BlockId::Water; }

bool BodyCollides(const World& world, const Vec3& p, float hw, float h)
{
    int x0 = FloorToInt(p.x - hw), x1 = FloorToInt(p.x + hw);
    int y0 = FloorToInt(p.y), y1 = FloorToInt(p.y + h);
    int z0 = FloorToInt(p.z - hw), z1 = FloorToInt(p.z + hw);
    for (int y = y0; y <= y1; ++y)
        for (int z = z0; z <= z1; ++z)
            for (int x = x0; x <= x1; ++x)
                if (IsSolidBlockAt(world, x, y, z)) return true;
    return false;
}

float FindGroundBelow(const World& world, float x, float y, float z, int maxDrop)
{
    int bx = FloorToInt(x), bz = FloorToInt(z), by = FloorToInt(y);
    if (!world.IsBlockLoaded(bx, bz)) return -1e9f;
    for (int i = 0; i <= maxDrop; ++i)
    {
        int yy = by - i;
        if (yy < 0) break;
        if (IsSolidBlockAt(world, bx, yy, bz)) return static_cast<float>(yy + 1);
    }
    return -1e9f;
}

bool HasLineOfSight(const World& world, const Vec3& a, const Vec3& b)
{
    Vec3 d = b - a;
    float len = Length(d);
    int steps = static_cast<int>(len * 2.0f) + 1;
    for (int i = 1; i < steps; ++i)
    {
        Vec3 p = a + d * (static_cast<float>(i) / steps);
        if (IsSolidBlockAt(world, FloorToInt(p.x), FloorToInt(p.y), FloorToInt(p.z))) return false;
    }
    return true;
}

MoveResult MoveBody(const World& world, Vec3& pos, Vec3& vel, float hw, float h, float dt, MoveMode mode, bool stepUp,
                    float gravity)
{
    MoveResult r;
    if (!world.IsBlockLoaded(FloorToInt(pos.x), FloorToInt(pos.z)))
    {
        vel = Vec3();
        return r;
    }
    int fx = FloorToInt(pos.x), fz = FloorToInt(pos.z);
    r.inWater = IsWaterAt(world, fx, FloorToInt(pos.y + 0.1f), fz) || IsWaterAt(world, fx, FloorToInt(pos.y + h * 0.5f), fz);
    r.headInWater = IsWaterAt(world, fx, FloorToInt(pos.y + h), fz);

    if (mode == MoveMode::Walk)
    {
        if (r.inWater)
        {
            vel.y += (r.headInWater ? 6.0f : -2.0f) * dt; // bob at the surface
            vel.y *= std::exp(-3.0f * dt);
            vel.x *= std::exp(-1.5f * dt);
            vel.z *= std::exp(-1.5f * dt);
        }
        else
            vel.y = std::max(vel.y - gravity * dt, -60.0f);
    }
    else if (mode == MoveMode::Swim)
    {
        if (!r.inWater) vel.y = std::max(vel.y - gravity * dt, -60.0f);
        else if (!r.headInWater && vel.y > 0.0f) vel.y *= 0.5f; // don't leave the water
    }

    int steps = std::max(1, std::min(8, static_cast<int>(std::ceil(Length(vel) * dt / 0.4f))));
    float sh = dt / static_cast<float>(steps);
    for (int s = 0; s < steps; ++s)
    {
        if (MoveAxis(world, pos, 1, vel.y * sh, hw, h))
        {
            if (vel.y < 0.0f) r.onGround = true;
            vel.y = 0.0f;
        }
        for (int axis = 0; axis < 3; axis += 2)
        {
            float& v = axis == 0 ? vel.x : vel.z;
            Vec3 before = pos;
            if (!MoveAxis(world, pos, axis, v * sh, hw, h)) continue;
            // Step up a 1-block ledge when walking.
            if (stepUp && mode == MoveMode::Walk && (r.onGround || r.inWater))
            {
                Vec3 up = before + Vec3(0.0f, 1.01f, 0.0f);
                if (!BodyCollides(world, up, hw, h))
                {
                    Vec3 tryPos = up;
                    if (axis == 0) tryPos.x += v * sh;
                    else tryPos.z += v * sh;
                    if (!BodyCollides(world, tryPos, hw, h))
                    {
                        pos = tryPos;
                        continue;
                    }
                }
            }
            v = 0.0f;
            r.hitWall = true;
        }
    }
    return r;
}
