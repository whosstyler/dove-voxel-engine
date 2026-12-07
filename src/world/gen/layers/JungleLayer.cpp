// Lost Underground Jungle (layer 2): a warm, damp cavern overgrown with bioluminescent life: giant roots
// (pillars and hanging arches), jungle trees under the stone sky, giant glowcaps, glow vines and flowers,
// waterfalls into green pools, Jade Ore, and the Ancient City: a flattened district of tiled streets,
// ruined houses and towers, rune lamps and a stepped temple at its heart.
#include <algorithm>
#include <cmath>

#include "world/gen/layers/CaveLayer.h"
#include "world/gen/layers/Layers.h"

namespace layers
{
namespace
{
CaveShape JungleShape()
{
    CaveShape s;
    s.floorBase = 40.0f, s.floorAmp = 10.0f, s.floorFreq = 1.0f / 80.0f;
    s.gapMax = 105.0f, s.wallCut = 12.0f, s.openFreq = 1.0f / 160.0f, s.openBias = 0.12f;
    s.stalactite = 12.0f, s.stalagmite = 5.0f;
    s.fluidLevel = 34;
    s.fluid = BlockId::Water;
    s.pillarCell = 36, s.pillarChance = 0.55f, s.pillarMinR = 3.0f, s.pillarMaxR = 7.5f;
    return s;
}

constexpr int CITY_FLOOR = 46;      // y of the city's street level (floor block)
constexpr float CITY_R = 50.0f;     // flat, built-up core
constexpr float CITY_BLEND = 66.0f; // the flattening fades out here
constexpr int CITY_MARGIN = 72;     // keeps a city (and its blend ring) inside its site cell
constexpr int TEMPLE_HALF = 15;     // base of the ziggurat: 31 x 31
constexpr int TEMPLE_TIERS = 5;     // 4 blocks each, 3 blocks narrower per tier
constexpr int LAMP_COLOR = 0x70FFC0;

const char* const kCityNames[] = {"Xal'tuun, the Sunken City", "Ichamal", "Old Ka'ruun", "The Emerald Ruins"};
const char* const kTempleNames[] = {"Temple of the Green Sun", "Pyramid of Roots", "Temple of the Glowing Serpent",
                                    "Moonwell Ziggurat"};
const char* const kDungeonNames[] = {"Overgrown Catacombs", "Root-Choked Crypt", "Vault of the Serpent", "Drowned Sanctum"};

int Mod(int a, int m) { return ((a % m) + m) % m; }
} // namespace

class JungleLayer final : public CaveLayer
{
public:
    explicit JungleLayer(uint32_t seed) : CaveLayer(Dimension::LostJungle, seed, JungleShape()) {}

    const char* BiomeName(int x, int z) const override
    {
        if (CityDist(x, z) < CITY_R + 4.0f) return "Ancient City";
        const CaveColumn c = Column(x, z);
        if (c.open && c.floor < m_shape.fluidLevel) return "Glowwater Pools";
        return m_nFloor.Simplex2(x / 170.0f + 9.0f, z / 170.0f) > 0.3f ? "Mushroom Hollow" : "Glowroot Jungle";
    }
    Region GetRegion(int x, int, int z) const override
    {
        return CityDist(x, z) < CITY_R + 4.0f ? Region::AncientCity : Region::LostJungle;
    }

protected:
    // ---- the ancient city: a pure function of the site cell, so the terrain can flatten around it ----
    bool CityCenter(int cellX, int cellZ, int& x, int& z) const
    {
        if (cellX == 0 && cellZ == 0)
        {
            x = 150, z = 70;
            return true;
        }
        if (Hash01(HashInts(m_seed ^ 0xC17Fu, cellX, cellZ, static_cast<int>(m_dim))) >= 0.35f) return false;
        CellPoint(cellX, cellZ, 0xC17Eu, CITY_MARGIN, x, z);
        return true;
    }
    float CityDist(int x, int z) const
    {
        int cx = 0, cz = 0;
        if (!CityCenter(FloorDiv(x, SITE_CELL), FloorDiv(z, SITE_CELL), cx, cz)) return 1e9f;
        const float dx = static_cast<float>(x - cx), dz = static_cast<float>(z - cz);
        return std::sqrt(dx * dx + dz * dz);
    }
    void AdjustColumn(int x, int z, CaveColumn& c) const override
    {
        const float d = CityDist(x, z);
        if (d >= CITY_BLEND) return;
        const float t = 1.0f - SmoothStep(CITY_R, CITY_BLEND, d);
        const int prevCeil = std::max(c.ceil, c.floor);
        const float ceilTarget = CITY_FLOOR + 62.0f + m_nDetail.Simplex2(x * 0.04f, z * 0.04f) * 6.0f;
        c.floor = static_cast<int>(std::lround(c.floor + (CITY_FLOOR - c.floor) * t));
        c.ceil = static_cast<int>(std::lround(prevCeil + (ceilTarget - prevCeil) * t));
        c.open = c.ceil - c.floor >= 3;
    }
    // Features stay out of the city core and away from the other sites.
    bool Blocked(const std::vector<Site>& sites, int x, int z, int pad) const
    {
        for (const Site& s : sites)
        {
            if (s.type == StructureType::AncientCity)
            {
                const float dx = static_cast<float>(x - s.x), dz = static_cast<float>(z - s.z);
                if (dx * dx + dz * dz < (CITY_R + pad) * (CITY_R + pad)) return true;
            }
            else if (x >= s.minX - pad && x <= s.maxX + pad && z >= s.minZ - pad && z <= s.maxZ + pad)
                return true;
        }
        return false;
    }

