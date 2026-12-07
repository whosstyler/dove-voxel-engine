// Site bookkeeping, generation driver, arrival search and shared stamps of the layer dimensions.
#include "world/gen/layers/LayerCommon.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <memory>

namespace layers
{
uint32_t StructureIdFor(uint32_t seed, Dimension d, StructureType t, int x, int z)
{
    return HashInts(seed ^ (static_cast<uint32_t>(d) * 0x9E3779B1u), static_cast<int>(t), x, z);
}

StructureInfo MakeInfo(uint32_t seed, Dimension d, const Site& s, const std::string& name, Region theme)
{
    StructureInfo info;
    info.type = s.type;
    info.id = StructureIdFor(seed, d, s.type, s.x, s.z);
    info.name = name;
    info.theme = theme;
    info.x = s.x, info.y = s.y, info.z = s.z;
    info.minX = s.minX, info.minY = s.minY, info.minZ = s.minZ;
    info.maxX = s.maxX, info.maxY = s.maxY, info.maxZ = s.maxZ;
    return info;
}

void AddAnchor(StructureInfo& info, const char* name, int x, int y, int z, int param)
{
    info.anchors.push_back(StructureAnchor{name, x, y, z, param});
}

// ---------------------------------------------------------------------------------------------------------
void LayerGenerator::CollectSites(int minX, int minZ, int maxX, int maxZ, std::vector<Site>& out) const
{
    const int c0x = FloorDiv(minX - MAX_SITE_EXTENT, SITE_CELL), c1x = FloorDiv(maxX + MAX_SITE_EXTENT, SITE_CELL);
    const int c0z = FloorDiv(minZ - MAX_SITE_EXTENT, SITE_CELL), c1z = FloorDiv(maxZ + MAX_SITE_EXTENT, SITE_CELL);
    for (int cz = c0z; cz <= c1z; ++cz)
        for (int cx = c0x; cx <= c1x; ++cx) SitesInCell(cx, cz, out);
}

bool LayerGenerator::NearestSite(StructureType type, int x, int z, int radius, Site& out) const
{
    std::vector<Site> sites;
    const int c0x = FloorDiv(x - radius, SITE_CELL), c1x = FloorDiv(x + radius, SITE_CELL);
    const int c0z = FloorDiv(z - radius, SITE_CELL), c1z = FloorDiv(z + radius, SITE_CELL);
    for (int cz = c0z; cz <= c1z; ++cz)
        for (int cx = c0x; cx <= c1x; ++cx) SitesInCell(cx, cz, sites);
    long long best = LLONG_MAX;
    for (const Site& s : sites)
    {
        if (s.type != type) continue;
        long long dx = s.x - x, dz = s.z - z, d = dx * dx + dz * dz;
        if (d < best) best = d, out = s;
    }
    return best != LLONG_MAX;
}

void LayerGenerator::CellPoint(int cellX, int cellZ, uint32_t salt, int margin, int& x, int& z) const
{
    uint32_t h = HashInts(m_seed ^ salt, cellX, cellZ, static_cast<int>(m_dim));
    const int span = SITE_CELL - 2 * margin;
    x = cellX * SITE_CELL + margin + static_cast<int>(h % static_cast<uint32_t>(span));
    z = cellZ * SITE_CELL + margin + static_cast<int>((h >> 12) % static_cast<uint32_t>(span));
}

bool LayerGenerator::SitesOverlap(const std::vector<Site>& sites, int x, int z, int pad) const
{
    for (const Site& s : sites)
        if (x >= s.minX - pad && x <= s.maxX + pad && z >= s.minZ - pad && z <= s.maxZ + pad) return true;
    return false;
}

void LayerGenerator::Prism(ChunkWriter& w, float bx, float by, float bz, float dx, float dy, float dz, float length, float radius,
                           float tipRadius, BlockId id, bool intoRock) const
{
    const float ex = bx + dx * length, ey = by + dy * length, ez = bz + dz * length;
    const float pad = std::max(radius, tipRadius) + 1.0f;
    const int x0 = std::max(static_cast<int>(std::floor(std::min(bx, ex) - pad)), w.x0);
    const int x1 = std::min(static_cast<int>(std::floor(std::max(bx, ex) + pad)), w.x0 + CHUNK_SIZE_X - 1);
    const int z0 = std::max(static_cast<int>(std::floor(std::min(bz, ez) - pad)), w.z0);
    const int z1 = std::min(static_cast<int>(std::floor(std::max(bz, ez) + pad)), w.z0 + CHUNK_SIZE_Z - 1);
    const int y0 = std::max(static_cast<int>(std::floor(std::min(by, ey) - pad)), 1);
    const int y1 = std::min(static_cast<int>(std::floor(std::max(by, ey) + pad)), CHUNK_HEIGHT - 2);
    if (x0 > x1 || z0 > z1) return;
    for (int y = y0; y <= y1; ++y)
        for (int z = z0; z <= z1; ++z)
            for (int x = x0; x <= x1; ++x)
            {
                const float px = x + 0.5f - bx, py = y + 0.5f - by, pz = z + 0.5f - bz;
                const float t = (px * dx + py * dy + pz * dz) / length;
                if (t < 0.0f || t > 1.0f) continue;
                const float ax = px - dx * t * length, ay = py - dy * t * length, az = pz - dz * t * length;
                const float r = radius + (tipRadius - radius) * t;
                if (ax * ax + ay * ay + az * az > r * r) continue;
                const BlockId cur = w.Get(x, y, z);
                if (cur == BlockId::Water || cur == BlockId::Lava || cur == BlockId::Bedrock) continue;
                if (cur == BlockId::Air || intoRock) w.Set(x, y, z, id);
            }
}

void LayerGenerator::Generate(Chunk& chunk) const
{
    chunk.blocks.fill(BlockId::Air);
    chunk.meta.fill(0);
    ChunkWriter w(chunk);
    std::vector<Site> all, near;
    CollectSites(w.x0, w.z0, w.x0 + CHUNK_SIZE_X - 1, w.z0 + CHUNK_SIZE_Z - 1, all);
    for (const Site& s : all)
        if (w.OverlapsXZ(s.minX - 24, s.minZ - 24, s.maxX + 24, s.maxZ + 24)) near.push_back(s);
    GenerateTerrain(w, near);
    for (const Site& s : near)
        if (w.OverlapsXZ(s.minX, s.minZ, s.maxX, s.maxZ)) StampSite(s, w);
}

void LayerGenerator::FindStructures(int minX, int minZ, int maxX, int maxZ, std::vector<StructureInfo>& out) const
{
    std::vector<Site> sites;
    CollectSites(minX, minZ, maxX, maxZ, sites);
    std::vector<StructureInfo> infos;
    for (const Site& s : sites)
    {
        if (s.maxX < minX || s.minX > maxX || s.maxZ < minZ || s.minZ > maxZ) continue;
        infos.clear();
        DescribeSite(s, infos);
        for (auto& info : infos)
            if (!(info.maxX < minX || info.minX > maxX || info.maxZ < minZ || info.minZ > maxZ)) out.push_back(std::move(info));
    }
}

void LayerGenerator::ArrivalTarget(int x, int z, bool fromAbove, int& tx, int& tz) const
{
    tx = x, tz = z;
    Site rift;
    if (!fromAbove && NearestSite(StructureType::Rift, x, z, 2 * SITE_CELL, rift))
    {
        // between the hole and the ascend platform: as if the traveller had just climbed out of the rift
        tx = (rift.x + rift.a) / 2;
        tz = (rift.z + rift.b) / 2;
    }
}

// Generates chunks in rings around the target and picks the closest column with a safe, dry floor under open
// headroom (the topmost cavern / island surface, never inside a dungeon).
Vec3 LayerGenerator::FindArrival(int x, int z, bool fromAbove) const
{
    int tx = x, tz = z;
    ArrivalTarget(x, z, fromAbove, tx, tz);
    std::vector<Site> sites, dungeons;
    CollectSites(tx - 96, tz - 96, tx + 96, tz + 96, sites);
    for (const Site& s : sites)
        if (s.type == StructureType::Dungeon) dungeons.push_back(s);

    auto chunk = std::make_unique<Chunk>();
    auto safeFloor = [](BlockId id) {
        const BlockInfo& b = GetBlockInfo(id);
        return b.solid && b.render == RenderType::Opaque && id != BlockId::Lava;
    };
    auto passable = [](BlockId id) {
        const BlockInfo& b = GetBlockInfo(id);
        return !b.solid && id != BlockId::Water;
    };
    const ChunkCoord c0 = ChunkCoordFromBlock(tx, tz);
    for (int ring = 0; ring <= 5; ++ring)
    {
        long long best = LLONG_MAX;
        Vec3 bestPos;
        for (int dz = -ring; dz <= ring; ++dz)
            for (int dx = -ring; dx <= ring; ++dx)
            {
                if (std::max(std::abs(dx), std::abs(dz)) != ring) continue;
                chunk->coord = {c0.x + dx, c0.z + dz};
                Generate(*chunk);
                for (int lz = 2; lz < CHUNK_SIZE_Z - 2; ++lz)
                    for (int lx = 2; lx < CHUNK_SIZE_X - 2; ++lx)
                    {
                        const int wx = chunk->WorldX() + lx, wz = chunk->WorldZ() + lz;
                        if (SitesOverlap(dungeons, wx, wz, 2)) continue;
                        int run = 0;
                        int floorY = -1;
                        for (int y = CHUNK_HEIGHT - 2; y >= 1; --y)
                        {
                            BlockId id = chunk->Get(lx, y, lz);
                            if (passable(id))
                            {
                                ++run;
                                continue;
                            }
                            if (run >= 8) floorY = y; // topmost floor under real headroom
                            if (run >= 8 || id == BlockId::Water || id == BlockId::Lava) break;
                            run = 0;
                        }
                        if (floorY < 0 || !safeFloor(chunk->Get(lx, floorY, lz))) continue;
                        // a 5x5 patch of the same solid ground with room to stand (not a crevice, a ledge or a hole)
                        bool roomy = true;
                        for (int dz = -2; dz <= 2 && roomy; ++dz)
                            for (int dx = -2; dx <= 2 && roomy; ++dx)
                            {
                                roomy = safeFloor(chunk->Get(lx + dx, floorY, lz + dz));
                                for (int y = floorY + 1; y <= floorY + 3 && roomy; ++y) roomy = passable(chunk->Get(lx + dx, y, lz + dz));
                            }
                        if (!roomy) continue;
                        long long ddx = wx - tx, ddz = wz - tz, d = ddx * ddx + ddz * ddz;
                        if (d < best)
                        {
                            best = d;
                            bestPos = Vec3(wx + 0.5f, static_cast<float>(floorY + 1), wz + 0.5f);
                        }
                    }
            }
        if (best != LLONG_MAX) return bestPos;
    }
    return Vec3(tx + 0.5f, 200.0f, tz + 0.5f);
}

// ---------------------------------------------------------------------------------------------------------
void StampRiftHole(ChunkWriter& w, int x, int floorY, int z, uint32_t hash, BlockId rock, bool liningOnlySolid)
{
    if (!w.OverlapsXZ(x - 6, z - 6, x + 6, z + 6)) return;
    for (int dz = -6; dz <= 6; ++dz)
        for (int dx = -6; dx <= 6; ++dx)
        {
            const int wx = x + dx, wz = z + dz;
            if (!w.ContainsXZ(wx, wz)) continue;
            const float jag = (Hash01(HashInts(hash, wx, wz, 1)) - 0.5f) * 0.8f;
            const float d = std::sqrt(static_cast<float>(dx * dx + dz * dz)) + jag;
            if (d < 2.6f)
            {
                for (int y = 0; y <= floorY + 4; ++y) w.Set(wx, y, wz, BlockId::Air); // straight through the bedrock
            }
            else if (d < 3.7f)
            {
                // the shaft wall: glowing fissures all the way down so the fall is lit
                for (int y = 1; y <= floorY; ++y)
                {
                    if (liningOnlySolid && y < floorY && w.Get(wx, y, wz) == BlockId::Air) continue;
                    const bool streak = Hash01(HashInts(hash, wx, y / 3, wz)) < 0.35f;
                    w.Set(wx, y, wz, streak || y == floorY ? BlockId::RiftStone : rock);
                }
            }
            else if (d < 5.2f && Hash01(HashInts(hash, wx, wz, 2)) < 0.55f)
                w.Set(wx, floorY, wz, BlockId::RiftStone);
        }
    // a crown of jagged shards around the rim
    for (int k = 0; k < 6; ++k)
    {
        const float a = (k + Hash01(HashInts(hash, k, 3))) * (6.2831853f / 6.0f);
        const int sx = x + static_cast<int>(std::lround(std::cos(a) * 4.6f));
        const int sz = z + static_cast<int>(std::lround(std::sin(a) * 4.6f));
        const int h = 1 + static_cast<int>(HashInts(hash, k, 4) % 4);
        for (int y = floorY + 1; y <= floorY + h; ++y) w.Set(sx, y, sz, BlockId::RiftStone);
    }
}

void StampAscendPlatform(ChunkWriter& w, int x, int floorY, int z, BlockId trim)
{
    if (!w.OverlapsXZ(x - 3, z - 3, x + 3, z + 3)) return;
    for (int dz = -2; dz <= 2; ++dz)
        for (int dx = -2; dx <= 2; ++dx)
        {
            const int wx = x + dx, wz = z + dz;
            const bool inner = std::abs(dx) <= 1 && std::abs(dz) <= 1;
            for (int y = floorY - 3; y < floorY; ++y)
                if (w.Get(wx, y, wz) == BlockId::Air) w.Set(wx, y, wz, trim);
            w.Set(wx, floorY, wz, inner ? BlockId::RiftStone : trim);
            for (int y = floorY + 1; y <= floorY + 7; ++y) w.Set(wx, y, wz, BlockId::Air);
            if (std::abs(dx) == 2 && std::abs(dz) == 2) // corner posts
            {
                w.Set(wx, floorY + 1, wz, trim);
                w.Set(wx, floorY + 2, wz, BlockId::RiftStone);
            }
        }
}

void FlattenDisc(ChunkWriter& w, int cx, int cz, int radius, int floorY, int depth, int clear, BlockId fill, BlockId top)
{
    if (!w.OverlapsXZ(cx - radius, cz - radius, cx + radius, cz + radius)) return;
    for (int dz = -radius; dz <= radius; ++dz)
        for (int dx = -radius; dx <= radius; ++dx)
        {
            if (dx * dx + dz * dz > radius * radius + radius) continue;
            const int x = cx + dx, z = cz + dz;
            if (!w.ContainsXZ(x, z)) continue;
            for (int y = floorY - depth; y < floorY; ++y)
                if (w.Get(x, y, z) == BlockId::Air || w.Get(x, y, z) == BlockId::Water) w.Set(x, y, z, fill);
            w.Set(x, floorY, z, top);
            for (int y = floorY + 1; y <= floorY + clear; ++y) w.Set(x, y, z, BlockId::Air);
        }
}
} // namespace layers
