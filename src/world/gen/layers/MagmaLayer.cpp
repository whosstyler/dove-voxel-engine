// Magma Depths (layer 3): blackstone and basalt caves around glowing lava lakes. Lava falls pour from the
// ceiling, obsidian and magma rock crust the shores, ash drifts over the floors, ember vents smoulder, basalt
// column fields and spikes break up the ground; Magmite Ore glints near the heat. Landmark: the Ember Forge.
//
// Lava choice: lava is an opaque, emissive, *solid* crust block (BlockId::Lava, block light 15). It is never
// simulated (lakes and falls are static, so they cost nothing and cannot flood a cave), it can be stood on,
// and the RiftSystem burns whoever does (mild damage + a hop), so it reads as "hot ground" rather than a pit.
#include <algorithm>
#include <cmath>

#include "world/gen/layers/CaveLayer.h"
#include "world/gen/layers/Layers.h"

namespace layers
{
namespace
{
CaveShape MagmaShape()
{
    CaveShape s;
    s.floorBase = 42.0f, s.floorAmp = 14.0f, s.floorFreq = 1.0f / 85.0f;
    s.gapMax = 88.0f, s.wallCut = 12.0f, s.openFreq = 1.0f / 140.0f, s.openBias = 0.02f;
    s.stalactite = 16.0f, s.stalagmite = 8.0f;
    s.fluidLevel = 35;
    s.fluid = BlockId::Lava;
    s.pillarCell = 42, s.pillarChance = 0.4f, s.pillarMinR = 3.0f, s.pillarMaxR = 6.0f;
    return s;
}

const char* const kForgeNames[] = {"The Ember Forge", "Anvil of the Deep", "Forge of the First Flame", "Cinderheart Smithy"};
const char* const kDungeonNames[] = {"Cinder Keep", "Obsidian Halls", "Furnace of Ashes", "Magmaw Bastion"};
constexpr int FORGE_R = 12;
} // namespace

class MagmaLayer final : public CaveLayer
{
public:
    explicit MagmaLayer(uint32_t seed) : CaveLayer(Dimension::Magma, seed, MagmaShape()) {}

    const char* BiomeName(int x, int z) const override
    {
        const CaveColumn c = Column(x, z);
        if (c.open && c.floor < m_shape.fluidLevel + 2) return "Lava Lakes";
        const float n = m_nFloor.Simplex2(x / 150.0f - 30.0f, z / 150.0f);
        return n > 0.25f ? "Basalt Deltas" : (n < -0.3f ? "Ashen Wastes" : "Magma Depths");
    }
    Region GetRegion(int, int, int) const override { return Region::MagmaDepths; }

protected:
    BlockId DeepRock() const override { return BlockId::Blackstone; }
    BlockId Rock(int x, int y, int z) const override
    {
        const uint32_t h = Hash32(static_cast<uint32_t>(x >> 1) * 73856093u ^ static_cast<uint32_t>(y >> 1) * 19349663u ^
                                  static_cast<uint32_t>(z >> 1) * 83492791u ^ m_seed ^ 0x3A63u);
        const uint32_t r = h & 1023;
        const int nearHeat = y < m_shape.fluidLevel + 12 ? 6 : 0; // magmite gathers near the lava
        if (r < static_cast<uint32_t>(6 + nearHeat)) return BlockId::MagmiteOre;
        if (r < static_cast<uint32_t>(14 + nearHeat)) return BlockId::CoalOre;
        if (r < static_cast<uint32_t>(22 + nearHeat)) return BlockId::IronOre;
        if (r < static_cast<uint32_t>(40 + nearHeat)) return BlockId::MagmaRock;
        if (m_nDetail.Simplex2(x * 0.07f + y * 0.05f, z * 0.07f - 70.0f) > 0.35f) return BlockId::Basalt; // basalt seams
        return BlockId::Blackstone;
    }
    BlockId PillarBlock(int x, int y, int z) const override
    {
        return (HashInts(m_seed, x, y / 3, z) % 23) == 0 ? BlockId::MagmaRock : BlockId::Basalt;
    }

