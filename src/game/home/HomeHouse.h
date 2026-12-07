#pragma once
#include <cstdint>

#include "core/MathTypes.h"
#include "world/Block.h"

class World;
struct StructureInfo;

// ---------------------------------------------------------------------------------------------
// The player's cottage (StructureType::PlayerHome) seen in its own frame, and the home upgrades built into the
// world with ordinary blocks. Local frame (same as VillageBuilder's BK_HOME, 7 x 7): walls at x 0..6, z 0..6,
// door at (3, 1, 0) facing local -Z, floor at y 0 (oy = interior_min.y - 1).
//   Level 1 "Cozy Extension": a west wing (x -6..-1) opened through an arch.
//   Level 2 "Back Room & Porch": a rear room under a cross gable (z 7..12) and a covered front porch.
//   Level 3 "Attic Loft": the roof raised by a storey, a loft floor with stairs and railings.
// ---------------------------------------------------------------------------------------------
namespace Home
{
struct HouseFrame
{
    bool valid = false;
    int ox = 0, oy = 0, oz = 0; // world block of local (0, 0, 0)
    int ax = 1, az = 0;         // world xz of local +X
    int bx = 0, bz = 1;         // world xz of local +Z
    // Materials read from the generated cottage.
    BlockId wall = BlockId::Plaster, corner = BlockId::OakLog, beam = BlockId::OakLog, floor = BlockId::Planks,
            foundation = BlockId::Cobblestone, roof = BlockId::RoofRed, eave = BlockId::RoofRed;

    void W(int lx, int ly, int lz, int& x, int& y, int& z) const
    {
        x = ox + lx * ax + lz * bx;
        y = oy + ly;
        z = oz + lx * az + lz * bz;
    }
    // World point of continuous local coordinates (local block i spans [i, i + 1)).
    Vec3 Point(float lx, float ly, float lz) const
    {
        const float x = static_cast<float>(ox) + 0.5f + (lx - 0.5f) * ax + (lz - 0.5f) * bx;
        const float z = static_cast<float>(oz) + 0.5f + (lx - 0.5f) * az + (lz - 0.5f) * bz;
        return Vec3(x, static_cast<float>(oy) + ly, z);
    }
    // World block -> local block.
    void Local(int x, int y, int z, int& lx, int& ly, int& lz) const
    {
        const int dx = x - ox, dz = z - oz;
        lx = dx * ax + dz * az;
        lz = dx * bx + dz * bz;
        ly = y - oy;
    }
    // Yaw of local +Z (Rig convention: 0 = +Z, +a turns toward +X).
    float YawZ() const { return std::atan2(static_cast<float>(bx), static_cast<float>(bz)); }
};

// Matches the frame against the structure's anchors and the generated blocks (needs its chunks loaded).
bool DetectHouse(const World& world, const StructureInfo& home, HouseFrame& out);
// True when every chunk an upgrade may touch is loaded.
bool HouseAreaLoaded(const World& world, const HouseFrame& f);
// Builds upgrade `level` (1..3) with world blocks (persistent edits).
void BuildUpgrade(World& world, const HouseFrame& f, int level);
// Is the block inside the rooms of a home of this level?
bool InsideHome(const HouseFrame& f, int level, int x, int y, int z);

struct UpgradeCost
{
    const char* key;
    int count;
};
struct UpgradeInfo
{
    const char* name;
    const char* desc;
    int coins;
    UpgradeCost mats[3];
};
constexpr int MAX_HOME_LEVEL = 3;
// Level 1..3.
const UpgradeInfo& Upgrade(int level);
} // namespace Home
