// Crystal Caverns (layer 1): huge shale caverns lit by giant glowing crystal clusters in cyan / violet / pink zones,
// geodes, glow-moss lichen, ceiling waterfalls and still underground lakes; Crystal Ore and Moonstone Ore.
// Landmark: the Crystal Spire.
#include <cmath>

#include "world/gen/layers/CaveLayer.h"
#include "world/gen/layers/Layers.h"

namespace layers
{
namespace
{
CaveShape CrystalShape()
{
    CaveShape s;
    s.floorBase = 44.0f, s.floorAmp = 15.0f, s.floorFreq = 1.0f / 95.0f;
    s.gapMax = 100.0f, s.wallCut = 14.0f, s.openFreq = 1.0f / 150.0f, s.openBias = 0.05f;
    s.stalactite = 18.0f, s.stalagmite = 8.0f;
    s.fluidLevel = 40;
    s.fluid = BlockId::Water;
    s.pillarCell = 44, s.pillarChance = 0.45f, s.pillarMinR = 3.0f, s.pillarMaxR = 7.0f;
    return s;
}

const char* const kSpireNames[] = {"The Prism Spire", "Spire of Echoes", "The Glimmering Needle", "Moonlit Spire"};
const char* const kDungeonNames[] = {"Crystal Vault", "Hall of Prisms", "Geode Sanctum", "Amethyst Labyrinth"};
} // namespace

class CrystalLayer final : public CaveLayer
{
public:
    explicit CrystalLayer(uint32_t seed) : CaveLayer(Dimension::Crystal, seed, CrystalShape()) {}

    const char* BiomeName(int x, int z) const override
    {
        const CaveColumn c = Column(x, z);
        if (c.open && c.floor < m_shape.fluidLevel) return "Crystal Lake";
        switch (Zone(x, z))
        {
        case 0: return "Glimmering Caverns";
        case 1: return "Amethyst Deeps";
        default: return "Rose Quartz Hollows";
        }
    }
    Region GetRegion(int, int, int) const override { return Region::CrystalCaverns; }

protected:
    // 0 cyan, 1 violet, 2 pink: large zones give each cavern its own colour.
    int Zone(int x, int z) const
    {
        const float n = m_nFloor.Simplex2(x / 140.0f + 50.0f, z / 140.0f - 20.0f);
        return n > 0.2f ? 0 : (n > -0.25f ? 1 : 2);
    }
    BlockId ZoneCrystal(int zone, uint32_t h) const
    {
        static const BlockId ids[3] = {BlockId::CrystalCyan, BlockId::CrystalViolet, BlockId::CrystalPink};
        return (h & 7) == 0 ? ids[(zone + 1 + ((h >> 3) & 1)) % 3] : ids[zone]; // an odd one out now and then
    }

    BlockId DeepRock() const override { return BlockId::Shale; }
    BlockId Rock(int x, int y, int z) const override
    {
        const uint32_t h = Hash32(static_cast<uint32_t>(x >> 1) * 73856093u ^ static_cast<uint32_t>(y >> 1) * 19349663u ^
                                  static_cast<uint32_t>(z >> 1) * 83492791u ^ m_seed);
        const uint32_t r = h & 1023;
        if (r < 9) return BlockId::CrystalOre;
        if (r < 15) return BlockId::MoonstoneOre;
        if (r < 22) return BlockId::IronOre;
        if (r < 27) return BlockId::CoalOre;
        if (((y + static_cast<int>((h >> 20) & 1)) % 11) == 0 && ((h >> 12) & 3) != 0) return BlockId::Calcite; // pale strata
        return BlockId::Shale;
    }
    BlockId PillarBlock(int x, int y, int z) const override
    {
        const uint32_t h = HashInts(m_seed, x, y / 2, z);
        if ((h & 63) == 0) return ZoneCrystal(Zone(x, z), h >> 6);
        return (y % 9 == 0) ? BlockId::Calcite : BlockId::Shale;
    }