    void DecorateColumn(ChunkWriter& w, int x, int z, const CaveColumn& c) const override
    {
        const uint32_t h = HashInts(m_seed, x, z, 0xDEC3);
        const int L = m_shape.fluidLevel;
        if (c.floor < L) return; // lake bed: lava all the way
        if (c.floor <= L + 2)
        {
            // shores crust over: obsidian where the lava touched, magma rock glowing through
            w.Set(x, c.floor, z, (h & 3) == 0 ? BlockId::MagmaRock : BlockId::Obsidian);
            return;
        }
        const float ash = m_nDetail.Simplex2(x * 0.045f + 300.0f, z * 0.045f);
        const float basalt = m_nFloor.Simplex2(x / 150.0f - 30.0f, z / 150.0f);
        if (ash > 0.2f) w.Set(x, c.floor, z, BlockId::Ash);
        else if (basalt > 0.25f) w.Set(x, c.floor, z, BlockId::Basalt);
        else if ((h & 15) == 0) w.Set(x, c.floor, z, BlockId::MagmaRock);
        if (ash > 0.45f && (h >> 4) % 9 == 0) w.SetIfAir(x, c.floor + 1, z, BlockId::DryTallGrass); // scorched tufts
        // glowing veins in the ceiling
        if (m_nDetail.Simplex2(x * 0.08f - 90.0f, z * 0.08f) > 0.45f) w.Set(x, c.ceil, z, BlockId::MagmaRock);
    }

    void PlaceFeatures(ChunkWriter& w, const std::vector<Site>& sites) const override
    {
        const int L = m_shape.fluidLevel;
        // lava falls
        ForFeatures(w, 58, 4, 0.5f, 0x1A7Au, [&](int fx, int fz, uint32_t) {
            if (!SitesOverlap(sites, fx, fz, 6)) StampFall(w, fx, fz, BlockId::Lava);
        });
        // basalt column fields: clusters of hexagonal-ish columns of varied height
        ForFeatures(w, 30, 8, 0.5f, 0xBA5Au, [&](int fx, int fz, uint32_t h) {
            const CaveColumn c = Column(fx, fz);
            if (!c.open || c.floor <= L + 1 || c.ceil - c.floor < 16 || SitesOverlap(sites, fx, fz, 8)) return;
            const float R = 3.5f + Hash01(h) * 3.5f;
            for (int dz = -7; dz <= 7; ++dz)
                for (int dx = -7; dx <= 7; ++dx)
                {
                    const int x = fx + dx, z = fz + dz;
                    if (!w.ContainsXZ(x, z) || dx * dx + dz * dz > R * R) continue;
                    const CaveColumn cc = Column(x, z);
                    if (!cc.open || cc.floor <= L) continue;
                    const uint32_t ch = HashInts(h, (x + 64) / 2, (z + 64) / 2); // 2x2 columns
                    const int H = 1 + static_cast<int>(ch % 7) + static_cast<int>((R - std::sqrt(static_cast<float>(dx * dx + dz * dz))) * 0.8f);
                    for (int y = cc.floor + 1; y <= cc.floor + H && y < cc.ceil - 2; ++y) w.Set(x, y, z, BlockId::Basalt);
                }
        });
        // ember vents: small basalt cones with a smouldering mouth
        ForFeatures(w, 15, 2, 0.45f, 0xE7B7u, [&](int fx, int fz, uint32_t h) {
            const CaveColumn c = Column(fx, fz);
            if (!c.open || c.floor <= L + 1 || c.ceil - c.floor < 8 || SitesOverlap(sites, fx, fz, 4)) return;
            const int H = 1 + static_cast<int>(h % 3);
            for (int dz = -1; dz <= 1; ++dz)
                for (int dx = -1; dx <= 1; ++dx)
                    if ((dx == 0 || dz == 0) && (dx | dz) != 0)
                        for (int y = c.floor + 1; y < c.floor + H; ++y) w.Set(fx + dx, y, fz + dz, (h >> 4) & 1 ? BlockId::Basalt : BlockId::MagmaRock);
            for (int y = c.floor + 1; y < c.floor + H; ++y) w.Set(fx, y, fz, BlockId::MagmaRock);
            w.Set(fx, c.floor + H, fz, BlockId::EmberVent);
        });
        // spikes up from the floor and down from the ceiling
        ForFeatures(w, 13, 6, 0.55f, 0x5B1Cu, [&](int fx, int fz, uint32_t h) {
            const CaveColumn c = Column(fx, fz);
            if (!c.open || c.ceil - c.floor < 14 || SitesOverlap(sites, fx, fz, 4)) return;
            const bool down = (h & 1) != 0;
            if (!down && c.floor <= L) return;
            const float a = Hash01(h >> 2) * 6.2831853f, tilt = Hash01(h >> 10) * 0.3f;
            const float dx = std::sin(tilt) * std::cos(a), dz = std::sin(tilt) * std::sin(a);
            const float len = 4.0f + Hash01(h >> 18) * std::min(14.0f, (c.ceil - c.floor) * 0.4f);
            Prism(w, fx + 0.5f, down ? c.ceil + 1.0f : static_cast<float>(c.floor), fz + 0.5f, dx, down ? -std::cos(tilt) : std::cos(tilt), dz,
                  len, 1.2f + Hash01(h >> 5) * 0.8f, 0.2f, down ? BlockId::Blackstone : BlockId::Basalt, false);
        });
        // obsidian boulders on the shores
        ForFeatures(w, 23, 3, 0.4f, 0x0B51u, [&](int fx, int fz, uint32_t h) {
            const CaveColumn c = Column(fx, fz);
            if (!c.open || c.floor < L || c.floor > L + 3 || SitesOverlap(sites, fx, fz, 3)) return;
            for (int dz = -2; dz <= 2; ++dz)
                for (int dx = -2; dx <= 2; ++dx)
                    for (int dy = 0; dy <= 2; ++dy)
                        if (dx * dx + dz * dz + dy * dy * 2 <= 4 + static_cast<int>(HashInts(h, dx, dy, dz) % 3))
                            w.SetIfAir(fx + dx, c.floor + 1 + dy, fz + dz, BlockId::Obsidian);
        });
    }

