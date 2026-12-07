#pragma once
// Small world queries shared by the catching systems (water surfaces, floors and ceilings).
#include "core/MathTypes.h"
#include "world/Block.h"
#include "world/World.h"

namespace Catch
{
// Surface height of the topmost liquid in column (x, z) scanning from yTop down to yBottom. Stops at solid blocks.
// Water: y + level height. Lava: y + 1 (treated as a liquid surface, `lava` set).
inline bool LiquidInColumn(const World& w, int x, int z, int yTop, int yBottom, float& surfY, bool& lava, int minDepth = 2)
{
    if (!w.IsBlockLoaded(x, z)) return false;
    for (int y = yTop; y >= yBottom; --y)
    {
        const BlockId b = w.GetBlock(x, y, z);
        if (b == BlockId::Water)
        {
            if (w.GetBlock(x, y + 1, z) == BlockId::Water) continue; // started inside the water: keep going to the top? no, scan down only
            for (int d = 1; d < minDepth; ++d)
                if (w.GetBlock(x, y - d, z) != BlockId::Water) return false;
            surfY = static_cast<float>(y) + WaterSurfaceHeight(w.GetMeta(x, y, z));
            lava = false;
            return true;
        }
        if (b == BlockId::Lava)
        {
            surfY = static_cast<float>(y) + 1.0f;
            lava = true;
            return true;
        }
        if (GetBlockInfo(b).solid) return false;
    }
    return false;
}

// Floor below (x, z): the y of the top face of the first solid block at or below yTop (scanning down to yBottom)
// that has two free cells above it. `water` is set when the first thing hit is water (floorY = its surface).
inline bool FloorInColumn(const World& w, int x, int z, int yTop, int yBottom, float& floorY, bool& water)
{
    if (!w.IsBlockLoaded(x, z)) return false;
    water = false;
    for (int y = yTop; y >= yBottom; --y)
    {
        const BlockId b = w.GetBlock(x, y, z);
        if (b == BlockId::Water)
        {
            if (w.GetBlock(x, y + 1, z) == BlockId::Water) continue;
            floorY = static_cast<float>(y) + WaterSurfaceHeight(w.GetMeta(x, y, z));
            water = true;
            return true;
        }
        if (b == BlockId::Lava) return false;
        const BlockInfo& bi = GetBlockInfo(b);
        if (bi.solid)
        {
            const BlockInfo& a1 = GetBlockInfo(w.GetBlock(x, y + 1, z));
            const BlockInfo& a2 = GetBlockInfo(w.GetBlock(x, y + 2, z));
            if (a1.solid || a2.solid || w.GetBlock(x, y + 1, z) == BlockId::Water) return false;
            floorY = static_cast<float>(y) + 1.0f;
            return true;
        }
    }
    return false;
}

// Height of the first solid ceiling above y0 within `maxUp` blocks (returns y0 + maxUp when open).
inline float CeilingAbove(const World& w, int x, int z, float y0, int maxUp)
{
    const int by = FloorToInt(y0);
    for (int d = 1; d <= maxUp; ++d)
        if (GetBlockInfo(w.GetBlock(x, by + d, z)).solid) return static_cast<float>(by + d);
    return y0 + static_cast<float>(maxUp);
}
} // namespace Catch
