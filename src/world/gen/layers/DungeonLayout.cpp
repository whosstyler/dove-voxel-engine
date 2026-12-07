// Grid-of-rooms dungeon generator shared by every layer (see DungeonLayout.h).
#include "world/gen/layers/DungeonLayout.h"

#include <algorithm>
#include <cmath>

#include "world/Noise.h"
#include "world/gen/layers/ChunkWriter.h"

namespace
{
constexpr int SHAFT_RADIUS = 3;   // stair shaft interior: 7 x 7 around the entrance column
constexpr int PILLAR_RADIUS = 1;  // central 3 x 3 pillar the stairs wind around
constexpr int ARCH_RADIUS = 5;    // entrance platform / arch around the shaft
constexpr int STEPS_PER_TURN = 16;

// Local (u along `facing`, v across) -> world XZ offsets.
void ToWorld(int facing, int u, int v, int& dx, int& dz)
{
    switch (facing & 3)
    {
    case 0: dx = u, dz = v; break;
    case 1: dx = -v, dz = u; break;
    case 2: dx = -u, dz = -v; break;
    default: dx = v, dz = -u; break;
    }
}

DungeonBox LocalBox(const DungeonLayout& L, int u0, int v0, int u1, int v1, int y0, int y1)
{
    int ax, az, bx, bz;
    ToWorld(L.facing, u0, v0, ax, az);
    ToWorld(L.facing, u1, v1, bx, bz);
    DungeonBox b;
    b.minX = L.entranceX + std::min(ax, bx), b.maxX = L.entranceX + std::max(ax, bx);
    b.minZ = L.entranceZ + std::min(az, bz), b.maxZ = L.entranceZ + std::max(az, bz);
    b.minY = y0, b.maxY = y1;
    return b;
}

void Union(DungeonBox& a, const DungeonBox& b)
{
    a.minX = std::min(a.minX, b.minX), a.minY = std::min(a.minY, b.minY), a.minZ = std::min(a.minZ, b.minZ);
    a.maxX = std::max(a.maxX, b.maxX), a.maxY = std::max(a.maxY, b.maxY), a.maxZ = std::max(a.maxZ, b.maxZ);
}

void AddAnchor(DungeonLayout& L, std::string name, int x, int y, int z, int param = 0)
{
    StructureAnchor a;
    a.name = std::move(name);
    a.x = x, a.y = y, a.z = z;
    a.param = param;
    L.anchors.push_back(std::move(a));
}

// Step index (0..15) of a shaft column around the centre: one block lower per 1/16 turn.
int StepIndex(int dx, int dz)
{
    float a = std::atan2(static_cast<float>(dz), static_cast<float>(dx)); // -pi..pi
    int k = static_cast<int>(std::floor((a + PI) / (2.0f * PI) * STEPS_PER_TURN));
    return ((k % STEPS_PER_TURN) + STEPS_PER_TURN) % STEPS_PER_TURN;
}
} // namespace

