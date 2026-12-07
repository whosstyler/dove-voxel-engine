#pragma once
#include <algorithm>
#include <cstdint>

#include "world/Chunk.h"

// World-space block writes into one chunk: everything outside the chunk is silently ignored, so a feature or
// structure that spans several chunks is simply stamped once per chunk it touches (each chunk writes only its
// own blocks, which keeps generation order-independent and thread-safe).
struct ChunkWriter
{
    Chunk& chunk;
    int x0 = 0, z0 = 0; // world coordinates of the chunk's (0, 0) column

    explicit ChunkWriter(Chunk& c) : chunk(c), x0(c.WorldX()), z0(c.WorldZ()) {}

    bool ContainsXZ(int x, int z) const { return x >= x0 && x < x0 + CHUNK_SIZE_X && z >= z0 && z < z0 + CHUNK_SIZE_Z; }
    bool Contains(int x, int y, int z) const { return y >= 0 && y < CHUNK_HEIGHT && ContainsXZ(x, z); }
    // True if the XZ rectangle (inclusive) touches this chunk.
    bool OverlapsXZ(int minX, int minZ, int maxX, int maxZ) const
    {
        return maxX >= x0 && minX < x0 + CHUNK_SIZE_X && maxZ >= z0 && minZ < z0 + CHUNK_SIZE_Z;
    }

    BlockId Get(int x, int y, int z) const { return Contains(x, y, z) ? chunk.Get(x - x0, y, z - z0) : BlockId::Air; }
    void Set(int x, int y, int z, BlockId id, uint8_t meta = 0)
    {
        if (Contains(x, y, z)) chunk.Set(x - x0, y, z - z0, id, meta);
    }
    // Only into air (plants, decorations that must not cut terrain).
    void SetIfAir(int x, int y, int z, BlockId id, uint8_t meta = 0)
    {
        if (Contains(x, y, z) && chunk.Get(x - x0, y, z - z0) == BlockId::Air) chunk.Set(x - x0, y, z - z0, id, meta);
    }
    // Only into non-air (ore veins, wall streaks).
    void SetIfSolid(int x, int y, int z, BlockId id)
    {
        if (Contains(x, y, z) && chunk.Get(x - x0, y, z - z0) != BlockId::Air && chunk.Get(x - x0, y, z - z0) != BlockId::Water)
            chunk.Set(x - x0, y, z - z0, id, 0);
    }
    // Fills the inclusive box, clipped to the chunk.
    void Box(int minX, int minY, int minZ, int maxX, int maxY, int maxZ, BlockId id)
    {
        minX = std::max(minX, x0), maxX = std::min(maxX, x0 + CHUNK_SIZE_X - 1);
        minZ = std::max(minZ, z0), maxZ = std::min(maxZ, z0 + CHUNK_SIZE_Z - 1);
        minY = std::max(minY, 0), maxY = std::min(maxY, CHUNK_HEIGHT - 1);
        for (int y = minY; y <= maxY; ++y)
            for (int z = minZ; z <= maxZ; ++z)
                for (int x = minX; x <= maxX; ++x) chunk.Set(x - x0, y, z - z0, id, 0);
    }
};