    void DecorateColumn(ChunkWriter& w, int x, int z, const CaveColumn& c) const override
    {
        const uint32_t h = HashInts(m_seed, x, z, 0xDEC0);
        if (c.floor < m_shape.fluidLevel)
        {
            w.Set(x, c.floor, z, (h & 3) ? BlockId::Calcite : BlockId::Sand); // pale lake bed
            if ((h >> 4) % 60 == 0) w.SetIfAir(x, c.floor + 1, z, BlockId::CrystalShard);
        }
        else
        {
            const float moss = m_nDetail.Simplex2(x * 0.06f + 100.0f, z * 0.06f);
            if (moss > 0.25f) w.Set(x, c.floor, z, BlockId::GlowMoss);
            else if (moss < -0.55f) w.Set(x, c.floor, z, BlockId::Calcite);
            if (Hash01(h) < 0.03f) w.SetIfAir(x, c.floor + 1, z, BlockId::CrystalShard);
        }
        if (m_nDetail.Simplex2(x * 0.07f - 50.0f, z * 0.07f) > 0.4f) w.Set(x, c.ceil, z, BlockId::GlowMoss); // lichen
    }

    // A cluster of `n` crystals growing from (x, y, z) up (or down from the ceiling).
    void Cluster(ChunkWriter& w, int x, int y, int z, bool down, int n, float minLen, float maxLen, float minR, float maxR,
                 float maxTilt, uint32_t h) const
    {
        const int zone = Zone(x, z);
        Rng rng(h);
        for (int i = 0; i < n; ++i)
        {
            const float tilt = rng.Float() * maxTilt * (i == 0 ? 0.3f : 1.0f);
            const float yaw = rng.Float() * 6.2831853f;
            const float dx = std::sin(tilt) * std::cos(yaw), dz = std::sin(tilt) * std::sin(yaw);
            const float dy = down ? -std::cos(tilt) : std::cos(tilt);
            const float len = minLen + rng.Float() * (maxLen - minLen) * (i == 0 ? 1.0f : 0.75f);
            const float r = minR + rng.Float() * (maxR - minR) * (i == 0 ? 1.0f : 0.8f);
            const float by = static_cast<float>(y) + (down ? 1.0f : 0.0f) - dy * 1.5f; // root it inside the rock
            Prism(w, x + 0.5f + dx * 1.2f * i, by, z + 0.5f + dz * 1.2f * i, dx, dy, dz, len, r, 0.25f,
                  ZoneCrystal(zone, rng.Next()), true);
        }
    }

