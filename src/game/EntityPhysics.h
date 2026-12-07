#pragma once
#include <cstdint>

#include "core/MathTypes.h"

class World;

// Simple AABB movement for creatures (same collision rules as the player): separate-axis sweeps against
// solid blocks, gravity / buoyancy, auto step-up of 1-block ledges for walkers.
enum class MoveMode : uint8_t
{
    Walk, // gravity, steps up 1 block when blocked (if stepUp), floats up gently in deep water
    Swim, // stays in water: no gravity in water, falls when out of it
    Fly   // no gravity, collides
};

struct MoveResult
{
    bool onGround = false;
    bool hitWall = false;   // blocked horizontally (after step-up attempt)
    bool inWater = false;   // body overlaps water
    bool headInWater = false;
};

MoveResult MoveBody(const World& world, Vec3& pos, Vec3& vel, float halfWidth, float height, float dt, MoveMode mode,
                    bool stepUp = true, float gravity = 28.0f);

// Helpers
bool IsSolidBlockAt(const World& world, int x, int y, int z);
bool IsWaterAt(const World& world, int x, int y, int z);
// Feet y of the walkable ground below (x, y, z), searching down up to maxDrop; -1e9 if none.
float FindGroundBelow(const World& world, float x, float y, float z, int maxDrop = 16);
// True if a box of the given size at feet pos overlaps solid blocks.
bool BodyCollides(const World& world, const Vec3& pos, float halfWidth, float height);
// Line of sight between two points through non-solid blocks (coarse 0.5-block steps).
bool HasLineOfSight(const World& world, const Vec3& a, const Vec3& b);
