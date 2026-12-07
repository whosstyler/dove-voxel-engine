// Shared cavern terrain and sites of the underground layers (see CaveLayer.h).
#include "world/gen/layers/CaveLayer.h"

#include <algorithm>
#include <cmath>

namespace layers
{
namespace
{
constexpr int DX4[4] = {1, 0, -1, 0};
constexpr int DZ4[4] = {0, 1, 0, -1};
} // namespace

CaveLayer::CaveLayer(Dimension d, uint32_t seed, const CaveShape& shape)
    : LayerGenerator(d, seed), m_shape(shape), m_nFloor(seed ^ 0x1F00D5u + static_cast<uint32_t>(d)),
      m_nOpen(seed ^ 0x0BE11u + static_cast<uint32_t>(d) * 7u), m_nDetail(seed ^ 0xDE7A11u + static_cast<uint32_t>(d) * 13u),
      m_nWarp(seed ^ 0x3A4B5u + static_cast<uint32_t>(d) * 31u)
{
}

CaveColumn CaveLayer::Column(int x, int z) const
{
    const CaveShape& s = m_shape;
    const float fx = static_cast<float>(x), fz = static_cast<float>(z);
    float wx = fx, wz = fz;
    m_nWarp.Warp2(wx, wz, 28.0f, 1.0f / 110.0f, 2);
    const float open = SmoothStep(-0.3f, 0.25f, m_nOpen.Fbm2(wx * s.openFreq, wz * s.openFreq, 3) + s.openBias);
    const float base = s.floorBase + m_nFloor.Fbm2(fx * s.floorFreq, fz * s.floorFreq, 4) * s.floorAmp * 1.6f;
    const float mound = m_nDetail.Simplex2(fx * 0.13f + 31.7f, fz * 0.13f - 12.3f);
    const float floorY = base + std::pow(std::max(0.0f, mound - 0.45f) / 0.55f, 2.0f) * s.stalagmite;
    const float gap = open * s.gapMax - s.wallCut + m_nDetail.Simplex2(fx * 0.05f, fz * 0.05f) * 5.0f;
    const float drip = m_nDetail.Simplex2(fx * 0.11f - 7.1f, fz * 0.11f + 3.3f);
    const float spike = std::pow(std::max(0.0f, drip - 0.3f) / 0.7f, 1.6f) * s.stalactite;
    CaveColumn c;
    c.floor = std::clamp(static_cast<int>(std::floor(floorY)), 4, 200);
    c.ceil = std::min(static_cast<int>(std::floor(base + gap - spike)), 246);
    c.open = c.ceil - c.floor >= 3;
    AdjustColumn(x, z, c);
    if (!c.open) c.ceil = c.floor;
    return c;
}

float CaveLayer::PillarAt(int x, int z, float& radius) const
{
    const int P = m_shape.pillarCell;
    const int cx0 = FloorDiv(x, P), cz0 = FloorDiv(z, P);
    float best = 1e9f, bestScore = 1e9f;
    radius = 0.0f;
    for (int dz = -1; dz <= 1; ++dz)
        for (int dx = -1; dx <= 1; ++dx)
        {
            const uint32_t h = HashInts(m_seed ^ 0x9111A5u, cx0 + dx, cz0 + dz, static_cast<int>(m_dim));
            if (Hash01(h) >= m_shape.pillarChance) continue;
            const float px = static_cast<float>((cx0 + dx) * P + 4 + static_cast<int>((h >> 8) % static_cast<uint32_t>(P - 8)));
            const float pz = static_cast<float>((cz0 + dz) * P + 4 + static_cast<int>((h >> 18) % static_cast<uint32_t>(P - 8)));
            const float r = m_shape.pillarMinR + Hash01(Hash32(h)) * (m_shape.pillarMaxR - m_shape.pillarMinR);
            const float ddx = x + 0.5f - px, ddz = z + 0.5f - pz;
            const float d = std::sqrt(ddx * ddx + ddz * ddz);
            if (d - r < bestScore)
            {
                bestScore = d - r;
                best = d;
                radius = r;
            }
        }
    return best;
}

bool CaveLayer::OpenSpot(int x, int z, int minGap, int& floorY) const
{
    const CaveColumn c = Column(x, z);
    floorY = c.floor;
    if (!c.open || c.ceil - c.floor - 1 < minGap || c.floor < m_shape.fluidLevel) return false;
    float r = 0.0f;
    return PillarAt(x, z, r) > r * 1.2f + 4.0f;
}

void CaveLayer::StampFall(ChunkWriter& w, int x, int z, BlockId fluid) const
{
    if (!w.OverlapsXZ(x - 3, z - 3, x + 3, z + 3)) return;
    const CaveColumn c = Column(x, z);
    if (!c.open || c.ceil - c.floor < 18) return;
    const int L = m_shape.fluidLevel;
    const bool water = fluid == BlockId::Water;
    int pool = c.floor;
    const bool intoLake = c.floor < L;
    if (intoLake)
        pool = L;
    else
        for (int dz = -3; dz <= 3; ++dz)
            for (int dx = -3; dx <= 3; ++dx)
                if (dx * dx + dz * dz <= 10) pool = std::min(pool, Column(x + dx, z + dz).floor);
    if (pool >= c.ceil - 6) return;

    if (!intoLake) // a round basin; its rim is never lower than the water (pool = lowest floor around)
        for (int dz = -2; dz <= 2; ++dz)
            for (int dx = -2; dx <= 2; ++dx)
            {
                if (dx * dx + dz * dz > 5) continue;
                const int px = x + dx, pz = z + dz;
                if (!w.ContainsXZ(px, pz)) continue;
                const int top = Column(px, pz).floor;
                for (int y = pool + 1; y <= top; ++y) w.Set(px, y, pz, BlockId::Air);
                w.Set(px, pool, pz, fluid);
                w.Set(px, pool - 1, pz, fluid);
            }
    if (!w.ContainsXZ(x, z) && !w.OverlapsXZ(x - 1, z - 1, x + 1, z + 1)) return;
    // the spring: a source tucked into the ceiling, walled in so it can only fall
    for (int k = 0; k < 4; ++k)
        if (w.Get(x + DX4[k], c.ceil + 1, z + DZ4[k]) == BlockId::Air) w.Set(x + DX4[k], c.ceil + 1, z + DZ4[k], DeepRock());
    w.Set(x, c.ceil + 1, z, fluid);
    for (int y = c.ceil; y > pool; --y) w.Set(x, y, z, fluid, water ? MakeWaterMeta(0, true) : 0);
}

// ---------------------------------------------------------------------------------------------------------
void CaveLayer::GenerateTerrain(ChunkWriter& w, const std::vector<Site>& sites) const
{
    Chunk& ch = w.chunk;
    const BlockId deep = DeepRock();
    const int L = m_shape.fluidLevel;
    for (int lz = 0; lz < CHUNK_SIZE_Z; ++lz)
        for (int lx = 0; lx < CHUNK_SIZE_X; ++lx)
        {
            const int x = w.x0 + lx, z = w.z0 + lz;
            const CaveColumn c = Column(x, z);
            const uint32_t bh = HashInts(m_seed, x, z, 0xBED);

            // bulk rock between bedrock floor and ceiling (ragged bedrock edges)
            for (int y = 1; y < CHUNK_HEIGHT - 1; ++y) ch.blocks[ChunkIndex(lx, y, lz)] = deep;
            ch.Set(lx, 0, lz, BlockId::Bedrock);
            ch.Set(lx, CHUNK_HEIGHT - 1, lz, BlockId::Bedrock);
            for (int k = 1; k <= 3; ++k)
            {
                if ((bh >> k) & 1 && k < 3) ch.Set(lx, k, lz, BlockId::Bedrock);
                if ((bh >> (k + 8)) & 1 && k < 3) ch.Set(lx, CHUNK_HEIGHT - 1 - k, lz, BlockId::Bedrock);
            }

            // varied rock (ores, bands) only where it can be seen
            auto rockRange = [&](int y0, int y1) {
                for (int y = std::max(y0, 3); y <= std::min(y1, CHUNK_HEIGHT - 4); ++y) ch.Set(lx, y, lz, Rock(x, y, z));
            };
            if (!c.open)
            {
                rockRange(c.floor - 4, c.floor + 56);
                continue;
            }
            rockRange(c.floor - 6, c.floor);
            rockRange(c.ceil, c.ceil + 6);

            float pr = 0.0f;
            const float pd = SitesOverlap(sites, x, z, 3) ? 1e9f : PillarAt(x, z, pr);
            const float span = static_cast<float>(std::max(1, c.ceil - c.floor));
            for (int y = c.floor + 1; y < c.ceil; ++y)
            {
                if (pd < pr * 1.7f)
                {
                    const float t = (y - c.floor) / span - 0.5f;
                    if (pd < pr * (0.6f + 1.6f * t * t))
                    {
                        ch.Set(lx, y, lz, PillarBlock(x, y, z));
                        continue;
                    }
                }
                ch.Set(lx, y, lz, (y <= L) ? m_shape.fluid : BlockId::Air);
            }
            DecorateColumn(w, x, z, c);
        }
    PlaceFeatures(w, sites);
}

// ---------------------------------------------------------------------------------------------------------
DungeonLayout CaveLayer::DungeonFor(const Site& s) const
{
    return BuildDungeonLayout(s.hash, s.x, s.y, s.z, s.a, s.variant, DungeonSettings());
}

void CaveLayer::SitesInCell(int cellX, int cellZ, std::vector<Site>& out) const
{
    const size_t first = out.size();
    const bool home = cellX == 0 && cellZ == 0;

    // ---- rift: a hole through the floor plus an ascend platform 8 blocks away ----
    for (int t = 0; t < 24; ++t)
    {
        int x, z;
        if (home)
            x = 40 + (t % 5 - 2) * 11, z = 30 + (t / 5) * 11;
        else
            CellPoint(cellX, cellZ, 0x51F7u + t, 48, x, z);
        int fy = 0;
        if (!OpenSpot(x, z, 14, fy)) continue;
        bool placed = false;
        for (int k = 0; k < 4 && !placed; ++k)
        {
            const int ax = x + DX4[k] * 8, az = z + DZ4[k] * 8;
            int afy = 0;
            if (!OpenSpot(ax, az, 10, afy) || std::abs(afy - fy) > 6) continue;
            Site s;
            s.type = StructureType::Rift;
            s.x = x, s.y = fy + 1, s.z = z;
            s.a = ax, s.b = az, s.c = afy;
            s.minX = std::min(x, ax) - 7, s.maxX = std::max(x, ax) + 7;
            s.minZ = std::min(z, az) - 7, s.maxZ = std::max(z, az) + 7;
            s.minY = 0, s.maxY = std::max(fy, afy) + 8;
            s.hash = HashInts(m_seed, x, z, 0x41F7);
            out.push_back(s);
            placed = true;
        }
        if (placed) break;
    }

    // ---- dungeon: entrance on the cavern floor, rooms dug into the rock below ----
    const bool want = home || Hash01(HashInts(m_seed ^ 0xD0u, cellX, cellZ, static_cast<int>(m_dim))) < 0.35f;
    const DungeonParams params = DungeonSettings();
    for (int t = 0; want && t < 20; ++t)
    {
        int x, z;
        if (home)
            x = 22 + (t % 4) * 12, z = 100 + (t / 4) * 12;
        else
            CellPoint(cellX, cellZ, 0xD06Eu + t, 64, x, z);
        int fy = 0;
        if (!OpenSpot(x, z, 8, fy) || SitesOverlap(out, x, z, 24)) continue;
        const int ccx = cellX * SITE_CELL + SITE_CELL / 2 - x, ccz = cellZ * SITE_CELL + SITE_CELL / 2 - z;
        const int facing = home ? 1 : (std::abs(ccx) > std::abs(ccz) ? (ccx > 0 ? 0 : 2) : (ccz > 0 ? 1 : 3));
        const uint32_t hash = HashInts(m_seed, x, z, 0xD6E0);
        const int groundY = fy + 1;
        DungeonLayout lay = BuildDungeonLayout(hash, x, groundY, z, groundY - 18, facing, params);
        // keep the rooms under the cavern floor everywhere above them
        int minFloor = groundY;
        for (int sz = lay.bounds.minZ; sz <= lay.bounds.maxZ; sz += 8)
            for (int sx = lay.bounds.minX; sx <= lay.bounds.maxX; sx += 8)
            {
                const CaveColumn c = Column(sx, sz);
                if (c.open) minFloor = std::min(minFloor, c.floor);
            }
        const int top = lay.floorY + params.arenaHeight + 1;
        if (top > minFloor - 3)
        {
            const int floorY = std::max(4, std::min(minFloor - 4 - params.arenaHeight, groundY - 10));
            lay = BuildDungeonLayout(hash, x, groundY, z, floorY, facing, params);
        }
        bool clash = false;
        for (size_t i = first; i < out.size(); ++i)
            clash |= !(lay.bounds.maxX < out[i].minX - 4 || lay.bounds.minX > out[i].maxX + 4 ||
                       lay.bounds.maxZ < out[i].minZ - 4 || lay.bounds.minZ > out[i].maxZ + 4);
        if (clash) continue;
        Site s;
        s.type = StructureType::Dungeon;
        s.x = x, s.y = groundY, s.z = z;
        s.a = lay.floorY;
        s.variant = facing;
        s.hash = hash;
        s.minX = lay.bounds.minX, s.maxX = lay.bounds.maxX, s.minZ = lay.bounds.minZ, s.maxZ = lay.bounds.maxZ;
        s.minY = lay.bounds.minY, s.maxY = lay.bounds.maxY;
        out.push_back(s);
        break;
    }

    LandmarkSites(cellX, cellZ, out);
}

void CaveLayer::DescribeSite(const Site& s, std::vector<StructureInfo>& out) const
{
    switch (s.type)
    {
    case StructureType::Rift:
    {
        StructureInfo info = MakeInfo(m_seed, m_dim, s, RiftName(), Theme());
        AddAnchor(info, "rift", s.x, s.y, s.z, static_cast<int>(DimensionBelow(m_dim)));
        AddAnchor(info, "ascend", s.a, s.c + 1, s.b, static_cast<int>(DimensionAbove(m_dim)));
        out.push_back(std::move(info));
        break;
    }
    case StructureType::Dungeon: DescribeDungeon(DungeonFor(s), m_seed, m_dim, DungeonName(s.hash), Theme(), out); break;
    default: DescribeLandmark(s, out); break;
    }
}

void CaveLayer::StampSite(const Site& s, ChunkWriter& w) const
{
    switch (s.type)
    {
    case StructureType::Rift:
    {
        const BlockId rock = DeepRock();
        FlattenDisc(w, s.x, s.z, 6, s.y - 1, 3, 6, rock, rock);
        FlattenDisc(w, s.a, s.b, 3, s.c, 3, 7, rock, rock);
        StampRiftHole(w, s.x, s.y - 1, s.z, s.hash, rock);
        StampAscendPlatform(w, s.a, s.c, s.b, DungeonBlocks().wallAccent);
        break;
    }
    case StructureType::Dungeon: StampDungeon(DungeonFor(s), DungeonBlocks(), w.chunk); break;
    default: StampLandmark(s, w); break;
    }
}
} // namespace layers