    BlockId DeepRock() const override { return BlockId::Stone; }
    BlockId Rock(int x, int y, int z) const override
    {
        const uint32_t h = Hash32(static_cast<uint32_t>(x >> 1) * 73856093u ^ static_cast<uint32_t>(y >> 1) * 19349663u ^
                                  static_cast<uint32_t>(z >> 1) * 83492791u ^ m_seed ^ 0x6A6Au);
        const uint32_t r = h & 1023;
        if (r < 10) return BlockId::JadeOre;
        if (r < 18) return BlockId::CoalOre;
        if (r < 24) return BlockId::IronOre;
        if (r < 120) return BlockId::MossyStone;
        if (((y + static_cast<int>((h >> 20) & 1)) % 13) == 0 && ((h >> 12) & 3) != 0) return BlockId::Clay;
        return BlockId::Stone;
    }
    BlockId PillarBlock(int, int, int) const override { return BlockId::AncientRoot; } // the pillars are giant roots

    void DecorateColumn(ChunkWriter& w, int x, int z, const CaveColumn& c) const override
    {
        const uint32_t h = HashInts(m_seed, x, z, 0xDEC2);
        const int L = m_shape.fluidLevel;
        const bool city = CityDist(x, z) < CITY_R + 2.0f;
        if (c.floor < L)
        {
            w.Set(x, c.floor, z, (h & 3) == 0 ? BlockId::Clay : BlockId::Mud);
            if ((h >> 3) % 24 == 0) w.SetIfAir(x, L + 1, z, BlockId::LilyPad);
        }
        else
        {
            w.Set(x, c.floor, z, BlockId::JungleMoss);
            w.Set(x, c.floor - 1, z, BlockId::Dirt);
            const float r = Hash01(h);
            const float lush = m_nDetail.Simplex2(x * 0.05f + 77.0f, z * 0.05f);
            if (c.floor == L && r < 0.15f)
            {
                w.SetIfAir(x, c.floor + 1, z, BlockId::Reeds);
                w.SetIfAir(x, c.floor + 2, z, BlockId::ReedsTop);
            }
            else if (!city || r < 0.08f)
            {
                const float k = city ? r * 4.0f : r;
                if (k < 0.22f + lush * 0.12f) w.SetIfAir(x, c.floor + 1, z, BlockId::TallGrass);
                else if (k < 0.30f + lush * 0.12f) w.SetIfAir(x, c.floor + 1, z, BlockId::Fern);
                else if (k < 0.35f + lush * 0.12f) w.SetIfAir(x, c.floor + 1, z, BlockId::GlowFlower);
                else if (k < 0.37f + lush * 0.12f) w.SetIfAir(x, c.floor + 1, z, BlockId::GlowMushroom);
                else if (k < 0.38f + lush * 0.12f) w.SetIfAir(x, c.floor + 1, z, BlockId::Bush);
            }
        }
        // the stone sky: moss patches and curtains of glow vines
        if (m_nDetail.Simplex2(x * 0.06f - 40.0f, z * 0.06f) > 0.15f)
        {
            w.Set(x, c.ceil, z, BlockId::JungleMoss);
            if ((h >> 10) % 3 == 0)
            {
                const int len = 1 + static_cast<int>((h >> 13) % 10);
                const BlockId vine = ((h >> 18) & 3) == 0 ? BlockId::Vines : BlockId::GlowVines;
                for (int k = 1; k <= len && c.ceil - k > c.floor + 3; ++k) w.SetIfAir(x, c.ceil - k, z, vine);
            }
        }
    }