DungeonLayout BuildDungeonLayout(uint32_t seed, int entranceX, int groundY, int entranceZ, int floorY, int facing,
                                 const DungeonParams& p)
{
    DungeonLayout L;
    L.entranceX = entranceX, L.groundY = groundY, L.entranceZ = entranceZ;
    L.floorY = std::max(3, std::min(floorY, groundY - 8));
    L.facing = facing & 3;
    L.seed = seed;
    Rng rng(HashInts(seed, entranceX, entranceZ, 0xD00D));

    const int W = std::max(1, p.gridLength), H = std::max(1, p.gridWidth);
    const int startJ = H / 2;
    auto idx = [&](int i, int j) { return j * W + i; };

    // ---- Room graph: random spanning tree from the entrance cell (some cells left out), plus loops ----
    std::vector<uint8_t> blocked(W * H, 0), visited(W * H, 0);
    for (int c = 0; c < W * H; ++c)
        if (c != idx(0, startJ) && rng.Chance(0.15f)) blocked[c] = 1;
    std::vector<std::pair<int, int>> edges;
    std::vector<int> stack = {idx(0, startJ)};
    visited[idx(0, startJ)] = 1;
    const int DI[4] = {1, 0, -1, 0}, DJ[4] = {0, 1, 0, -1};
    while (!stack.empty())
    {
        int c = stack.back();
        int ci = c % W, cj = c / W;
        int order[4] = {0, 1, 2, 3};
        for (int k = 3; k > 0; --k) std::swap(order[k], order[rng.Range(0, k)]);
        bool moved = false;
        for (int k = 0; k < 4 && !moved; ++k)
        {
            int ni = ci + DI[order[k]], nj = cj + DJ[order[k]];
            if (ni < 0 || nj < 0 || ni >= W || nj >= H) continue;
            int n = idx(ni, nj);
            if (visited[n] || blocked[n]) continue;
            visited[n] = 1;
            edges.push_back({c, n});
            stack.push_back(n);
            moved = true;
        }
        if (!moved) stack.pop_back();
    }
    std::vector<int> degree(W * H, 0);
    for (auto& e : edges) ++degree[e.first], ++degree[e.second];
    for (int t = 0, added = 0; t < 12 && added < p.extraLoops; ++t)
    {
        int c = rng.Range(0, W * H - 1), d = rng.Range(0, 3);
        int ni = c % W + DI[d], nj = c / W + DJ[d];
        if (!visited[c] || ni < 0 || nj < 0 || ni >= W || nj >= H || !visited[idx(ni, nj)]) continue;
        int n = idx(ni, nj);
        bool exists = false;
        for (auto& e : edges) exists |= (e.first == c && e.second == n) || (e.first == n && e.second == c);
        if (exists) continue;
        edges.push_back({c, n});
        ++added;
    }

    // Depth (BFS over all corridors); the deepest room becomes the arena.
    std::vector<int> depth(W * H, -1);
    std::vector<int> queue = {idx(0, startJ)};
    depth[idx(0, startJ)] = 0;
    for (size_t q = 0; q < queue.size(); ++q)
        for (auto& e : edges)
        {
            int a = queue[q], b = e.first == a ? e.second : (e.second == a ? e.first : -1);
            if (b >= 0 && depth[b] < 0)
            {
                depth[b] = depth[a] + 1;
                queue.push_back(b);
            }
        }
    int bossCell = idx(0, startJ);
    for (int c = 0; c < W * H; ++c)
        if (depth[c] > depth[bossCell] || (depth[c] == depth[bossCell] && depth[c] > 0 && c % W > bossCell % W)) bossCell = c;

    // ---- Rooms ----
    std::vector<int> roomOfCell(W * H, -1);
    std::vector<int> halfU(W * H, 0), halfV(W * H, 0);
    const int maxHalf = std::max(4, p.cellSize / 2 - 4);
    std::vector<int> cells = queue; // BFS order: the entrance room first
    int trapN = 0, puzzleN = 0, chestN = 0;
    for (int c : cells)
    {
        const int ci = c % W, cj = c / W;
        DungeonRoom room;
        room.depth = depth[c];
        int hu = rng.Range(4, maxHalf), hv = rng.Range(4, maxHalf), h = p.roomHeight;
        if (c == idx(0, startJ))
        {
            room.kind = DungeonRoomKind::Entrance;
            hu = hv = SHAFT_RADIUS + 3;
        }
        else if (c == bossCell)
        {
            room.kind = DungeonRoomKind::Boss;
            hu = hv = p.cellSize / 2 - 1;
            h = p.arenaHeight;
        }
        else if (degree[c] == 1)
        {
            room.kind = DungeonRoomKind::Treasure;
            h = std::max(4, p.roomHeight - 1);
        }
        else
        {
            uint32_t r = rng.Next() % 5;
            room.kind = r < 2 ? DungeonRoomKind::Trap : (r < 4 ? DungeonRoomKind::Puzzle : DungeonRoomKind::Hall);
        }
        halfU[c] = hu, halfV[c] = hv;
        const int u = ci * p.cellSize, v = (cj - startJ) * p.cellSize;
        room.box = LocalBox(L, u - hu, v - hv, u + hu, v + hv, L.floorY, L.floorY + h - 1);
        roomOfCell[c] = static_cast<int>(L.rooms.size());

        // anchors (feet level)
        const int n = roomOfCell[c];
        int cx = room.box.CenterX(), cz = room.box.CenterZ();
        AddAnchor(L, "room:" + std::to_string(n), cx, L.floorY, cz, static_cast<int>(room.kind));
        if (room.kind == DungeonRoomKind::Trap && !p.trapKinds.empty())
        {
            const std::string& kind = p.trapKinds[rng.Next() % p.trapKinds.size()];
            AddAnchor(L, "trap:" + kind + ":" + std::to_string(trapN++), cx, L.floorY, cz, n);
        }
        else if (room.kind == DungeonRoomKind::Puzzle && !p.puzzleKinds.empty())
        {
            const std::string& kind = p.puzzleKinds[rng.Next() % p.puzzleKinds.size()];
            AddAnchor(L, "puzzle:" + kind + ":" + std::to_string(puzzleN++), cx, L.floorY, cz, n);
        }
        else if (room.kind == DungeonRoomKind::Treasure)
            AddAnchor(L, "chest:" + std::to_string(chestN++), cx, L.floorY + 1, cz, n); // on the dais
        else if (room.kind == DungeonRoomKind::Boss)
        {
            L.bossRoom = n;
            AddAnchor(L, "boss", cx, L.floorY, cz);
            AddAnchor(L, "arena_center", cx, L.floorY, cz);
            AddAnchor(L, "arena_min", room.box.minX, room.box.minY, room.box.minZ);
            AddAnchor(L, "arena_max", room.box.maxX, room.box.maxY, room.box.maxZ);
            int ex, ez;
            ToWorld(L.facing, u + hu - 2, v, ex, ez);
            AddAnchor(L, "exit", L.entranceX + ex, L.floorY, L.entranceZ + ez);
            ToWorld(L.facing, u + hu - 2, v + 3, ex, ez);
            AddAnchor(L, "chest:" + std::to_string(chestN++), L.entranceX + ex, L.floorY, L.entranceZ + ez, n);
        }
        L.rooms.push_back(room);
    }

    // ---- Corridors between connected rooms ----
    for (auto& e : edges)
    {
        int a = e.first, b = e.second;
        if (roomOfCell[a] < 0 || roomOfCell[b] < 0) continue;
        int ai = a % W, aj = a / W, bi = b % W, bj = b / W;
        int ua = ai * p.cellSize, va = (aj - startJ) * p.cellSize, ub = bi * p.cellSize, vb = (bj - startJ) * p.cellSize;
        DungeonBox box;
        if (aj == bj) // along u
        {
            if (ua > ub) std::swap(ua, ub), std::swap(a, b);
            box = LocalBox(L, ua + halfU[a] + 1, va - 1, ub - halfU[b] - 1, va + 1, L.floorY, L.floorY + p.corridorHeight - 1);
        }
        else
        {
            if (va > vb) std::swap(va, vb), std::swap(a, b);
            box = LocalBox(L, ua - 1, va + halfV[a] + 1, ua + 1, vb - halfV[b] - 1, L.floorY, L.floorY + p.corridorHeight - 1);
        }
        L.corridors.push_back(box);
    }

    // ---- Stair shaft and the entrance (bottom: entrance room floor, top: a little above ground) ----
    L.shaft = {entranceX - SHAFT_RADIUS, L.floorY, entranceZ - SHAFT_RADIUS, entranceX + SHAFT_RADIUS, groundY + 4,
               entranceZ + SHAFT_RADIUS};
    int ax, az;
    ToWorld(L.facing, -ARCH_RADIUS, 0, ax, az);
    L.anchors.insert(L.anchors.begin(), StructureAnchor{"entrance", entranceX + ax, groundY, entranceZ + az, 0});

    L.bounds = L.shaft.Grow(1);
    Union(L.bounds, {entranceX - ARCH_RADIUS, groundY - 4, entranceZ - ARCH_RADIUS, entranceX + ARCH_RADIUS, groundY + 5,
                     entranceZ + ARCH_RADIUS});
    for (const auto& r : L.rooms) Union(L.bounds, r.box.Grow(1));
    for (const auto& c : L.corridors) Union(L.bounds, c.Grow(1));
    return L;
}

