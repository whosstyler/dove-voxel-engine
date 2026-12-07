#pragma once
#include <climits>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "world/Block.h"
#include "world/Chunk.h"

// ---------------------------------------------------------------------------------------------
// Minecraft-like finite flowing water.
//
// The rules are written as a "pull" model: the state a non-source cell should have is a pure function
// of its neighbourhood (ComputeState). A simulation re-evaluates queued cells until nothing changes;
// the resulting fixed point is the same whether it is reached offline (world generation pre-simulates
// waterfalls with these exact rules) or at runtime (WaterSim), so generated water is already stable
// when the runtime simulation wakes up around a player edit.
//
//   * Sources (meta 0) never change by themselves.
//   * Water directly below any water is falling water (WATER_FALLING, level 0).
//   * Otherwise a cell takes level L+1 from the best horizontal neighbour of level L (falling and source
//     water count as level 0) that spreads sideways towards it; levels beyond 7 dry up (recede).
//     A neighbour spreads sideways only when it cannot flow down: it rests on a solid block, or it is a
//     source resting on water. It prefers the directions with the shortest path (<= 4 blocks) to a drop.
//   * Two horizontal source neighbours over a solid or source floor create a new source (infinite water).
// ---------------------------------------------------------------------------------------------
namespace WaterRules
{
// Cell classification used by the rules. Values >= 0 are water meta bytes.
constexpr int SOLID = -2; // blocks water (terrain, logs, leaves, unloaded chunks)
constexpr int OPEN = -1;  // air or a replaceable plant
constexpr int MAX_SLOPE_DISTANCE = 4;
constexpr int DX[4] = {1, -1, 0, 0};
constexpr int DZ[4] = {0, 0, 1, -1};

inline bool IsWater(int c) { return c >= 0; }
inline bool IsSourceCell(int c) { return c >= 0 && WaterIsSource(static_cast<uint8_t>(c)); }
// Flowing water can move through this cell (open, or non-source water).
inline bool Passable(int c) { return c == OPEN || (c >= 0 && !IsSourceCell(c)); }

// Classifies a block for the rules (world blocks -> SOLID / OPEN / water meta).
inline int ClassifyBlock(BlockId id, uint8_t meta)
{
    if (id == BlockId::Water) return meta & (WATER_LEVEL_MASK | WATER_FALLING);
    if (id == BlockId::Air) return OPEN;
    RenderType r = GetBlockInfo(id).render;
    return (r == RenderType::Cross || r == RenderType::Flat) ? OPEN : SOLID;
}

// A drop: water entering (x,y,z) could continue downwards.
template <class G> bool IsHole(const G& g, int x, int y, int z)
{
    int below = g.Cell(x, y - 1, z);
    return below == OPEN || below >= 0;
}

template <class G> int SlopeDistance(const G& g, int x, int y, int z, int depth, int fromDir)
{
    int best = 1000;
    for (int d = 0; d < 4; ++d)
    {
        if (d == fromDir) continue;
        int qx = x + DX[d], qz = z + DZ[d];
        if (!Passable(g.Cell(qx, y, qz))) continue;
        if (IsHole(g, qx, y, qz)) return depth;
        if (depth < MAX_SLOPE_DISTANCE)
        {
            int r = SlopeDistance(g, qx, y, qz, depth + 1, d ^ 1);
            if (r < best) best = r;
        }
    }
    return best;
}

// Bitmask (bit d = direction DX[d],DZ[d]) of the directions water at (x,y,z) would spread into:
// the passable directions with the shortest distance to a drop, or all passable ones if none is near.
template <class G> int ComputeSpreadMask(const G& g, int x, int y, int z)
{
    int dist[4];
    int best = INT_MAX;
    for (int d = 0; d < 4; ++d)
    {
        int qx = x + DX[d], qz = z + DZ[d];
        if (!Passable(g.Cell(qx, y, qz)))
        {
            dist[d] = INT_MAX;
            continue;
        }
        dist[d] = IsHole(g, qx, y, qz) ? 0 : SlopeDistance(g, qx, y, qz, 1, d ^ 1);
        if (dist[d] < best) best = dist[d];
    }
    int mask = 0;
    if (best == INT_MAX) return 0;
    for (int d = 0; d < 4; ++d)
        if (dist[d] == best) mask |= 1 << d;
    return mask;
}

// Desired state of a non-source, non-solid cell: OPEN (no water) or a water meta byte.
// G must provide: int Cell(x,y,z) const; int SpreadMask(x,y,z) const (ComputeSpreadMask, may be cached).
template <class G> int ComputeState(const G& g, int x, int y, int z)
{
    if (g.Cell(x, y + 1, z) >= 0) return WATER_FALLING; // fed from above

    int sources = 0;
    int best = WATER_MAX_LEVEL + 1;
    for (int d = 0; d < 4; ++d)
    {
        int nx = x + DX[d], nz = z + DZ[d];
        int c = g.Cell(nx, y, nz);
        if (c < 0) continue;
        bool src = WaterIsSource(static_cast<uint8_t>(c));
        if (src) ++sources;
        int lvl = WaterIsFalling(static_cast<uint8_t>(c)) ? 0 : WaterLevel(static_cast<uint8_t>(c));
        if (lvl + 1 >= best) continue;
        int nb = g.Cell(nx, y - 1, nz);
        bool spreads = nb == SOLID || (src && nb >= 0);
        if (!spreads) continue;
        if (!(g.SpreadMask(nx, y, nz) & (1 << (d ^ 1)))) continue; // n -> p is direction d^1
        best = lvl + 1;
    }
    if (sources >= 2)
    {
        int below = g.Cell(x, y - 1, z);
        if (below == SOLID || IsSourceCell(below)) return 0;
    }
    return best <= WATER_MAX_LEVEL ? MakeWaterMeta(best, false) : OPEN;
}
} // namespace WaterRules