    void JungleTree(ChunkWriter& w, int fx, int fy, int fz, uint32_t h) const
    {
        const int trunkH = 9 + static_cast<int>(h % 9);
        const bool thick = trunkH > 13;
        for (int y = fy + 1; y <= fy + trunkH; ++y)
            for (int k = 0; k < (thick ? 4 : 1); ++k) w.Set(fx + (k & 1), y, fz + (k >> 1), BlockId::AncientRoot);
        // buttress roots
        for (int k = 0; k < 4; ++k)
        {
            const float a = k * 1.5707963f + Hash01(Hash32(h + k)) * 0.8f;
            const float dx = std::cos(a), dz = std::sin(a);
            Prism(w, fx + 0.5f + dx * (thick ? 1.5f : 0.8f), static_cast<float>(fy + 3 + (thick ? 2 : 0)), fz + 0.5f + dz * (thick ? 1.5f : 0.8f),
                  dx * 0.6f, -0.8f, dz * 0.6f, thick ? 6.0f : 4.0f, thick ? 1.1f : 0.8f, 0.45f, BlockId::AncientRoot, false);
        }
        // canopy: a flat, wide crown with glow vines dripping from its rim
        const float rx = (thick ? 6.5f : 4.5f) + Hash01(h >> 3) * 1.5f, ry = thick ? 3.2f : 2.5f;
        const int cy = fy + trunkH + 1;
        const float ccx = fx + (thick ? 1.0f : 0.5f), ccz = fz + (thick ? 1.0f : 0.5f);
        const int R = static_cast<int>(rx) + 1;
        for (int dz = -R; dz <= R + 1; ++dz)
            for (int dx = -R; dx <= R + 1; ++dx)
            {
                const int x = fx + dx, z = fz + dz;
                if (!w.ContainsXZ(x, z)) continue;
                const float px = x + 0.5f - ccx, pz = z + 0.5f - ccz;
                const float rr = (px * px + pz * pz) / (rx * rx);
                if (rr > 1.15f) continue;
                for (int dy = -2; dy <= 2; ++dy)
                {
                    const float n = (Hash01(HashInts(h, x, cy + dy, z)) - 0.5f) * 0.35f;
                    if (rr + (dy * dy) / (ry * ry) + (dy < 0 ? 0.25f : 0.0f) < 1.0f + n) w.SetIfAir(x, cy + dy, z, BlockId::GlowJungleLeaves);
                }
                if (rr > 0.55f && (HashInts(h, x, z) % 5) == 0)
                {
                    const int len = 2 + static_cast<int>(HashInts(h, z, x) % 6);
                    for (int k = 0; k < len; ++k)
                    {
                        const int y = cy - 2 - k;
                        if (w.Get(x, y, z) == BlockId::GlowJungleLeaves) continue;
                        if (w.Get(x, y, z) != BlockId::Air || y <= fy + 2) break;
                        w.Set(x, y, z, BlockId::GlowVines);
                    }
                }
            }
    }

