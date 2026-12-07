#pragma once
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "world/Chunk.h"
#include "world/Dimension.h"
#include "world/WorldGen.h"

// ---------------------------------------------------------------------------------------------
// Surface structures: villages, the player's home, monuments and rifts.
//
// Layout is a pure function of the seed. Every structure kind lives on its own jittered grid (villages
// 560 blocks, monuments 250, rifts 800; the cells containing the origin are special-cased so the first
// village, the home and a rift are close to spawn). A site is chosen from a few candidates by sampling
// the natural terrain (flatness, water, lakes), then the plan is built once and cached:
//   - StructureInfo (name, bounds, anchors as documented in world/Dimension.h),
//   - Terraform shapes: WorldGen applies them while sampling terrain columns, so the ground is flattened
//     (or a rift shaft is sunk) before surface blocks, caves, trees and pre-simulated water are computed,
//   - a list of build ops (boxes, discs, ellipsoids, trees) that every chunk overlapping the structure
//     applies clipped to itself, so structures are never cut by chunk borders.
// Thread-safe: chunks generate on worker threads.
// ---------------------------------------------------------------------------------------------
namespace surface
{
// What the planner and the builders need from the terrain generator (implemented by WorldGen::Impl).
class TerrainSource
{
public:
    virtual ~TerrainSource() = default;
    // Natural column, without structure terraforming.
    virtual ColumnSample RawColumn(int x, int z) const = 0;
    // True if a lake (its water, rim or shore blend) reaches into the rectangle.
    virtual bool LakeNear(int minX, int minZ, int maxX, int maxZ) const = 0;
    // Grows the natural tree of `biome` with its trunk base at (x, y, z) (y = first block above the ground),
    // writing only the blocks inside `chunk`.
    virtual void PlaceTree(Chunk& chunk, int x, int y, int z, Biome biome, uint32_t hash) const = 0;
};

// How a structure reshapes the natural terrain columns around it.
struct Terraform
{
    enum Kind : uint8_t
    {
        Flat,  // platform rectangle at height y, blended back to the natural ground over `blend` columns
        Shaft  // rift: a round shaft down to floor y (radius), with a funnel `blend` columns wide around it
    };
    Kind kind = Flat;
    int minX = 0, minZ = 0, maxX = 0, maxZ = 0; // Flat: platform; Shaft: unused
    int y = 0;
    int blend = 10;
    float cx = 0.0f, cz = 0.0f, radius = 0.0f; // Shaft
    Biome landBiome = Biome::Plains;           // biome for columns raised out of the sea
    // Flat: repaint the platform (and, dithered, the inner half of the blend ring) with this biome's surface, so a
    // meadow village built on a biome edge is not half sand. Biome::Count = keep the natural biome.
    Biome groundBiome = Biome::Count;
};

// Applies the shape to a column sample (height, water, biome). Returns false if the column is unaffected.
bool ApplyTerraform(const Terraform& t, int x, int z, ColumnSample& s);

enum OpKind : uint8_t
{
    OP_BOX,          // fill the box
    OP_BOX_SOFT,     // fill only air / plant cells (leaves, decorations)
    OP_CLEAR_PLANTS, // plants in the box become air
    OP_DISC,         // horizontal disc: centre (x0, z0), y0..y1, radius = param / 16
    OP_ELLIPSOID,    // ellipsoid inscribed in the box, ragged edge (hash = param)
    OP_ELLIPSOID_SOFT,
    OP_TREE          // natural tree at (x0, y0, z0); biome = (Biome)id2, hash = param
};

struct BuildOp
{
    int x0 = 0, y0 = 0, z0 = 0, x1 = 0, y1 = 0, z1 = 0;
    BlockId id = BlockId::Air;
    BlockId id2 = BlockId::Air; // mixed in with probability mix/255 (by block hash)
    uint8_t kind = OP_BOX;
    uint8_t mix = 0;
    uint8_t holes = 0;          // probability/255 that a block is skipped (ruins)
    uint32_t param = 0;
};

struct StructurePlan
{
    StructureInfo info;
    std::vector<Terraform> terraform;
    // Natural features (trees, boulders, logs, cacti, vines, waterfalls) are not generated inside this rectangle.
    int clearMinX = 0, clearMinZ = 0, clearMaxX = 0, clearMaxZ = 0;
    // Rectangle the terraforming reaches (columns outside it are untouched).
    int infMinX = 0, infMinZ = 0, infMaxX = 0, infMaxZ = 0;
    std::vector<BuildOp> ops;
    uint32_t seed = 0;

    bool InClear(int x, int z, int pad = 0) const
    {
        return x >= clearMinX - pad && x <= clearMaxX + pad && z >= clearMinZ - pad && z <= clearMaxZ + pad;
    }
    bool InInfluence(int x, int z, int pad = 0) const
    {
        return x >= infMinX - pad && x <= infMaxX + pad && z >= infMinZ - pad && z <= infMaxZ + pad;
    }
};
using PlanPtr = std::shared_ptr<const StructurePlan>;
using PlanList = std::vector<PlanPtr>;

// Writes the plan's ops that touch the chunk (clipped to it). Called at the end of chunk generation.
void BuildIntoChunk(const StructurePlan& plan, Chunk& chunk, const TerrainSource& terrain);

// Deterministic placement and caching of every surface structure.
class StructureLayout
{
public:
    StructureLayout(uint32_t seed, const TerrainSource& terrain);
    ~StructureLayout();
    StructureLayout(const StructureLayout&) = delete;
    StructureLayout& operator=(const StructureLayout&) = delete;