// Runtime water simulation (main thread). Cells are queued by Wake(); each Tick re-evaluates the
// queued cells (Jacobi style: all new states are computed, then applied) and queues the dependants
// of every changed cell for the next tick, so water advances one block per tick.
class WaterSim
{
public:
    class Host
    {
    public:
        virtual ~Host() = default;
        // Classification of a cell (WaterRules::SOLID / OPEN / water meta). Unloaded chunks are SOLID.
        virtual int Cell(int x, int y, int z) const = 0;
        // Applies a new state (OPEN removes the water, >= 0 places water with that meta) and marks the
        // affected chunks for remeshing. Only called for cells whose chunk is loaded.
        virtual void SetWaterCell(int x, int y, int z, int state) = 0;
    };

    // Queues the cells around a changed block: the 3x3x3 neighbourhood plus every water cell close enough
    // for its preferred flow direction to change.
    void WakeAround(const Host& host, int x, int y, int z);
    // Queues a single cell.
    void Wake(int x, int y, int z);
    // One simulation step; returns the number of cells changed. At most maxUpdates cells are evaluated,
    // the rest stay queued.
    int Tick(Host& host, int maxUpdates);
    // Drops queued cells inside an unloaded chunk.
    void ForgetChunk(const ChunkCoord& c);
    size_t QueuedCount() const { return m_queue.size(); }
    void Clear();

private:
    // Grid adaptor handed to WaterRules (adds a per-tick spread-mask cache).
    struct View
    {
        const Host& host;
        std::unordered_map<int64_t, int>& maskCache;
        int Cell(int x, int y, int z) const { return host.Cell(x, y, z); }
        int SpreadMask(int x, int y, int z) const;
    };

    static int64_t Key(int x, int y, int z);
    static void Decode(int64_t key, int& x, int& y, int& z);
    void Push(int x, int y, int z);

    std::vector<int64_t> m_queue;
    std::unordered_set<int64_t> m_queued;
    std::unordered_map<int64_t, int> m_maskCache;
};