    void GiantGlowcap(ChunkWriter& w, int fx, int fy, int fz, int maxH, uint32_t h) const
    {
        const int H = std::min(maxH, 6 + static_cast<int>(h % 8));
        const BlockId cap = (h >> 4) & 1 ? BlockId::GlowCapBlue : BlockId::GlowCapPink;
        const float lean = (Hash01(h >> 6) - 0.5f) * 0.6f;
        for (int y = fy + 1; y <= fy + H; ++y)
            w.Set(fx + static_cast<int>(std::lround(lean * (y - fy) * 0.3f)), y, fz, BlockId::MushroomStem);
        const int topX = fx + static_cast<int>(std::lround(lean * H * 0.3f));
        const float R = 2.5f + H * 0.33f;
        const int r = static_cast<int>(R) + 1;
        for (int dz = -r; dz <= r; ++dz)
            for (int dx = -r; dx <= r; ++dx)
            {
                const float d = std::sqrt(static_cast<float>(dx * dx + dz * dz));
                if (d > R) continue;
                const int y = fy + H + 1 + static_cast<int>(std::lround((1.0f - (d / R) * (d / R)) * R * 0.45f));
                w.Set(topX + dx, y, fz + dz, cap);
                if (d > R - 1.3f) w.Set(topX + dx, y - 1, fz + dz, cap); // drooping rim
            }
    }

    void PlaceFeatures(ChunkWriter& w, const std::vector<Site>& sites) const override
    {
        const int L = m_shape.fluidLevel;
        // waterfalls from the stone sky
        ForFeatures(w, 46, 4, 0.5f, 0xFA12u, [&](int fx, int fz, uint32_t) {
            if (!Blocked(sites, fx, fz, 6)) StampFall(w, fx, fz, BlockId::Water);
        });
        // hanging roots: some reach the floor and form arches
        ForFeatures(w, 34, 22, 0.5f, 0x2007u, [&](int fx, int fz, uint32_t h) {
            const CaveColumn c = Column(fx, fz);
            if (!c.open || c.ceil - c.floor < 20 || Blocked(sites, fx, fz, 8)) return;
            const float a = Hash01(h) * 6.2831853f, tilt = 0.2f + Hash01(h >> 8) * 0.45f;
            const float dx = std::sin(tilt) * std::cos(a), dz = std::sin(tilt) * std::sin(a), dy = -std::cos(tilt);
            const float len = (c.ceil - c.floor) * (0.5f + Hash01(h >> 16) * 0.6f);
            Prism(w, fx + 0.5f, c.ceil + 2.0f, fz + 0.5f, dx, dy, dz, len, 1.8f + Hash01(h >> 4) * 0.8f, 0.5f, BlockId::AncientRoot, false);
        });
        // giant glowcaps
        ForFeatures(w, 27, 9, 0.5f, 0x6C4Bu, [&](int fx, int fz, uint32_t h) {
            const CaveColumn c = Column(fx, fz);
            if (!c.open || c.floor <= L || c.ceil - c.floor < 16 || Blocked(sites, fx, fz, 6)) return;
            GiantGlowcap(w, fx, c.floor, fz, c.ceil - c.floor - 8, h);
        });
        // jungle trees (a few stand in the city's outer ring too)
        ForFeatures(w, 12, 9, 0.55f, 0x7EEEu, [&](int fx, int fz, uint32_t h) {
            const CaveColumn c = Column(fx, fz);
            if (!c.open || c.floor <= L || c.ceil - c.floor < 26 || Blocked(sites, fx, fz, -2)) return;
            float pr = 0.0f;
            if (PillarAt(fx, fz, pr) < pr + 3.0f) return;
            if (CityDist(fx, fz) < CITY_R + 8.0f && (h & 3) != 0) return;
            JungleTree(w, fx, c.floor, fz, h);
        });
    }

    // ---- the Ancient City (landmark) ----
    void LandmarkSites(int cellX, int cellZ, std::vector<Site>& out) const override
    {
        int x = 0, z = 0;
        if (!CityCenter(cellX, cellZ, x, z)) return;
        // the city claims its ground: drop this cell's rift / dungeon if they landed in it
        const int pad = static_cast<int>(CITY_BLEND) + 6;
        out.erase(std::remove_if(out.begin(), out.end(),
                                 [&](const Site& s) {
                                     return FloorDiv(s.x, SITE_CELL) == cellX && FloorDiv(s.z, SITE_CELL) == cellZ &&
                                            s.maxX >= x - pad && s.minX <= x + pad && s.maxZ >= z - pad && s.minZ <= z + pad;
                                 }),
                  out.end());
        Site s;
        s.type = StructureType::AncientCity;
        s.x = x, s.y = CITY_FLOOR + 1, s.z = z;
        const int r = static_cast<int>(CITY_BLEND);
        s.minX = x - r, s.maxX = x + r, s.minZ = z - r, s.maxZ = z + r;
        s.minY = CITY_FLOOR - 4, s.maxY = CITY_FLOOR + 4 * TEMPLE_TIERS + 8;
        s.hash = HashInts(m_seed, x, z, 0xC171);
        out.push_back(s);
    }

