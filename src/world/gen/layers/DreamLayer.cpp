// The Dream Realm (layer 4, the deepest): pastel floating islands adrift in a starry void. Dream grass over
// star sand, moonwood trees with softly glowing leaves, dream flowers, nebula crystals hanging beneath the
// islands, water spilling off the rims into nothing, Starlight Ore. Falling into the void wakes the player on
// an island again (RiftSystem). Only an ascend beam leads out. Landmark: the Dream Observatory.
#include <algorithm>
#include <cmath>

#include "world/gen/layers/IslandLayer.h"
#include "world/gen/layers/Layers.h"

namespace layers
{
namespace
{
IslandShape DreamShape()
{
    IslandShape s;
    s.cell = 56;
    s.density = 0.62f;
    s.minR = 6.0f, s.maxR = 24.0f;
    s.minTop = 96, s.maxTop = 150;
    s.depthScale = 1.35f;
    s.hill = 6.0f;
    s.minBottom = 30;
    s.homeTop = 120;
    return s;
}

const char* const kObservatoryNames[] = {"The Dreaming Observatory", "Stargazer's Spire", "Observatory of Lost Wishes",
                                         "The Moonlit Lens"};
const char* const kDungeonNames[] = {"Palace of Nightmares", "The Sleepless Vault", "Labyrinth of Echoes", "Hall of Fading Stars"};
} // namespace

class DreamLayer final : public IslandLayer
{
public:
    explicit DreamLayer(uint32_t seed) : IslandLayer(Dimension::Dream, seed, DreamShape()) {}

    const char* BiomeName(int x, int z) const override
    {
        std::vector<Island> islands;
        IslandsNear(x, z, x, z, std::vector<Site>{}, islands);
        int top = 0;
        float s = 0.0f;
        if (!SurfaceAt(islands, x, z, top, s)) return "Starry Void";
        return m_nHill.Simplex2(x / 120.0f, z / 120.0f + 40.0f) > 0.2f ? "Moonwood Isles" : "Dreaming Isles";
    }
    Region GetRegion(int, int, int) const override { return Region::DreamRealm; }

protected:
    HomePlan Home() const override
    {
        HomePlan p;
        p.riftX = 62, p.riftZ = 18, p.riftTop = 122;
        p.dungeonX = 8, p.dungeonZ = 88, p.dungeonTop = 116;
        p.landmarkX = 138, p.landmarkZ = 66, p.landmarkTop = 128;
        return p;
    }

    void FillColumn(ChunkWriter& w, int x, int z, int bottom, int top, float s, const Island& is) const override
    {
        const uint32_t h = HashInts(m_seed, x, z, 0xD4EA);
        const bool shore = s < 0.12f && !is.site;
        for (int y = bottom; y <= top; ++y)
        {
            const int k = top - y;
            BlockId b;
            if (k == 0) b = shore ? BlockId::StarSand : BlockId::DreamGrass;
            else if (k <= 2 + static_cast<int>(h & 1)) b = BlockId::StarSand;
            else if ((HashInts(h, y) % 90) == 0) b = BlockId::StarlightOre;
            else if (y <= bottom + 1 && (HashInts(h, y, 7) % 7) == 0) b = BlockId::NebulaCrystal; // glimmers on the underside
            else b = BlockId::DreamStone;
            w.Set(x, y, z, b);
        }
        if (shore || is.site) return;
        const float r = Hash01(h >> 3);
        if (r < 0.03f) w.SetIfAir(x, top + 1, z, BlockId::DreamFlower);
        else if (r < 0.06f) w.SetIfAir(x, top + 1, z, BlockId::PinkPetals);
        else if (r < 0.065f) w.SetIfAir(x, top + 1, z, BlockId::Allium);
        else if (r < 0.07f) w.SetIfAir(x, top + 1, z, BlockId::Cornflower);
    }

    void MoonwoodTree(ChunkWriter& w, int fx, int fy, int fz, uint32_t h) const
    {
        const int H = 5 + static_cast<int>(h % 5);
        const int lean = static_cast<int>((h >> 4) % 3) - 1, leanZ = static_cast<int>((h >> 6) % 3) - 1;
        int x = fx, z = fz;
        for (int y = fy + 1; y <= fy + H; ++y)
        {
            if (y == fy + H / 2 + 1) x += lean, z += leanZ; // one gentle kink
            w.Set(x, y, z, BlockId::MoonwoodLog);
        }
        const float R = 2.6f + Hash01(h >> 9) * 1.2f;
        const int cy = fy + H + 1, r = static_cast<int>(R) + 1;
        for (int dy = -2; dy <= r; ++dy)
            for (int dz = -r; dz <= r; ++dz)
                for (int dx = -r; dx <= r; ++dx)
                {
                    const float d2 = static_cast<float>(dx * dx + dz * dz) + dy * dy * 1.6f;
                    const float n = (Hash01(HashInts(h, x + dx, cy + dy, z + dz)) - 0.5f) * 2.5f;
                    if (d2 < R * R + n) w.SetIfAir(x + dx, cy + dy, z + dz, BlockId::DreamLeaves);
                }
    }

