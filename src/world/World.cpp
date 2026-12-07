#include "world/World.h"

#include <algorithm>
#include <chrono>
#include <climits>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>

#include "core/Log.h"
#include "world/WaterSim.h"

namespace
{
constexpr float WATER_TICK_SECONDS = 0.2f; // 5 water ticks per second
constexpr int WATER_MAX_UPDATES_PER_TICK = 2048;
constexpr double MESH_SNAPSHOT_BUDGET_MS = 2.5; // main-thread time per frame for mesh snapshots
constexpr float MESH_JOB_PRIORITY_BONUS = 3.0f; // mesh jobs run before generation jobs at similar distance

// Circular chunk radius test (a little rounder than dx^2 + dz^2 <= r^2).
bool InRadius(int dx, int dz, int r) { return dx * dx + dz * dz <= r * r + r; }

struct ChunkSlot
{
    std::unique_ptr<Chunk> chunk;
    bool dirty = true;       // needs (re)meshing
    uint64_t meshTicket = 0; // mesh job in flight for this slot (0 = none)
    int topY = 0;            // highest non-air y (bounds snapshot copies)
};

enum class JobType
{
    Generate,
    Mesh
};

struct Job
{
    JobType type = JobType::Generate;
    ChunkCoord coord;
    float priority = 0.0f; // lower runs first
    uint64_t ticket = 0;
    std::unique_ptr<MeshInput> input;
};

struct MeshResult
{
    ChunkCoord coord;
    uint64_t ticket = 0;
    std::unique_ptr<ChunkMesh> mesh;
};

int ComputeTopY(const Chunk& c)
{
    for (int y = CHUNK_HEIGHT - 1; y >= 0; --y)
    {
        const BlockId* layer = &c.blocks[ChunkIndex(0, y, 0)];
        for (int i = 0; i < CHUNK_SIZE_X * CHUNK_SIZE_Z; ++i)
            if (layer[i] != BlockId::Air) return y;
    }
    return 0;
}
} // namespace

struct World::Impl : public WaterSim::Host
{
    Impl(uint32_t s, int rd, Dimension d)
        : seed(s), renderDistance(std::max(2, rd)), dimension(d), genPtr(CreateGenerator(d, s)), gen(*genPtr)
    {
    }

    uint32_t seed;
    int renderDistance;
    Dimension dimension;
    std::unique_ptr<ChunkGenerator> genPtr;
    const ChunkGenerator& gen;
    WaterSim water;

    // ---- Persistent edits (player / game changes), re-applied when a chunk is generated again ----
    std::unordered_map<ChunkCoord, std::unordered_map<int, std::pair<BlockId, uint8_t>>, ChunkCoordHash> edits;

    // ---- Structure cache: per 256x256-block cell ----
    static constexpr int STRUCT_CELL = 256;
    std::unordered_map<ChunkCoord, std::vector<StructureInfo>, ChunkCoordHash> structCache;

    // ---- Main-thread state ----
    std::unordered_map<ChunkCoord, ChunkSlot, ChunkCoordHash> chunks;
    std::unordered_set<ChunkCoord, ChunkCoordHash> requested; // generation queued or running
    std::vector<std::unique_ptr<ChunkMesh>> readyMeshes;
    std::vector<ChunkCoord> unloaded;
    std::vector<std::pair<int, int>> genOffsets; // the generation set around the centre, nearest first
    ChunkCoord center;
    bool haveCenter = false;
    int offsetsRenderDistance = -1;
    float waterAccum = 0.0f;
    uint64_t nextTicket = 1;
    int meshesInFlight = 0;
    int pending = 1;
    mutable Chunk* lastChunk = nullptr; // one-entry lookup cache for block access
    mutable ChunkCoord lastCoord;

    // ---- Worker pool ----
    std::vector<std::thread> workers;
    std::mutex jobMutex;
    std::condition_variable jobCv;
    std::vector<Job> jobs;
    bool stopping = false;
    std::mutex doneMutex;
    std::vector<std::unique_ptr<Chunk>> doneChunks;
    std::vector<MeshResult> doneMeshes;

    int KeepRadius() const { return renderDistance + 2; } // unload beyond this

