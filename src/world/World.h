#pragma once
#include <cstdint>
#include <memory>
#include <vector>

#include "core/MathTypes.h"
#include "world/Chunk.h"
#include "world/Dimension.h"
#include "world/Mesh.h"

// A persistent block change (saved with the game, re-applied whenever the chunk is generated again).
struct BlockEdit
{
    int x = 0, y = 0, z = 0;
    BlockId id = BlockId::Air;
    uint8_t meta = 0;
};

// Owns all loaded chunks, generates them on background threads, simulates flowing water and
// schedules (re)meshing. All public methods are called from the main thread.
class World
{
public:
    explicit World(uint32_t seed, int renderDistanceChunks = 12, Dimension dimension = Dimension::Surface);
    ~World();
    World(const World&) = delete;
    World& operator=(const World&) = delete;

    // Once per frame. Streams chunks around `center` (generate within the render distance, unload
    // beyond it + 2), ticks the water simulation at a fixed rate, and schedules meshing of new/dirty
    // chunks on worker threads. A chunk is meshed only once all 8 neighbours are generated.
    void Update(const Vec3& center, float dt);

    // Air if the chunk is not loaded or y >= 256; Bedrock if y < 0.
    BlockId GetBlock(int x, int y, int z) const;
    uint8_t GetMeta(int x, int y, int z) const;
    // True once the chunk containing block column (x, z) has been generated.
    bool IsBlockLoaded(int x, int z) const;
    bool IsChunkLoaded(const ChunkCoord& c) const;

    // Changes a block (e.g. player break/place). Marks the chunk and any touched neighbours for
    // remeshing and wakes the water simulation around it. persistent: record it as a saved edit (the
    // default; pass false for transient changes such as effects that revert themselves).
    void SetBlock(int x, int y, int z, BlockId id, uint8_t meta = 0, bool persistent = true);

    // Highest y whose block is not Air (solid, plant or water) in the column; -1 if not loaded.
    int GetSurfaceHeight(int x, int z) const;
    // Display name of the biome at column (x, z), e.g. "Forest" (computed from the generator; any column).
    const char* GetBiomeName(int x, int z) const;
    // Shared region vocabulary (Caves underground on the Surface; per-layer regions elsewhere).
    Region GetRegion(int x, int y, int z) const;
    Dimension GetDimension() const;
    const ChunkGenerator& Generator() const;
    // Structures overlapping the XZ rectangle (inclusive), from a per-256-block cell cache. Main thread.
    void FindStructures(int minX, int minZ, int maxX, int maxZ, std::vector<StructureInfo>& out) const;

    // Saved edits of this dimension (ExportEdits for saving, ImportEdits after loading a save).
    void ExportEdits(std::vector<BlockEdit>& out) const;
    void ImportEdits(const std::vector<BlockEdit>& edits);

    // Finished meshes, ready for Renderer::UploadChunkMesh. Moves them out.
    void TakeReadyMeshes(std::vector<std::unique_ptr<ChunkMesh>>& out);
    // Chunks unloaded since the last call (Renderer::RemoveChunkMesh).
    void TakeUnloadedChunks(std::vector<ChunkCoord>& out);

    int RenderDistance() const;
    void SetRenderDistance(int chunks);
    uint32_t Seed() const;
    // Chunks waiting to be generated or meshed inside the render distance (0 = fully loaded).
    int PendingWork() const;

private:
    struct Impl;
    std::unique_ptr<Impl> m;
};