    // Street lamps stand on every other street crossing.
    template <class F> void ForLamps(const Site& s, F fn) const
    {
        for (int b = -3; b <= 3; ++b)
            for (int a = -3; a <= 3; ++a)
            {
                if (((a + b) & 1) != 0 || (std::abs(a) <= 1 && std::abs(b) <= 1)) continue;
                const int dx = a * 16 + 1, dz = b * 16 + 1;
                if (dx * dx + dz * dz > (CITY_R - 5) * (CITY_R - 5)) continue;
                fn(s.x + dx, s.z + dz);
            }
    }

    void DescribeLandmark(const Site& s, std::vector<StructureInfo>& out) const override
    {
        const int f = CITY_FLOOR;
        StructureInfo city = MakeInfo(m_seed, m_dim, s, kCityNames[s.hash % 4], Region::AncientCity);
        city.minX = s.x - static_cast<int>(CITY_R), city.maxX = s.x + static_cast<int>(CITY_R);
        city.minZ = s.z - static_cast<int>(CITY_R), city.maxZ = s.z + static_cast<int>(CITY_R);
        AddAnchor(city, "plaza", s.x, f + 1, s.z + 26);
        AddAnchor(city, "lore", s.x + 5, f + 1, s.z + 26, static_cast<int>(s.hash % 8));
        int n = 0;
        ForLamps(s, [&](int lx, int lz) { AddAnchor(city, ("light:" + std::to_string(n++)).c_str(), lx, f + 4, lz, LAMP_COLOR); });
        AddAnchor(city, "viewpoint", s.x, f + 4 * TEMPLE_TIERS + 1, s.z + 2);
        out.push_back(std::move(city));

        Site t = s;
        t.type = StructureType::Temple;
        t.minX = s.x - TEMPLE_HALF, t.maxX = s.x + TEMPLE_HALF, t.minZ = s.z - TEMPLE_HALF, t.maxZ = s.z + TEMPLE_HALF + 8;
        t.minY = f, t.maxY = f + 4 * TEMPLE_TIERS + 6;
        StructureInfo temple = MakeInfo(m_seed, m_dim, t, kTempleNames[(s.hash >> 4) % 4], Region::AncientCity);
        const int top = f + 4 * TEMPLE_TIERS;
        AddAnchor(temple, "light:0", s.x, top + 3, s.z, 0x60FFB0);
        for (int k = 0; k < 4; ++k)
            AddAnchor(temple, ("light:" + std::to_string(k + 1)).c_str(), s.x + ((k & 1) ? 13 : -13), f + 6,
                      s.z + ((k & 2) ? 13 : -13), 0x50E0A0);
        AddAnchor(temple, "lore", s.x, top + 1, s.z - 1, static_cast<int>((s.hash >> 8) % 8));
        AddAnchor(temple, "chest:0", s.x + 1, top + 1, s.z - 1);
        AddAnchor(temple, "viewpoint", s.x, top + 1, s.z + 3);
        out.push_back(std::move(temple));
    }