    // Generation set: every chunk within the render radius plus its 8 neighbours (needed for meshing).
    bool InGenSet(int dx, int dz) const
    {
        for (int oz = -1; oz <= 1; ++oz)
            for (int ox = -1; ox <= 1; ++ox)
                if (InRadius(dx + ox, dz + oz, renderDistance)) return true;
        return false;
    }

    void StartWorkers()
    {
        unsigned hc = std::thread::hardware_concurrency();
        int n = std::max(1, static_cast<int>(hc) - 1);
        for (int i = 0; i < n; ++i) workers.emplace_back([this] { WorkerLoop(); });
        LogInfo("World: seed %u, %d worker threads", seed, n);
    }

    void StopWorkers()
    {
        {
            std::lock_guard<std::mutex> lock(jobMutex);
            stopping = true;
            jobs.clear();
        }
        jobCv.notify_all();
        for (auto& t : workers) t.join();
        workers.clear();
    }

    void WorkerLoop()
    {
        for (;;)
        {
            Job job;
            {
                std::unique_lock<std::mutex> lock(jobMutex);
                jobCv.wait(lock, [this] { return stopping || !jobs.empty(); });
                if (stopping) return;
                size_t best = 0;
                for (size_t i = 1; i < jobs.size(); ++i)
                    if (jobs[i].priority < jobs[best].priority) best = i;
                job = std::move(jobs[best]);
                if (best != jobs.size() - 1) jobs[best] = std::move(jobs.back());
                jobs.pop_back();
            }
            if (job.type == JobType::Generate)
            {
                auto chunk = std::make_unique<Chunk>();
                chunk->coord = job.coord;
                gen.Generate(*chunk);
                std::lock_guard<std::mutex> lock(doneMutex);
                doneChunks.push_back(std::move(chunk));
            }
            else
            {
                auto mesh = std::make_unique<ChunkMesh>();
                BuildChunkMesh(*job.input, *mesh);
                mesh->coord = job.coord;
                job.input.reset();
                std::lock_guard<std::mutex> lock(doneMutex);
                doneMeshes.push_back({job.coord, job.ticket, std::move(mesh)});
            }
        }
    }

    // ---- Block access (main thread) ----
    Chunk* FindChunk(const ChunkCoord& c) const
    {
        if (lastChunk && lastCoord == c) return lastChunk;
        auto it = chunks.find(c);
        if (it == chunks.end()) return nullptr;
        lastChunk = it->second.chunk.get();
        lastCoord = c;
        return lastChunk;
    }

    ChunkSlot* FindSlot(const ChunkCoord& c)
    {
        auto it = chunks.find(c);
        return it == chunks.end() ? nullptr : &it->second;
    }

    // Marks every chunk whose mesh (chunk + 1-block border) contains block (x, y, z).
    void MarkDirty(int x, int y, int z)
    {
        ChunkCoord c = ChunkCoordFromBlock(x, z);
        int lx = FloorMod(x, CHUNK_SIZE_X), lz = FloorMod(z, CHUNK_SIZE_Z);
        int x0 = lx == 0 ? -1 : 0, x1 = lx == CHUNK_SIZE_X - 1 ? 1 : 0;
        int z0 = lz == 0 ? -1 : 0, z1 = lz == CHUNK_SIZE_Z - 1 ? 1 : 0;
        for (int dz = z0; dz <= z1; ++dz)
            for (int dx = x0; dx <= x1; ++dx)
                if (ChunkSlot* s = FindSlot({c.x + dx, c.z + dz}))
                {
                    s->dirty = true;
                    if (dx == 0 && dz == 0) s->topY = std::max(s->topY, y);
                }
    }

    void SetBlockRaw(int x, int y, int z, BlockId id, uint8_t meta)
    {
        Chunk* ch = FindChunk(ChunkCoordFromBlock(x, z));
        if (!ch) return;
        ch->Set(FloorMod(x, CHUNK_SIZE_X), y, FloorMod(z, CHUNK_SIZE_Z), id, meta);
        MarkDirty(x, y, z);
    }

    // ---- WaterSim::Host ----
    int Cell(int x, int y, int z) const override
    {
        if (y < 0) return WaterRules::SOLID;
        if (y >= CHUNK_HEIGHT) return WaterRules::OPEN;
        const Chunk* ch = FindChunk(ChunkCoordFromBlock(x, z));
        if (!ch) return WaterRules::SOLID;
        int i = ChunkIndex(FloorMod(x, CHUNK_SIZE_X), y, FloorMod(z, CHUNK_SIZE_Z));
        return WaterRules::ClassifyBlock(ch->blocks[i], ch->meta[i]);
    }

