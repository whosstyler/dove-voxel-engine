#include "game/home/HomeHouse.h"

#include <algorithm>
#include <cstdio>

#include "world/Dimension.h"
#include "world/World.h"

namespace Home
{
namespace
{
struct Builder
{
    World& w;
    const HouseFrame& f;
    BlockId Get(int lx, int ly, int lz) const
    {
        int x, y, z;
        f.W(lx, ly, lz, x, y, z);
        return w.GetBlock(x, y, z);
    }
    void Set(int lx, int ly, int lz, BlockId b) const
    {
        int x, y, z;
        f.W(lx, ly, lz, x, y, z);
        if (w.GetBlock(x, y, z) != b) w.SetBlock(x, y, z, b);
    }
    void Box(int x0, int y0, int z0, int x1, int y1, int z1, BlockId b) const
    {
        for (int y = std::min(y0, y1); y <= std::max(y0, y1); ++y)
            for (int z = std::min(z0, z1); z <= std::max(z0, z1); ++z)
                for (int x = std::min(x0, x1); x <= std::max(x0, x1); ++x) Set(x, y, z, b);
    }
};

bool IsTree(BlockId b)
{
    switch (b)
    {
    case BlockId::OakLog: case BlockId::OakLeaves: case BlockId::BirchLog: case BlockId::BirchLeaves:
    case BlockId::SpruceLog: case BlockId::SpruceLeaves: case BlockId::CherryLog: case BlockId::CherryLeaves:
    case BlockId::MapleLeavesOrange: case BlockId::MapleLeavesRed: case BlockId::MapleLeavesYellow:
    case BlockId::WillowLeaves: case BlockId::AcaciaLog: case BlockId::AcaciaLeaves: case BlockId::Vines:
        return true;
    default: return false;
    }
}
bool IsLeaves(BlockId b) { return IsTree(b) && b != BlockId::OakLog && b != BlockId::BirchLog && b != BlockId::SpruceLog && b != BlockId::CherryLog && b != BlockId::AcaciaLog; }

// Removes the cottage's tree (and any foliage) where the extensions go. Logs that belong to the house (corner
// posts) are kept.
void ClearTrees(const Builder& b)
{
    for (int y = 1; y <= 18; ++y)
        for (int z = -3; z <= 14; ++z)
            for (int x = -10; x <= 10; ++x)
            {
                const BlockId id = b.Get(x, y, z);
                if (!IsTree(id)) continue;
                if (!IsLeaves(id))
                {
                    const bool lineZ = (z == 0 || z == 6 || z == 12) && x >= -6 && x <= 6;
                    const bool lineX = (x == -6 || x == 0 || x == 6) && z >= 0 && z <= 12;
                    const bool post = (x == -6 || x == 0 || x == 6) && (z == 0 || z == 6 || z == 12);
                    if (y <= 8 && (post || ((y == 4 || y == 8) && (lineZ || lineX)))) continue; // timber of the house
                }
                b.Set(x, y, z, BlockId::Air);
            }
}

// Gable roof rows with the ridge along local x (like the cottage): rows k at y = y0 + k, z = -1 + k and 7 - k,
// spanning x0..x1; gable walls at gx0 / gx1 (if not -999) with a round window at k == 2.
void GableX(const Builder& b, int y0, int x0, int x1, int gx0, int gx1)
{
    const HouseFrame& f = b.f;
    for (int k = 0;; ++k)
    {
        const int zf = -1 + k, zb = 7 - k, ly = y0 + k;
        if (zf > zb) break;
        const BlockId mat = k == 0 ? f.eave : f.roof;
        b.Box(x0, ly, zf, x1, ly, zf, mat);
        b.Box(x0, ly, zb, x1, ly, zb, mat);
        if (k >= 1 && zf + 1 <= zb - 1)
            for (int gx : {gx0, gx1})
            {
                if (gx == -999) continue;
                b.Box(gx, ly, zf + 1, gx, ly, zb - 1, f.wall);
                if (k == 2) b.Set(gx, ly, 3, BlockId::Glass);
            }
        if (zf >= zb - 1) break;
    }
}

// Cross gable over the rear room (ridge along local z): rows k at y = 4 + k, x = -1 + k and 7 - k, from zFrom to
// z 13; the valley part (z < 7) only fills air outside the main roof's vault. Back gable wall at z 12.
void RearRoof(const Builder& b, int zFrom, int mainRoofY)
{
    const HouseFrame& f = b.f;
    for (int k = 0;; ++k)
    {
        const int xl = -1 + k, xr = 7 - k, ly = 4 + k;
        if (xl > xr) break;
        const BlockId mat = k == 0 ? f.eave : f.roof;
        for (int z = zFrom; z <= 13; ++z)
            for (int x : {xl, xr})
            {
                if (z < 7)
                {
                    // inside the main roof's vault? (rows at y = mainRoofY + j, z = -1 + j .. 7 - j)
                    const int j = ly - mainRoofY;
                    if (j >= 1 && z > -1 + j && z < 7 - j && x >= 0 && x <= 6) continue;
                    if (b.Get(x, ly, z) != BlockId::Air) continue;
                }
                b.Set(x, ly, z, mat);
            }
        if (k >= 1 && xl + 1 <= xr - 1)
        {
            b.Box(xl + 1, ly, 12, xr - 1, ly, 12, f.wall);
            if (k == 2) b.Set(3, ly, 12, BlockId::Glass);
            // front gable where the rear vault meets the main house
            for (int x = xl + 1; x <= xr - 1; ++x)
                if (b.Get(x, ly, 6) == BlockId::Air) b.Set(x, ly, 6, f.wall);
        }
        if (xl >= xr - 1) break;
    }
}

void BuildWing(const Builder& b)
{
    const HouseFrame& f = b.f;
    ClearTrees(b);
    b.Box(-7, 1, -1, -1, 9, 7, BlockId::Air);
    b.Box(-6, -2, 0, -1, 0, 6, f.foundation);
    b.Box(-5, 0, 1, -1, 0, 5, f.floor);
    b.Box(0, 0, 2, 0, 0, 4, f.floor);
    b.Box(-6, 1, 0, -1, 4, 6, f.wall);
    b.Box(-5, 1, 1, -1, 4, 5, BlockId::Air);
    b.Box(-6, 1, 0, -6, 4, 0, f.corner);
    b.Box(-6, 1, 6, -6, 4, 6, f.corner);
    b.Box(-6, 4, 0, -1, 4, 0, f.beam);
    b.Box(-6, 4, 6, -1, 4, 6, f.beam);
    b.Box(-6, 4, 0, -6, 4, 6, f.beam);
    for (int x : {-4, -2})
    {
        b.Set(x, 2, 0, BlockId::Glass);
        b.Set(x, 2, 6, BlockId::Glass);
    }
    b.Set(-6, 2, 2, BlockId::Glass);
    b.Set(-6, 2, 4, BlockId::Glass);
    // Arch through the old west wall, and the old gable opened into one vault.
    b.Box(0, 1, 2, 0, 3, 4, BlockId::Air);
    for (int k = 1; k <= 3; ++k) b.Box(0, 4 + k, k, 0, 4 + k, 6 - k, BlockId::Air);
    GableX(b, 4, -7, -1, -6, -999);
    b.Set(-3, 4, 3, BlockId::Lantern);
}

void BuildBackAndPorch(const Builder& b)
{
    const HouseFrame& f = b.f;
    ClearTrees(b);
    b.Box(-1, 1, 7, 7, 9, 13, BlockId::Air);
    b.Box(0, -2, 7, 6, 0, 12, f.foundation);
    b.Box(1, 0, 7, 5, 0, 11, f.floor);
    b.Set(3, 0, 6, f.floor);
    b.Box(0, 1, 7, 6, 4, 12, f.wall);
    b.Box(1, 1, 7, 5, 4, 11, BlockId::Air);
    b.Box(0, 1, 12, 0, 4, 12, f.corner);
    b.Box(6, 1, 12, 6, 4, 12, f.corner);
    b.Box(0, 4, 7, 0, 4, 12, f.beam);
    b.Box(6, 4, 7, 6, 4, 12, f.beam);
    b.Box(0, 4, 12, 6, 4, 12, f.beam);
    b.Box(3, 1, 6, 3, 2, 6, BlockId::Air);
    b.Set(0, 2, 9, BlockId::Glass);
    b.Set(6, 2, 9, BlockId::Glass);
    b.Set(2, 2, 12, BlockId::Glass);
    b.Set(4, 2, 12, BlockId::Glass);
    RearRoof(b, 4, 4);
    b.Set(3, 4, 9, BlockId::Lantern);
    // Covered porch: a plank deck, posts with lanterns, low rails and an awning.
    b.Box(0, 1, -2, 6, 3, -2, BlockId::Air);
    b.Box(0, 0, -2, 6, 0, -1, BlockId::Planks);
    for (int x : {0, 6})
    {
        b.Box(x, 1, -2, x, 2, -2, BlockId::Fence);
        b.Set(x, 3, -2, BlockId::Lantern);
    }
    for (int x : {1, 2, 4, 5}) b.Set(x, 1, -2, BlockId::Fence);
    b.Box(-1, 4, -2, 7, 4, -2, BlockId::Awning);
}

void BuildLoft(const Builder& b)
{
    const HouseFrame& f = b.f;
    ClearTrees(b);
    b.Box(0, 5, -1, 7, 9, 7, BlockId::Air);
    // Loft floor with a stair well along the east wall, steps and a railing.
    b.Box(1, 4, 1, 5, 4, 5, f.floor);
    b.Box(5, 4, 1, 5, 4, 3, BlockId::Air);
    b.Set(5, 1, 1, f.floor);
    b.Set(5, 2, 2, f.floor);
    b.Set(5, 3, 3, f.floor);
    b.Box(4, 5, 1, 4, 5, 3, BlockId::Fence);
    b.Set(2, 3, 3, BlockId::Lantern);
    // Upper storey.
    b.Box(0, 5, 0, 6, 8, 6, f.wall);
    b.Box(1, 5, 1, 5, 8, 5, BlockId::Air);
    for (int c = 0; c < 4; ++c) b.Box((c & 1) ? 6 : 0, 5, (c & 2) ? 6 : 0, (c & 1) ? 6 : 0, 8, (c & 2) ? 6 : 0, f.corner);
    b.Box(0, 8, 0, 6, 8, 0, f.beam);
    b.Box(0, 8, 6, 6, 8, 6, f.beam);
    b.Box(0, 8, 0, 0, 8, 6, f.beam);
    b.Box(6, 8, 0, 6, 8, 6, f.beam);
    b.Set(2, 6, 0, BlockId::Glass);
    b.Set(4, 6, 0, BlockId::Glass);
    b.Set(6, 6, 2, BlockId::Glass);
    b.Set(6, 6, 4, BlockId::Glass);
    GableX(b, 8, -1, 7, 0, 6);
    b.Set(3, 8, 3, BlockId::Lantern);
    RearRoof(b, 7, 8);
}
} // namespace

bool DetectHouse(const World& world, const StructureInfo& home, HouseFrame& out)
{
    const StructureAnchor* door = home.FindAnchor("door");
    const StructureAnchor* imin = home.FindAnchor("interior_min");
    const StructureAnchor* imax = home.FindAnchor("interior_max");
    if (!door || !imin || !imax) return false;
    if (!world.IsBlockLoaded(imin->x, imin->z) || !world.IsBlockLoaded(imax->x, imax->z) || !world.IsBlockLoaded(door->x, door->z))
        return false;
    static const int axes[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    int bestScore = -1;
    HouseFrame best;
    for (int a = 0; a < 4; ++a)
        for (int s = -1; s <= 1; s += 2)
        {
            HouseFrame f;
            f.ax = axes[a][0], f.az = axes[a][1];
            f.bx = -f.az * s, f.bz = f.ax * s;
            f.oy = imin->y - 1;
            // door = W(3, ., -1)
            f.ox = door->x - 3 * f.ax + f.bx;
            f.oz = door->z - 3 * f.az + f.bz;
            int x0, y0, z0, x1, y1, z1;
            f.W(1, 1, 1, x0, y0, z0);
            f.W(5, 1, 5, x1, y1, z1);
            if (std::min(x0, x1) != std::min(imin->x, imax->x) || std::max(x0, x1) != std::max(imin->x, imax->x) ||
                std::min(z0, z1) != std::min(imin->z, imax->z) || std::max(z0, z1) != std::max(imin->z, imax->z))
                continue;
            int score = 1;
            int x, y, z;
            f.W(5, 1, -1, x, y, z);
            if (world.GetBlock(x, y, z) == BlockId::Mailbox) score += 4;
            f.W(1, 1, 5, x, y, z);
            if (world.GetBlock(x, y, z) == BlockId::Bed) score += 4;
            f.W(5, 1, 5, x, y, z);
            if (world.GetBlock(x, y, z) == BlockId::Bookshelf) score += 2;
            if (score > bestScore)
            {
                bestScore = score;
                best = f;
            }
        }
    if (bestScore < 0) return false;
    // Materials of the generated cottage.
    auto get = [&](int lx, int ly, int lz) {
        int x, y, z;
        best.W(lx, ly, lz, x, y, z);
        return world.GetBlock(x, y, z);
    };
    auto pick = [&](BlockId& dst, BlockId b) {
        if (b != BlockId::Air && GetBlockInfo(b).solid) dst = b;
    };
    pick(best.wall, get(0, 1, 1));
    pick(best.corner, get(0, 1, 0));
    pick(best.beam, get(1, 4, 0));
    pick(best.floor, get(1, 0, 1));
    pick(best.foundation, get(0, 0, 0));
    pick(best.roof, get(3, 6, 1));
    pick(best.eave, get(3, 4, -1));
    best.valid = true;
    out = best;
    return true;
}

bool HouseAreaLoaded(const World& world, const HouseFrame& f)
{
    for (int lz = -4; lz <= 16; lz += 4)
        for (int lx = -10; lx <= 10; lx += 4)
        {
            int x, y, z;
            f.W(lx, 0, lz, x, y, z);
            if (!world.IsBlockLoaded(x, z)) return false;
        }
    return true;
}

void BuildUpgrade(World& world, const HouseFrame& f, int level)
{
    const Builder b{world, f};
    switch (level)
    {
    case 1: BuildWing(b); break;
    case 2: BuildBackAndPorch(b); break;
    case 3: BuildLoft(b); break;
    default: break;
    }
}

bool InsideHome(const HouseFrame& f, int level, int x, int y, int z)
{
    if (!f.valid) return false;
    int lx, ly, lz;
    f.Local(x, y, z, lx, ly, lz);
    const int top = level >= 3 ? 11 : 7;
    if (ly < 1 || ly > top) return false;
    if (lx >= 1 && lx <= 5 && lz >= 1 && lz <= 5) return true;
    if (level >= 1 && lx >= -5 && lx <= 0 && lz >= 1 && lz <= 5 && ly <= 7) return true;
    if (level >= 2 && lx >= 1 && lx <= 5 && lz >= 6 && lz <= 11 && ly <= 7) return true;
    return false;
}

const UpgradeInfo& Upgrade(int level)
{
    static const UpgradeInfo infos[MAX_HOME_LEVEL] = {
        {"Cozy Extension", "A whole new wing to the west, opened through an arch: room for a kitchen nook or a reading corner.",
         2500, {{"material.wood", 40}, {"material.stone", 30}, {"material.clay", 10}}},
        {"Back Room & Porch", "A bright back room under a cross gable, plus a covered front porch with lanterns and rails.",
         6000, {{"material.wood", 60}, {"ingot.iron", 8}, {"material.cloth", 10}}},
        {"Attic Loft", "Raise the roof! A loft upstairs with a staircase, railings and gable windows.",
         12000, {{"material.wood", 80}, {"ingot.gold", 6}, {"gem.crystal", 3}}},
    };
    return infos[std::clamp(level, 1, MAX_HOME_LEVEL) - 1];
}
} // namespace Home
