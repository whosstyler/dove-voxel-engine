#pragma once
#include <array>
#include <cstddef>
#include <cstdint>

#include "core/MathTypes.h"
#include "world/Block.h"

// Chunks are full-height columns of 16 x 256 x 16 blocks.
constexpr int CHUNK_SIZE_X = 16;
constexpr int CHUNK_SIZE_Z = 16;
constexpr int CHUNK_HEIGHT = 256;
constexpr int CHUNK_VOLUME = CHUNK_SIZE_X * CHUNK_SIZE_Z * CHUNK_HEIGHT;
constexpr int SEA_LEVEL = 62; // oceans are water source blocks up to and including y = SEA_LEVEL

struct ChunkCoord
{
    int x = 0;
    int z = 0;
    bool operator==(const ChunkCoord&) const = default;
};

struct ChunkCoordHash
{
    size_t operator()(const ChunkCoord& c) const noexcept
    {
        uint64_t k = (static_cast<uint64_t>(static_cast<uint32_t>(c.x)) << 32) | static_cast<uint32_t>(c.z);
        k ^= k >> 33;
        k *= 0xff51afd7ed558ccdULL;
        k ^= k >> 33;
        return static_cast<size_t>(k);
    }
};

inline ChunkCoord ChunkCoordFromBlock(int bx, int bz)
{
    return {FloorDiv(bx, CHUNK_SIZE_X), FloorDiv(bz, CHUNK_SIZE_Z)};
}

// Local index, y-major: all blocks of one layer are contiguous.
inline constexpr int ChunkIndex(int x, int y, int z) { return (y * CHUNK_SIZE_Z + z) * CHUNK_SIZE_X + x; }

struct Chunk
{
    ChunkCoord coord;
    std::array<BlockId, CHUNK_VOLUME> blocks{}; // zero-initialised = Air
    std::array<uint8_t, CHUNK_VOLUME> meta{};   // per-block metadata (water level etc.)

    BlockId Get(int x, int y, int z) const { return blocks[ChunkIndex(x, y, z)]; }
    uint8_t GetMeta(int x, int y, int z) const { return meta[ChunkIndex(x, y, z)]; }
    void Set(int x, int y, int z, BlockId id, uint8_t m = 0)
    {
        int i = ChunkIndex(x, y, z);
        blocks[i] = id;
        meta[i] = m;
    }
    int WorldX() const { return coord.x * CHUNK_SIZE_X; }
    int WorldZ() const { return coord.z * CHUNK_SIZE_Z; }
};