    void SetWaterCell(int x, int y, int z, int state) override
    {
        if (y < 0 || y >= CHUNK_HEIGHT) return;
        Chunk* ch = FindChunk(ChunkCoordFromBlock(x, z));
        if (!ch) return;
        int lx = FloorMod(x, CHUNK_SIZE_X), lz = FloorMod(z, CHUNK_SIZE_Z);
        if (state < 0)
        {
            if (ch->Get(lx, y, lz) != BlockId::Water) return;
            ch->Set(lx, y, lz, BlockId::Air, 0);
        }
        else
            ch->Set(lx, y, lz, BlockId::Water, static_cast<uint8_t>(state));
        MarkDirty(x, y, z);
    }

    // ---- Streaming ----
    void BuildOffsets()
    {
        genOffsets.clear();
        const int r = renderDistance + 2;
        for (int dz = -r; dz <= r; ++dz)
            for (int dx = -r; dx <= r; ++dx)
                if (InGenSet(dx, dz)) genOffsets.push_back({dx, dz});
        std::sort(genOffsets.begin(), genOffsets.end(), [](const auto& a, const auto& b) {
            return a.first * a.first + a.second * a.second < b.first * b.first + b.second * b.second;
        });
        offsetsRenderDistance = renderDistance;
    }

    float DistSq(const ChunkCoord& c) const
    {
        float dx = static_cast<float>(c.x - center.x), dz = static_cast<float>(c.z - center.z);
        return dx * dx + dz * dz;
    }

    void OnCenterChanged()
    {
        const int keepR = KeepRadius();
        if (offsetsRenderDistance != renderDistance) BuildOffsets();

        // Re-prioritise queued jobs and cancel generation that went out of range.
        {
            std::lock_guard<std::mutex> lock(jobMutex);
            for (size_t i = 0; i < jobs.size();)
            {
                Job& j = jobs[i];
                int dx = j.coord.x - center.x, dz = j.coord.z - center.z;
                if (j.type == JobType::Generate && !InGenSet(dx, dz))
                {
                    requested.erase(j.coord);
                    if (i != jobs.size() - 1) j = std::move(jobs.back());
                    jobs.pop_back();
                    continue;
                }
                j.priority = DistSq(j.coord) - (j.type == JobType::Mesh ? MESH_JOB_PRIORITY_BONUS : 0.0f);
                ++i;
            }
        }

        // Unload far chunks.
        for (auto it = chunks.begin(); it != chunks.end();)
        {
            int dx = it->first.x - center.x, dz = it->first.z - center.z;
            if (InRadius(dx, dz, keepR))
            {
                ++it;
                continue;
            }
            const ChunkCoord c = it->first;
            water.ForgetChunk(c);
            readyMeshes.erase(std::remove_if(readyMeshes.begin(), readyMeshes.end(),
                                             [&](const std::unique_ptr<ChunkMesh>& m) { return m->coord == c; }),
                              readyMeshes.end());
            unloaded.push_back(c);
            it = chunks.erase(it);
        }
        lastChunk = nullptr;
    }

