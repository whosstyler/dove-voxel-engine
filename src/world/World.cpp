// STUB - replaced by the world agent.
#include "world/World.h"

struct World::Impl
{
    uint32_t seed = 0;
    int renderDistance = 12;
};

World::World(uint32_t seed, int renderDistanceChunks) : m(std::make_unique<Impl>())
{
    m->seed = seed;
    m->renderDistance = renderDistanceChunks;
}
World::~World() = default;
void World::Update(const Vec3&, float) {}
BlockId World::GetBlock(int, int y, int) const { return y < 0 ? BlockId::Bedrock : BlockId::Air; }
uint8_t World::GetMeta(int, int, int) const { return 0; }
bool World::IsBlockLoaded(int, int) const { return true; }
bool World::IsChunkLoaded(const ChunkCoord&) const { return true; }
void World::SetBlock(int, int, int, BlockId, uint8_t) {}
int World::GetSurfaceHeight(int, int) const { return 64; }
void World::TakeReadyMeshes(std::vector<std::unique_ptr<ChunkMesh>>&) {}
void World::TakeUnloadedChunks(std::vector<ChunkCoord>&) {}
int World::RenderDistance() const { return m->renderDistance; }
void World::SetRenderDistance(int chunks) { m->renderDistance = chunks; }
uint32_t World::Seed() const { return m->seed; }
int World::PendingWork() const { return 0; }
