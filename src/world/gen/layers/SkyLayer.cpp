// Sky Islands (above the Surface): green islands drifting over a sea of clouds (the renderer draws the cloud
// slab below ~y 122). Meadow tops with small trees and flowers, stone undersides with Skyglass Ore, cloud
// puffs clinging to the islands, waterfalls pouring off the rims into the clouds, marble ruins. A rift hole
// drops back to the Surface (as does falling off an island: RiftSystem / Game). Landmark: the Temple of the Winds.
#include <algorithm>
#include <cmath>

#include "world/gen/layers/IslandLayer.h"
#include "world/gen/layers/Layers.h"

namespace layers
{
namespace
{
IslandShape SkyShape()
{
    IslandShape s;
    s.cell = 62;
    s.density = 0.6f;
    s.minR = 7.0f, s.maxR = 25.0f;
    s.minTop = 142, s.maxTop = 184;
    s.depthScale = 0.85f;
    s.hill = 5.0f;
    s.minBottom = 126; // keep every island above the cloud sea
    s.homeTop = 156;
    return s;
}

const char* const kTempleNames[] = {"Temple of the Winds", "Shrine of the Open Sky", "Sanctum of Zephyrs", "The Cloudkeeper's Hall"};
const char* const kDungeonNames[] = {"Stormspire Citadel", "Thunderhead Keep", "The Gale Bastion", "Halls of the Sky King"};
} // namespace

class SkyLayer final : public IslandLayer
{
public:
    explicit SkyLayer(uint32_t seed) : IslandLayer(Dimension::Sky, seed, SkyShape()) {}

    const char* BiomeName(int x, int z) const override
    {
        std::vector<Island> islands;
        IslandsNear(x, z, x, z, std::vector<Site>{}, islands);
        int top = 0;
        float s = 0.0f;
        if (!SurfaceAt(islands, x, z, top, s)) return "Sea of Clouds";
        return "Sky Islands";
    }
    Region GetRegion(int, int, int) const override { return Region::SkyIslands; }

protected:
    HomePlan Home() const override
    {
        HomePlan p;
        p.riftX = 60, p.riftZ = 24, p.riftTop = 158;
        p.dungeonX = 6, p.dungeonZ = 92, p.dungeonTop = 152;
        p.landmarkX = 136, p.landmarkZ = 64, p.landmarkTop = 164;
        return p;
    }

    // Arriving from the Surface (the ascend beam): beside the rift that leads back down.
    void ArrivalTarget(int x, int z, bool fromAbove, int& tx, int& tz) const override
    {
        tx = x, tz = z;
        Site rift;
        if (!fromAbove && NearestSite(StructureType::Rift, x, z, 2 * SITE_CELL, rift)) tx = rift.x + 8, tz = rift.z;
    }

    void FillColumn(ChunkWriter& w, int x, int z, int bottom, int top, float s, const Island& is) const override
    {
        const uint32_t h = HashInts(m_seed, x, z, 0x5C1E);
        const int soil = 2 + static_cast<int>(h % 2);
        for (int y = bottom; y <= top; ++y)
        {
            const int k = top - y;
            BlockId b;
            if (k == 0) b = BlockId::Grass;
            else if (k <= soil) b = BlockId::Dirt;
            else if ((HashInts(h, y) % 70) == 0) b = BlockId::SkyglassOre;
            else if ((HashInts(h, y, 3) % 23) == 0) b = BlockId::CoalOre;
            else b = BlockId::Stone;
            w.Set(x, y, z, b);
        }
        if (is.site) return;
        const float r = Hash01(h >> 3);
        if (r < 0.08f) w.SetIfAir(x, top + 1, z, BlockId::TallGrass);
        else if (r < 0.095f) w.SetIfAir(x, top + 1, z, BlockId::Daisy);
        else if (r < 0.105f) w.SetIfAir(x, top + 1, z, BlockId::FlowerYellow);
        else if (r < 0.115f) w.SetIfAir(x, top + 1, z, BlockId::Cornflower);
        else if (r < 0.12f) w.SetIfAir(x, top + 1, z, BlockId::FlowerRed);
        (void)s;
    }

    void OakTree(ChunkWriter& w, int fx, int fy, int fz, uint32_t h) const
    {
        const int H = 4 + static_cast<int>(h % 3);
        for (int y = fy + 1; y <= fy + H; ++y) w.Set(fx, y, fz, BlockId::OakLog);
        for (int dy = -2; dy <= 1; ++dy)
        {
            const int r = dy >= 0 ? 1 : 2;
            for (int dz = -r; dz <= r; ++dz)
                for (int dx = -r; dx <= r; ++dx)
                {
                    if (std::abs(dx) == r && std::abs(dz) == r && (HashInts(h, dx, dy, dz) & 1)) continue; // round the corners
                    w.SetIfAir(fx + dx, fy + H + dy, fz + dz, BlockId::OakLeaves);
                }
        }
        w.SetIfAir(fx, fy + H + 2, fz, BlockId::OakLeaves);
    }