    void DrainWorkerResults()
    {
        std::vector<std::unique_ptr<Chunk>> newChunks;
        std::vector<MeshResult> newMeshes;
        {
            std::lock_guard<std::mutex> lock(doneMutex);
            newChunks.swap(doneChunks);
            newMeshes.swap(doneMeshes);
        }
        const int keepR = KeepRadius();
        for (auto& ch : newChunks)
        {
            ChunkCoord c = ch->coord;
            requested.erase(c);
            if (!InRadius(c.x - center.x, c.z - center.z, keepR) || chunks.count(c)) continue;
            auto ed = edits.find(c);
            if (ed != edits.end())
                for (const auto& [idx, v] : ed->second)
                {
                    ch->blocks[idx] = v.first;
                    ch->meta[idx] = v.second;
                }
            ChunkSlot slot;
            slot.topY = ComputeTopY(*ch);
            slot.chunk = std::move(ch);
            chunks.emplace(c, std::move(slot));
            if (ed != edits.end())
            {
                lastChunk = nullptr;
                for (const auto& [idx, v] : ed->second)
                {
                    const int lx = idx % CHUNK_SIZE_X, lz = (idx / CHUNK_SIZE_X) % CHUNK_SIZE_Z,
                              y = idx / (CHUNK_SIZE_X * CHUNK_SIZE_Z);
                    water.WakeAround(*this, c.x * CHUNK_SIZE_X + lx, y, c.z * CHUNK_SIZE_Z + lz);
                }
            }
            // A chunk is only meshed once all 8 neighbours exist, so no neighbour needs a remesh here.
        }
        for (auto& r : newMeshes)
        {
            --meshesInFlight;
            ChunkSlot* slot = FindSlot(r.coord);
            if (!slot || slot->meshTicket != r.ticket) continue; // unloaded (or reloaded) meanwhile
            slot->meshTicket = 0;
            unloaded.erase(std::remove(unloaded.begin(), unloaded.end(), r.coord), unloaded.end());
            readyMeshes.push_back(std::move(r.mesh));
        }
    }

    void RequestGeneration()
    {
        std::vector<Job> newJobs;
        for (const auto& o : genOffsets)
        {
            ChunkCoord c{center.x + o.first, center.z + o.second};
            if (chunks.count(c) || requested.count(c)) continue;
            requested.insert(c);
            Job j;
            j.type = JobType::Generate;
            j.coord = c;
            j.priority = DistSq(c);
            newJobs.push_back(std::move(j));
        }
        if (newJobs.empty()) return;
        {
            std::lock_guard<std::mutex> lock(jobMutex);
            for (auto& j : newJobs) jobs.push_back(std::move(j));
        }
        jobCv.notify_all();
    }

    bool NeighboursLoaded(const ChunkCoord& c) const
    {
        for (int dz = -1; dz <= 1; ++dz)
            for (int dx = -1; dx <= 1; ++dx)
                if ((dx || dz) && !chunks.count({c.x + dx, c.z + dz})) return false;
        return true;
    }

    // Copies the chunk plus a 1-block border from its neighbours (all loaded) into a mesher snapshot.
    void BuildSnapshot(const ChunkCoord& c, MeshInput& in)
    {
        in.coord = c;
        const Chunk* nb[3][3];
        int topY = 0;
        for (int dz = -1; dz <= 1; ++dz)
            for (int dx = -1; dx <= 1; ++dx)
            {
                const ChunkSlot& s = chunks.find({c.x + dx, c.z + dz})->second;
                nb[dz + 1][dx + 1] = s.chunk.get();
                topY = std::max(topY, s.topY);
            }
        topY = std::min(topY + 1, CHUNK_HEIGHT - 1);
        for (int y = 0; y <= topY; ++y)
            for (int z = -1; z <= CHUNK_SIZE_Z; ++z)
            {
                int row = z < 0 ? 0 : (z >= CHUNK_SIZE_Z ? 2 : 1);
                int lz = FloorMod(z, CHUNK_SIZE_Z);
                const Chunk* L = nb[row][0];
                const Chunk* M = nb[row][1];
                const Chunk* R = nb[row][2];
                int src = ChunkIndex(0, y, lz);
                int dst = MeshInput::Index(-1, y, z);
                BlockId* db = &in.blocks[dst];
                uint8_t* dm = &in.meta[dst];
                db[0] = L->blocks[src + CHUNK_SIZE_X - 1];
                dm[0] = L->meta[src + CHUNK_SIZE_X - 1];
                std::memcpy(db + 1, &M->blocks[src], CHUNK_SIZE_X * sizeof(BlockId));
                std::memcpy(dm + 1, &M->meta[src], CHUNK_SIZE_X);
                db[CHUNK_SIZE_X + 1] = R->blocks[src];
                dm[CHUNK_SIZE_X + 1] = R->meta[src];
            }
    }