    void PlaceFeatures(ChunkWriter& w, const std::vector<Island>& islands, const std::vector<Site>& sites) const override
    {
        // moonwood trees
        ForFeatures(w, 9, 5, 0.42f, 0x3007u, [&](int fx, int fz, uint32_t h) {
            int top = 0;
            float s = 0.0f;
            const Island* is = nullptr;
            if (!SurfaceAt(islands, fx, fz, top, s, &is) || s < 0.3f || is->site || Blocked(sites, fx, fz, 3)) return;
            MoonwoodTree(w, fx, top, fz, h);
        });
        for (const Island& is : islands)
        {
            if (is.site || is.radius < 8.0f) continue;
            // nebula crystals hanging beneath the island
            const int n = 2 + static_cast<int>(is.hash % 3);
            for (int k = 0; k < n; ++k)
            {
                const uint32_t h = Hash32(is.hash + 17u * k);
                const float a = Hash01(h) * 6.2831853f, rr = Hash01(h >> 8) * is.radius * 0.5f;
                const int px = static_cast<int>(std::floor(is.x + std::cos(a) * rr)), pz = static_cast<int>(std::floor(is.z + std::sin(a) * rr));
                int b = 0, t = 0;
                float s = 0.0f;
                if (!Span(is, px, pz, b, t, s)) continue;
                const float tilt = Hash01(h >> 16) * 0.35f;
                Prism(w, px + 0.5f, b + 1.5f, pz + 0.5f, std::sin(tilt) * std::cos(a), -std::cos(tilt), std::sin(tilt) * std::sin(a),
                      4.0f + Hash01(h >> 20) * 9.0f, 1.0f + Hash01(h >> 4) * 1.2f, 0.2f, BlockId::NebulaCrystal, false);
            }
            // water spilling off the rim (the realm's falls flow upward on screen: see the report / renderer)
            if ((is.hash >> 12) % 5 < 2)
                StampEdgeFall(w, is, Hash01(is.hash >> 3) * 6.2831853f, 30 + static_cast<int>(is.hash % 40));
        }
    }

    BlockId BridgeDeck() const override { return BlockId::Marble; }
    BlockId BridgeRail() const override { return BlockId::MoonwoodLog; }
    BlockId BridgeLamp() const override { return BlockId::NebulaCrystal; }

    // ---- sites ----
    void DescribeRift(const Site& s, std::vector<StructureInfo>& out) const override
    {
        // the bottom of the world: no hole down, only the beam back up
        StructureInfo info = MakeInfo(m_seed, m_dim, s, "Wakeful Beam", Region::DreamRealm);
        AddAnchor(info, "ascend", s.x, s.y, s.z, static_cast<int>(DimensionAbove(m_dim)));
        out.push_back(std::move(info));
    }
    void StampRift(const Site& s, ChunkWriter& w) const override
    {
        FlattenDisc(w, s.x, s.z, 5, s.c, 2, 8, BlockId::DreamStone, BlockId::Marble);
        StampAscendPlatform(w, s.x, s.c, s.z, BlockId::Marble);
        for (int k = 0; k < 6; ++k) // a ring of nebula shards around the beam
        {
            const float a = k * 1.0471976f + 0.3f;
            const int x = s.x + static_cast<int>(std::lround(std::cos(a) * 5.0f)), z = s.z + static_cast<int>(std::lround(std::sin(a) * 5.0f));
            for (int y = s.c + 1; y <= s.c + 1 + static_cast<int>(HashInts(s.hash, k) % 3); ++y) w.Set(x, y, z, BlockId::NebulaCrystal);
        }
    }

