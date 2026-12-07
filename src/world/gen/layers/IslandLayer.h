#pragma once
#include <string>
#include <vector>

#include "world/gen/layers/LayerCommon.h"

// ---------------------------------------------------------------------------------------------
// Base of the open-air layers (Dream, Sky): floating islands over a void. Islands come from a jittered grid
// (one candidate per `cell`, taken with probability `density`; the column at the origin always gets one) plus
// one island per site (rift, dungeon, landmark) so sites never depend on the terrain. An island is a noisy disc
// with a gentle hilltop and a hanging, tapering underside. In the home cell, bridges join the origin island to
// the site islands, and grid islands keep clear of the bridges.
// Site fields of island sites: x, z = feature position, y = feet level on the island, c = island top (floor
// block y); dungeons: a = dungeon floor y, variant = facing; bridges (type Count, never described): (x, y, z)
// to (a, c, b) with the deck y at each end.
// ---------------------------------------------------------------------------------------------
namespace layers
{
struct IslandShape
{
    int cell = 60;
    float density = 0.6f;
    float minR = 9.0f, maxR = 22.0f;
    int minTop = 100, maxTop = 150;
    float depthScale = 1.2f; // underside depth relative to the radius
    float hill = 5.0f;
    int minBottom = 8;       // undersides never hang lower than this
    int homeTop = 120;       // top of the origin island
};

struct Island
{
    float x = 0.0f, z = 0.0f;
    int top = 0;            // y of the surface block at the rim (hills rise above it)
    float radius = 0.0f;
    float depth = 0.0f;
    float hill = 0.0f;
    uint32_t hash = 0;
    bool site = false;      // carries a site: flat, less ragged
};

class IslandLayer : public LayerGenerator
{
public:
    IslandLayer(Dimension d, uint32_t seed, const IslandShape& shape);
    int SeaLevel() const override { return -1; }

protected:
    static constexpr StructureType BRIDGE = StructureType::Count; // internal site kind: a bridge deck

    // ---- island queries ----
    bool GridIsland(int cellX, int cellZ, Island& out) const;
    Island SiteIsland(const Site& s) const;
    // Islands that may touch the rectangle (grid islands that clash with a site island or a bridge are dropped).
    void IslandsNear(int minX, int minZ, int maxX, int maxZ, const std::vector<Site>& sites, std::vector<Island>& out) const;
    // Vertical extent of an island at column (x, z); `s` = 0 at the rim .. 1 at the centre. False outside.
    bool Span(const Island& is, int x, int z, int& bottom, int& top, float& s) const;
    // Highest island surface at (x, z) among `islands`; false over the void.
    bool SurfaceAt(const std::vector<Island>& islands, int x, int z, int& top, float& s, const Island** which = nullptr) const;
    // Water spilling off the rim of an island in direction `angle`: a source in the rim and a falling sheet below.
    void StampEdgeFall(ChunkWriter& w, const Island& is, float angle, int length) const;
    // A walkway from (b.x, b.y, b.z) to (b.a, b.c, b.b) (deck y at each end), only where it crosses the void;
    // `islands` = the chunk's island list (to know where the bridge lands).
    void StampBridge(ChunkWriter& w, const Site& b, const std::vector<Island>& islands) const;
    bool NearBridge(const std::vector<Site>& sites, float x, float z, float pad) const;
    // Features keep off site islands (and bridges).
    bool Blocked(const std::vector<Site>& sites, int x, int z, int pad) const;

    // ---- hooks ----
    virtual void FillColumn(ChunkWriter& w, int x, int z, int bottom, int top, float s, const Island& is) const = 0;
    virtual void PlaceFeatures(ChunkWriter& w, const std::vector<Island>& islands, const std::vector<Site>& sites) const = 0;
    virtual BlockId BridgeDeck() const = 0;
    virtual BlockId BridgeRail() const = 0;
    virtual BlockId BridgeLamp() const = 0;
    virtual float SiteRadius(StructureType t) const;

    // ---- sites: the home layout and sparse sites elsewhere; subclasses fill in what stands on them ----
    // Positions of the home sites (cell 0, 0) and their island tops.
    struct HomePlan
    {
        int riftX = 64, riftZ = 20, riftTop = 122;
        int dungeonX = 10, dungeonZ = 92, dungeonTop = 118;
        int landmarkX = 140, landmarkZ = 70, landmarkTop = 126;
    };
    virtual HomePlan Home() const { return HomePlan{}; }
    virtual DungeonPalette DungeonBlocks() const = 0;
    virtual DungeonParams DungeonSettings() const;
    virtual std::string DungeonName(uint32_t hash) const = 0;
    virtual Region Theme() const = 0;
    virtual StructureType LandmarkType() const = 0;
    virtual void DescribeRift(const Site& s, std::vector<StructureInfo>& out) const = 0;
    virtual void StampRift(const Site& s, ChunkWriter& w) const = 0;
    virtual void DescribeLandmark(const Site& s, std::vector<StructureInfo>& out) const = 0;
    virtual void StampLandmark(const Site& s, ChunkWriter& w) const = 0;

    void GenerateTerrain(ChunkWriter& w, const std::vector<Site>& sites) const final;
    void SitesInCell(int cellX, int cellZ, std::vector<Site>& out) const final;
    void DescribeSite(const Site& s, std::vector<StructureInfo>& out) const final;
    void StampSite(const Site& s, ChunkWriter& w) const final;
    DungeonLayout DungeonFor(const Site& s) const;
    Site MakeSite(StructureType t, int x, int z, int top, uint32_t hash, int facing) const;

    IslandShape m_shape;
    Noise m_nEdge, m_nHill;
};
} // namespace layers