    // ---- the Ember Forge ----
    void LandmarkSites(int cellX, int cellZ, std::vector<Site>& out) const override
    {
        const bool home = cellX == 0 && cellZ == 0;
        if (!home && Hash01(HashInts(m_seed ^ 0xF06Eu, cellX, cellZ)) > 0.45f) return;
        for (int t = 0; t < 30; ++t)
        {
            int x, z;
            if (home)
                x = 130 + (t % 6 - 2) * 14, z = 60 + (t / 6 - 2) * 14;
            else
                CellPoint(cellX, cellZ, 0xF06Eu + t, 40, x, z);
            int fy = 0;
            if (!OpenSpot(x, z, 22, fy) || SitesOverlap(out, x, z, FORGE_R + 8)) continue;
            Site s;
            s.type = StructureType::Shrine;
            s.x = x, s.y = fy + 1, s.z = z;
            s.minX = x - FORGE_R, s.maxX = x + FORGE_R, s.minZ = z - FORGE_R, s.maxZ = z + FORGE_R;
            s.minY = fy - 4, s.maxY = fy + 18;
            s.hash = HashInts(m_seed, x, z, 0xF06E);
            out.push_back(s);
            return;
        }
    }
    void DescribeLandmark(const Site& s, std::vector<StructureInfo>& out) const override
    {
        StructureInfo info = MakeInfo(m_seed, m_dim, s, kForgeNames[s.hash % 4], Region::MagmaDepths);
        AddAnchor(info, "forge", s.x, s.y, s.z);
        for (int k = 0; k < 4; ++k)
            AddAnchor(info, ("light:" + std::to_string(k)).c_str(), s.x + ((k & 1) ? 8 : -8), s.y + 4, s.z + ((k & 2) ? 8 : -8), 0xFF7A30);
        AddAnchor(info, "light:4", s.x, s.y + 1, s.z, 0xFF5020); // the forge's heart
        AddAnchor(info, "chest:0", s.x + 2, s.y, s.z - 2);
        AddAnchor(info, "lore", s.x - 2, s.y, s.z + 4, static_cast<int>(s.hash % 8));
        AddAnchor(info, "viewpoint", s.x, s.y, s.z + 10);
        out.push_back(std::move(info));
    }
    void StampLandmark(const Site& s, ChunkWriter& w) const override
    {
        const int f = s.y - 1; // platform level
        FlattenDisc(w, s.x, s.z, FORGE_R - 1, f, 4, 14, BlockId::Blackstone, BlockId::Blackstone);
        for (int dz = -FORGE_R; dz <= FORGE_R; ++dz)
            for (int dx = -FORGE_R; dx <= FORGE_R; ++dx)
            {
                const int x = s.x + dx, z = s.z + dz;
                if (!w.ContainsXZ(x, z)) continue;
                const float d = std::sqrt(static_cast<float>(dx * dx + dz * dz));
                if (d > FORGE_R - 0.5f) continue;
                if (d > FORGE_R - 2.5f) w.Set(x, f, z, BlockId::Obsidian); // obsidian ring
                else if (std::abs(dx) <= 1 || std::abs(dz) <= 1) w.Set(x, f, z, BlockId::Basalt); // paths to the door
                const int ax = std::abs(dx), az = std::abs(dz);
                // the forge house: 7x7 basalt walls, open arches on every side, a stepped blackstone roof
                if (ax <= 3 && az <= 3)
                {
                    const bool wall = ax == 3 || az == 3;
                    for (int y = f + 1; y <= f + 5; ++y)
                    {
                        const bool arch = wall && (ax <= 1 || az <= 1) && y <= f + 3;
                        w.Set(x, y, z, wall && !arch ? ((ax == 3 && az == 3) ? BlockId::Obsidian : BlockId::Basalt) : BlockId::Air);
                    }
                    const int roofY = f + 6 + (3 - std::max(ax, az));
                    for (int y = f + 6; y <= roofY; ++y) w.Set(x, y, z, BlockId::Blackstone);
                    if (!wall) w.Set(x, f, z, BlockId::Blackstone);
                }
                // the chimney rising from the roof
                if (ax <= 1 && az <= 1)
                    for (int y = f + 6; y <= f + 14; ++y)
                        w.Set(x, y, z, (ax == 0 && az == 0) ? (y > f + 9 ? BlockId::Air : BlockId::MagmaRock) : BlockId::Blackstone);
                // braziers at the corners of the yard
                if (ax == 8 && az == 8)
                {
                    for (int y = f + 1; y <= f + 2; ++y) w.Set(x, y, z, BlockId::Basalt);
                    w.Set(x, f + 3, z, BlockId::EmberVent);
                }
            }
        // inside: a lava basin (the forge's heart, set into the floor) and obsidian anvils
        for (int dz = -1; dz <= 1; ++dz)
            for (int dx = -1; dx <= 1; ++dx)
            {
                w.Set(s.x + dx, f, s.z + dz, (dx == 0 && dz == 0) ? BlockId::Lava : BlockId::MagmaRock);
                w.Set(s.x + dx, f - 1, s.z + dz, BlockId::Obsidian);
            }
        w.Set(s.x - 2, f + 1, s.z - 2, BlockId::Obsidian);
        w.Set(s.x - 2, f + 1, s.z + 2, BlockId::Obsidian);
        w.Set(s.x + 2, f + 1, s.z + 2, BlockId::Obsidian);
    }

    DungeonPalette DungeonBlocks() const override
    {
        DungeonPalette p;
        p.wall = BlockId::Blackstone;
        p.wallAccent = BlockId::Basalt;
        p.floor = BlockId::Basalt;
        p.floorAccent = BlockId::MagmaRock;
        p.pillar = BlockId::Obsidian;
        p.light = BlockId::Lava;
        return p;
    }
    DungeonParams DungeonSettings() const override
    {
        DungeonParams p;
        p.trapKinds = {"flames", "lava", "spikes"};
        p.puzzleKinds = {"braziers", "plates", "levers"};
        return p;
    }
    std::string DungeonName(uint32_t hash) const override { return kDungeonNames[hash % 4]; }
    Region Theme() const override { return Region::MagmaDepths; }
    const char* RiftName() const override { return "Smouldering Rift"; }
};
} // namespace layers

std::unique_ptr<ChunkGenerator> CreateMagmaLayer(uint32_t seed) { return std::make_unique<layers::MagmaLayer>(seed); }