    static constexpr int INDEX_CELL = 128;
    // Plans whose influence or clear rectangle overlaps index cell (cx, cz) (INDEX_CELL blocks square).
    std::shared_ptr<const PlanList> CellPlans(int cx, int cz) const;
    // Plans whose influence rectangle (expanded by pad) overlaps the rectangle.
    void Query(int minX, int minZ, int maxX, int maxZ, int pad, PlanList& out) const;

    struct Impl;

private:
    std::unique_ptr<Impl> m;
};

// ---- Planners (StructurePlanner / VillageBuilder / MonumentBuilder .cpp) ----
// Everything is built relative to a site centre (cx, cz) on a platform whose top block is at y.
struct Site
{
    int cx = 0, cz = 0, y = 0;
    Biome biome = Biome::Plains;
    bool coastal = false;  // ocean within reach of the site
    int coastDx = 0, coastDz = 0; // rough direction towards the sea (coastal sites)
};
enum class VillageTheme : uint8_t
{
    Meadow,
    Cherry,
    Snow,
    Beach,
    Desert,
    Jungle
};
VillageTheme ThemeForSite(const Site& s);
void PlanVillage(StructurePlan& plan, const Site& site, VillageTheme theme, int half, uint32_t seed);
void PlanPlayerHome(StructurePlan& plan, const Site& site, int faceDx, int faceDz, uint32_t seed);
void PlanMonument(StructurePlan& plan, StructureType type, const Site& site, uint32_t seed);
void PlanRift(StructurePlan& plan, const Site& site, const TerrainSource& terrain, uint32_t seed);
int MonumentHalfSize(StructureType type);

// Small helpers shared by the planners.
class Blueprint
{
public:
    explicit Blueprint(StructurePlan& p) : plan(p) {}
    StructurePlan& plan;

    void Box(int x0, int y0, int z0, int x1, int y1, int z1, BlockId id, BlockId id2 = BlockId::Air, uint8_t mix = 0,
             uint8_t holes = 0);
    void Soft(int x0, int y0, int z0, int x1, int y1, int z1, BlockId id);
    void Set(int x, int y, int z, BlockId id) { Box(x, y, z, x, y, z, id); }
    void Air(int x0, int y0, int z0, int x1, int y1, int z1) { Box(x0, y0, z0, x1, y1, z1, BlockId::Air); }
    void ClearPlants(int x0, int y0, int z0, int x1, int y1, int z1);
    void Disc(int cx, int cz, int y0, int y1, float radius, BlockId id, BlockId id2 = BlockId::Air, uint8_t mix = 0,
              uint8_t holes = 0);
    void Ellipsoid(float cx, float cy, float cz, float rx, float ry, float rz, BlockId id, bool soft, uint32_t hash,
                   BlockId id2 = BlockId::Air, uint8_t mix = 0);
    void Tree(int x, int y, int z, Biome biome, uint32_t hash);
    void Anchor(const std::string& name, int x, int y, int z, int param = 0);
};

// Local frame of a rotated building: local x across the front, local z from the front (z = 0, door side,
// facing local -z) to the back. rot 0: front faces -Z, 1: +X, 2: +Z, 3: -X.
struct Frame
{
    int ox = 0, oy = 0, oz = 0, rot = 0;
    void W(int lx, int lz, int& x, int& z) const
    {
        switch (rot & 3)
        {
        case 0: x = ox + lx, z = oz + lz; break;
        case 1: x = ox - lz, z = oz + lx; break;
        case 2: x = ox - lx, z = oz - lz; break;
        default: x = ox + lz, z = oz - lx; break;
        }
    }
    // A frame whose w x d footprint is centred on (cx, cz), front facing direction rot.
    static Frame Centered(int cx, int y, int cz, int w, int d, int rot);
    void Box(Blueprint& bp, int lx0, int ly0, int lz0, int lx1, int ly1, int lz1, BlockId id, BlockId id2 = BlockId::Air,
             uint8_t mix = 0) const;
    void Set(Blueprint& bp, int lx, int ly, int lz, BlockId id) const { Box(bp, lx, ly, lz, lx, ly, lz, id); }
    void Anchor(Blueprint& bp, const std::string& name, int lx, int ly, int lz, int param = 0) const;
    // World bounds of the local rectangle.
    void Bounds(int lx0, int lz0, int lx1, int lz1, int& minX, int& minZ, int& maxX, int& maxZ) const;
};

// Rotation whose front faces the direction (dx, dz) (dominant axis).
int RotFacing(int dx, int dz);
uint32_t StructureId(StructureType type, int x, int z);
// Recomputes info bounds from the ops and anchors (plus the platform).
void FinishPlan(StructurePlan& plan, int clearPad);
} // namespace surface
