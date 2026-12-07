#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "world/Dimension.h"
#include "world/Noise.h"
#include "world/gen/layers/ChunkWriter.h"
#include "world/gen/layers/DungeonLayout.h"

// ---------------------------------------------------------------------------------------------
// Shared machinery of the layer dimensions (Crystal, LostJungle, Magma, Dream, Sky).
//
// A layer is terrain + sites. Sites (rifts, dungeons, landmarks) are placed per SITE_CELL x SITE_CELL cell by a
// pure function of (seed, cell); the same list feeds FindStructures (as StructureInfo) and Generate (each chunk
// stamps the part of every site that overlaps it, after its terrain). The cell containing the arrival point (0, 0)
// always gets a rift, a dungeon and the layer's landmark near the origin.
// ---------------------------------------------------------------------------------------------
namespace layers
{
constexpr int SITE_CELL = 256;
constexpr int MAX_SITE_EXTENT = 112; // a site's bounds never reach further than this from its cell

struct Site
{
    StructureType type = StructureType::Rift;
    int x = 0, y = 0, z = 0;                   // origin (ground level, feet)
    int minX = 0, minZ = 0, maxX = 0, maxZ = 0; // XZ bounds, inclusive
    int minY = 0, maxY = 0;
    uint32_t hash = 0;                         // per-site randomness
    int variant = 0;
    int a = 0, b = 0, c = 0;                   // layer-specific (e.g. the rift's ascend platform position)
};

uint32_t StructureIdFor(uint32_t seed, Dimension d, StructureType t, int x, int z);
StructureInfo MakeInfo(uint32_t seed, Dimension d, const Site& s, const std::string& name, Region theme);
void AddAnchor(StructureInfo& info, const char* name, int x, int y, int z, int param = 0);

class LayerGenerator : public ChunkGenerator
{
public:
    LayerGenerator(Dimension d, uint32_t seed) : m_dim(d), m_seed(seed) {}

    void Generate(Chunk& chunk) const override;
    void FindStructures(int minX, int minZ, int maxX, int maxZ, std::vector<StructureInfo>& out) const override;
    Vec3 FindArrival(int x, int z, bool fromAbove) const override;

protected:
    // Terrain and natural features of one chunk; `sites` are the sites near the chunk (to keep features clear).
    virtual void GenerateTerrain(ChunkWriter& w, const std::vector<Site>& sites) const = 0;
    virtual void SitesInCell(int cellX, int cellZ, std::vector<Site>& out) const = 0;
    virtual void DescribeSite(const Site& s, std::vector<StructureInfo>& out) const = 0;
    virtual void StampSite(const Site& s, ChunkWriter& w) const = 0;
    // Column the arrival search starts from (default: (x, z) from above; next to the nearest rift from below).
    virtual void ArrivalTarget(int x, int z, bool fromAbove, int& tx, int& tz) const;

    // Every site whose cell lies within MAX_SITE_EXTENT of the rectangle.
    void CollectSites(int minX, int minZ, int maxX, int maxZ, std::vector<Site>& out) const;
    // Nearest site of a type within `radius` blocks (searching whole cells); false if none.
    bool NearestSite(StructureType type, int x, int z, int radius, Site& out) const;
    // A cell-local random point: keeps sites `margin` blocks inside their cell.
    void CellPoint(int cellX, int cellZ, uint32_t salt, int margin, int& x, int& z) const;
    bool SitesOverlap(const std::vector<Site>& sites, int x, int z, int pad) const;

    // Calls fn(fx, fz, hash) for every feature of a jittered grid (`cell` blocks, one candidate per cell taken
    // with probability `chance`) whose position lies within `reach` of the chunk.
    template <class F> void ForFeatures(const ChunkWriter& w, int cell, int reach, float chance, uint32_t salt, F fn) const
    {
        const int c0x = FloorDiv(w.x0 - reach, cell), c1x = FloorDiv(w.x0 + CHUNK_SIZE_X - 1 + reach, cell);
        const int c0z = FloorDiv(w.z0 - reach, cell), c1z = FloorDiv(w.z0 + CHUNK_SIZE_Z - 1 + reach, cell);
        for (int cz = c0z; cz <= c1z; ++cz)
            for (int cx = c0x; cx <= c1x; ++cx)
            {
                uint32_t h = HashInts(m_seed ^ salt, cx, cz, static_cast<int>(m_dim));
                if (Hash01(h) >= chance) continue;
                int fx = cx * cell + static_cast<int>((h >> 4) % static_cast<uint32_t>(cell));
                int fz = cz * cell + static_cast<int>((h >> 14) % static_cast<uint32_t>(cell));
                if (fx + reach < w.x0 || fx - reach >= w.x0 + CHUNK_SIZE_X || fz + reach < w.z0 || fz - reach >= w.z0 + CHUNK_SIZE_Z)
                    continue;
                fn(fx, fz, Hash32(h ^ 0xA511E9B3u));
            }
    }
    // Rasterises a tapered prism (crystal, spike, root) from `base` along `dir` (unit) into air (or rock too).
    void Prism(ChunkWriter& w, float bx, float by, float bz, float dx, float dy, float dz, float length, float radius,
               float tipRadius, BlockId id, bool intoRock) const;

    Dimension m_dim;
    uint32_t m_seed;
};

// ---- shared stamps ----
// A rift: a glowing ring around a shaft through the floor (down to y = 0) at (x, floorY, z), and a 3x3 ascend
// platform with its beam column at (ax, aFloorY, az). floorY / aFloorY = y of the floor block.
// liningOnlySolid: line the shaft only where there is rock already (an island's hole must not grow a pillar
// down into the void).
void StampRiftHole(ChunkWriter& w, int x, int floorY, int z, uint32_t hash, BlockId rock, bool liningOnlySolid = false);
void StampAscendPlatform(ChunkWriter& w, int x, int floorY, int z, BlockId trim);
// Flattens a disc: solid `fill` up to floorY (from floorY - depth), air above up to floorY + clear.
void FlattenDisc(ChunkWriter& w, int cx, int cz, int radius, int floorY, int depth, int clear, BlockId fill, BlockId top);
} // namespace layers