    void PlaceFeatures(ChunkWriter& w, const std::vector<Site>& sites) const override
    {
        // waterfalls from the ceiling (first: crystals must not cut the falling water)
        ForFeatures(w, 52, 4, 0.45f, 0xFA11u, [&](int fx, int fz, uint32_t) {
            if (!SitesOverlap(sites, fx, fz, 6)) StampFall(w, fx, fz, BlockId::Water);
        });
        // geodes: half-buried spheres (calcite / amethyst / hollow), some cracked open
        ForFeatures(w, 72, 11, 0.5f, 0x6E0Du, [&](int fx, int fz, uint32_t h) {
            const CaveColumn c = Column(fx, fz);
            if (SitesOverlap(sites, fx, fz, 12)) return;
            const float R = 5.0f + Hash01(h) * 4.0f;
            const float cy = c.floor - R * 0.25f;
            const bool cracked = (h >> 9) & 1;
            const int r = static_cast<int>(R) + 1;
            for (int y = static_cast<int>(cy) - r; y <= static_cast<int>(cy) + r; ++y)
                for (int z = fz - r; z <= fz + r; ++z)
                    for (int x = fx - r; x <= fx + r; ++x)
                    {
                        if (!w.Contains(x, y, z) || y < 2) continue;
                        const float ddx = x + 0.5f - (fx + 0.5f), ddy = y + 0.5f - cy, ddz = z + 0.5f - (fz + 0.5f);
                        const float d = std::sqrt(ddx * ddx + ddy * ddy + ddz * ddz) + (Hash01(HashInts(h, x, y, z)) - 0.5f) * 0.6f;
                        if (d > R) continue;
                        const BlockId cur = w.Get(x, y, z);
                        if (cur == BlockId::Water || cur == BlockId::Bedrock) continue;
                        if (cracked && ddx > R * 0.35f && ddy > -R * 0.4f) // the open side faces the cavern
                        {
                            if (y > c.floor) w.Set(x, y, z, BlockId::Air);
                            continue;
                        }
                        if (d > R - 1.2f) w.Set(x, y, z, BlockId::Calcite);
                        else if (d > R - 2.3f)
                            w.Set(x, y, z, (HashInts(h, x, y, z) & 7) == 0 ? BlockId::CrystalViolet : BlockId::Amethyst);
                        else w.Set(x, y, z, BlockId::Air);
                    }
            // amethyst shards on the inner floor
            for (int y = static_cast<int>(cy) - r; y <= static_cast<int>(cy); ++y)
                for (int z = fz - r; z <= fz + r; ++z)
                    for (int x = fx - r; x <= fx + r; ++x)
                        if (w.Contains(x, y, z) && w.Get(x, y, z) == BlockId::Air &&
                            (w.Get(x, y - 1, z) == BlockId::Amethyst || w.Get(x, y - 1, z) == BlockId::CrystalViolet) &&
                            (HashInts(h, x, y, z) & 3) == 0)
                            w.Set(x, y, z, BlockId::CrystalShard);
        });
        // giant crystal clusters
        ForFeatures(w, 56, 46, 0.6f, 0x61A7u, [&](int fx, int fz, uint32_t h) {
            const CaveColumn c = Column(fx, fz);
            if (!c.open || c.ceil - c.floor < 30 || SitesOverlap(sites, fx, fz, 10)) return;
            Cluster(w, fx, c.floor, fz, false, 3 + static_cast<int>(h % 4), 14.0f, std::min(40.0f, (c.ceil - c.floor) * 0.8f),
                    1.8f, 3.6f, 0.5f, h);
        });
        // small clusters on the floor and hanging from the ceiling
        ForFeatures(w, 11, 12, 0.55f, 0x5AA1u, [&](int fx, int fz, uint32_t h) {
            const CaveColumn c = Column(fx, fz);
            if (!c.open || c.ceil - c.floor < 8 || SitesOverlap(sites, fx, fz, 4)) return;
            const bool down = (h & 7) < 3;
            Cluster(w, fx, down ? c.ceil : c.floor, fz, down, 2 + static_cast<int>((h >> 3) % 3), 3.0f, 9.0f, 0.7f, 1.4f, 0.65f, h);
        });
    }