    void ScheduleMeshing()
    {
        const int R = renderDistance;
        std::vector<std::pair<float, ChunkCoord>> cands;
        for (auto& [c, slot] : chunks)
        {
            if (!slot.dirty || slot.meshTicket != 0) continue;
            if (!InRadius(c.x - center.x, c.z - center.z, R)) continue;
            if (!NeighboursLoaded(c)) continue;
            cands.push_back({DistSq(c), c});
        }
        if (cands.empty()) return;
        std::sort(cands.begin(), cands.end(), [](const auto& a, const auto& b) { return a.first < b.first; });

        const int maxInFlight = static_cast<int>(workers.size()) * 2 + 4;
        auto start = std::chrono::steady_clock::now();
        std::vector<Job> newJobs;
        for (const auto& cand : cands)
        {
            if (meshesInFlight >= maxInFlight) break;
            double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
            if (!newJobs.empty() && ms > MESH_SNAPSHOT_BUDGET_MS) break;
            ChunkSlot& slot = chunks.find(cand.second)->second;
            Job j;
            j.type = JobType::Mesh;
            j.coord = cand.second;
            j.priority = cand.first - MESH_JOB_PRIORITY_BONUS;
            j.ticket = nextTicket++;
            j.input = std::make_unique<MeshInput>();
            BuildSnapshot(cand.second, *j.input);
            slot.dirty = false;
            slot.meshTicket = j.ticket;
            ++meshesInFlight;
            newJobs.push_back(std::move(j));
        }
        {
            std::lock_guard<std::mutex> lock(jobMutex);
            for (auto& j : newJobs) jobs.push_back(std::move(j));
        }
        jobCv.notify_all();
    }

    int CountPending() const
    {
        int n = 0;
        for (const auto& o : genOffsets)
            if (!chunks.count({center.x + o.first, center.z + o.second})) ++n;
        for (const auto& [c, slot] : chunks)
            if ((slot.dirty || slot.meshTicket != 0) && InRadius(c.x - center.x, c.z - center.z, renderDistance)) ++n;
        return n;
    }

    void Update(const Vec3& pos, float dt)
    {
        ChunkCoord c = ChunkCoordFromBlock(FloorToInt(pos.x), FloorToInt(pos.z));
        if (!haveCenter || !(c == center) || offsetsRenderDistance != renderDistance)
        {
            center = c;
            haveCenter = true;
            OnCenterChanged();
        }
        DrainWorkerResults();
        RequestGeneration();

        waterAccum += dt;
        int ticks = 0;
        while (waterAccum >= WATER_TICK_SECONDS && ticks < 2)
        {
            water.Tick(*this, WATER_MAX_UPDATES_PER_TICK);
            waterAccum -= WATER_TICK_SECONDS;
            ++ticks;
        }
        waterAccum = std::min(waterAccum, WATER_TICK_SECONDS);

        ScheduleMeshing();
        pending = CountPending();
    }
};

World::World(uint32_t seed, int renderDistanceChunks, Dimension dimension)
    : m(std::make_unique<Impl>(seed, renderDistanceChunks, dimension))
{
    m->StartWorkers();
}

World::~World() { m->StopWorkers(); }

void World::Update(const Vec3& center, float dt) { m->Update(center, dt); }

BlockId World::GetBlock(int x, int y, int z) const
{
    if (y < 0) return BlockId::Bedrock;
    if (y >= CHUNK_HEIGHT) return BlockId::Air;
    const Chunk* ch = m->FindChunk(ChunkCoordFromBlock(x, z));
    return ch ? ch->Get(FloorMod(x, CHUNK_SIZE_X), y, FloorMod(z, CHUNK_SIZE_Z)) : BlockId::Air;
}

uint8_t World::GetMeta(int x, int y, int z) const
{
    if (y < 0 || y >= CHUNK_HEIGHT) return 0;
    const Chunk* ch = m->FindChunk(ChunkCoordFromBlock(x, z));
    return ch ? ch->GetMeta(FloorMod(x, CHUNK_SIZE_X), y, FloorMod(z, CHUNK_SIZE_Z)) : 0;
}

bool World::IsBlockLoaded(int x, int z) const { return m->FindChunk(ChunkCoordFromBlock(x, z)) != nullptr; }

bool World::IsChunkLoaded(const ChunkCoord& c) const { return m->FindChunk(c) != nullptr; }