    StructureType LandmarkType() const override { return StructureType::RuinedTower; }
    void DescribeLandmark(const Site& s, std::vector<StructureInfo>& out) const override
    {
        StructureInfo info = MakeInfo(m_seed, m_dim, s, kObservatoryNames[s.hash % 4], Region::DreamRealm);
        AddAnchor(info, "light:0", s.x, s.c + 21, s.z, 0xB090FF);
        AddAnchor(info, "light:1", s.x, s.c + 3, s.z, 0x90C0FF);
        AddAnchor(info, "lore", s.x + 2, s.c + 1, s.z, static_cast<int>(s.hash % 8));
        AddAnchor(info, "chest:0", s.x - 2, s.c + 1, s.z + 1);
        AddAnchor(info, "viewpoint", s.x, s.c + 18, s.z + 3);
        out.push_back(std::move(info));
    }
    void StampLandmark(const Site& s, ChunkWriter& w) const override
    {
        const int f = s.c;
        constexpr int H = 16; // tower height up to the gallery
        for (int dz = -7; dz <= 7; ++dz)
            for (int dx = -7; dx <= 7; ++dx)
            {
                const int x = s.x + dx, z = s.z + dz;
                if (!w.ContainsXZ(x, z)) continue;
                const float d = std::sqrt(static_cast<float>(dx * dx + dz * dz));
                if (d < 7.5f) w.Set(x, f, z, d > 6.3f ? BlockId::NebulaCrystal : BlockId::Marble); // the plaza
                // the round tower: marble shell, star-glass windows, a spiral stair around a central post
                const float ang = std::atan2(static_cast<float>(dz), static_cast<float>(dx)) + 3.14159265f; // 0..2pi
                auto onStep = [&](int y) {
                    const float a = std::fmod((y - f) * 0.785398f, 6.2831853f);
                    const float da = std::fmod(ang - a + 6.2831853f * 2.0f, 6.2831853f);
                    return d >= 0.9f && d <= 3.3f && da < 0.95f;
                };
                if (d < 4.6f)
                {
                    const bool shell = d > 3.4f;
                    for (int y = f + 1; y <= f + H; ++y)
                    {
                        BlockId b = BlockId::Air;
                        if (shell)
                        {
                            const bool window = (y - f) % 5 == 3 && (std::abs(dx) <= 1 || std::abs(dz) <= 1);
                            const bool door = dz > 0 && std::abs(dx) <= 1 && y <= f + 3;
                            b = door ? BlockId::Air : (window ? BlockId::Glass : ((y - f) % 5 == 0 ? BlockId::DreamStone : BlockId::Marble));
                        }
                        else if ((dx == 0 && dz == 0) || (y > f + 1 && onStep(y))) b = BlockId::Marble;
                        w.Set(x, y, z, b);
                    }
                }
                // the gallery (with a stairwell opening) and the glowing dome
                if (d < 6.0f)
                    w.Set(x, f + H + 1, z, (onStep(f + H) || onStep(f + H - 1)) ? BlockId::Air : (d > 5.0f ? BlockId::MoonwoodLog : BlockId::Marble));
                if (d > 5.0f && d < 6.0f && ((dx + dz) & 1) == 0) w.Set(x, f + H + 2, z, BlockId::MoonwoodLog); // railing
                for (int y = f + H + 2; y <= f + H + 7; ++y)
                {
                    const float dy = static_cast<float>(y - (f + H + 2));
                    const float rr = std::sqrt(static_cast<float>(dx * dx + dz * dz) + dy * dy);
                    if (rr < 4.4f && rr > 3.4f) w.Set(x, y, z, ((dx * 7 + dz * 3 + y) % 4 == 0) ? BlockId::NebulaCrystal : BlockId::Glass);
                }
            }
        // the telescope: a long moonwood tube aimed at the stars through the dome
        Prism(w, s.x + 0.5f, f + H + 3.5f, s.z + 0.5f, 0.55f, 0.75f, -0.37f, 9.0f, 0.9f, 0.7f, BlockId::MoonwoodLog, true);
    }

    DungeonPalette DungeonBlocks() const override
    {
        DungeonPalette p;
        p.wall = BlockId::DreamStone;
        p.wallAccent = BlockId::Marble;
        p.floor = BlockId::Marble;
        p.floorAccent = BlockId::NebulaCrystal;
        p.pillar = BlockId::MoonwoodLog;
        p.light = BlockId::NebulaCrystal;
        return p;
    }
    DungeonParams DungeonSettings() const override
    {
        DungeonParams p = IslandLayer::DungeonSettings();
        p.trapKinds = {"illusions", "spikes", "gravity"};
        p.puzzleKinds = {"stars", "mirrors", "plates"};
        return p;
    }
    std::string DungeonName(uint32_t hash) const override { return kDungeonNames[hash % 4]; }
    Region Theme() const override { return Region::DreamRealm; }
};
} // namespace layers

std::unique_ptr<ChunkGenerator> CreateDreamLayer(uint32_t seed) { return std::make_unique<layers::DreamLayer>(seed); }