    void StampTemple(const Site& s, ChunkWriter& w) const
    {
        const int f = CITY_FLOOR;
        for (int z = std::max(w.z0, s.z - TEMPLE_HALF); z <= std::min(w.z0 + CHUNK_SIZE_Z - 1, s.z + TEMPLE_HALF + 8); ++z)
            for (int x = std::max(w.x0, s.x - TEMPLE_HALF - 1); x <= std::min(w.x0 + CHUNK_SIZE_X - 1, s.x + TEMPLE_HALF + 1); ++x)
            {
                const int dx = x - s.x, dz = z - s.z, ax = std::abs(dx), az = std::abs(dz);
                // the tiers
                for (int k = 0; k < TEMPLE_TIERS; ++k)
                {
                    const int half = TEMPLE_HALF - 3 * k;
                    if (ax > half || az > half) break;
                    const bool edge = ax == half || az == half;
                    for (int y = f + 1 + 4 * k; y <= f + 4 + 4 * k; ++y)
                    {
                        BlockId b = BlockId::AncientBrick;
                        if (edge && y == f + 2 + 4 * k && ((dx + dz) & 3) == 0) b = BlockId::RuneStone; // glowing glyph band
                        else if (edge && ax == half && az == half) b = BlockId::AncientPillar;
                        else if (y == f + 4 + 4 * k) b = BlockId::AncientTile;
                        else if ((HashInts(s.hash, x, y, z) % 7) == 0) b = BlockId::MossyStone;
                        w.Set(x, y, z, b);
                    }
                }
                // the grand stair on the +Z side, cut into the tiers
                if (ax <= 3 && dz >= 3 && dz <= 3 + 4 * TEMPLE_TIERS)
                {
                    const int stepTop = f + std::min(4 * TEMPLE_TIERS, 3 + 4 * TEMPLE_TIERS - dz + 1);
                    for (int y = f + 1; y <= f + 4 * TEMPLE_TIERS + 1; ++y)
                    {
                        if (ax == 3) // balustrades
                        {
                            if (y <= stepTop + 1) w.Set(x, y, z, y == stepTop + 1 ? BlockId::AncientPillar : BlockId::AncientBrick);
                            else if (y > stepTop + 1 && dz > TEMPLE_HALF) w.Set(x, y, z, BlockId::Air);
                            continue;
                        }
                        if (y < stepTop) w.Set(x, y, z, BlockId::AncientBrick);
                        else if (y == stepTop) w.Set(x, y, z, BlockId::AncientTile);
                        else if (dz <= TEMPLE_HALF || y <= stepTop + 4) w.Set(x, y, z, BlockId::Air);
                    }
                }
            }
        // the shrine on top: four pillars, a slab roof, a rune altar
        const int top = f + 4 * TEMPLE_TIERS;
        for (int dz = -3; dz <= 3; ++dz)
            for (int dx = -3; dx <= 3; ++dx)
            {
                const int x = s.x + dx, z = s.z + dz;
                if (std::abs(dx) == 2 && std::abs(dz) == 2)
                    for (int y = top + 1; y <= top + 4; ++y) w.Set(x, y, z, BlockId::AncientPillar);
                w.Set(x, top + 5, z, (dx == 0 && dz == 0) ? BlockId::RuneStone : BlockId::AncientBrick);
                if (std::abs(dx) == 3 || std::abs(dz) == 3) w.Set(x, top + 5, z, BlockId::AncientTile);
            }
        for (int y = top + 6; y <= top + 7; ++y)
            for (int dz = -1; dz <= 1; ++dz)
                for (int dx = -1; dx <= 1; ++dx)
                    if (y == top + 6 || (dx == 0 && dz == 0)) w.Set(s.x + dx, y, s.z + dz, y == top + 7 ? BlockId::RuneStone : BlockId::AncientBrick);
        w.Set(s.x, top + 1, s.z - 1, BlockId::RuneStone); // the altar
    }

