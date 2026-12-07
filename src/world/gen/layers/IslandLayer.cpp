// Floating-island terrain and island sites shared by the Dream and Sky layers (see IslandLayer.h).
#include "world/gen/layers/IslandLayer.h"

#include <algorithm>
#include <cmath>

namespace layers
{
namespace
{
constexpr int DX4[4] = {1, 0, -1, 0};
constexpr int DZ4[4] = {0, 1, 0, -1};
constexpr float DUNGEON_ISLAND_OFFSET = 14.0f; // a dungeon island is centred this far past its entrance

float SegmentDistance(float px, float pz, float ax, float az, float bx, float bz)
{
    const float vx = bx - ax, vz = bz - az;
    const float len2 = vx * vx + vz * vz;
    float t = len2 > 0.0f ? ((px - ax) * vx + (pz - az) * vz) / len2 : 0.0f;
    t = std::clamp(t, 0.0f, 1.0f);
    const float dx = px - (ax + vx * t), dz = pz - (az + vz * t);
    return std::sqrt(dx * dx + dz * dz);
}
} // namespace

IslandLayer::IslandLayer(Dimension d, uint32_t seed, const IslandShape& shape)
    : LayerGenerator(d, seed), m_shape(shape), m_nEdge(seed ^ 0xED6E5u + static_cast<uint32_t>(d)),
      m_nHill(seed ^ 0x4111Fu + static_cast<uint32_t>(d) * 5u)
{
}

float IslandLayer::SiteRadius(StructureType t) const
{
    switch (t)
    {
    case StructureType::Rift: return 13.0f;
    case StructureType::Dungeon: return 24.0f;
    default: return 22.0f;
    }
}

DungeonParams IslandLayer::DungeonSettings() const
{
    DungeonParams p;
    p.gridLength = 3, p.gridWidth = 2, p.cellSize = 18;
    return p;
}

// ---------------------------------------------------------------------------------------------------------
bool IslandLayer::GridIsland(int cellX, int cellZ, Island& out) const
{
    const float C = static_cast<float>(m_shape.cell);
    const uint32_t h = HashInts(m_seed ^ 0x15A1u, cellX, cellZ, static_cast<int>(m_dim));
    out.hash = Hash32(h);
    out.site = false;
    if (cellX == 0 && cellZ == 0) // the arrival island
    {
        out.x = 0.0f, out.z = 0.0f;
        out.radius = 22.0f;
        out.top = m_shape.homeTop;
        out.depth = out.radius * m_shape.depthScale;
        out.hill = m_shape.hill * 0.6f;
        return true;
    }
    if (Hash01(h) >= m_shape.density) return false;
    const float u1 = Hash01(Hash32(h + 1)), u2 = Hash01(Hash32(h + 2)), u3 = Hash01(Hash32(h + 3)), u4 = Hash01(Hash32(h + 4));
    out.x = cellX * C + C * (0.2f + 0.6f * u1);
    out.z = cellZ * C + C * (0.2f + 0.6f * u2);
    out.radius = m_shape.minR + (m_shape.maxR - m_shape.minR) * std::pow(u3, 1.5f);
    out.top = m_shape.minTop + static_cast<int>(Hash32(h + 5) % static_cast<uint32_t>(m_shape.maxTop - m_shape.minTop + 1));
    out.depth = out.radius * m_shape.depthScale * (0.8f + 0.4f * u4);
    out.hill = m_shape.hill * (0.5f + u4);
    return true;
}

Island IslandLayer::SiteIsland(const Site& s) const
{
    Island is;
    is.x = static_cast<float>(s.x), is.z = static_cast<float>(s.z);
    if (s.type == StructureType::Dungeon)
    {
        is.x += DX4[s.variant & 3] * DUNGEON_ISLAND_OFFSET;
        is.z += DZ4[s.variant & 3] * DUNGEON_ISLAND_OFFSET;
    }
    is.radius = SiteRadius(s.type);
    is.top = s.c;
    is.depth = s.type == StructureType::Dungeon ? 30.0f : is.radius * 1.2f;
    is.hill = 0.0f;
    is.hash = s.hash;
    is.site = true;
    return is;
}

bool IslandLayer::NearBridge(const std::vector<Site>& sites, float x, float z, float pad) const
{
    for (const Site& b : sites)
        if (b.type == BRIDGE && SegmentDistance(x, z, static_cast<float>(b.x), static_cast<float>(b.z), static_cast<float>(b.a),
                                                static_cast<float>(b.b)) < pad)
            return true;
    return false;
}

bool IslandLayer::Blocked(const std::vector<Site>& sites, int x, int z, int pad) const
{
    for (const Site& s : sites)
    {
        if (s.type == BRIDGE) continue;
        if (s.type == StructureType::Dungeon && x >= s.minX - pad && x <= s.maxX + pad && z >= s.minZ - pad && z <= s.maxZ + pad)
            return true;
        const Island is = SiteIsland(s);
        const float dx = x + 0.5f - is.x, dz = z + 0.5f - is.z;
        if (dx * dx + dz * dz < (is.radius + pad) * (is.radius + pad)) return true;
    }
    return NearBridge(sites, x + 0.5f, z + 0.5f, 3.0f + pad);
}

void IslandLayer::IslandsNear(int minX, int minZ, int maxX, int maxZ, const std::vector<Site>& sites, std::vector<Island>& out) const
{
    const int pad = static_cast<int>(m_shape.maxR * 1.35f) + 2;
    const int C = m_shape.cell;
    const int c0x = FloorDiv(minX - pad, C), c1x = FloorDiv(maxX + pad, C);
    const int c0z = FloorDiv(minZ - pad, C), c1z = FloorDiv(maxZ + pad, C);
    auto touches = [&](const Island& is) {
        const float r = is.radius * 1.35f + 1.0f;
        return is.x + r >= minX && is.x - r <= maxX + 1 && is.z + r >= minZ && is.z - r <= maxZ + 1;
    };
    for (int cz = c0z; cz <= c1z; ++cz)
        for (int cx = c0x; cx <= c1x; ++cx)
        {
            Island is;
            if (!GridIsland(cx, cz, is) || !touches(is)) continue;
            bool clash = false;
            if (cx != 0 || cz != 0) // the arrival island always stays
            {
                // drop a grid island that would collide with a site island or sit across a bridge
                for (const Site& s : sites)
                {
                    if (s.type == BRIDGE) continue;
                    const Island si = SiteIsland(s);
                    const float dx = si.x - is.x, dz = si.z - is.z, r = si.radius * 1.3f + is.radius * 1.3f + 6.0f;
                    clash |= dx * dx + dz * dz < r * r;
                    if (s.type == StructureType::Dungeon)
                        clash |= is.x + is.radius * 1.3f >= s.minX && is.x - is.radius * 1.3f <= s.maxX &&
                                 is.z + is.radius * 1.3f >= s.minZ && is.z - is.radius * 1.3f <= s.maxZ;
                }
                clash = clash || NearBridge(sites, is.x, is.z, is.radius * 1.3f + 5.0f);
            }
            if (!clash) out.push_back(is);
        }
    for (const Site& s : sites)
    {
        if (s.type == BRIDGE) continue;
        const Island si = SiteIsland(s);
        if (touches(si)) out.push_back(si);
    }
}

bool IslandLayer::Span(const Island& is, int x, int z, int& bottom, int& top, float& s) const
{
    const float dx = x + 0.5f - is.x, dz = z + 0.5f - is.z;
    const float reach = is.radius * 1.3f;
    if (std::fabs(dx) > reach || std::fabs(dz) > reach) return false;
    const float d = std::sqrt(dx * dx + dz * dz) / is.radius;
    float n = m_nEdge.Simplex2(x * 0.055f, z * 0.055f) * 0.17f + m_nEdge.Simplex2(x * 0.16f + 7.1f, z * 0.16f - 3.3f) * 0.06f;
    if (is.site) n *= 0.4f;
    const float dn = d + n;
    if (dn >= 1.0f) return false;
    s = 1.0f - dn;
    if (is.site)
        top = is.top;
    else
    {
        const float hn = 0.5f + 0.5f * m_nHill.Simplex2(x * 0.05f + (is.hash % 1000) * 0.37f, z * 0.05f);
        top = is.top + static_cast<int>(std::floor(is.hill * std::min(1.0f, s * 1.6f) * hn + 0.5f));
        if (s < 0.1f) top -= 1; // the rim droops
    }
    float under = is.depth * std::pow(s, 0.6f) * (0.75f + 0.3f * (0.5f + 0.5f * m_nHill.Simplex2(x * 0.09f + 50.0f, z * 0.09f))) + 1.0f;
    const uint32_t h = HashInts(is.hash, x, z);
    if (s > 0.2f && Hash01(h) < 0.05f) under += 2.0f + static_cast<float>((h >> 8) % 5); // dangling rock teeth
    bottom = std::max(m_shape.minBottom, is.top - static_cast<int>(under));
    bottom = std::min(bottom, top);
    return true;
}

bool IslandLayer::SurfaceAt(const std::vector<Island>& islands, int x, int z, int& top, float& s, const Island** which) const
{
    bool any = false;
    for (const Island& is : islands)
    {
        int b = 0, t = 0;
        float ss = 0.0f;
        if (!Span(is, x, z, b, t, ss)) continue;
        if (!any || t > top)
        {
            top = t, s = ss, any = true;
            if (which) *which = &is;
        }
    }
    return any;
}

void IslandLayer::StampEdgeFall(ChunkWriter& w, const Island& is, float angle, int length) const
{
    const float ca = std::cos(angle), sa = std::sin(angle);
    if (!w.OverlapsXZ(static_cast<int>(is.x - is.radius * 1.4f), static_cast<int>(is.z - is.radius * 1.4f),
                      static_cast<int>(is.x + is.radius * 1.4f), static_cast<int>(is.z + is.radius * 1.4f)))
        return;
    int ix = 0, iz = 0, itop = 0, ox = 0, oz = 0;
    bool inside = false, found = false;
    for (float r = 0.0f; r < is.radius * 1.4f; r += 0.5f)
    {
        const int px = static_cast<int>(std::floor(is.x + ca * r)), pz = static_cast<int>(std::floor(is.z + sa * r));
        int b = 0, t = 0;
        float s = 0.0f;
        if (Span(is, px, pz, b, t, s))
        {
            ix = px, iz = pz, itop = t, inside = true;
            continue;
        }
        if (inside && (px != ix || pz != iz))
        {
            ox = px, oz = pz, found = true;
            break;
        }
    }
    if (!found || (ox != ix && oz != iz)) return; // the spill must leave through a face, not a corner
    // a short brook feeding the rim, then the falling sheet
    w.Set(ix, itop, iz, BlockId::Water);
    w.Set(ix, itop - 1, iz, BlockId::Water);
    for (int y = itop; y > std::max(1, itop - length); --y)
    {
        if (w.ContainsXZ(ox, oz) && w.Get(ox, y, oz) != BlockId::Air) break;
        w.Set(ox, y, oz, BlockId::Water, MakeWaterMeta(0, true));
    }
}

void IslandLayer::StampBridge(ChunkWriter& w, const Site& b, const std::vector<Island>& islands) const
{
    const int minX = std::min(b.x, b.a) - 4, maxX = std::max(b.x, b.a) + 4;
    const int minZ = std::min(b.z, b.b) - 4, maxZ = std::max(b.z, b.b) + 4;
    if (!w.OverlapsXZ(minX, minZ, maxX, maxZ)) return;
    const float ax = b.x + 0.5f, az = b.z + 0.5f, bx = b.a + 0.5f, bz = b.b + 0.5f;
    const float len = std::sqrt((bx - ax) * (bx - ax) + (bz - az) * (bz - az));
    if (len < 1.0f) return;
    const float ux = (bx - ax) / len, uz = (bz - az) / len; // along
    const float px = -uz, pz = ux;                         // across
    const int half = std::max(1, b.variant / 2);
    const int steps = static_cast<int>(len * 2.0f);
    for (int i = 0; i <= steps; ++i)
    {
        const float t = static_cast<float>(i) / steps;
        const float cx = ax + (bx - ax) * t, cz = az + (bz - az) * t;
        // the deck dips gently in the middle like a hanging walkway
        const int y = static_cast<int>(std::lround(b.y + (b.c - b.y) * t - std::sin(t * 3.14159265f) * std::min(4.0f, len * 0.03f)));
        int top = 0;
        float s = 0.0f;
        if (SurfaceAt(islands, static_cast<int>(std::floor(cx)), static_cast<int>(std::floor(cz)), top, s) && top >= y - 2)
            continue; // on solid ground
        const float along = t * len;
        for (int k = -half - 1; k <= half + 1; ++k)
        {
            const int x = static_cast<int>(std::floor(cx + px * k)), z = static_cast<int>(std::floor(cz + pz * k));
            if (!w.ContainsXZ(x, z)) continue;
            if (std::abs(k) <= half)
            {
                w.SetIfAir(x, y, z, BridgeDeck());
                for (int yy = y + 1; yy <= y + 3; ++yy)
                    if (w.Get(x, yy, z) == BridgeRail()) w.Set(x, yy, z, BlockId::Air); // never a rail across the deck
                continue;
            }
            w.SetIfAir(x, y, z, BridgeDeck());
            const bool post = std::fmod(along, 6.0f) < 0.5f;
            if (w.Get(x, y + 1, z) == BlockId::Air) w.Set(x, y + 1, z, BridgeRail());
            if (post)
            {
                w.SetIfAir(x, y + 2, z, BridgeRail());
                if (std::fmod(along, 18.0f) < 0.5f) w.SetIfAir(x, y + 3, z, BridgeLamp());
            }
        }
    }
}

// ---------------------------------------------------------------------------------------------------------
void IslandLayer::GenerateTerrain(ChunkWriter& w, const std::vector<Site>& sites) const
{
    std::vector<Island> islands;
    IslandsNear(w.x0 - 12, w.z0 - 12, w.x0 + CHUNK_SIZE_X + 11, w.z0 + CHUNK_SIZE_Z + 11, sites, islands);
    for (int lz = 0; lz < CHUNK_SIZE_Z; ++lz)
        for (int lx = 0; lx < CHUNK_SIZE_X; ++lx)
        {
            const int x = w.x0 + lx, z = w.z0 + lz;
            for (const Island& is : islands)
            {
                int bottom = 0, top = 0;
                float s = 0.0f;
                if (Span(is, x, z, bottom, top, s)) FillColumn(w, x, z, bottom, top, s, is);
            }
        }
    for (const Site& s : sites)
        if (s.type == BRIDGE) StampBridge(w, s, islands);
    PlaceFeatures(w, islands, sites);
}

Site IslandLayer::MakeSite(StructureType t, int x, int z, int top, uint32_t hash, int facing) const
{
    Site s;
    s.type = t;
    s.x = x, s.z = z, s.y = top + 1, s.c = top;
    s.hash = hash;
    s.variant = facing;
    const Island is = SiteIsland(s);
    const float r = is.radius * 1.3f + 1.0f;
    s.minX = static_cast<int>(std::floor(is.x - r)), s.maxX = static_cast<int>(std::ceil(is.x + r));
    s.minZ = static_cast<int>(std::floor(is.z - r)), s.maxZ = static_cast<int>(std::ceil(is.z + r));
    s.minY = std::max(0, top - static_cast<int>(is.depth) - 8), s.maxY = std::min(CHUNK_HEIGHT - 1, top + 40);
    if (t == StructureType::Dungeon)
    {
        s.a = std::max(m_shape.minBottom + 2, top + 1 - 20);
        const DungeonLayout lay = DungeonFor(s);
        s.minX = std::min(s.minX, lay.bounds.minX), s.maxX = std::max(s.maxX, lay.bounds.maxX);
        s.minZ = std::min(s.minZ, lay.bounds.minZ), s.maxZ = std::max(s.maxZ, lay.bounds.maxZ);
        s.minY = std::min(s.minY, lay.bounds.minY), s.maxY = std::max(s.maxY, lay.bounds.maxY);
    }
    return s;
}

DungeonLayout IslandLayer::DungeonFor(const Site& s) const
{
    return BuildDungeonLayout(s.hash, s.x, s.y, s.z, s.a, s.variant, DungeonSettings());
}

void IslandLayer::SitesInCell(int cellX, int cellZ, std::vector<Site>& out) const
{
    const StructureType kinds[3] = {StructureType::Rift, StructureType::Dungeon, LandmarkType()};
    if (cellX == 0 && cellZ == 0)
    {
        const HomePlan p = Home();
        const Site home[3] = {MakeSite(kinds[0], p.riftX, p.riftZ, p.riftTop, HashInts(m_seed, p.riftX, p.riftZ, 0x41F7), 0),
                              MakeSite(kinds[1], p.dungeonX, p.dungeonZ, p.dungeonTop, HashInts(m_seed, p.dungeonX, p.dungeonZ, 0xD6E0), 1),
                              MakeSite(kinds[2], p.landmarkX, p.landmarkZ, p.landmarkTop, HashInts(m_seed, p.landmarkX, p.landmarkZ, 0x1A4D), 0)};
        for (const Site& s : home)
        {
            out.push_back(s);
            // a bridge from the arrival island to the site's island
            const Island is = SiteIsland(s);
            Site b;
            b.type = BRIDGE;
            b.x = 0, b.z = 0, b.y = m_shape.homeTop;
            b.a = static_cast<int>(is.x), b.b = static_cast<int>(is.z), b.c = s.c;
            b.variant = 3;
            b.minX = std::min(b.x, b.a) - 4, b.maxX = std::max(b.x, b.a) + 4;
            b.minZ = std::min(b.z, b.b) - 4, b.maxZ = std::max(b.z, b.b) + 4;
            b.minY = std::min(b.y, b.c) - 6, b.maxY = std::max(b.y, b.c) + 4;
            b.hash = HashInts(m_seed, b.a, b.b, 0xB41D);
            out.push_back(b);
        }
        return;
    }
    const float chance[3] = {0.5f, 0.3f, 0.4f};
    const size_t first = out.size();
    for (int k = 0; k < 3; ++k)
    {
        if (Hash01(HashInts(m_seed ^ (0x5170u + k), cellX, cellZ, static_cast<int>(m_dim))) >= chance[k]) continue;
        for (int t = 0; t < 10; ++t)
        {
            int x = 0, z = 0;
            CellPoint(cellX, cellZ, 0x5171u + k * 131 + t, 60, x, z);
            bool clear = true;
            for (size_t i = first; i < out.size(); ++i)
            {
                const long long dx = out[i].x - x, dz = out[i].z - z;
                clear &= dx * dx + dz * dz > 95 * 95;
            }
            if (!clear) continue;
            const uint32_t h = HashInts(m_seed, x, z, 0x5172 + k);
            const int top = m_shape.minTop + 4 + static_cast<int>(h % static_cast<uint32_t>(std::max(1, m_shape.maxTop - m_shape.minTop - 8)));
            out.push_back(MakeSite(kinds[k], x, z, top, h, static_cast<int>((h >> 8) & 3)));
            break;
        }
    }
}

void IslandLayer::DescribeSite(const Site& s, std::vector<StructureInfo>& out) const
{
    if (s.type == BRIDGE) return;
    if (s.type == StructureType::Rift) DescribeRift(s, out);
    else if (s.type == StructureType::Dungeon) DescribeDungeon(DungeonFor(s), m_seed, m_dim, DungeonName(s.hash), Theme(), out);
    else DescribeLandmark(s, out);
}

void IslandLayer::StampSite(const Site& s, ChunkWriter& w) const
{
    if (s.type == BRIDGE) return; // bridges are part of the terrain pass (they need the island list)
    if (s.type == StructureType::Rift) StampRift(s, w);
    else if (s.type == StructureType::Dungeon) StampDungeon(DungeonFor(s), DungeonBlocks(), w.chunk);
    else StampLandmark(s, w);
}
} // namespace layers
