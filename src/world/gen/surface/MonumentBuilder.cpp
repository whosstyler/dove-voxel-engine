// Monuments (temples, giant trees, crystal spires, ruined towers, shrines, statues, lighthouses) and rifts, emitted as
// build ops on a flattened platform (see SurfaceStructures.h). Each monument has a lore tablet ("lore", param =
// lore index), accent lights ("light:<n>", param = 0xRRGGBB), a chest, a viewpoint and some a dungeon entrance.
#include "world/gen/surface/SurfaceStructures.h"

#include <algorithm>
#include <cmath>
#include <string>

#include "world/Noise.h"

namespace surface
{
namespace
{
constexpr uint32_t WARM = 0xFFB060u;
constexpr uint32_t CANDLE = 0xFFC890u;
constexpr uint32_t RUNE = 0x60D8FFu;
constexpr uint32_t CRYSTAL_A = 0x7FE0FFu;
constexpr uint32_t CRYSTAL_B = 0xC8A0FFu;
constexpr uint32_t RIFT_VIOLET = 0xB070FFu;

struct Ctx
{
    Blueprint& bp;
    int lights = 0;
    int chests = 0;
    void Light(int x, int y, int z, uint32_t rgb) { bp.Anchor("light:" + std::to_string(lights++), x, y, z, static_cast<int>(rgb)); }
    void Chest(int x, int y, int z)
    {
        bp.Set(x, y, z, BlockId::AncientChest);
        bp.Anchor("chest:" + std::to_string(chests++), x, y, z);
    }
    void Lore(int x, int y, int z, StructureType type, uint32_t seed)
    {
        bp.Set(x, y, z, BlockId::LoreTablet);
        bp.Anchor("lore", x, y, z, static_cast<int>(type) * 10 + static_cast<int>(seed % 3));
    }
};

void Platform(StructurePlan& plan, const Site& s, int half, Biome land)
{
    Terraform t;
    t.minX = s.cx - half, t.maxX = s.cx + half, t.minZ = s.cz - half, t.maxZ = s.cz + half;
    t.y = s.y;
    t.blend = 10;
    t.landBiome = land;
    plan.terraform.push_back(t);
}

// A sealed underground chamber reached by straight stairs. The stairs start at local (lx, lz) on floor level 0 and
// descend 1 block per step along local +z (dirZ = 1) or -z (dirZ = -1). hw = corridor half width.
void DungeonStairs(Ctx& c, const Frame& f, int lx, int lz, int dirZ, int hw, BlockId wall, BlockId floor, int steps)
{
    Blueprint& bp = c.bp;
    for (int i = 0; i <= steps; ++i)
    {
        const int z = lz + dirZ * i, fy = -i;
        f.Box(bp, lx - hw - 1, fy - 1, z, lx + hw + 1, std::min(fy + 4, 0), z, wall); // the shell stays below ground
        f.Box(bp, lx - hw, fy, z, lx + hw, fy, z, floor);
        f.Box(bp, lx - hw, fy + 1, z, lx + hw, fy + 3, z, BlockId::Air);
        if (i % 4 == 2) f.Set(bp, lx - hw - 1, fy + 2, z, BlockId::RuneStone);
    }
    // Chamber: 7 wide, 7 long, 5 high, beyond the last step.
    const int fy = -steps;
    const int z0 = lz + dirZ * (steps + 1), z1 = lz + dirZ * (steps + 7);
    f.Box(bp, lx - 4, fy - 1, z0, lx + 4, fy + 6, z1 + dirZ, wall);
    f.Box(bp, lx - 3, fy, z0, lx + 3, fy, z1, floor);
    f.Box(bp, lx - 3, fy + 1, z0, lx + 3, fy + 5, z1, BlockId::Air);
    for (int sx : {-3, 3})
        for (int k = 1; k <= 5; k += 2) f.Set(bp, lx + sx, fy + 3, z0 + dirZ * k, BlockId::RuneStone);
    // The sealed door: carved bricks with a glowing rune stone in the middle of the far wall.
    f.Box(bp, lx - 1, fy + 1, z1 + dirZ, lx + 1, fy + 4, z1 + dirZ, BlockId::AncientBricks);
    f.Set(bp, lx, fy + 2, z1 + dirZ, BlockId::RuneStone);
    f.Anchor(bp, "dungeon_entrance", lx, fy + 1, z1);
    int x, z;
    f.W(lx + 3, z1, x, z);
    c.Chest(x, f.oy + fy + 1, z);
    f.W(lx, z0 + dirZ * 3, x, z);
    c.Light(x, f.oy + fy + 4, z, RUNE);
    bp.Soft(x, f.oy + fy + 5, z, x, f.oy + fy + 5, z, BlockId::GlowWorms);
}

void Temple(Ctx& c, const Site& s, uint32_t seed)
{
    Blueprint& bp = c.bp;
    Rng rng(seed);
    const bool desert = s.biome == Biome::Desert || s.biome == Biome::Savanna;
    const bool jungle = s.biome == Biome::Jungle || s.biome == Biome::BambooJungle || s.biome == Biome::Swamp;
    const BlockId mat = desert ? BlockId::SandstoneBricks : BlockId::AncientBricks;
    const BlockId moss = desert ? BlockId::Sandstone : BlockId::MossyStone;
    const uint8_t mossMix = desert ? 40 : (jungle ? 90 : 40);
    const BlockId pillar = desert ? BlockId::ChiseledSandstone : BlockId::RuneStone;
    const Frame f = Frame::Centered(s.cx, s.y, s.cz, 25, 25, rng.Range(0, 3));

    f.Box(bp, 0, 1, 0, 24, 18, 24, BlockId::Air);
    f.Box(bp, 0, 0, 0, 24, 0, 24, desert ? BlockId::Sandstone : BlockId::StoneBricks, moss, 60);
    for (int k = 0; k < 3; ++k)
    {
        const int in = 2 + 3 * k;
        f.Box(bp, in, 1 + 3 * k, in, 24 - in, 3 + 3 * k, 24 - in, mat, moss, mossMix);
        f.Box(bp, in, 3 + 3 * k, in, 24 - in, 3 + 3 * k, 24 - in, desert ? BlockId::ChiseledSandstone : mat, moss, mossMix);
    }
    // Front stairway to the top.
    for (int i = 0; i <= 8; ++i)
    {
        f.Box(bp, 11, 1 + i, i, 13, 1 + i, i, desert ? BlockId::Sandstone : BlockId::StoneBricks);
        f.Box(bp, 11, 2 + i, i, 13, 10, i, BlockId::Air);
    }
    // Sanctum on top: four pillars, a roof, the lore tablet, a chest and a hanging lantern.
    for (int p = 0; p < 4; ++p) f.Box(bp, (p & 1) ? 15 : 9, 10, (p & 2) ? 15 : 9, (p & 1) ? 15 : 9, 12, (p & 2) ? 15 : 9, pillar);
    f.Box(bp, 8, 13, 8, 16, 13, 16, mat, moss, mossMix);
    f.Box(bp, 10, 14, 10, 14, 14, 14, mat);
    f.Box(bp, 12, 15, 12, 12, 15, 12, desert ? BlockId::GoldOre : BlockId::RuneStone);
    int x, z;
    f.W(12, 14, x, z);
    c.Lore(x, s.y + 10, z, StructureType::Temple, seed);
    f.W(10, 14, x, z);
    c.Chest(x, s.y + 10, z);
    f.W(12, 12, x, z);
    bp.Set(x, s.y + 12, z, BlockId::Lantern);
    c.Light(x, s.y + 12, z, WARM);
    for (int p = 0; p < 4; ++p)
    {
        f.W((p & 1) ? 15 : 9, (p & 2) ? 15 : 9, x, z);
        c.Light(x, s.y + 11, z, desert ? CANDLE : RUNE);
    }
    f.Anchor(bp, "viewpoint", 12, 10, 9);
    // Braziers at the foot of the stairs.
    for (int lx : {9, 15})
    {
        f.Set(bp, lx, 1, 0, mat);
        f.Set(bp, lx, 2, 0, BlockId::Glowstone);
        f.W(lx, 0, x, z);
        c.Light(x, s.y + 2, z, WARM);
    }
    // Vines on the tiers (jungle temples are overgrown).
    if (jungle)
        for (int i = 0; i < 40; ++i)
        {
            const int k = rng.Range(0, 2), in = 2 + 3 * k - 1;
            const int along = rng.Range(in + 1, 23 - in), len = rng.Range(1, 3);
            const int side = rng.Range(0, 3);
            const int lx = side < 2 ? along : (side == 2 ? in : 24 - in), lz = side < 2 ? (side == 0 ? in : 24 - in) : along;
            f.W(lx, lz, x, z);
            bp.Soft(x, s.y + 3 + 3 * k - len + 1, z, x, s.y + 3 + 3 * k, z, BlockId::Vines);
        }
    // Dungeon entrance at the back: a doorway into the base and stairs down under the temple.
    f.Box(bp, 11, 1, 22, 13, 3, 23, BlockId::Air);
    f.Box(bp, 10, 4, 22, 14, 4, 23, pillar);
    DungeonStairs(c, f, 12, 21, -1, 1, mat, BlockId::StoneBricks, 10);
}

void GiantTree(Ctx& c, const Site& s, uint32_t seed)
{
    Blueprint& bp = c.bp;
    Rng rng(seed);
    const bool jungle = s.biome == Biome::Jungle || s.biome == Biome::BambooJungle;
    const BlockId log = jungle ? BlockId::JungleLog : BlockId::OakLog;
    const BlockId leaves = jungle ? BlockId::JungleLeaves
                           : s.biome == Biome::AutumnForest ? BlockId::MapleLeavesOrange
                           : s.biome == Biome::BirchForest  ? BlockId::BirchLeaves
                                                            : BlockId::OakLeaves;
    const int cx = s.cx, cz = s.cz, Y = s.y;
    bp.Box(cx - 11, Y + 1, cz - 11, cx + 11, Y + 3, cz + 11, BlockId::Air);
    bp.Disc(cx, cz, Y, Y, 10.5f, BlockId::Grass, BlockId::MossyStone, 30);
    // Roots radiating out and down.
    for (int r = 0; r < 7; ++r)
    {
        const float a = static_cast<float>(r) * (2.0f * PI / 7.0f) + rng.Float() * 0.4f;
        for (int t = 2; t <= 8; ++t)
        {
            const int x = cx + static_cast<int>(std::lround(std::cos(a) * t)), z = cz + static_cast<int>(std::lround(std::sin(a) * t));
            const int y = Y + 2 - t / 3;
            bp.Box(x, y - 1, z, x, y, z, log);
            if (t < 5) bp.Set(x, y + 1, z, log);
        }
    }
    // Spiral stairs around the trunk up to a viewing platform.
    const int platY = Y + 16;
    const float a0 = rng.Float() * 2.0f * PI;
    std::vector<std::pair<int, int>> top;
    for (int i = 0; Y + 1 + i < platY; ++i)
    {
        const float a = a0 + static_cast<float>(i) / 3.9f;
        for (float r : {3.6f, 4.5f})
        {
            const int x = cx + static_cast<int>(std::lround(std::cos(a) * r)), z = cz + static_cast<int>(std::lround(std::sin(a) * r));
            bp.Set(x, Y + 1 + i, z, BlockId::Planks);
            bp.Box(x, Y + 2 + i, z, x, Y + 4 + i, z, BlockId::Air);
            if (Y + 1 + i >= platY - 2) top.push_back({x, z});
        }
    }
    bp.Disc(cx, cz, platY, platY, 6.5f, BlockId::Planks);
    bp.Disc(cx, cz, platY + 1, platY + 1, 6.5f, BlockId::Fence);
    bp.Disc(cx, cz, platY + 1, platY + 1, 5.6f, BlockId::Air);
    for (const auto& p : top) bp.Box(p.first, platY, p.second, p.first, platY + 1, p.second, BlockId::Air);
    for (int i = 0; i < 4; ++i)
    {
        const float a = a0 + PI * 0.25f + static_cast<float>(i) * (PI * 0.5f);
        const int x = cx + static_cast<int>(std::lround(std::cos(a) * 6.0f)), z = cz + static_cast<int>(std::lround(std::sin(a) * 6.0f));
        bp.Box(x, platY + 1, z, x, platY + 1, z, BlockId::Fence);
        bp.Set(x, platY + 2, z, BlockId::Lantern);
        c.Light(x, platY + 2, z, WARM);
    }
    bp.Anchor("viewpoint", cx + 5, platY + 1, cz);
    // Trunk (after the platform so it stays whole), hollow at the base with a doorway.
    bp.Disc(cx, cz, Y - 2, Y + 30, 2.6f, log);
    bp.Disc(cx, cz, Y + 1, Y + 4, 1.5f, BlockId::Air);
    bp.Disc(cx, cz, Y, Y, 1.5f, BlockId::Planks);
    bp.Box(cx, Y + 1, cz - 3, cx, Y + 3, cz - 2, BlockId::Air);
    c.Lore(cx, Y + 1, cz + 1, StructureType::GiantTree, seed);
    c.Chest(cx + 1, Y + 1, cz);
    bp.Set(cx, Y + 4, cz, BlockId::Lantern);
    c.Light(cx, Y + 4, cz, CANDLE);
    // Branches with leaf clouds, and the crown.
    for (int b = 0; b < 6; ++b)
    {
        const float a = static_cast<float>(b) * (2.0f * PI / 6.0f) + rng.Float() * 0.6f;
        const int by = Y + 18 + rng.Range(0, 9), len = rng.Range(6, 9);
        int ex = cx, ey = by, ez = cz;
        for (int t = 2; t <= len; ++t)
        {
            ex = cx + static_cast<int>(std::lround(std::cos(a) * t));
            ez = cz + static_cast<int>(std::lround(std::sin(a) * t));
            ey = by + t / 2;
            bp.Box(ex, ey, ez, ex, ey + (t < 4 ? 1 : 0), ez, log);
        }
        bp.Ellipsoid(ex + 0.5f, ey + 1.5f, ez + 0.5f, 4.5f, 3.0f, 4.5f, leaves, true, HashInts(seed, b, 1));
        if (b % 2 == 0)
        {
            bp.Soft(ex, ey - 1, ez, ex, ey - 1, ez, BlockId::Lantern);
            c.Light(ex, ey - 1, ez, WARM);
        }
    }
    bp.Ellipsoid(cx + 0.5f, Y + 31.0f, cz + 0.5f, 8.5f, 5.0f, 8.5f, leaves, true, HashInts(seed, 99, 2));
    bp.Ellipsoid(cx + 3.5f, Y + 27.0f, cz - 2.5f, 6.0f, 3.5f, 6.0f, leaves, true, HashInts(seed, 98, 3));
    // Glowing mushrooms among the roots.
    for (int i = 0; i < 14; ++i)
    {
        const float a = rng.Float() * 2.0f * PI, r = 3.5f + rng.Float() * 5.0f;
        const int x = cx + static_cast<int>(std::cos(a) * r), z = cz + static_cast<int>(std::sin(a) * r);
        bp.Soft(x, Y + 1, z, x, Y + 1, z, i % 3 ? BlockId::GlowMushroom : BlockId::Fern);
    }
}

void CrystalSpire(Ctx& c, const Site& s, uint32_t seed)
{
    Blueprint& bp = c.bp;
    Rng rng(seed);
    const int cx = s.cx, cz = s.cz, Y = s.y;
    bp.Box(cx - 10, Y + 1, cz - 10, cx + 10, Y + 4, cz + 10, BlockId::Air);
    bp.Ellipsoid(cx + 0.5f, static_cast<float>(Y) + 0.5f, cz + 0.5f, 8.5f, 4.0f, 8.5f, BlockId::Stone, false, seed,
                 BlockId::MossyStone, 80);
    struct Spike
    {
        float x, z, r, lx, lz;
        int h;
    };
    std::vector<Spike> spikes;
    spikes.push_back({cx + 0.5f, cz + 0.5f, 2.8f, (rng.Float() - 0.5f) * 0.2f, (rng.Float() - 0.5f) * 0.2f, 22 + rng.Range(0, 4)});
    const int n = rng.Range(5, 7);
    for (int i = 0; i < n; ++i)
    {
        const float a = static_cast<float>(i) * (2.0f * PI / static_cast<float>(n)) + rng.Float() * 0.5f;
        const float d = 3.5f + rng.Float() * 2.5f;
        spikes.push_back({cx + 0.5f + std::cos(a) * d, cz + 0.5f + std::sin(a) * d, 1.2f + rng.Float() * 0.8f, std::cos(a) * 0.28f,
                          std::sin(a) * 0.28f, 8 + rng.Range(0, 8)});
    }
    for (size_t i = 0; i < spikes.size(); ++i)
    {
        const Spike& sp = spikes[i];
        int tx = 0, ty = 0, tz = 0;
        for (int t = 0; t <= sp.h; ++t)
        {
            const float k = static_cast<float>(t) / static_cast<float>(sp.h);
            const float r = sp.r * std::pow(1.0f - k, 0.85f) + 0.35f;
            tx = static_cast<int>(std::floor(sp.x + sp.lx * t)), tz = static_cast<int>(std::floor(sp.z + sp.lz * t));
            ty = Y - 1 + t;
            bp.Disc(tx, tz, ty, ty, r, BlockId::SpireCrystal);
        }
        c.Light(tx, ty, tz, i % 2 ? CRYSTAL_B : CRYSTAL_A);
    }
    // Shards scattered around the mound.
    for (int i = 0; i < 10; ++i)
    {
        const float a = rng.Float() * 2.0f * PI, r = 7.0f + rng.Float() * 3.0f;
        const int x = cx + static_cast<int>(std::cos(a) * r), z = cz + static_cast<int>(std::sin(a) * r);
        bp.Soft(x, Y + 1, z, x, Y + rng.Range(1, 2), z, BlockId::SpireCrystal);
    }
    // Lore tablet and chest on a small paved terrace in front.
    bp.Box(cx - 3, Y, cz - 10, cx + 3, Y, cz - 8, BlockId::StoneBricks);
    bp.Box(cx - 3, Y + 1, cz - 10, cx + 3, Y + 3, cz - 8, BlockId::Air);
    c.Lore(cx, Y + 1, cz - 9, StructureType::CrystalSpire, seed);
    c.Chest(cx + 2, Y + 1, cz - 9);
    bp.Anchor("viewpoint", cx, Y + 1, cz - 12);
}

void RuinedTower(Ctx& c, const Site& s, uint32_t seed)
{
    Blueprint& bp = c.bp;
    Rng rng(seed);
    const int cx = s.cx, cz = s.cz, Y = s.y;
    const int H = 18 + rng.Range(0, 6);
    bp.Box(cx - 8, Y + 1, cz - 8, cx + 8, Y + H + 2, cz + 8, BlockId::Air);
    bp.Disc(cx, cz, Y, Y, 7.5f, BlockId::Cobblestone, BlockId::Gravel, 90);
    // Walls in 3-block bands, increasingly broken towards the top.
    for (int y = 1; y <= H; y += 3)
    {
        const float k = static_cast<float>(y) / static_cast<float>(H);
        const uint8_t holes = static_cast<uint8_t>(k < 0.6f ? 8 : 40 + 160 * (k - 0.6f));
        bp.Disc(cx, cz, Y + y, std::min(Y + y + 2, Y + H), 4.5f, BlockId::StoneBricks, BlockId::MossyStone, 80, holes);
    }
    bp.Disc(cx, cz, Y + 1, Y + H + 2, 3.5f, BlockId::Air);
    bp.Disc(cx, cz, Y, Y, 3.5f, BlockId::Cobblestone);
    bp.Box(cx, Y + 1, cz - 5, cx, Y + 3, cz - 3, BlockId::Air); // doorway (front = -z)
    // Spiral stairs along the inside wall up to a wooden top floor.
    const int topY = Y + H - 5;
    std::vector<std::pair<int, int>> last;
    for (int i = 0; Y + 1 + i < topY; ++i)
    {
        const float a = -PI * 0.5f + 0.6f + static_cast<float>(i) * 0.42f;
        for (float r : {2.0f, 2.9f})
        {
            const int x = cx + static_cast<int>(std::lround(std::cos(a) * r)), z = cz + static_cast<int>(std::lround(std::sin(a) * r));
            bp.Set(x, Y + 1 + i, z, BlockId::StoneBricks);
            if (Y + 1 + i >= topY - 2) last.push_back({x, z});
        }
    }
    bp.Disc(cx, cz, topY, topY, 3.6f, BlockId::Planks);
    for (const auto& p : last) bp.Box(p.first, topY, p.second, p.first, topY, p.second, BlockId::Air);
    bp.Set(cx, topY + 3, cz, BlockId::Lantern);
    c.Light(cx, topY + 3, cz, WARM);
    bp.Anchor("viewpoint", cx, topY + 1, cz);
    c.Chest(cx + 1, topY + 1, cz + 2);
    // Lantern on a post by the door, lore plaque beside it.
    bp.Box(cx + 2, Y + 1, cz - 6, cx + 2, Y + 2, cz - 6, BlockId::Fence);
    bp.Set(cx + 2, Y + 3, cz - 6, BlockId::Lantern);
    c.Light(cx + 2, Y + 3, cz - 6, WARM);
    c.Lore(cx - 2, Y + 1, cz - 6, StructureType::RuinedTower, seed);
    // Rubble and vines.
    for (int i = 0; i < 14; ++i)
    {
        const float a = rng.Float() * 2.0f * PI, r = 5.0f + rng.Float() * 2.5f;
        const int x = cx + static_cast<int>(std::cos(a) * r), z = cz + static_cast<int>(std::sin(a) * r);
        if (std::abs(x - cx) <= 2 && z < cz) continue; // keep the entrance free
        bp.Soft(x, Y + 1, z, x, Y + 1, z, rng.Chance(0.5f) ? BlockId::MossyStone : BlockId::Cobblestone);
    }
    for (int i = 0; i < 24; ++i)
    {
        const float a = rng.Float() * 2.0f * PI;
        const int x = cx + static_cast<int>(std::lround(std::cos(a) * 5.0f)), z = cz + static_cast<int>(std::lround(std::sin(a) * 5.0f));
        const int y = Y + rng.Range(4, H - 2), len = rng.Range(2, 5);
        bp.Soft(x, y - len, z, x, y, z, BlockId::Vines);
    }
    // Dungeon: a hatch in the tower floor, 1-wide stairs down towards the back.
    bp.Box(cx - 1, Y, cz + 1, cx + 1, Y, cz + 2, BlockId::Air);
    const Frame f = Frame::Centered(cx, Y, cz, 1, 1, 0);
    DungeonStairs(c, f, 0, 1, 1, 0, BlockId::StoneBricks, BlockId::Cobblestone, 9);
}

void Shrine(Ctx& c, const Site& s, uint32_t seed)
{
    Blueprint& bp = c.bp;
    Rng rng(seed);
    const Frame f = Frame::Centered(s.cx, s.y, s.cz, 25, 25, rng.Range(0, 3));
    f.Box(bp, 0, 1, 0, 24, 12, 24, BlockId::Air);
    f.Box(bp, 0, 0, 0, 24, 0, 24, BlockId::Grass);
    // Gravel path with stepping stones from the gate to the hall.
    f.Box(bp, 11, 0, 0, 13, 0, 14, BlockId::Gravel);
    for (int lz = 1; lz <= 13; lz += 2) f.Set(bp, 12, 0, lz, BlockId::StoneBricks);
    // Torii gate.
    for (int lx : {8, 16}) f.Box(bp, lx, 1, 4, lx, 7, 4, BlockId::RedLacquer);
    f.Box(bp, 9, 5, 4, 15, 5, 4, BlockId::RedLacquer);
    f.Box(bp, 7, 7, 4, 17, 7, 4, BlockId::RedLacquer);
    f.Box(bp, 6, 8, 4, 18, 8, 4, BlockId::DarkPlanks);
    // Stone lanterns along the path.
    int x, z;
    for (int lz : {7, 11})
        for (int lx : {9, 15})
        {
            f.Set(bp, lx, 1, lz, BlockId::StoneBricks);
            f.Set(bp, lx, 2, lz, BlockId::PaperLantern);
            f.Set(bp, lx, 3, lz, BlockId::StoneBricks);
            f.W(lx, lz, x, z);
            c.Light(x, s.y + 2, z, 0xFFA080u);
        }
    // Hall: raised floor, red pillars, wooden back walls, a two-tier pagoda roof.
    f.Box(bp, 7, 0, 14, 17, 1, 22, BlockId::StoneBricks);
    f.Box(bp, 8, 1, 15, 16, 1, 21, BlockId::CherryPlanks);
    for (int p = 0; p < 4; ++p) f.Box(bp, (p & 1) ? 16 : 8, 2, (p & 2) ? 21 : 15, (p & 1) ? 16 : 8, 5, (p & 2) ? 21 : 15, BlockId::RedLacquer);
    f.Box(bp, 9, 2, 21, 15, 5, 21, BlockId::DarkPlanks);
    f.Box(bp, 8, 2, 18, 8, 5, 20, BlockId::DarkPlanks);
    f.Box(bp, 16, 2, 18, 16, 5, 20, BlockId::DarkPlanks);
    f.Box(bp, 6, 6, 13, 18, 6, 23, BlockId::RoofPink);
    f.Box(bp, 7, 7, 14, 17, 7, 22, BlockId::RoofPink);
    f.Box(bp, 9, 8, 16, 15, 8, 20, BlockId::RedLacquer);
    f.Box(bp, 8, 9, 15, 16, 9, 21, BlockId::RoofPink);
    f.Box(bp, 10, 10, 17, 14, 10, 19, BlockId::RoofPink);
    f.Box(bp, 11, 11, 18, 13, 11, 18, BlockId::DarkPlanks);
    f.W(12, 20, x, z);
    c.Lore(x, s.y + 2, z, StructureType::Shrine, seed);
    f.W(14, 20, x, z);
    c.Chest(x, s.y + 2, z);
    f.Set(bp, 10, 2, 20, BlockId::Barrel);
    for (int lx : {10, 14})
    {
        f.Set(bp, lx, 5, 17, BlockId::PaperLantern);
        f.W(lx, 17, x, z);
        c.Light(x, s.y + 5, z, 0xFF9A78u);
    }
    // Koi pond with lily pads.
    f.Box(bp, 1, -2, 7, 7, 0, 13, BlockId::StoneBricks, BlockId::MossyStone, 80);
    f.Box(bp, 2, -1, 8, 6, 0, 12, BlockId::Water);
    for (int i = 0; i < 4; ++i)
    {
        const int lx = rng.Range(2, 6), lz = rng.Range(8, 12);
        f.W(lx, lz, x, z);
        bp.Soft(x, s.y + 1, z, x, s.y + 1, z, BlockId::LilyPad);
    }
    // Blossoms all around.
    const int trees[5][2] = {{3, 18}, {21, 18}, {21, 8}, {3, 2}, {20, 1}};
    for (int i = 0; i < 5; ++i)
    {
        f.W(trees[i][0], trees[i][1], x, z);
        bp.Tree(x, s.y + 1, z, Biome::CherryGrove, HashInts(seed, i, 0xC4));
    }
    for (int i = 0; i < 30; ++i)
    {
        f.W(rng.Range(0, 24), rng.Range(0, 24), x, z);
        bp.Soft(x, s.y + 1, z, x, s.y + 1, z, BlockId::PinkPetals);
    }
    f.Anchor(bp, "viewpoint", 12, 1, 1);
}

void Statue(Ctx& c, const Site& s, uint32_t seed)
{
    Blueprint& bp = c.bp;
    Rng rng(seed);
    const Frame f = Frame::Centered(s.cx, s.y, s.cz, 21, 21, rng.Range(0, 3));
    const int cx = s.cx, cz = s.cz, Y = s.y;
    f.Box(bp, 0, 1, 0, 20, 22, 20, BlockId::Air);
    bp.Disc(cx, cz, Y, Y, 10.5f, BlockId::StoneBricks);
    bp.Disc(cx, cz, Y, Y, 9.3f, BlockId::Marble, BlockId::StoneBricks, 90);
    // Plinth.
    f.Box(bp, 6, 1, 6, 14, 1, 14, BlockId::StoneBricks);
    f.Box(bp, 7, 2, 7, 13, 3, 13, BlockId::StoneBricks, BlockId::MossyStone, 30);
    // The robed star-keeper, facing the front, one arm raised holding a glowing star.
    f.Box(bp, 8, 4, 8, 12, 7, 12, BlockId::Marble);
    f.Box(bp, 9, 8, 9, 11, 11, 11, BlockId::Marble);
    f.Box(bp, 8, 11, 9, 12, 12, 11, BlockId::Marble);
    f.Box(bp, 9, 13, 9, 11, 15, 11, BlockId::Marble);
    f.Box(bp, 9, 16, 10, 11, 16, 11, BlockId::Marble); // hood
    f.Set(bp, 10, 14, 8, BlockId::StoneBricks);      // shadowed face under the hood
    f.Box(bp, 9, 4, 13, 11, 6, 13, BlockId::Marble);   // cloak trailing behind
    f.Box(bp, 8, 8, 10, 8, 10, 10, BlockId::Marble);   // lowered arm
    f.Box(bp, 12, 13, 10, 12, 17, 10, BlockId::Marble); // raised arm
    int x, z;
    f.W(12, 10, x, z);
    bp.Ellipsoid(x + 0.5f, Y + 19.5f, z + 0.5f, 1.6f, 1.6f, 1.6f, BlockId::SpireCrystal, false, seed);
    c.Light(x, Y + 19, z, 0xA0E8FFu);
    f.W(10, 7, x, z);
    c.Lore(x, Y + 2, z, StructureType::Statue, seed);
    f.W(10, 16, x, z);
    c.Chest(x, Y + 1, z);
    // Lamp posts and benches around the plaza.
    for (int p = 0; p < 4; ++p)
    {
        const int lx = (p & 1) ? 17 : 3, lz = (p & 2) ? 17 : 3;
        f.Box(bp, lx, 1, lz, lx, 2, lz, BlockId::Fence);
        f.Set(bp, lx, 3, lz, BlockId::Lantern);
        f.W(lx, lz, x, z);
        c.Light(x, Y + 3, z, WARM);
    }
    f.Set(bp, 6, 1, 2, BlockId::Bench);
    f.Set(bp, 14, 1, 2, BlockId::Bench);
    f.Anchor(bp, "viewpoint", 10, 1, 0);
}

void Lighthouse(Ctx& c, const Site& s, uint32_t seed)
{
    Blueprint& bp = c.bp;
    Rng rng(seed);
    const int cx = s.cx, cz = s.cz, Y = s.y;
    const int H = 22 + rng.Range(0, 4);
    bp.Box(cx - 9, Y + 1, cz - 9, cx + 9, Y + H + 8, cz + 9, BlockId::Air);
    bp.Disc(cx, cz, Y, Y, 8.5f, BlockId::StoneBricks, BlockId::Gravel, 60);
    // Striped tower.
    for (int y = 1, band = 0; y <= H; y += 3, ++band)
        bp.Disc(cx, cz, Y + y, std::min(Y + y + 2, Y + H), 4.3f, band % 2 ? BlockId::Bricks : BlockId::Plaster);
    bp.Disc(cx, cz, Y + 1, Y + H, 3.2f, BlockId::Air);
    bp.Box(cx, Y + 1, cz, cx, Y + H - 1, cz, BlockId::Cobblestone); // newel
    // Door on the land side.
    int ldx = -s.coastDx, ldz = -s.coastDz;
    if (ldx == 0 && ldz == 0) ldz = -1;
    const int rot = RotFacing(ldx, ldz);
    int ddx = 0, ddz = 0;
    Frame dir;
    dir.rot = rot;
    dir.W(0, -1, ddx, ddz);
    bp.Box(cx + ddx * 3, Y + 1, cz + ddz * 3, cx + ddx * 4, Y + 3, cz + ddz * 4, BlockId::Air);
    // Spiral stairs around the newel.
    std::vector<std::pair<int, int>> last;
    for (int i = 0; Y + 1 + i < Y + H; ++i)
    {
        const float a = std::atan2(static_cast<float>(ddz), static_cast<float>(ddx)) + 0.9f + static_cast<float>(i) * 0.5f;
        for (float r : {1.2f, 2.2f})
        {
            const int x = cx + static_cast<int>(std::lround(std::cos(a) * r)), z = cz + static_cast<int>(std::lround(std::sin(a) * r));
            if (x == cx && z == cz) continue;
            bp.Set(x, Y + 1 + i, z, BlockId::StoneBricks);
            if (Y + 1 + i >= Y + H - 2) last.push_back({x, z});
        }
    }
    // Gallery, railing, lamp room and roof.
    bp.Disc(cx, cz, Y + H, Y + H, 5.6f, BlockId::Planks);
    bp.Disc(cx, cz, Y + H + 1, Y + H + 1, 5.6f, BlockId::Fence);
    bp.Disc(cx, cz, Y + H + 1, Y + H + 1, 4.7f, BlockId::Air);
    bp.Disc(cx, cz, Y + H + 1, Y + H + 3, 3.6f, BlockId::Glass);
    bp.Disc(cx, cz, Y + H + 1, Y + H + 3, 2.7f, BlockId::Air);
    for (const auto& p : last) bp.Set(p.first, Y + H, p.second, BlockId::Air);
    bp.Box(cx - ddx * 3, Y + H + 1, cz - ddz * 3, cx - ddx * 3, Y + H + 2, cz - ddz * 3, BlockId::Air); // gallery door (sea side)
    bp.Box(cx, Y + H, cz, cx, Y + H + 2, cz, BlockId::Glowstone);
    c.Light(cx, Y + H + 2, cz, 0xFFE0A0u);
    bp.Disc(cx, cz, Y + H + 4, Y + H + 4, 4.2f, BlockId::RoofRed);
    bp.Disc(cx, cz, Y + H + 5, Y + H + 5, 3.0f, BlockId::RoofRed);
    bp.Disc(cx, cz, Y + H + 6, Y + H + 6, 1.8f, BlockId::RoofRed);
    bp.Set(cx, Y + H + 7, cz, BlockId::Lantern);
    c.Light(cx, Y + H + 7, cz, WARM);
    bp.Anchor("viewpoint", cx - ddx * 5, Y + H + 1, cz - ddz * 5);
    // At the foot: lore plaque by the door, lamp post, barrels, a bench and a chest inside.
    const int px = cx + ddx * 6 + ddz * 2, pz = cz + ddz * 6 - ddx * 2;
    c.Lore(cx + ddx * 5 - ddz * 2, Y + 1, cz + ddz * 5 + ddx * 2, StructureType::Lighthouse, seed);
    bp.Box(px, Y + 1, pz, px, Y + 2, pz, BlockId::Fence);
    bp.Set(px, Y + 3, pz, BlockId::Lantern);
    c.Light(px, Y + 3, pz, WARM);
    bp.Set(cx + ddx * 6 - ddz * 4, Y + 1, cz + ddz * 6 + ddx * 4, BlockId::Barrel);
    bp.Set(cx + ddx * 7 - ddz * 4, Y + 1, cz + ddz * 7 + ddx * 4, BlockId::Barrel);
    bp.Set(cx + ddx * 7 + ddz * 4, Y + 1, cz + ddz * 7 - ddx * 4, BlockId::Bench);
    c.Chest(cx - ddz * 2, Y + 1, cz + ddx * 2);
}
} // namespace

int MonumentHalfSize(StructureType type)
{
    switch (type)
    {
    case StructureType::Temple: return 13;
    case StructureType::GiantTree: return 11;
    case StructureType::CrystalSpire: return 10;
    case StructureType::Shrine: return 13;
    case StructureType::Statue: return 11;
    case StructureType::Lighthouse: return 9;
    default: return 8;
    }
}

void PlanMonument(StructurePlan& plan, StructureType type, const Site& site, uint32_t seed)
{
    Blueprint bp(plan);
    Ctx c{bp};
    plan.info.type = type;
    plan.info.x = site.cx, plan.info.y = site.y + 1, plan.info.z = site.cz;
    plan.info.theme = BiomeToRegion(site.biome);
    Platform(plan, site, MonumentHalfSize(type), site.biome == Biome::Beach || site.coastal ? Biome::Beach : site.biome);
    switch (type)
    {
    case StructureType::Temple: Temple(c, site, seed); break;
    case StructureType::GiantTree: GiantTree(c, site, seed); break;
    case StructureType::CrystalSpire: CrystalSpire(c, site, seed); break;
    case StructureType::Shrine: Shrine(c, site, seed); break;
    case StructureType::Statue: Statue(c, site, seed); break;
    case StructureType::Lighthouse: Lighthouse(c, site, seed); break;
    default: RuinedTower(c, site, seed); break;
    }
}

void PlanRift(StructurePlan& plan, const Site& site, const TerrainSource& terrain, uint32_t seed)
{
    Blueprint bp(plan);
    Ctx c{bp};
    Rng rng(seed);
    const int cx = site.cx, cz = site.cz, Y = site.y;
    const float R = 6.5f;
    const int blend = 8;
    const int F = 14 + static_cast<int>(seed % 4); // shaft floor
    plan.info.type = StructureType::Rift;
    plan.info.x = cx, plan.info.y = Y + 1, plan.info.z = cz;
    plan.info.theme = BiomeToRegion(site.biome);
    Terraform t;
    t.kind = Terraform::Shaft;
    t.cx = cx + 0.5f, t.cz = cz + 0.5f, t.radius = R;
    t.y = F;
    t.blend = blend;
    t.landBiome = site.biome;
    plan.terraform.push_back(t);

    // Shaft floor: mossy rubble, a ring of rift stone around the hole through the bedrock, glowing pillars.
    bp.Disc(cx, cz, F - 1, F, R - 0.3f, BlockId::MossyStone, BlockId::Gravel, 80);
    bp.Disc(cx, cz, F - 2, F, 3.6f, BlockId::RiftStone);
    bp.Disc(cx, cz, 0, F + 4, 2.3f, BlockId::Air);
    bp.Anchor("rift", cx, F, cz);
    for (int i = 0; i < 3; ++i)
    {
        const float a = static_cast<float>(i) * (2.0f * PI / 3.0f) + 0.4f;
        const int x = cx + static_cast<int>(std::lround(std::cos(a) * 4.6f)), z = cz + static_cast<int>(std::lround(std::sin(a) * 4.6f));
        bp.Box(x, F + 1, z, x, F + 3 + rng.Range(0, 2), z, BlockId::RiftStone);
        c.Light(x, F + 3, z, RIFT_VIOLET);
    }
    for (int i = 0; i < 12; ++i)
    {
        const float a = rng.Float() * 2.0f * PI, r = 3.7f + rng.Float() * 2.0f;
        const int x = cx + static_cast<int>(std::cos(a) * r), z = cz + static_cast<int>(std::sin(a) * r);
        bp.Soft(x, F + 1, z, x, F + 1, z, i % 3 ? BlockId::GlowMushroom : BlockId::Fern);
    }
    // Spiral stair carved along the shaft wall, from the funnel down to the floor, with glow worms underneath.
    const int top = Y - 6;
    const float a0 = rng.Float() * 2.0f * PI;
    for (int i = 0; top - i > F; ++i)
    {
        const int y = top - i;
        const float a = a0 + static_cast<float>(i) / (R - 1.6f);
        for (float r : {R - 1.0f, R - 2.0f})
        {
            const int x = cx + static_cast<int>(std::lround(std::cos(a) * r)), z = cz + static_cast<int>(std::lround(std::sin(a) * r));
            bp.Box(x, y, z, x, y, z, BlockId::StoneBricks, BlockId::Cobblestone, 90);
            bp.Box(x, y + 1, z, x, y + 3, z, BlockId::Air);
            if (i % 3 == 1 && r < R - 1.5f) bp.Soft(x, y - 2, z, x, y - 1, z, BlockId::GlowWorms);
        }
        if (i % 7 == 3)
        {
            const int x = cx + static_cast<int>(std::lround(std::cos(a) * (R + 0.4f))),
                      z = cz + static_cast<int>(std::lround(std::sin(a) * (R + 0.4f)));
            bp.Set(x, y + 2, z, BlockId::RiftStone);
        }
    }
    // Standing stones around the rim, topped with glowing runes; a lore tablet at the foot of one.
    const float rim = R + static_cast<float>(blend) + 2.5f;
    for (int i = 0; i < 6; ++i)
    {
        const float a = static_cast<float>(i) * (2.0f * PI / 6.0f) + a0;
        const int x = cx + static_cast<int>(std::lround(std::cos(a) * rim)), z = cz + static_cast<int>(std::lround(std::sin(a) * rim));
        const int g = terrain.RawColumn(x, z).height;
        const int h = 2 + rng.Range(0, 2);
        bp.Box(x, g - 1, z, x, g + h, z, BlockId::AncientBricks, BlockId::MossyStone, 70);
        bp.Set(x, g + h + 1, z, BlockId::RuneStone);
        c.Light(x, g + h + 1, z, RIFT_VIOLET);
        if (i == 0)
        {
            const int lx = cx + static_cast<int>(std::lround(std::cos(a) * (rim - 1.5f))),
                      lz = cz + static_cast<int>(std::lround(std::sin(a) * (rim - 1.5f)));
            c.Lore(lx, terrain.RawColumn(lx, lz).height + 1, lz, StructureType::Rift, seed);
        }
    }
}
} // namespace surface