void StampDungeon(const DungeonLayout& L, const DungeonPalette& pal, Chunk& chunk)
{
    ChunkWriter w(chunk);
    if (!w.OverlapsXZ(L.bounds.minX, L.bounds.minZ, L.bounds.maxX, L.bounds.maxZ)) return;
    const int ex = L.entranceX, ez = L.entranceZ, gy = L.groundY, fy = L.floorY;
    auto shell = [&](const DungeonBox& b) {
        if (w.OverlapsXZ(b.minX - 1, b.minZ - 1, b.maxX + 1, b.maxZ + 1))
            w.Box(b.minX - 1, b.minY - 1, b.minZ - 1, b.maxX + 1, b.maxY + 1, b.maxZ + 1, pal.wall);
    };
    auto carve = [&](const DungeonBox& b) {
        if (w.OverlapsXZ(b.minX, b.minZ, b.maxX, b.maxZ)) w.Box(b.minX, b.minY, b.minZ, b.maxX, b.maxY, b.maxZ, BlockId::Air);
    };

    // 1. closed shells, 2. interiors (corridor shells must not close room interiors)
    for (const auto& r : L.rooms) shell(r.box);
    for (const auto& c : L.corridors) shell(c);
    shell({L.shaft.minX, fy, L.shaft.minZ, L.shaft.maxX, gy - 2, L.shaft.maxZ});
    for (const auto& r : L.rooms) carve(r.box);
    for (const auto& c : L.corridors) carve(c);
    carve(L.shaft);

    // 3. floors with accent borders, a skirting band and wall lights
    for (const auto& r : L.rooms)
    {
        const DungeonBox& b = r.box;
        if (!w.OverlapsXZ(b.minX - 1, b.minZ - 1, b.maxX + 1, b.maxZ + 1)) continue;
        for (int z = b.minZ; z <= b.maxZ; ++z)
            for (int x = b.minX; x <= b.maxX; ++x)
            {
                bool border = x == b.minX || x == b.maxX || z == b.minZ || z == b.maxZ;
                w.Set(x, fy - 1, z, border ? pal.floorAccent : pal.floor);
            }
        for (int x = b.minX - 1; x <= b.maxX + 1; ++x)
            for (int z = b.minZ - 1; z <= b.maxZ + 1; ++z)
            {
                bool wallCol = x == b.minX - 1 || x == b.maxX + 1 || z == b.minZ - 1 || z == b.maxZ + 1;
                if (!wallCol) continue;
                w.SetIfSolid(x, fy, z, pal.wallAccent);
                if (((x + z) % 5) == 0) w.SetIfSolid(x, fy + 2, z, pal.light);
            }
    }
    for (const auto& c : L.corridors)
        for (int z = c.minZ; z <= c.maxZ; ++z)
            for (int x = c.minX; x <= c.maxX; ++x)
                if (w.ContainsXZ(x, z)) w.Set(x, fy - 1, z, pal.floor);

    // 4. per-room furniture
    Rng rng(HashInts(L.seed, ex, ez, 0xF00D));
    for (const auto& r : L.rooms)
    {
        const DungeonBox& b = r.box;
        const int cx = b.CenterX(), cz = b.CenterZ();
        const int hx = (b.maxX - b.minX) / 2, hz = (b.maxZ - b.minZ) / 2;
        auto pillar = [&](int x, int z, BlockId lightAt) {
            for (int y = b.minY; y <= b.maxY; ++y) w.Set(x, y, z, pal.pillar);
            if (lightAt != BlockId::Air) w.Set(x, b.minY + (b.maxY - b.minY) / 2, z, lightAt);
        };
        switch (r.kind)
        {
        case DungeonRoomKind::Boss:
            for (int z = b.minZ; z <= b.maxZ; ++z)
                for (int x = b.minX; x <= b.maxX; ++x)
                {
                    int d = std::max(std::abs(x - cx), std::abs(z - cz));
                    if (d == 3 || d == hx - 2 || (d < 3 && ((x + z) & 1))) w.Set(x, fy - 1, z, pal.floorAccent);
                }
            pillar(b.minX + 2, b.minZ + 2, pal.light), pillar(b.maxX - 2, b.minZ + 2, pal.light);
            pillar(b.minX + 2, b.maxZ - 2, pal.light), pillar(b.maxX - 2, b.maxZ - 2, pal.light);
            break;
        case DungeonRoomKind::Treasure:
            for (int dz = -1; dz <= 1; ++dz)
                for (int dx = -1; dx <= 1; ++dx) w.Set(cx + dx, fy, cz + dz, pal.floorAccent); // dais
            break;
        case DungeonRoomKind::Puzzle:
            for (int k = -1; k <= 1; ++k)
            {
                int px = hx >= hz ? cx + k * 2 : cx, pz = hx >= hz ? cz : cz + k * 2;
                w.Set(px, fy, pz, pal.wallAccent);
                w.Set(px, fy + 1, pz, pal.light);
            }
            break;
        case DungeonRoomKind::Trap:
            for (int k = -hx + 1; k <= hx - 1; ++k) w.Set(cx + k, fy - 1, cz, pal.floorAccent); // pressure strip
            for (int k = -hz + 1; k <= hz - 1; ++k) w.Set(cx, fy - 1, cz + k, pal.floorAccent);
            break;
        case DungeonRoomKind::Hall:
            if (hx >= 5 && hz >= 5)
            {
                pillar(b.minX + 2, b.minZ + 2, BlockId::Air), pillar(b.maxX - 2, b.minZ + 2, BlockId::Air);
                pillar(b.minX + 2, b.maxZ - 2, BlockId::Air), pillar(b.maxX - 2, b.maxZ - 2, BlockId::Air);
            }
            if (rng.Chance(0.5f)) w.Set(cx, b.maxY, cz, pal.light); // a hanging lamp
            break;
        default: break;
        }
    }

    // 5. spiral stairs around a central pillar (two blocks wide, one block lower every 1/16 turn)
    if (w.OverlapsXZ(L.shaft.minX, L.shaft.minZ, L.shaft.maxX, L.shaft.maxZ))
        for (int dz = -SHAFT_RADIUS; dz <= SHAFT_RADIUS; ++dz)
            for (int dx = -SHAFT_RADIUS; dx <= SHAFT_RADIUS; ++dx)
            {
                const int x = ex + dx, z = ez + dz;
                if (!w.ContainsXZ(x, z)) continue;
                if (std::max(std::abs(dx), std::abs(dz)) <= PILLAR_RADIUS)
                {
                    for (int y = fy; y < gy; ++y) w.Set(x, y, z, pal.pillar);
                    if (dx == 0 && dz == 0)
                        for (int y = fy + 3; y < gy; y += 6) w.Set(x, y, z, pal.light); // lights inside the newel
                    continue;
                }
                const int k = StepIndex(dx, dz);
                for (int y = gy - 1 - k; y >= fy; y -= STEPS_PER_TURN) w.Set(x, y, z, pal.floorAccent);
            }

    // 6. entrance arch: a platform ring, four corner posts with lights and a lintel frame
    if (w.OverlapsXZ(ex - ARCH_RADIUS, ez - ARCH_RADIUS, ex + ARCH_RADIUS, ez + ARCH_RADIUS))
        for (int dz = -ARCH_RADIUS; dz <= ARCH_RADIUS; ++dz)
            for (int dx = -ARCH_RADIUS; dx <= ARCH_RADIUS; ++dx)
            {
                const int x = ex + dx, z = ez + dz;
                if (!w.ContainsXZ(x, z)) continue;
                const int d = std::max(std::abs(dx), std::abs(dz));
                for (int y = gy; y <= gy + 5; ++y) w.Set(x, y, z, BlockId::Air);
                if (d <= SHAFT_RADIUS) continue; // the open shaft
                for (int y = gy - 4; y < gy - 1; ++y)
                    if (w.Get(x, y, z) == BlockId::Air) w.Set(x, y, z, pal.wall); // support under the platform
                w.Set(x, gy - 1, z, d == SHAFT_RADIUS + 1 ? pal.wallAccent : pal.floorAccent);
                const bool corner = std::abs(dx) == SHAFT_RADIUS + 1 && std::abs(dz) == SHAFT_RADIUS + 1;
                if (corner)
                {
                    for (int y = gy; y < gy + 4; ++y) w.Set(x, y, z, pal.pillar);
                    w.Set(x, gy + 4, z, pal.light);
                }
                else if (d == SHAFT_RADIUS + 1)
                    w.Set(x, gy + 4, z, pal.wallAccent); // lintel
            }
}

