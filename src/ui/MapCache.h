#pragma once
#include <cstdint>
#include <unordered_map>

#include "core/MathTypes.h"
#include "ui/UiDraw.h"
#include "world/Dimension.h"

class World;
class SaveWriter;
class SaveReader;

// ---------------------------------------------------------------------------------------------
// Explored-map cache for the minimap and the full map screen: top-down colours per block column, stored per
// 16x16 chunk tile and sampled incrementally (at most a couple of tiles per frame, nearest unexplored first,
// then the stalest). Surface view (Mode::Surface) shows the highest block of each column; underground view
// shows the floor around the player's height (caves and the underworld dimensions).
// Colour 0 = unexplored.
// ---------------------------------------------------------------------------------------------
class MapCache
{
public:
    static constexpr int TILE = 16;
    enum class Mode : int
    {
        Surface = 0,
        Underground = 1
    };
    static Mode ModeFor(Dimension d, Region r);

    // Samples a few tiles around the player (call once per frame; cost is bounded).
    void Update(World& world, Dimension d, Mode m, const Vec3& player, float now);
    uint32_t ColorAt(Dimension d, Mode m, int x, int z) const;
    // Fills img (sizes must be set) with the map: pixel (i, j) shows block (originX + i*bpp, originZ + j*bpp);
    // unexplored pixels get `unknown`. Bumps img.version.
    void Compose(UiImage& img, Dimension d, Mode m, int originX, int originZ, int blocksPerPixel, uint32_t unknown) const;
    // Increases whenever any tile changed (cheap dirty check for the composed images).
    uint32_t Revision() const { return m_revision; }
    size_t TileCount(Dimension d, Mode m) const { return m_tiles[static_cast<int>(d)][static_cast<int>(m)].size(); }

    // Persistence: the surface views of every dimension as RGB565.
    void Save(SaveWriter& w) const;
    void Load(SaveReader& r);
    void Clear();

private:
    struct Tile
    {
        uint32_t px[TILE * TILE] = {};
        float sampledAt = -1000.0f;
    };
    bool SampleTile(World& world, Dimension d, Mode m, int cx, int cz, int playerY, Tile& out) const;

    std::unordered_map<uint64_t, Tile> m_tiles[static_cast<int>(Dimension::Count)][2];
    uint32_t m_revision = 0;
    uint32_t m_frame = 0;
};