void World::SetBlock(int x, int y, int z, BlockId id, uint8_t meta, bool persistent)
{
    if (y < 0 || y >= CHUNK_HEIGHT || !m->FindChunk(ChunkCoordFromBlock(x, z))) return;
    m->SetBlockRaw(x, y, z, id, meta);
    if (persistent)
        m->edits[ChunkCoordFromBlock(x, z)][ChunkIndex(FloorMod(x, CHUNK_SIZE_X), y, FloorMod(z, CHUNK_SIZE_Z))] = {id, meta};
    m->water.WakeAround(*m, x, y, z);
}

int World::GetSurfaceHeight(int x, int z) const
{
    const Chunk* ch = m->FindChunk(ChunkCoordFromBlock(x, z));
    if (!ch) return -1;
    int lx = FloorMod(x, CHUNK_SIZE_X), lz = FloorMod(z, CHUNK_SIZE_Z);
    for (int y = CHUNK_HEIGHT - 1; y >= 0; --y)
        if (ch->Get(lx, y, lz) != BlockId::Air) return y;
    return -1;
}

const char* World::GetBiomeName(int x, int z) const { return m->gen.BiomeName(x, z); }

Region World::GetRegion(int x, int y, int z) const { return m->gen.GetRegion(x, y, z); }

Dimension World::GetDimension() const { return m->dimension; }

const ChunkGenerator& World::Generator() const { return m->gen; }

void World::FindStructures(int minX, int minZ, int maxX, int maxZ, std::vector<StructureInfo>& out) const
{
    const int S = Impl::STRUCT_CELL;
    const size_t first = out.size();
    for (int cz = FloorDiv(minZ, S); cz <= FloorDiv(maxZ, S); ++cz)
        for (int cx = FloorDiv(minX, S); cx <= FloorDiv(maxX, S); ++cx)
        {
            auto it = m->structCache.find({cx, cz});
            if (it == m->structCache.end())
            {
                std::vector<StructureInfo> found;
                m->gen.FindStructures(cx * S, cz * S, cx * S + S - 1, cz * S + S - 1, found);
                it = m->structCache.emplace(ChunkCoord{cx, cz}, std::move(found)).first;
            }
            for (const auto& s : it->second)
            {
                if (s.maxX < minX || s.minX > maxX || s.maxZ < minZ || s.minZ > maxZ) continue;
                bool dup = false;
                for (size_t i = first; i < out.size() && !dup; ++i) dup = out[i].id == s.id;
                if (!dup) out.push_back(s);
            }
        }
}

void World::ExportEdits(std::vector<BlockEdit>& out) const
{
    for (const auto& [c, map] : m->edits)
        for (const auto& [idx, v] : map)
        {
            BlockEdit e;
            e.x = c.x * CHUNK_SIZE_X + idx % CHUNK_SIZE_X;
            e.z = c.z * CHUNK_SIZE_Z + (idx / CHUNK_SIZE_X) % CHUNK_SIZE_Z;
            e.y = idx / (CHUNK_SIZE_X * CHUNK_SIZE_Z);
            e.id = v.first;
            e.meta = v.second;
            out.push_back(e);
        }
}

void World::ImportEdits(const std::vector<BlockEdit>& edits)
{
    for (const auto& e : edits)
    {
        if (e.y < 0 || e.y >= CHUNK_HEIGHT) continue;
        const ChunkCoord c = ChunkCoordFromBlock(e.x, e.z);
        m->edits[c][ChunkIndex(FloorMod(e.x, CHUNK_SIZE_X), e.y, FloorMod(e.z, CHUNK_SIZE_Z))] = {e.id, e.meta};
        if (m->FindChunk(c)) SetBlock(e.x, e.y, e.z, e.id, e.meta, false);
    }
}

void World::TakeReadyMeshes(std::vector<std::unique_ptr<ChunkMesh>>& out)
{
    for (auto& mesh : m->readyMeshes) out.push_back(std::move(mesh));
    m->readyMeshes.clear();
}

void World::TakeUnloadedChunks(std::vector<ChunkCoord>& out)
{
    out.insert(out.end(), m->unloaded.begin(), m->unloaded.end());
    m->unloaded.clear();
}

int World::RenderDistance() const { return m->renderDistance; }

void World::SetRenderDistance(int chunks) { m->renderDistance = std::max(2, chunks); }

uint32_t World::Seed() const { return m->seed; }

int World::PendingWork() const { return m->pending; }
