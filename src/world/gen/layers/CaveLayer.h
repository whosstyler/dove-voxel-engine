#pragma once
#include <string>
#include <vector>

#include "world/gen/layers/LayerCommon.h"

// ---------------------------------------------------------------------------------------------
// Base of the enclosed underground layers (Crystal Caverns, Lost Jungle, Magma Depths): one huge cavern band
// per column between a floor and a ceiling heightfield (2D noise only, so generation stays cheap and lakes are
// stable), walls where the "openness" noise closes the band, stalactites / stalagmites, hourglass pillars,
// a fluid level (water lakes or lava lakes), and the shared sites: a rift + ascend platform, a dungeon dug into
// the rock under the cavern floor, and the layer's landmark.
// ---------------------------------------------------------------------------------------------
namespace layers
{
struct CaveShape
{
    float floorBase = 40.0f, floorAmp = 14.0f, floorFreq = 1.0f / 90.0f;
    float gapMax = 90.0f, wallCut = 12.0f, openFreq = 1.0f / 150.0f, openBias = 0.0f;
    float stalactite = 14.0f, stalagmite = 6.0f;
    int fluidLevel = 36;
    BlockId fluid = BlockId::Water;
    int pillarCell = 40;
    float pillarChance = 0.4f, pillarMinR = 2.5f, pillarMaxR = 6.0f;
};

struct CaveColumn
{
    int floor = 0; // y of the topmost floor block
    int ceil = 0;  // y of the lowest ceiling block
    bool open = false;
};

class CaveLayer : public LayerGenerator
{
public:
    CaveLayer(Dimension d, uint32_t seed, const CaveShape& shape);
    int SeaLevel() const override { return m_shape.fluid == BlockId::Water ? m_shape.fluidLevel : -1; }
    // Floor/ceiling of a column (city flattening etc. included). Thread-safe.
    CaveColumn Column(int x, int z) const;

protected:
    // ---- terrain hooks ----
    virtual void AdjustColumn(int x, int z, CaveColumn& c) const { (void)x, (void)z, (void)c; }
    virtual BlockId DeepRock() const = 0;
    // Rock near open space (ores, veins and bands live here).
    virtual BlockId Rock(int x, int y, int z) const = 0;
    virtual BlockId PillarBlock(int x, int y, int z) const { (void)x, (void)y, (void)z; return DeepRock(); }
    // Surface blocks and plants of one column (called after the column is filled).
    virtual void DecorateColumn(ChunkWriter& w, int x, int z, const CaveColumn& c) const = 0;
    virtual void PlaceFeatures(ChunkWriter& w, const std::vector<Site>& sites) const = 0;

    // ---- site hooks ----
    // Appends the landmark(s) of a cell; `out` already holds the cell's rift / dungeon (avoid them).
    virtual void LandmarkSites(int cellX, int cellZ, std::vector<Site>& out) const = 0;
    virtual void DescribeLandmark(const Site& s, std::vector<StructureInfo>& out) const = 0;
    virtual void StampLandmark(const Site& s, ChunkWriter& w) const = 0;
    virtual DungeonPalette DungeonBlocks() const = 0;
    virtual DungeonParams DungeonSettings() const { return DungeonParams{}; }
    virtual std::string DungeonName(uint32_t hash) const = 0;
    virtual Region Theme() const = 0;
    virtual const char* RiftName() const = 0;

    // ---- helpers ----
    // Distance to the nearest pillar centre (and its radius); large when none is near.
    float PillarAt(int x, int z, float& radius) const;
    // A dry floor with at least minGap of headroom; floorY = floor block.
    bool OpenSpot(int x, int z, int minGap, int& floorY) const;
    // Fluid falling from the ceiling at (x, z) into a pool (or a lake) below: water or lava.
    void StampFall(ChunkWriter& w, int x, int z, BlockId fluid) const;

    void GenerateTerrain(ChunkWriter& w, const std::vector<Site>& sites) const final;
    void SitesInCell(int cellX, int cellZ, std::vector<Site>& out) const final;
    void DescribeSite(const Site& s, std::vector<StructureInfo>& out) const final;
    void StampSite(const Site& s, ChunkWriter& w) const final;
    DungeonLayout DungeonFor(const Site& s) const;

    CaveShape m_shape;
    Noise m_nFloor, m_nOpen, m_nDetail, m_nWarp;
};
} // namespace layers