    // A soft ellipsoid of cloud blocks.
    void Puff(ChunkWriter& w, float cx, float cy, float cz, float rx, float ry, uint32_t h) const
    {
        const int r = static_cast<int>(rx) + 1, ryi = static_cast<int>(ry) + 1;
        if (!w.OverlapsXZ(static_cast<int>(cx) - r, static_cast<int>(cz) - r, static_cast<int>(cx) + r, static_cast<int>(cz) + r)) return;
        for (int dy = -ryi; dy <= ryi; ++dy)
            for (int dz = -r; dz <= r; ++dz)
                for (int dx = -r; dx <= r; ++dx)
                {
                    const int x = static_cast<int>(std::floor(cx)) + dx, y = static_cast<int>(std::floor(cy)) + dy, z = static_cast<int>(std::floor(cz)) + dz;
                    const float q = (dx * dx + dz * dz) / (rx * rx) + (dy * dy) / (ry * ry);
                    if (q < 1.0f - Hash01(HashInts(h, x, y, z)) * 0.25f) w.SetIfAir(x, y, z, BlockId::Cloud);
                }
    }

    void PlaceFeatures(ChunkWriter& w, const std::vector<Island>& islands, const std::vector<Site>& sites) const override
    {
        // small oaks
        ForFeatures(w, 8, 3, 0.35f, 0x0A4Bu, [&](int fx, int fz, uint32_t h) {
            int top = 0;
            float s = 0.0f;
            const Island* is = nullptr;
            if (!SurfaceAt(islands, fx, fz, top, s, &is) || s < 0.25f || is->site || Blocked(sites, fx, fz, 3)) return;
            OakTree(w, fx, top, fz, h);
        });
        for (const Island& is : islands)
        {
            if (is.radius < 8.0f && !is.site) continue;
            // clouds hugging the underside and drifting at the rim
            const int n = 2 + static_cast<int>(is.hash % 3);
            for (int k = 0; k < n; ++k)
            {
                const uint32_t h = Hash32(is.hash + 31u * k);
                const float a = Hash01(h) * 6.2831853f, rr = is.radius * (0.6f + Hash01(h >> 8) * 0.5f);
                const float px = is.x + std::cos(a) * rr, pz = is.z + std::sin(a) * rr;
                const float py = is.top - 3.0f - Hash01(h >> 16) * is.depth * 0.5f;
                Puff(w, px, py, pz, 4.0f + Hash01(h >> 4) * 4.0f, 1.6f + Hash01(h >> 12) * 1.2f, h);
            }
            if (is.site) continue;
            // waterfalls into the clouds
            if ((is.hash >> 12) % 5 < 2) StampEdgeFall(w, is, Hash01(is.hash >> 3) * 6.2831853f, 50);
            // marble ruins: a ring of broken columns on some islands
            if ((is.hash >> 20) % 4 == 0 && is.radius > 11.0f)
                for (int k = 0; k < 6; ++k)
                {
                    const float a = k * 1.0471976f + Hash01(is.hash >> 5);
                    const int x = static_cast<int>(std::floor(is.x + std::cos(a) * 5.0f)), z = static_cast<int>(std::floor(is.z + std::sin(a) * 5.0f));
                    if (!w.ContainsXZ(x, z)) continue;
                    int top = 0;
                    float s = 0.0f;
                    if (!SurfaceAt(islands, x, z, top, s)) continue;
                    const int H = 1 + static_cast<int>(HashInts(is.hash, k) % 5);
                    for (int y = top + 1; y <= top + H; ++y) w.Set(x, y, z, BlockId::Marble);
                    w.Set(x, top, z, BlockId::Marble);
                }
        }
        // free-floating clouds between the islands
        ForFeatures(w, 40, 9, 0.5f, 0xC10Du, [&](int fx, int fz, uint32_t h) {
            if (Blocked(sites, fx, fz, 4)) return;
            Puff(w, fx + 0.5f, 128.0f + (h % 60), fz + 0.5f, 5.0f + Hash01(h >> 6) * 4.0f, 1.5f + Hash01(h >> 14) * 1.5f, h);
        });
    }

    BlockId BridgeDeck() const override { return BlockId::Planks; }
    BlockId BridgeRail() const override { return BlockId::OakLog; }
    BlockId BridgeLamp() const override { return BlockId::Glowstone; }

