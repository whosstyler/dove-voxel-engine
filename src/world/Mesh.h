#pragma once
#include <cstdint>
#include <vector>

#include "world/Chunk.h"

// ---------------------------------------------------------------------------------------------
// Vertex format shared by the mesher (CPU) and every terrain/water shader (see shaders/common.hlsli).
// Input layout: POSITION R32G32B32_FLOAT @0, TEXCOORD0 R32G32_FLOAT @12, TEXCOORD1 R32G32_FLOAT @20,
//               DATA R32_UINT @28. Stride 32 bytes.
// ---------------------------------------------------------------------------------------------
struct ChunkVertex
{
    float pos[3];  // world-space position (blocks)
    float uv[2];   // texture coordinates in tiles (0..1 per block face; may exceed 1 if faces are merged)
    float flow[2]; // water only: top faces = flow direction in world XZ * speed (0,0 = still);
                   // side faces of falling water = (0, speed) meaning the texture scrolls down (+v)
    uint32_t packed; // see PackVertex
};
static_assert(sizeof(ChunkVertex) == 32, "ChunkVertex must be 32 bytes");

// Vertex flags (bits 13-16 of packed)
constexpr uint32_t VFLAG_WAVING_LEAVES = 1; // whole vertex sways (leaves)
constexpr uint32_t VFLAG_WAVING_PLANT = 2;  // set only on the TOP vertices of plant quads (bottom stays rooted)
constexpr uint32_t VFLAG_WATER = 4;         // water surface / side
constexpr uint32_t VFLAG_FALLING = 8;       // water: part of a falling column (waterfall)

// Extra packed bits, OR them into the PackVertex result:
constexpr uint32_t VBIT_PLANT = 1u << 25;   // cross-plant geometry (two-sided foliage lighting / translucency)
constexpr uint32_t VBIT_FOLIAGE = 1u << 26; // grass tops, leaves, plants: receive natural colour variation

// packed bits:  0-2 normal index (Face order) | 3-4 ambient occlusion 0..3 (3 = fully lit)
//               5-12 texture layer (TextureId)  | 13-16 flags | 17-20 sky light 0..15 | 21-24 block light 0..15
//               25 VBIT_PLANT | 26 VBIT_FOLIAGE | 27-31 reserved
inline constexpr uint32_t PackVertex(uint32_t face, uint32_t ao, uint32_t texLayer, uint32_t flags, uint32_t skyLight,
                                     uint32_t blockLight)
{
    return (face & 7u) | ((ao & 3u) << 3) | ((texLayer & 255u) << 5) | ((flags & 15u) << 13) |
           ((skyLight & 15u) << 17) | ((blockLight & 15u) << 21);
}

struct MeshBuffers
{
    std::vector<ChunkVertex> vertices;
    std::vector<uint32_t> indices; // triangle list, clockwise front faces (D3D default)
    bool Empty() const { return indices.empty(); }
    void Clear()
    {
        vertices.clear();
        indices.clear();
    }
};

struct ChunkMesh
{
    ChunkCoord coord;
    MeshBuffers opaque; // RenderType::Opaque
    MeshBuffers cutout; // RenderType::Cutout + Cross (alpha tested, no culling of back faces for Cross)
    MeshBuffers water;  // RenderType::Water (translucent)
    bool Empty() const { return opaque.Empty() && cutout.Empty() && water.Empty(); }
};

// A self-contained snapshot of one chunk plus a 1-block border from its 8 neighbours, so meshing can
// run on any thread without touching the World. x,z in [-1, 16], y in [0, 255].
struct MeshInput
{
    static constexpr int SX = CHUNK_SIZE_X + 2;
    static constexpr int SZ = CHUNK_SIZE_Z + 2;
    static constexpr int SY = CHUNK_HEIGHT;
    static constexpr int VOLUME = SX * SY * SZ;

    ChunkCoord coord;
    std::vector<BlockId> blocks = std::vector<BlockId>(VOLUME, BlockId::Air);
    std::vector<uint8_t> meta = std::vector<uint8_t>(VOLUME, 0);

    static constexpr int Index(int x, int y, int z) { return (y * SZ + (z + 1)) * SX + (x + 1); }

    // Outside the vertical range: below 0 is solid bedrock, above the top is air.
    BlockId Get(int x, int y, int z) const
    {
        if (y < 0) return BlockId::Bedrock;
        if (y >= SY) return BlockId::Air;
        return blocks[Index(x, y, z)];
    }
    uint8_t GetMeta(int x, int y, int z) const
    {
        if (y < 0 || y >= SY) return 0;
        return meta[Index(x, y, z)];
    }
};

// Builds the render meshes for input.coord. Pure function of the input; thread-safe.
// Positions are world space: chunk origin (coord.x*16, 0, coord.z*16) + local position.
void BuildChunkMesh(const MeshInput& input, ChunkMesh& out);