    // ---- the Crystal Spire ----
    void LandmarkSites(int cellX, int cellZ, std::vector<Site>& out) const override
    {
        const bool home = cellX == 0 && cellZ == 0;
        if (!home && Hash01(HashInts(m_seed ^ 0x5B1u, cellX, cellZ)) > 0.5f) return;
        for (int t = 0; t < 24; ++t)
        {
            int x, z;
            if (home)
                x = 140 + (t % 5 - 2) * 14, z = 60 + (t / 5 - 2) * 14;
            else
                CellPoint(cellX, cellZ, 0x5B1Eu + t, 40, x, z);
            int fy = 0;
            if (!OpenSpot(x, z, 45, fy) || SitesOverlap(out, x, z, 22)) continue;
            Site s;
            s.type = StructureType::CrystalSpire;
            s.x = x, s.y = fy + 1, s.z = z;
            s.a = Column(x, z).ceil;
            s.minX = x - 18, s.maxX = x + 18, s.minZ = z - 18, s.maxZ = z + 18;
            s.minY = fy - 3, s.maxY = s.a;
            s.hash = HashInts(m_seed, x, z, 0x5B1E);
            out.push_back(s);
            return;
        }
    }
    void DescribeLandmark(const Site& s, std::vector<StructureInfo>& out) const override
    {
        StructureInfo info = MakeInfo(m_seed, m_dim, s, kSpireNames[s.hash % 4], Region::CrystalCaverns);
        static const int colors[4] = {0x60E0FF, 0xB070FF, 0xFF80D0, 0x80FFF0};
        for (int k = 0; k < 4; ++k)
        {
            const float a = k * 1.5707963f + 0.4f;
            AddAnchor(info, ("light:" + std::to_string(k)).c_str(), s.x + static_cast<int>(std::lround(std::cos(a) * 8.0f)),
                      s.y + 3, s.z + static_cast<int>(std::lround(std::sin(a) * 8.0f)), colors[k]);
        }
        AddAnchor(info, "lore", s.x + 7, s.y, s.z, static_cast<int>(s.hash % 8));
        AddAnchor(info, "viewpoint", s.x, s.y, s.z + 14);
        out.push_back(std::move(info));
    }
    void StampLandmark(const Site& s, ChunkWriter& w) const override
    {
        const int fy = s.y - 1;
        // calcite mound
        for (int dz = -11; dz <= 11; ++dz)
            for (int dx = -11; dx <= 11; ++dx)
            {
                const float d = std::sqrt(static_cast<float>(dx * dx + dz * dz));
                if (d > 11.0f || !w.ContainsXZ(s.x + dx, s.z + dz)) continue;
                const int h = static_cast<int>(3.2f * std::pow(1.0f - d / 11.0f, 0.7f));
                for (int y = fy - 3; y <= fy + h; ++y) w.Set(s.x + dx, y, s.z + dz, (y == fy + h && d > 8.0f) ? BlockId::GlowMoss : BlockId::Calcite);
                for (int y = fy + h + 1; y <= fy + 8; ++y)
                    if (w.Get(s.x + dx, y, s.z + dz) != BlockId::Air && d > 5.0f) w.Set(s.x + dx, y, s.z + dz, BlockId::Air);
                if (d > 6.5f && d < 9.5f && (HashInts(s.hash, dx, dz) & 3) == 0) w.SetIfAir(s.x + dx, fy + h + 1, s.z + dz, BlockId::CrystalShard);
            }
        // the spire: floor to ceiling
        const float height = static_cast<float>(s.a - fy + 2);
        Prism(w, s.x + 0.5f, static_cast<float>(fy), s.z + 0.5f, 0.0f, 1.0f, 0.0f, height, 4.6f, 1.2f, BlockId::CrystalCyan, true);
        Prism(w, s.x + 0.5f, static_cast<float>(fy) + height * 0.15f, s.z + 0.5f, 0.0f, 1.0f, 0.0f, height * 0.7f, 2.0f, 1.0f,
              BlockId::CrystalViolet, true); // a violet core peeking through the upper tip
        // satellites leaning outward
        Rng rng(s.hash);
        for (int k = 0; k < 7; ++k)
        {
            const float yaw = (k + rng.Float() * 0.5f) * (6.2831853f / 7.0f);
            const float tilt = 0.3f + rng.Float() * 0.35f;
            const float dx = std::sin(tilt) * std::cos(yaw), dz = std::sin(tilt) * std::sin(yaw), dy = std::cos(tilt);
            const float len = 12.0f + rng.Float() * 16.0f;
            Prism(w, s.x + 0.5f + std::cos(yaw) * 4.5f, static_cast<float>(fy), s.z + 0.5f + std::sin(yaw) * 4.5f, dx, dy, dz, len,
                  1.8f + rng.Float(), 0.3f, (k & 1) ? BlockId::CrystalPink : BlockId::CrystalViolet, true);
        }
    }

    DungeonPalette DungeonBlocks() const override
    {
        DungeonPalette p;
        p.wall = BlockId::Shale;
        p.wallAccent = BlockId::Amethyst;
        p.floor = BlockId::Calcite;
        p.floorAccent = BlockId::CrystalViolet;
        p.pillar = BlockId::Calcite;
        p.light = BlockId::CrystalCyan;
        return p;
    }
    DungeonParams DungeonSettings() const override
    {
        DungeonParams p;
        p.trapKinds = {"shards", "darts", "spikes"};
        p.puzzleKinds = {"crystals", "mirrors", "plates"};
        return p;
    }
    std::string DungeonName(uint32_t hash) const override { return kDungeonNames[hash % 4]; }
    Region Theme() const override { return Region::CrystalCaverns; }
    const char* RiftName() const override { return "Crystal Rift"; }
};
} // namespace layers

std::unique_ptr<ChunkGenerator> CreateCrystalLayer(uint32_t seed) { return std::make_unique<layers::CrystalLayer>(seed); }