    // ---- sites ----
    void DescribeRift(const Site& s, std::vector<StructureInfo>& out) const override
    {
        StructureInfo info = MakeInfo(m_seed, m_dim, s, "Skyfall Rift", Region::SkyIslands);
        AddAnchor(info, "rift", s.x, s.y, s.z, static_cast<int>(DimensionBelow(m_dim)));
        out.push_back(std::move(info));
    }
    void StampRift(const Site& s, ChunkWriter& w) const override
    {
        FlattenDisc(w, s.x, s.z, 6, s.c, 2, 8, BlockId::Stone, BlockId::Marble);
        StampRiftHole(w, s.x, s.c, s.z, s.hash, BlockId::Stone, true);
    }

    StructureType LandmarkType() const override { return StructureType::Temple; }
    void DescribeLandmark(const Site& s, std::vector<StructureInfo>& out) const override
    {
        StructureInfo info = MakeInfo(m_seed, m_dim, s, kTempleNames[s.hash % 4], Region::SkyIslands);
        for (int k = 0; k < 4; ++k)
            AddAnchor(info, ("light:" + std::to_string(k)).c_str(), s.x + ((k & 1) ? 7 : -7), s.c + 7, s.z + ((k & 2) ? 7 : -7), 0xFFF0C0);
        AddAnchor(info, "light:4", s.x, s.c + 3, s.z, 0xC0E8FF);
        AddAnchor(info, "lore", s.x, s.c + 2, s.z - 2, static_cast<int>(s.hash % 8));
        AddAnchor(info, "chest:0", s.x + 2, s.c + 2, s.z - 2);
        AddAnchor(info, "viewpoint", s.x, s.c + 1, s.z + 14);
        out.push_back(std::move(info));
    }
    void StampLandmark(const Site& s, ChunkWriter& w) const override
    {
        const int f = s.c;
        for (int dz = -10; dz <= 10; ++dz)
            for (int dx = -10; dx <= 10; ++dx)
            {
                const int x = s.x + dx, z = s.z + dz;
                if (!w.ContainsXZ(x, z)) continue;
                const int ax = std::abs(dx), az = std::abs(dz);
                // a stepped marble podium
                if (ax <= 9 && az <= 9) w.Set(x, f, z, BlockId::Marble);
                if (ax <= 8 && az <= 8) w.Set(x, f + 1, z, (ax + az) % 4 == 0 ? BlockId::Cobblestone : BlockId::Marble);
                for (int y = f + 2; y <= f + 12; ++y)
                    if (ax <= 8 && az <= 8) w.Set(x, y, z, BlockId::Air);
                // a colonnade on the podium edge
                if ((ax == 7 || az == 7) && ax <= 7 && az <= 7 && (dx + dz) % 2 == 0)
                    for (int y = f + 2; y <= f + 7; ++y) w.Set(x, y, z, BlockId::Marble);
                // the roof ring (open to the sky in the middle: the winds' oculus)
                if (ax <= 8 && az <= 8 && (ax >= 6 || az >= 6)) w.Set(x, f + 8, z, BlockId::Marble);
                if (ax <= 7 && az <= 7 && (ax >= 5 || az >= 5)) w.Set(x, f + 9, z, (ax + az) % 3 == 0 ? BlockId::Glowstone : BlockId::Marble);
                // the wind altar
                if (ax <= 1 && az <= 1) w.Set(x, f + 2, z, BlockId::Marble);
                // steps down on the +Z side
                if (dz == 9 && ax <= 2) w.Set(x, f + 1, z, BlockId::Marble);
                if (dz == 10 && ax <= 2) w.Set(x, f, z, BlockId::Marble);
            }
        w.Set(s.x, f + 3, s.z, BlockId::SkyglassOre); // the wind-crystal on the altar
    }

    DungeonPalette DungeonBlocks() const override
    {
        DungeonPalette p;
        p.wall = BlockId::Marble;
        p.wallAccent = BlockId::Stone;
        p.floor = BlockId::Cobblestone;
        p.floorAccent = BlockId::Marble;
        p.pillar = BlockId::Marble;
        p.light = BlockId::Glowstone;
        return p;
    }
    DungeonParams DungeonSettings() const override
    {
        DungeonParams p = IslandLayer::DungeonSettings();
        p.trapKinds = {"gusts", "darts", "spikes"};
        p.puzzleKinds = {"winds", "plates", "levers"};
        return p;
    }
    std::string DungeonName(uint32_t hash) const override { return kDungeonNames[hash % 4]; }
    Region Theme() const override { return Region::SkyIslands; }
};
} // namespace layers

std::unique_ptr<ChunkGenerator> CreateSkyLayer(uint32_t seed) { return std::make_unique<layers::SkyLayer>(seed); }