    void StampLandmark(const Site& s, ChunkWriter& w) const override
    {
        const int f = CITY_FLOOR;
        const int R = static_cast<int>(CITY_R);
        for (int z = std::max(w.z0, s.z - R - 2); z <= std::min(w.z0 + CHUNK_SIZE_Z - 1, s.z + R + 2); ++z)
            for (int x = std::max(w.x0, s.x - R - 2); x <= std::min(w.x0 + CHUNK_SIZE_X - 1, s.x + R + 2); ++x)
            {
                const int dx = x - s.x, dz = z - s.z;
                const float d = std::sqrt(static_cast<float>(dx * dx + dz * dz));
                const uint32_t ch = HashInts(s.hash, x, z, 0x57);
                const float edgeN = m_nDetail.Simplex2(x * 0.08f, z * 0.08f) * 4.0f;
                if (d > CITY_R + edgeN) continue; // ragged city edge, swallowed by the jungle
                const bool overgrown = m_nDetail.Simplex2(x * 0.09f + 13.0f, z * 0.09f) > 0.3f + (CITY_R - d) * 0.012f;
                const int mx = Mod(dx, 16), mz = Mod(dz, 16);
                const bool street = mx < 3 || mz < 3;
                const int lotX = FloorDiv(dx, 16), lotZ = FloorDiv(dz, 16);
                const bool templeLot = (lotX == -1 || lotX == 0) && (lotZ == -1 || lotZ == 0);
                if (templeLot) continue;

                // ground
                w.Set(x, f - 1, z, BlockId::Stone);
                if (street)
                {
                    w.Set(x, f, z, overgrown || (ch % 9) == 0 ? BlockId::MossyStone : BlockId::AncientTile);
                    for (int y = f + 1; y <= f + 2; ++y)
                    {
                        const BlockInfo& bi = GetBlockInfo(w.Get(x, y, z));
                        if (!bi.solid && w.Get(x, y, z) != BlockId::Water && !(overgrown && (ch & 3) == 0)) w.Set(x, y, z, BlockId::Air);
                    }
                    // lamps at every other crossing
                    if (mx == 1 && mz == 1 && ((lotX + lotZ) & 1) == 0 && !(std::abs(lotX) <= 1 && std::abs(lotZ) <= 1) &&
                        dx * dx + dz * dz <= (CITY_R - 5) * (CITY_R - 5))
                    {
                        for (int y = f + 1; y <= f + 3; ++y) w.Set(x, y, z, BlockId::AncientPillar);
                        w.Set(x, f + 4, z, BlockId::RuneStone);
                    }
                    continue;
                }

                // lots: ruins, towers, gardens, plazas
                const uint32_t lh = HashInts(s.hash, lotX, lotZ, 0x107);
                const int ix = mx - 3, iz = mz - 3; // 0..12 inside the lot
                const float lotD = std::sqrt(static_cast<float>((lotX * 16 + 9) * (lotX * 16 + 9) + (lotZ * 16 + 9) * (lotZ * 16 + 9)));
                int kind = static_cast<int>(lh % 8);
                if (lotZ == 1 && (lotX == -1 || lotX == 0)) kind = 5; // the temple forecourt
                else if (lotD > CITY_R - 6.0f) kind = (kind < 4) ? 7 : 4; // outskirts: broken walls and gardens

                switch (kind)
                {
                case 0: case 1: case 2: case 3: // a ruined house
                {
                    const bool wall = (ix == 1 || ix == 11 || iz == 1 || iz == 11) && ix >= 1 && ix <= 11 && iz >= 1 && iz <= 11;
                    const bool inside = ix > 1 && ix < 11 && iz > 1 && iz < 11;
                    if (inside || wall) w.Set(x, f, z, (ch % 5) == 0 ? BlockId::MossyStone : BlockId::AncientTile);
                    const int H = 3 + static_cast<int>(lh % 4);
                    if (inside)
                        for (int y = f + 1; y <= f + H + 1; ++y) w.Set(x, y, z, BlockId::Air);
                    if (wall)
                    {
                        const int side = (lh >> 4) & 3; // the door faces a street
                        const bool door = ((side == 0 && ix == 1) || (side == 1 && ix == 11)) ? (iz == 5 || iz == 6)
                                          : ((side == 2 && iz == 1) || (side == 3 && iz == 11)) ? (ix == 5 || ix == 6) : false;
                        const int broken = (ch % 3 == 0) ? static_cast<int>((ch >> 4) % static_cast<uint32_t>(H)) : 0;
                        const bool corner = (ix == 1 || ix == 11) && (iz == 1 || iz == 11);
                        for (int y = f + 1; y <= f + H - broken; ++y)
                        {
                            if (door && y <= f + 3) continue;
                            const bool window = y == f + 2 && !corner && ((ix == 1 || ix == 11) ? (iz == 3 || iz == 9) : (ix == 3 || ix == 9));
                            if (window) continue;
                            w.Set(x, y, z, corner ? BlockId::AncientPillar
                                                  : ((HashInts(lh, x, y, z) % 5) == 0 ? BlockId::MossyStone : BlockId::AncientBrick));
                        }
                    }
                    break;
                }
                case 4: // an overgrown garden bed
                    if (ix >= 2 && ix <= 10 && iz >= 2 && iz <= 10)
                    {
                        const bool rim = ix == 2 || ix == 10 || iz == 2 || iz == 10;
                        w.Set(x, f, z, rim ? BlockId::AncientBrick : BlockId::JungleMoss);
                        if (!rim && w.Get(x, f + 1, z) == BlockId::Air && (ch & 3) == 0)
                            w.Set(x, f + 1, z, (ch >> 3) & 1 ? BlockId::GlowFlower : BlockId::Fern);
                    }
                    break;
                case 5: // a tiled plaza with a fountain
                {
                    w.Set(x, f, z, (ch % 11) == 0 ? BlockId::MossyStone : BlockId::AncientTile);
                    for (int y = f + 1; y <= f + 3; ++y) w.Set(x, y, z, BlockId::Air);
                    const int fx = ix - 6, fz = iz - 6;
                    if (std::abs(fx) <= 2 && std::abs(fz) <= 2)
                    {
                        if (std::abs(fx) == 2 || std::abs(fz) == 2) w.Set(x, f + 1, z, BlockId::AncientBrick);
                        else
                        {
                            w.Set(x, f - 1, z, BlockId::AncientBrick);
                            w.Set(x, f, z, BlockId::Water); // basin bounded by its rim: stable
                            if (fx == 0 && fz == 0)
                            {
                                w.Set(x, f, z, BlockId::AncientPillar);
                                w.Set(x, f + 1, z, BlockId::AncientPillar);
                                w.Set(x, f + 2, z, BlockId::RuneStone);
                            }
                        }
                    }
                    break;
                }
                case 6: // a broken watchtower
                {
                    const int tx = ix - 6, tz = iz - 6;
                    if (std::abs(tx) <= 2 && std::abs(tz) <= 2)
                    {
                        const int H = 8 + static_cast<int>((lh >> 8) % 9);
                        const bool shell = std::abs(tx) == 2 || std::abs(tz) == 2;
                        for (int y = f + 1; y <= f + H; ++y)
                        {
                            if (!shell) { w.Set(x, y, z, BlockId::Air); continue; }
                            if (y > f + H - 3 && (HashInts(lh, x, y, z) % 3) == 0) continue; // crumbling top
                            const bool slit = y % 4 == 0 && (tx == 0 || tz == 0);
                            if (tz == 2 && tx == 0 && y <= f + 3) continue; // doorway
                            w.Set(x, y, z, slit ? BlockId::Air : (y == f + H - 4 ? BlockId::RuneStone : BlockId::AncientBrick));
                        }
                        w.Set(x, f, z, BlockId::AncientTile);
                    }
                    break;
                }
                case 7: // tumbled wall stubs
                    if ((ix == 4 || iz == 8) && (ch % 4) != 0)
                    {
                        const int H = 1 + static_cast<int>((ch >> 5) % 3);
                        for (int y = f + 1; y <= f + H; ++y) w.Set(x, y, z, (ch >> 9) & 1 ? BlockId::MossyStone : BlockId::AncientBrick);
                    }
                    break;
                }
                // ivy and glow vines creep over the ruins
                if (overgrown && (ch % 3) == 0)
                    for (int y = f + 6; y > f + 1; --y)
                        if (w.Get(x, y, z) == BlockId::Air && GetBlockInfo(w.Get(x, y + 1, z)).opaque)
                        {
                            w.Set(x, y, z, (ch >> 7) & 1 ? BlockId::GlowVines : BlockId::Vines);
                            break;
                        }
            }
        StampTemple(s, w);
    }

    DungeonPalette DungeonBlocks() const override
    {
        DungeonPalette p;
        p.wall = BlockId::AncientBrick;
        p.wallAccent = BlockId::MossyStone;
        p.floor = BlockId::AncientTile;
        p.floorAccent = BlockId::RuneStone;
        p.pillar = BlockId::AncientPillar;
        p.light = BlockId::RuneStone;
        return p;
    }
    DungeonParams DungeonSettings() const override
    {
        DungeonParams p;
        p.trapKinds = {"darts", "spikes", "vines", "flood"};
        p.puzzleKinds = {"glyphs", "plates", "levers"};
        return p;
    }
    std::string DungeonName(uint32_t hash) const override { return kDungeonNames[hash % 4]; }
    Region Theme() const override { return Region::LostJungle; }
    const char* RiftName() const override { return "Overgrown Rift"; }
};
} // namespace layers

std::unique_ptr<ChunkGenerator> CreateJungleLayer(uint32_t seed) { return std::make_unique<layers::JungleLayer>(seed); }