void DescribeDungeon(const DungeonLayout& L, uint32_t worldSeed, Dimension dim, const std::string& name, Region theme,
                     std::vector<StructureInfo>& out)
{
    StructureInfo d;
    d.type = StructureType::Dungeon;
    d.id = HashInts(worldSeed ^ (static_cast<uint32_t>(dim) * 0x9E3779B1u), static_cast<int>(d.type), L.entranceX, L.entranceZ);
    d.name = name;
    d.theme = theme;
    d.x = L.entranceX, d.y = L.groundY, d.z = L.entranceZ;
    d.minX = L.bounds.minX, d.minY = L.bounds.minY, d.minZ = L.bounds.minZ;
    d.maxX = L.bounds.maxX, d.maxY = L.bounds.maxY, d.maxZ = L.bounds.maxZ;
    d.anchors = L.anchors;

    StructureInfo e;
    e.type = StructureType::DungeonEntrance;
    e.id = HashInts(worldSeed ^ (static_cast<uint32_t>(dim) * 0x9E3779B1u), static_cast<int>(e.type), L.entranceX, L.entranceZ);
    e.name = name;
    e.theme = theme;
    e.x = L.entranceX, e.y = L.groundY, e.z = L.entranceZ;
    e.minX = L.entranceX - ARCH_RADIUS, e.minY = L.groundY - 4, e.minZ = L.entranceZ - ARCH_RADIUS;
    e.maxX = L.entranceX + ARCH_RADIUS, e.maxY = L.groundY + 5, e.maxZ = L.entranceZ + ARCH_RADIUS;
    e.anchors.push_back(L.anchors.front()); // "entrance"
    e.anchors.push_back(StructureAnchor{"dungeon", L.entranceX, L.floorY, L.entranceZ, static_cast<int>(d.id)});

    out.push_back(std::move(d));
    out.push_back(std::move(e));
}
