#include "game/dungeon/DungeonSystem.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "audio/SoundCue.h"
#include "core/Log.h"
#include "game/Game.h"
#include "game/GameState.h"
#include "game/Particles.h"
#include "game/Player.h"
#include "game/SaveFile.h"
#include "game/dungeon/DungeonBoss.h"
#include "ui/UiDraw.h"
#include "ui/Widgets.h"
#include "world/World.h"

REGISTER_GAME_SYSTEM(DungeonSystem, SYS_ORDER_DUNGEON);

using namespace dungeon;

namespace
{
constexpr int SCAN_CELL = 256;
constexpr float SCAN_REACH = 160.0f;     // dungeons overlapping this square around the player are known
constexpr float ACTIVATE_DIST = 64.0f;   // XZ distance to the dungeon bounds
constexpr float DEACTIVATE_DIST = 96.0f;
constexpr float DRAW_DIST = 80.0f;
constexpr float EXIT_TIME = 1.2f;
constexpr float FIGHT_INTRO = 3.0f;
constexpr float TITLE_TIME = 4.6f;
constexpr float BANNER_TIME = 4.0f;

int64_t CellKey(int cx, int cz) { return (static_cast<int64_t>(cx) << 32) ^ static_cast<int64_t>(static_cast<uint32_t>(cz)); }

bool Solid(const World& w, int x, int y, int z) { return GetBlockInfo(w.GetBlock(x, y, z)).solid; }

bool StartsWith(const std::string& s, const char* p) { return s.compare(0, std::strlen(p), p) == 0; }

// "trap:<kind>:<n>" -> kind, n
bool SplitAnchor(const std::string& name, const char* prefix, std::string& kind, int& n)
{
    if (!StartsWith(name, prefix)) return false;
    const size_t a = std::strlen(prefix), b = name.rfind(':');
    if (b == std::string::npos || b < a) return false;
    kind = name.substr(a, b - a);
    n = std::atoi(name.c_str() + b + 1);
    return true;
}

uint32_t UiRgb(uint32_t rgb, float a) { return UiColor::Rgb(rgb, static_cast<uint32_t>(Saturate(a) * 255.0f + 0.5f)); }

const char* DirectionName(float dx, float dz)
{
    static const char* names[8] = {"north", "north-east", "east", "south-east", "south", "south-west", "west", "north-west"};
    float a = std::atan2(dx, dz); // 0 = +Z (north), +pi/2 = +X (east)
    int k = static_cast<int>(std::floor(a / (PI / 4.0f) + 0.5f));
    return names[((k % 8) + 8) % 8];
}
} // namespace

// =============================================================================================
// Props
// =============================================================================================
void DungeonProp::Draw(const GameContext& ctx, RenderList& out) const
{
    if (sys) sys->DrawProp(ctx, *this, out);
}

bool DungeonProp::Interact(GameContext& ctx)
{
    if (sys) sys->TouchProp(ctx, *this);
    return true;
}

void DungeonProp::OnHit(GameContext& ctx, const DamageInfo& dmg)
{
    (void)dmg;
    hitFlash = 0.6f;
    if (sys) sys->TouchProp(ctx, *this);
}

// =============================================================================================
// Lifecycle
// =============================================================================================
void DungeonSystem::Init(GameContext& ctx)
{
    (void)ctx;
    if (const char* e = std::getenv("VOXEL_DUNGEON_DEMO")) m_demo = e;
    if (const char* e = std::getenv("VOXEL_DUNGEON_BOSS")) m_forceBoss = e;
    if (!m_demo.empty()) LogInfo("DungeonSystem: demo '%s'", m_demo.c_str());
}

void DungeonSystem::OnDimensionChanged(GameContext& ctx)
{
    (void)ctx;
    // The World (and every entity) was replaced: all cached dungeons belong to the old one.
    m_fight = Fight{};
    m_sites.clear();
    m_siteById.clear();
    m_scannedCells.clear();
    m_lastSite = -1;
    m_exitCharge = 0.0f;
    ClearFx();
    if (!m_demo.empty() && m_demoStage > 0 && m_demoStage < 3) m_demoStage = 0;
}

void DungeonSystem::Update(GameContext& ctx, float dt)
{
    if (!ctx.player || !ctx.world) return;
    m_time += dt;
    ++m_frames;
    m_playerPos = ctx.player->Position();
    m_bannerT += dt;
    m_victoryT += dt;

    Discover(ctx, SCAN_REACH);
    UpdateDemo(ctx);
    UpdateSites(ctx, dt);
    UpdateFight(ctx, dt);
    UpdateFx(ctx, dt);

    // entry banner + mood
    int inside = -1;
    for (size_t i = 0; i < m_sites.size(); ++i)
        if (m_sites[i]->Contains(m_playerPos, 0.0f))
        {
            inside = static_cast<int>(i);
            break;
        }
    if (inside != m_lastSite && inside >= 0)
    {
        const Site& s = *m_sites[static_cast<size_t>(inside)];
        m_bannerT = 0.0f;
        m_bannerName = s.info.name;
        m_bannerSub = s.cleared ? "Its guardian sleeps peacefully" : "Dungeon  -  mind the traps!";
        PostUiSound("ui.discover", 0.6f);
    }
    m_lastSite = inside;
    if (inside >= 0 && ctx.mood)
    {
        ctx.mood->danger = std::max(ctx.mood->danger, m_sites[static_cast<size_t>(inside)]->cleared ? 0.1f : 0.35f);
        ctx.mood->indoors = true;
    }
    if (InBossFight() && ctx.mood)
    {
        ctx.mood->bossFight = true;
        ctx.mood->danger = 1.0f;
        ctx.mood->musicOverride = "boss";
    }
}

// =============================================================================================
// Discovery and activation
// =============================================================================================
bool DungeonSystem::Discover(GameContext& ctx, float reach)
{
    const int px = FloorToInt(m_playerPos.x), pz = FloorToInt(m_playerPos.z);
    const int r = static_cast<int>(reach);
    const int cx0 = FloorDiv(px - r, SCAN_CELL), cx1 = FloorDiv(px + r, SCAN_CELL);
    const int cz0 = FloorDiv(pz - r, SCAN_CELL), cz1 = FloorDiv(pz + r, SCAN_CELL);
    const int pcx = FloorDiv(px, SCAN_CELL), pcz = FloorDiv(pz, SCAN_CELL);
    int bx = 0, bz = 0, best = INT_MAX;
    for (int cz = cz0; cz <= cz1; ++cz)
        for (int cx = cx0; cx <= cx1; ++cx)
        {
            if (m_scannedCells.count(CellKey(cx, cz))) continue;
            const int d = (cx - pcx) * (cx - pcx) + (cz - pcz) * (cz - pcz);
            if (d < best) best = d, bx = cx, bz = cz;
        }
    if (best == INT_MAX) return false;
    m_scannedCells.insert(CellKey(bx, bz));
    m_scan.clear();
    ctx.world->FindStructures(bx * SCAN_CELL, bz * SCAN_CELL, bx * SCAN_CELL + SCAN_CELL - 1, bz * SCAN_CELL + SCAN_CELL - 1, m_scan);
    for (const StructureInfo& s : m_scan)
    {
        if (s.type == StructureType::Dungeon) AddSite(s);
        else if (ctx.dimension == Dimension::Surface && (s.type == StructureType::Temple || s.type == StructureType::RuinedTower))
            if (const StructureAnchor* a = s.FindAnchor("dungeon_entrance")) AddHollow(ctx, s, *a);
    }
    return true;
}

void DungeonSystem::AddSite(const StructureInfo& info)
{
    if (m_siteById.count(info.id)) return;
    auto s = std::make_unique<Site>();
    s->info = info;
    s->cleared = m_cleared.count(info.id) != 0;
    m_siteById[info.id] = static_cast<int>(m_sites.size());
    m_sites.push_back(std::move(s));
}

void DungeonSystem::UpdateSites(GameContext& ctx, float dt)
{
    for (size_t i = 0; i < m_sites.size(); ++i)
    {
        Site& s = *m_sites[i];
        const int si = static_cast<int>(i);
        const float d = s.DistXZ(m_playerPos);
        if (!s.active && d < ACTIVATE_DIST)
        {
            if (s.hollow && !s.hollow->Ready())
            {
                UpdateHollow(ctx, s);
                continue;
            }
            if (!s.analysed && !Analyse(ctx, s)) continue;
            Activate(ctx, si);
        }
        else if (s.active && d > DEACTIVATE_DIST)
            Deactivate(ctx, si);
        if (!s.active) continue;

        if (s.hollow) UpdateHollow(ctx, s);
        UpdateDoors(ctx, s, si, dt);
        for (Trap& t : s.traps) UpdateTrap(ctx, s, t, dt);
        for (Puzzle& p : s.puzzles) UpdatePuzzle(ctx, s, si, p, dt);
        for (Chest& c : s.chests)
            if (c.opened) c.openT = std::min(1.0f, c.openT + dt * 1.6f);
        UpdateExit(ctx, s, dt);
    }
}

std::string DungeonSystem::Flag(const Site& s, char kind, int n) const
{
    return std::to_string(s.info.id) + ":" + kind + std::to_string(n);
}

bool DungeonSystem::MeasureRoom(const World& w, Room& r) const
{
    // Walk out from the centre above the corridor tops (corridors are 4 high, rooms 5+): hits the walls.
    const int y = r.fy + 4;
    const int dx[4] = {1, -1, 0, 0}, dz[4] = {0, 0, 1, -1};
    int e[4] = {};
    for (int k = 0; k < 4; ++k)
    {
        e[k] = -1;
        for (int d = 1; d <= 18; ++d)
            if (Solid(w, r.cx + dx[k] * d, y, r.cz + dz[k] * d))
            {
                e[k] = d - 1;
                break;
            }
        if (e[k] < 3) return false;
    }
    r.maxX = r.cx + e[0], r.minX = r.cx - e[1], r.maxZ = r.cz + e[2], r.minZ = r.cz - e[3];
    r.topY = r.fy;
    while (r.topY < r.fy + 14 && !Solid(w, r.cx + 1, r.topY + 1, r.cz + 1)) ++r.topY;
    return true;
}

int DungeonSystem::RoomBeyond(const Site& s, const Room& from, int side, float along) const
{
    const int sx = side == 0 ? 1 : (side == 1 ? -1 : 0), sz = side == 2 ? 1 : (side == 3 ? -1 : 0);
    int best = -1;
    float bestF = 1e9f;
    for (const Room& r : s.rooms)
    {
        if (r.index < 0 || r.index == from.index) continue;
        const float fwd = static_cast<float>((r.cx - from.cx) * sx + (r.cz - from.cz) * sz);
        const float perp = side < 2 ? static_cast<float>(r.cz) - along : static_cast<float>(r.cx) - along;
        if (fwd > 2.0f && std::fabs(perp) < 7.0f && fwd < bestF) bestF = fwd, best = r.index;
    }
    return best;
}

void DungeonSystem::FindDoorways(const World& w, const Site& s, const Room& r, Door::Role role, int puzzle,
                                 std::vector<Door>& out) const
{
    for (int side = 0; side < 4; ++side)
    {
        const bool alongZ = side < 2; // the wall runs along Z
        const int fixed = side == 0 ? r.maxX + 1 : side == 1 ? r.minX - 1 : side == 2 ? r.maxZ + 1 : r.minZ - 1;
        const int lo = alongZ ? r.minZ : r.minX, hi = alongZ ? r.maxZ : r.maxX;
        auto open = [&](int v) {
            const int x = alongZ ? fixed : v, z = alongZ ? v : fixed;
            return !Solid(w, x, r.fy, z) && !Solid(w, x, r.fy + 1, z);
        };
        for (int v = lo; v <= hi; ++v)
        {
            if (!open(v)) continue;
            int e = v;
            while (e + 1 <= hi && open(e + 1)) ++e;
            const int mid = (v + e) / 2;
            const int mx = alongZ ? fixed : mid, mz = alongZ ? mid : fixed;
            int h = 0;
            while (h < 6 && !Solid(w, mx, r.fy + h, mz)) ++h;
            Door d;
            d.role = role;
            d.room = r.index;
            d.puzzle = puzzle;
            d.side = side;
            d.toRoom = RoomBeyond(s, r, side, static_cast<float>(mid));
            if (alongZ) d.x0 = d.x1 = fixed, d.z0 = v, d.z1 = e;
            else d.z0 = d.z1 = fixed, d.x0 = v, d.x1 = e;
            d.y0 = r.fy, d.y1 = r.fy + std::max(2, h) - 1;
            // the lintel above the doorway is plain wall: build the door from it
            const BlockId lintel = w.GetBlock(mx, r.fy + h, mz);
            const BlockInfo& bi = GetBlockInfo(lintel);
            d.block = (bi.solid && bi.emission == 0 && bi.render == RenderType::Opaque) ? lintel : BlockId::Cobblestone;
            v = e;
            if (role == Door::Role::Puzzle && (d.toRoom < 0 || d.toRoom < r.index)) continue; // the way back stays open
            out.push_back(d);
        }
    }
}

bool DungeonSystem::Analyse(GameContext& ctx, Site& s)
{
    const World& w = *ctx.world;
    const StructureInfo& info = s.info;
    for (int x = info.minX; x <= info.maxX + 15; x += 16)
        for (int z = info.minZ; z <= info.maxZ + 15; z += 16)
            if (!w.IsBlockLoaded(std::min(x, info.maxX), std::min(z, info.maxZ))) return false;

    // rooms
    for (const StructureAnchor& a : info.anchors)
        if (StartsWith(a.name, "room:"))
        {
            const int n = std::atoi(a.name.c_str() + 5);
            if (n < 0 || n > 64) continue;
            if (static_cast<int>(s.rooms.size()) <= n) s.rooms.resize(static_cast<size_t>(n) + 1);
            Room& r = s.rooms[static_cast<size_t>(n)];
            r.index = n;
            r.kind = static_cast<DungeonRoomKind>(a.param);
            r.cx = a.x, r.cz = a.z, r.fy = a.y;
        }
    const StructureAnchor* amin = info.FindAnchor("arena_min");
    const StructureAnchor* amax = info.FindAnchor("arena_max");
    for (Room& r : s.rooms)
    {
        if (r.index < 0) continue;
        if (r.kind == DungeonRoomKind::Boss && amin && amax)
        {
            r.minX = amin->x, r.minZ = amin->z, r.maxX = amax->x, r.maxZ = amax->z, r.topY = amax->y;
            r.ok = true;
            s.bossRoom = r.index;
        }
        else if (r.kind != DungeonRoomKind::Entrance)
            r.ok = MeasureRoom(w, r);
    }
    if (amin && amax)
    {
        Arena& a = s.arena;
        a.valid = true;
        a.minX = static_cast<float>(amin->x), a.maxX = static_cast<float>(amax->x + 1);
        a.minZ = static_cast<float>(amin->z), a.maxZ = static_cast<float>(amax->z + 1);
        a.floorY = static_cast<float>(amin->y), a.topY = static_cast<float>(amax->y + 1);
        a.center = Vec3((a.minX + a.maxX) * 0.5f, a.floorY, (a.minZ + a.maxZ) * 0.5f);
    }
    if (const StructureAnchor* e = info.FindAnchor("exit"))
        s.hasExit = true, s.exit = Vec3(e->x + 0.5f, static_cast<float>(e->y), e->z + 0.5f);
    if (const StructureAnchor* e = info.FindAnchor("entrance"))
        s.hasEntrance = true, s.entrance = Vec3(e->x + 0.5f, static_cast<float>(e->y), e->z + 0.5f);

    auto roomOk = [&](int n) { return n >= 0 && n < static_cast<int>(s.rooms.size()) && s.rooms[static_cast<size_t>(n)].ok; };

    // traps and puzzles
    std::string kind;
    int n = 0;
    for (const StructureAnchor& a : info.anchors)
    {
        if (SplitAnchor(a.name, "trap:", kind, n) && roomOk(a.param))
        {
            Trap t;
            BuildTrap(s, s.rooms[static_cast<size_t>(a.param)], kind, n, t);
            s.traps.push_back(std::move(t));
        }
        else if (SplitAnchor(a.name, "puzzle:", kind, n) && roomOk(a.param))
        {
            Puzzle p;
            BuildPuzzle(s, s.rooms[static_cast<size_t>(a.param)], kind, n, p);
            if (HasFlag(Flag(s, 'p', n)))
            {
                p.solved = true;
                p.solveT = 100.0f;
                for (PuzzleElem& e : p.elems)
                {
                    e.state = p.kind == PuzzleKind::Levers ? ((p.target >> (&e - p.elems.data())) & 1) : 1;
                    if (p.kind == PuzzleKind::Mirrors) e.state = 0;
                    e.anim = static_cast<float>(e.state);
                }
                if (p.kind == PuzzleKind::Mirrors && p.elems.size() >= 2) p.elems[0].state = 0, p.elems[1].state = 1;
                if (p.kind == PuzzleKind::Sequence) p.progress = 4;
                if (p.kind == PuzzleKind::Mirrors) TraceBeam(p);
            }
            s.puzzles.push_back(std::move(p));
        }
    }
    // doors: puzzle rooms seal the way on, the arena has the boss doors
    for (size_t pi = 0; pi < s.puzzles.size(); ++pi)
        FindDoorways(w, s, s.rooms[static_cast<size_t>(s.puzzles[pi].room)], Door::Role::Puzzle, static_cast<int>(pi), s.doors);
    if (roomOk(s.bossRoom)) FindDoorways(w, s, s.rooms[static_cast<size_t>(s.bossRoom)], Door::Role::Boss, -1, s.doors);

    // chests (the lowest non-arena chest holds the key)
    int keyChest = -1;
    for (const StructureAnchor& a : info.anchors)
    {
        if (!StartsWith(a.name, "chest:")) continue;
        Chest c;
        c.n = std::atoi(a.name.c_str() + 6);
        c.room = a.param;
        c.pos = Vec3(a.x + 0.5f, static_cast<float>(a.y), a.z + 0.5f);
        c.arena = c.room == s.bossRoom;
        c.opened = HasFlag(Flag(s, 'c', c.n));
        c.openT = c.opened ? 1.0f : 0.0f;
        Vec3 face = c.arena ? s.arena.center - c.pos : (s.hasEntrance ? s.entrance - c.pos : Vec3(0, 0, -1));
        if (std::fabs(face.x) > std::fabs(face.z)) c.yaw = face.x > 0 ? PI * 0.5f : -PI * 0.5f;
        else c.yaw = face.z > 0 ? 0.0f : PI;
        if (!c.arena && (keyChest < 0 || c.n < s.chests[static_cast<size_t>(keyChest)].n)) keyChest = static_cast<int>(s.chests.size());
        s.chests.push_back(c);
    }
    if (keyChest >= 0) s.chests[static_cast<size_t>(keyChest)].key = true;
    bool hasBossDoor = false;
    for (const Door& d : s.doors) hasBossDoor |= d.role == Door::Role::Boss;
    s.locked = keyChest >= 0 && hasBossDoor && !s.cleared && !HasFlag(Flag(s, 'k', 0));
    s.analysed = true;
    LogInfo("DungeonSystem: '%s' analysed: %d rooms, %d traps, %d puzzles, %d doors, %d chests%s", info.name.c_str(),
            static_cast<int>(s.rooms.size()), static_cast<int>(s.traps.size()), static_cast<int>(s.puzzles.size()),
            static_cast<int>(s.doors.size()), static_cast<int>(s.chests.size()), s.locked ? " (boss door locked)" : "");
    return true;
}

void DungeonSystem::Activate(GameContext& ctx, int si)
{
    Site& s = *m_sites[static_cast<size_t>(si)];
    s.active = true;
    for (size_t ci = 0; ci < s.chests.size(); ++ci)
    {
        Chest& c = s.chests[ci];
        auto e = std::make_unique<DungeonProp>();
        e->sys = this;
        e->type = DungeonProp::Type::Chest;
        e->site = si, e->index = static_cast<int>(ci);
        e->kind = EntityKind::Prop;
        e->species = "dungeon.chest";
        e->label = c.arena ? "Guardian's Chest" : "Treasure Chest";
        e->pos = c.pos;
        e->yaw = c.yaw;
        e->radius = 0.55f, e->height = 0.95f;
        e->despawnDistance = 1e9f;
        c.entity = ctx.entities->Add(std::move(e))->id;
    }
    for (size_t pi = 0; pi < s.puzzles.size(); ++pi)
    {
        Puzzle& p = s.puzzles[pi];
        if (p.kind == PuzzleKind::Plates) continue; // stepped on, not clicked
        for (size_t k = 0; k < p.elems.size(); ++k)
        {
            if (p.kind == PuzzleKind::Mirrors && k >= 3) continue;
            auto e = std::make_unique<DungeonProp>();
            e->sys = this;
            e->type = DungeonProp::Type::Element;
            e->site = si, e->index = static_cast<int>(pi), e->elem = static_cast<int>(k);
            e->kind = EntityKind::Prop;
            e->species = "dungeon.puzzle";
            const char* labels[] = {"Plate", "Lever", "Brazier", "Rune", "Mirror"};
            e->label = labels[static_cast<int>(p.kind)];
            if (p.kind == PuzzleKind::LightsOut && p.style == Fx::Gust) e->label = "Wind Vane";
            if (p.kind == PuzzleKind::LightsOut && p.style == Fx::Star) e->label = "Star Lamp";
            if (p.kind == PuzzleKind::Sequence && p.style == Fx::Crystal) e->label = "Singing Crystal";
            e->pos = p.elems[k].pos;
            e->radius = 0.45f;
            e->height = p.kind == PuzzleKind::Sequence ? 1.9f : (p.kind == PuzzleKind::Mirrors ? 1.5f : 1.25f);
            e->despawnDistance = 1e9f;
            p.elems[k].entity = ctx.entities->Add(std::move(e))->id;
        }
    }
    // doors take their state at once (no animation when a dungeon wakes up far from the player)
    for (Door& d : s.doors)
    {
        d.anim = 0;
        const bool want = DoorWantsClosed(s, si, d);
        if (want != d.blocksIn || want) SetDoorBlocks(ctx, d, want);
    }
}

void DungeonSystem::Deactivate(GameContext& ctx, int si)
{
    Site& s = *m_sites[static_cast<size_t>(si)];
    if (m_fight.site == si && m_fight.state != FightState::None) EndFight(ctx, false);
    auto kill = [&](uint32_t& id) {
        if (id)
            if (Entity* e = ctx.entities->Get(id)) e->alive = false;
        id = 0;
    };
    for (Chest& c : s.chests) kill(c.entity);
    for (Puzzle& p : s.puzzles)
        for (PuzzleElem& e : p.elems) kill(e.entity);
    for (Trap& t : s.traps) t.awake = false;
    s.active = false;
}

// =============================================================================================
// Doors
// =============================================================================================
bool DungeonSystem::DoorWantsClosed(const Site& s, int si, const Door& d) const
{
    if (d.role == Door::Role::Puzzle)
        return d.puzzle >= 0 && d.puzzle < static_cast<int>(s.puzzles.size()) && !s.puzzles[static_cast<size_t>(d.puzzle)].solved;
    const bool fight = m_fight.site == si && (m_fight.state == FightState::Intro || m_fight.state == FightState::Fighting);
    return fight || (s.locked && !s.cleared);
}

void DungeonSystem::SetDoorBlocks(GameContext& ctx, Door& d, bool in)
{
    World& w = *ctx.world;
    const int mx = (d.x0 + d.x1) / 2, mz = (d.z0 + d.z1) / 2;
    for (int y = d.y0; y <= d.y1; ++y)
        for (int z = d.z0; z <= d.z1; ++z)
            for (int x = d.x0; x <= d.x1; ++x)
            {
                if (!w.IsBlockLoaded(x, z)) continue;
                BlockId id = BlockId::Air;
                if (in)
                {
                    id = d.block;
                    if (x == mx && z == mz && y == d.y0 + 1) id = d.role == Door::Role::Puzzle ? BlockId::RuneStone : BlockId::Obsidian;
                }
                if (w.GetBlock(x, y, z) != id) w.SetBlock(x, y, z, id, 0, false);
            }
    d.blocksIn = in;
}

void DungeonSystem::UpdateDoors(GameContext& ctx, Site& s, int si, float dt)
{
    const bool verify = std::fmod(m_time, 1.0f) < dt; // about once a second
    for (Door& d : s.doors)
    {
        const bool want = DoorWantsClosed(s, si, d);
        if (d.anim != 0) d.animT += dt;
        if (d.anim == 1 && d.animT >= 1.8f) d.anim = 0;
        if (d.anim == 2 && d.animT >= 0.7f)
        {
            d.anim = 0;
            SetDoorBlocks(ctx, d, true);
            const Vec3 c = d.Center();
            Dust(ctx, Vec3(c.x, static_cast<float>(d.y0) + 0.2f, c.z), 18, 0x9A8E7E, 1.4f);
            PostSound("world.door", c, 1.0f, 0.6f);
            if (Length(c - m_playerPos) < 24.0f) ctx.game->AddShake(0.35f);
        }
        if (d.anim != 0) continue;
        if (want && !d.blocksIn)
        {
            d.anim = 2;
            d.animT = 0.0f;
            PostSound("world.door", d.Center(), 0.9f, 0.75f);
        }
        else if (!want && d.blocksIn)
        {
            SetDoorBlocks(ctx, d, false);
            d.anim = 1;
            d.animT = 0.0f;
            const Vec3 c = d.Center();
            PostSound("world.door", c, 1.0f, 0.85f);
            PostSound("tool.treefall", c, 0.5f, 0.6f);
            const float dist = Length(c - m_playerPos);
            if (dist < 40.0f) ctx.game->AddShake(0.5f * (1.0f - dist / 40.0f) + 0.1f);
            for (int z = d.z0; z <= d.z1; ++z)
                for (int x = d.x0; x <= d.x1; ++x)
                    Dust(ctx, Vec3(x + 0.5f, static_cast<float>(d.y0) + 0.1f, z + 0.5f), 8, 0xB0A28C, 0.8f);
        }
        else if (verify && d.blocksIn && ctx.world->IsBlockLoaded(d.x0, d.z0) &&
                 ctx.world->GetBlock(d.x0, d.y0, d.z0) == BlockId::Air)
            SetDoorBlocks(ctx, d, true); // the chunk was regenerated: put the door back
    }
}

void DungeonSystem::DrawDoors(const GameContext& ctx, const Site& s, int si, RenderList& out) const
{
    const LayerTheme& th = ThemeFor(ctx.dimension);
    for (const Door& d : s.doors)
    {
        const Vec3 c = d.Center();
        if (Length(c - m_playerPos) > 56.0f) continue;
        const uint16_t layer = static_cast<uint16_t>(GetBlockInfo(d.block).tex[FACE_POS_X]);
        if (d.anim == 1 || d.anim == 2)
        {
            // the slab sinks into the floor (opening) or rises out of it (closing)
            const float h = static_cast<float>(d.y1 - d.y0 + 1);
            float k = d.anim == 1 ? Saturate(d.animT / 1.8f) : 1.0f - Saturate(d.animT / 0.7f);
            k = k * k * (3.0f - 2.0f * k);
            const float shake = d.anim == 1 ? 0.03f * std::sin(m_time * 60.0f) * (1.0f - k) : 0.0f;
            for (int y = d.y0; y <= d.y1; ++y)
                for (int z = d.z0; z <= d.z1; ++z)
                    for (int x = d.x0; x <= d.x1; ++x)
                    {
                        RenderBox& b = PushBox(out.boxes, Mat34::Identity(), Vec3(x + 0.5f + shake, y + 0.5f - k * h, z + 0.5f),
                                               Vec3(0.998f, 0.998f, 0.998f), 0xFFFFFFFFu);
                        b.texLayer = layer;
                        b.pixelDensity = 0.0f;
                    }
            continue;
        }
        if (!d.blocksIn) continue;
        // closed: glowing marks on both faces of the door
        const bool alongZ = d.side < 2;
        const float pulse = 0.65f + 0.35f * std::sin(m_time * 2.4f + c.x * 0.3f);
        for (int f = -1; f <= 1; f += 2)
        {
            const float off = 0.53f * static_cast<float>(f);
            const Vec3 face = alongZ ? Vec3(c.x + off, c.y, c.z) : Vec3(c.x, c.y, c.z + off);
            const Mat34 m = Mat34::Translate(face) * Mat34::RotateY(alongZ ? PI * 0.5f : 0.0f);
            if (d.role == Door::Role::Puzzle)
            {
                // a ring of runes around a central eye
                for (int k = 0; k < 8; ++k)
                {
                    const float a = k * (PI / 4.0f) + m_time * 0.4f;
                    PushGlow(out.boxes, m, Vec3(std::cos(a) * 0.95f, std::sin(a) * 0.95f, 0.0f), Vec3(0.16f, 0.16f, 0.04f),
                             th.glow, 0.55f * pulse);
                }
                PushGlow(out.boxes, m, Vec3(0, 0, 0), Vec3(0.34f, 0.34f, 0.05f), th.glow, 0.9f * pulse);
            }
            else
            {
                const bool fight = m_fight.site == si && (m_fight.state == FightState::Intro || m_fight.state == FightState::Fighting);
                if (fight)
                {
                    // a shimmering red seal
                    RenderBox& b = PushGlow(out.boxes, m, Vec3(0, 0, 0), Vec3(static_cast<float>(alongZ ? d.z1 - d.z0 + 1 : d.x1 - d.x0 + 1), static_cast<float>(d.y1 - d.y0 + 1), 0.04f),
                                            0xFF4A3A, 0.45f * pulse, 0.35f);
                    b.pixelDensity = 3.0f;
                }
                else
                {
                    // the great lock: a golden plate, keyhole and two chains
                    PushBox(out.boxes, m, Vec3(0, 0.05f, 0), Vec3(0.7f, 0.8f, 0.08f), Col(0xD9A63A));
                    PushBox(out.boxes, m, Vec3(0, 0.05f, 0.03f * f), Vec3(0.56f, 0.66f, 0.06f), Col(0xF2C85B));
                    PushBox(out.boxes, m, Vec3(0, 0.12f, 0.06f * f), Vec3(0.12f, 0.16f, 0.04f), Col(0x2A1C10));
                    PushBox(out.boxes, m, Vec3(0, -0.02f, 0.06f * f), Vec3(0.06f, 0.16f, 0.04f), Col(0x2A1C10));
                    for (int k = -1; k <= 1; k += 2)
                        for (int l = 0; l < 4; ++l)
                            PushBox(out.boxes, m, Vec3(0.45f * k + 0.25f * k * l, 0.55f - 0.32f * l, 0.0f), Vec3(0.12f, 0.2f, 0.07f),
                                    Col(0x8D8F96));
                    PushGlow(out.boxes, m, Vec3(0, 0.6f, 0.02f * f), Vec3(0.16f, 0.16f, 0.05f), th.glow, 0.8f * pulse);
                }
            }
        }
    }
}

// =============================================================================================
// Exits, chests
// =============================================================================================
void DungeonSystem::UpdateExit(GameContext& ctx, Site& s, float dt)
{
    const Vec3 p = m_playerPos;
    auto inBeam = [&](const Vec3& b) {
        const float dx = p.x - b.x, dz = p.z - b.z, dy = p.y - b.y;
        return dx * dx + dz * dz < 1.1f * 1.1f && dy > -0.6f && dy < 3.5f;
    };
    bool in = false;
    if (s.cleared && s.hasExit && inBeam(s.exit)) in = true;
    if (s.hollow && s.hasEntrance && inBeam(s.entrance)) in = true;
    if (!in)
    {
        s.exitCharge = 0.0f;
        return;
    }
    if (s.exitCharge == 0.0f) PostSound("world.rift.ascend", p, 0.7f);
    s.exitCharge += dt;
    m_exitCharge = s.exitCharge / EXIT_TIME;
    if (ctx.player->Velocity().y < 1.0f) ctx.player->ApplyImpulse(Vec3(0.0f, 10.0f * dt, 0.0f));
    if (s.exitCharge < EXIT_TIME) return;
    s.exitCharge = 0.0f;
    m_exitCharge = 0.0f;
    const Vec3 to = s.hollow ? s.hollow->door : s.entrance + Vec3(0.0f, 0.05f, 0.0f);
    ctx.game->Teleport(to, ctx.player->Yaw());
    PostSound("world.portal", to);
    float col[4];
    ParticleColor(ThemeFor(ctx.dimension).glow, 1.6f, 1.0f, col);
    ctx.particles->SpawnBurst(ParticleType::Glow, to + Vec3(0.0f, 1.0f, 0.0f), 30, col, 3.0f, 0.12f, 1.4f, 1.5f, 0.6f);
}

void DungeonSystem::OpenChest(GameContext& ctx, Site& s, Chest& c)
{
    if (c.opened)
    {
        ctx.Toast("It's empty... but it smells faintly of old adventures.", 0xFFD8D0C0u);
        return;
    }
    if (c.arena && !s.cleared)
    {
        ctx.Toast("The chest is sealed by the guardian's magic.", 0xFFB0A0FFu);
        PostSound("ui.error", c.pos, 0.6f);
        return;
    }
    c.opened = true;
    m_flags.insert(Flag(s, 'c', c.n));
    PostSound("world.chest", c.pos);
    PostSound("ui.discover", c.pos, 0.7f);
    float gold[4];
    ParticleColor(0xFFD36B, 2.0f, 1.0f, gold);
    ctx.particles->SpawnBurst(ParticleType::Sparkle, c.pos + Vec3(0.0f, 0.9f, 0.0f), 26, gold, 2.6f, 0.1f, 1.3f, 2.5f, 0.3f);
    float glow[4];
    ParticleColor(ThemeFor(ctx.dimension).glow, 1.5f, 1.0f, glow);
    ctx.particles->SpawnBurst(ParticleType::Glow, c.pos + Vec3(0.0f, 0.8f, 0.0f), 12, glow, 1.2f, 0.12f, 1.6f, 1.6f, 0.3f);
    GiveLoot(ctx, s, c);
}

// =============================================================================================
// Use
// =============================================================================================
bool DungeonSystem::OnUse(GameContext& ctx, UseAction& use)
{
    // Heart Crystal: RMB raises max health by 10 (up to 200)
    if (use.button == 1 && use.pressed && use.item != ITEM_NONE && use.item == Items::Find("dungeon.heart_crystal") && ctx.stats &&
        !dynamic_cast<DungeonProp*>(use.entity))
    {
        if (ctx.stats->maxHealth >= 200.0f)
        {
            ctx.Toast("Your heart is already as full as it can be!", 0xFFC0B0FFu);
            PostUiSound("ui.error", 0.6f);
            return true;
        }
        ctx.inventory->Remove(use.item, 1);
        ctx.stats->maxHealth = std::min(200.0f, ctx.stats->maxHealth + 10.0f);
        ctx.stats->health = ctx.stats->maxHealth;
        PostUiSound("ui.levelup", 0.8f);
        float pink[4];
        ParticleColor(0xFF7AA8, 1.6f, 1.0f, pink);
        ctx.particles->SpawnBurst(ParticleType::Heart, m_playerPos + Vec3(0, 1.2f, 0), 12, pink, 1.6f, 0.15f, 1.4f, 1.5f, 0.4f);
        char buf[96];
        std::snprintf(buf, sizeof(buf), "Your maximum health rose to %d!", static_cast<int>(ctx.stats->maxHealth));
        ctx.Toast(buf, 0xFFA88CFFu);
        return true;
    }
    if (use.entity)
    {
        if (auto* prop = dynamic_cast<DungeonProp*>(use.entity))
        {
            if (use.pressed) TouchProp(ctx, *prop);
            return true;
        }
        return false;
    }
    if (!use.hasBlock) return false;
    const int bx = use.block[0], by = use.block[1], bz = use.block[2];
    for (size_t i = 0; i < m_sites.size(); ++i)
    {
        Site& s = *m_sites[i];
        if (s.active)
            for (Door& d : s.doors)
            {
                if (!d.blocksIn || !d.Contains(bx, by, bz)) continue;
                if (!use.pressed) return true; // no mining through dungeon doors
                if (d.role == Door::Role::Boss && s.locked && !InBossFight())
                {
                    const ItemId key = Items::Find("key.dungeon");
                    if (key != ITEM_NONE && ctx.inventory->Has(key))
                    {
                        ctx.inventory->Remove(key, 1);
                        s.locked = false;
                        m_flags.insert(Flag(s, 'k', 0));
                        ctx.Toast("The Dungeon Key turns with a heavy clunk...", 0xFF7FD9FFu);
                        PostSound("world.lever", d.Center(), 1.0f, 0.6f);
                    }
                    else
                    {
                        ctx.Toast("A great locked door. A Dungeon Key would fit... check the treasure rooms!", 0xFFB0C8FFu);
                        PostSound("ui.error", d.Center(), 0.6f);
                    }
                }
                else if (d.role == Door::Role::Boss)
                    ctx.Toast("The seal holds fast while the guardian stirs!", 0xFF8080FFu);
                else
                    ctx.Toast("The rune door won't budge. Perhaps the puzzle in this room opens it?", 0xFFB0C8FFu);
                return true;
            }
        if (s.hollow && use.pressed)
        {
            const Vec3 c(bx + 0.5f, by + 0.5f, bz + 0.5f);
            const Vec3 dv = c - s.hollow->door;
            const BlockId b = ctx.world->GetBlock(bx, by, bz);
            if (Dot(dv, dv) < 3.2f * 3.2f && (b == BlockId::RuneStone || b == BlockId::AncientBricks))
            {
                if (!s.hollow->Ready() || !s.analysed)
                {
                    ctx.Toast("The rune door hums softly... it is waking up.", 0xFFFFE0A0u);
                    return true;
                }
                // arrive on the stair platform, beside (not inside) the way-back beam
                const DungeonLayout& L = s.hollow->layout;
                const bool alongX = (L.facing & 1) == 0;
                const Vec3 arrive(L.entranceX + 0.5f + (alongX ? 0.0f : 4.0f), static_cast<float>(L.groundY) + 0.05f,
                                  L.entranceZ + 0.5f + (alongX ? 4.0f : 0.0f));
                const Vec3 look = Vec3(L.entranceX + 0.5f, 0, L.entranceZ + 0.5f) - arrive;
                ctx.game->Teleport(arrive, std::atan2(look.x, look.z));
                PostSound("world.portal", arrive);
                PostSound("world.door", arrive, 0.8f, 0.7f);
                ctx.game->AddShake(0.4f);
                float col[4];
                ParticleColor(0xFFB060, 1.6f, 1.0f, col);
                ctx.particles->SpawnBurst(ParticleType::Glow, arrive + Vec3(0.0f, 1.0f, 0.0f), 30, col, 2.5f, 0.12f, 1.4f, 1.0f, 0.6f);
                ctx.Toast("The rune door swallows you whole... down into the Hollow!", 0xFFFFD080u);
                return true;
            }
        }
    }
    return false;
}

void DungeonSystem::TouchProp(GameContext& ctx, DungeonProp& prop)
{
    if (prop.site < 0 || prop.site >= static_cast<int>(m_sites.size())) return;
    Site& s = *m_sites[static_cast<size_t>(prop.site)];
    if (prop.type == DungeonProp::Type::Chest)
    {
        if (prop.index >= 0 && prop.index < static_cast<int>(s.chests.size())) OpenChest(ctx, s, s.chests[static_cast<size_t>(prop.index)]);
        return;
    }
    if (prop.index < 0 || prop.index >= static_cast<int>(s.puzzles.size())) return;
    TouchElement(ctx, s, s.puzzles[static_cast<size_t>(prop.index)], prop.elem);
}

void DungeonSystem::DrawProp(const GameContext& ctx, const DungeonProp& prop, RenderList& out) const
{
    if (prop.site < 0 || prop.site >= static_cast<int>(m_sites.size())) return;
    const Site& s = *m_sites[static_cast<size_t>(prop.site)];
    if (prop.type == DungeonProp::Type::Chest)
    {
        if (prop.index >= 0 && prop.index < static_cast<int>(s.chests.size()))
            DrawChest(ctx, s, s.chests[static_cast<size_t>(prop.index)], prop.highlighted, prop.hitFlash, out);
        return;
    }
    if (prop.index >= 0 && prop.index < static_cast<int>(s.puzzles.size()))
        DrawElement(ctx, s.puzzles[static_cast<size_t>(prop.index)], prop.elem, prop.highlighted, out);
}

void DungeonSystem::DrawChest(const GameContext& ctx, const Site& s, const Chest& c, bool hl, float flash, RenderList& out) const
{
    const LayerTheme& th = ThemeFor(ctx.dimension);
    const uint8_t fl = hl ? BOX_OUTLINE : BOX_NONE;
    const Mat34 root = Mat34::Translate(c.pos) * Mat34::RotateY(c.yaw);
    const uint32_t wood = c.arena ? Col(0x5B3A6E) : Col(0x8A5A32), woodDark = c.arena ? Col(0x3E2650) : Col(0x5C3A1E);
    const uint32_t trim = c.arena ? Col(0xE8C25A) : Col(0xC9A774);
    PushBox(out.boxes, root, Vec3(0, 0.3f, 0), Vec3(1.0f, 0.6f, 0.72f), wood, fl, flash);
    PushBox(out.boxes, root, Vec3(0, 0.05f, 0), Vec3(1.04f, 0.1f, 0.76f), woodDark, fl, flash);
    for (int k = -1; k <= 1; k += 2) PushBox(out.boxes, root, Vec3(0.36f * k, 0.31f, 0), Vec3(0.1f, 0.62f, 0.76f), trim, fl, flash);
    // lid (hinged at the back)
    const float open = c.openT * c.openT * (3.0f - 2.0f * c.openT);
    const Mat34 lid = root * Mat34::Translate(Vec3(0, 0.6f, -0.36f)) * Mat34::RotateX(-1.9f * open);
    PushBox(out.boxes, lid, Vec3(0, 0.13f, 0.36f), Vec3(1.0f, 0.26f, 0.72f), wood, fl, flash);
    for (int k = -1; k <= 1; k += 2) PushBox(out.boxes, lid, Vec3(0.36f * k, 0.135f, 0.36f), Vec3(0.1f, 0.28f, 0.76f), trim, fl, flash);
    PushBox(out.boxes, lid, Vec3(0, 0.1f, 0.73f), Vec3(0.16f, 0.2f, 0.06f), Col(0xF2C85B), fl, flash); // latch
    if (c.opened)
    {
        // a warm glow from inside, fading after a while
        PushGlow(out.boxes, root, Vec3(0, 0.55f, 0), Vec3(0.84f, 0.06f, 0.58f), 0xFFD36B, 0.7f);
        if (open > 0.5f) PushLight(out, c.pos + Vec3(0, 1.0f, 0), 5.0f, LightRgb(0xFFD36B, 1.2f));
    }
    else
    {
        const float pulse = 0.6f + 0.4f * std::sin(m_time * 3.0f + c.pos.x);
        if (c.arena && !s.cleared)
        {
            // sealed: a ring of runes slowly orbiting the chest
            for (int k = 0; k < 6; ++k)
            {
                const float a = m_time * 0.8f + k * (PI / 3.0f);
                PushGlow(out.boxes, Mat34::Translate(c.pos), Vec3(std::cos(a) * 0.9f, 0.45f + 0.1f * std::sin(m_time * 2 + k), std::sin(a) * 0.9f),
                         Vec3(0.12f, 0.2f, 0.12f), th.glow, 0.7f * pulse);
            }
        }
        else
            PushGlow(out.boxes, root, Vec3(0, 0.65f, 0.37f), Vec3(0.08f, 0.08f, 0.04f), 0xFFF0B0, pulse); // the latch glints
        if (c.key) PushGlow(out.boxes, root, Vec3(0, 0.95f + 0.06f * std::sin(m_time * 2.0f), 0), Vec3(0.1f, 0.1f, 0.1f), 0x7FD9FF, pulse);
    }
}

// =============================================================================================
// Boss fight
// =============================================================================================
const Arena* DungeonSystem::FightArena() const
{
    if (m_fight.state == FightState::None || m_fight.site < 0 || m_fight.site >= static_cast<int>(m_sites.size())) return nullptr;
    return &m_sites[static_cast<size_t>(m_fight.site)]->arena;
}

void DungeonSystem::StartFight(GameContext& ctx, int si)
{
    Site& s = *m_sites[static_cast<size_t>(si)];
    BossId id = BossForDimension(ctx.dimension);
    if (!m_forceBoss.empty()) BossFromTag(m_forceBoss, id);
    const BossDef& def = GetBossDef(id);
    Vec3 at = s.arena.center;
    Vec3 away = at - m_playerPos;
    away.y = 0.0f;
    if (Length(away) > 0.5f) at = s.arena.Clamp(at + Normalize(away) * 3.0f, 3.0f);
    at.y = s.arena.floorY;
    auto boss = std::make_unique<BossEntity>(this, id, s.arena);
    boss->pos = at;
    const Vec3 look = m_playerPos - at;
    boss->yaw = std::atan2(look.x, look.z);
    BossEntity* b = static_cast<BossEntity*>(ctx.entities->Add(std::move(boss)));
    m_fight = Fight{};
    m_fight.state = FightState::Intro;
    m_fight.site = si;
    m_fight.boss = b->id;
    m_fight.id = id;
    m_fight.hazardT = 2.0f;
    if (m_demo == "boss2" || m_demo == "boss3") b->ForcePhase(ctx, m_demo == "boss2" ? 2 : 3);
    m_fight.phase = b->Phase();
    ClearFx();
    PostSound("world.door", s.arena.center, 1.0f, 0.5f);
    ctx.game->AddShake(0.6f);
    ctx.Post(GameEventType::Custom, std::string("dungeon:boss_start:") + def.tag);
    LogInfo("DungeonSystem: boss fight '%s' in '%s'", def.name, s.info.name.c_str());
}

void DungeonSystem::EndFight(GameContext& ctx, bool victory)
{
    if (!victory && m_fight.boss)
        if (Entity* e = ctx.entities->Get(m_fight.boss)) e->alive = false;
    ClearFx();
    m_fight.state = FightState::None;
    m_fight.boss = 0;
}

void DungeonSystem::OnBossPhase(GameContext& ctx, int phase)
{
    m_fight.phase = phase;
    m_fight.phaseFlash = 1.0f;
    m_fight.hazardT = 1.0f;
    ctx.game->AddShake(0.9f);
    PostSound("boss.phase", m_playerPos, 1.0f);
    const BossDef& def = GetBossDef(m_fight.id);
    ctx.Toast(phase == 2 ? std::string(def.name) + " is getting angry!" : std::string(def.name) + " is furious! Hang in there!",
              0xFF6060FFu);
}

void DungeonSystem::Victory(GameContext& ctx, Site& s)
{
    const BossDef& def = GetBossDef(m_fight.id);
    s.cleared = true;
    s.locked = false;
    m_cleared.insert(s.info.id);
    ++m_bossesCalmed;
    ctx.Post(GameEventType::BossDefeated, def.tag);
    if (ctx.collections) ctx.collections->Discover(std::string("flag.") + def.tag);
    GiveBossDrops(ctx, def);
    ClearFx();
    m_fight.state = FightState::Victory;
    m_fight.t = 0.0f;
    m_fight.boss = 0;
    m_victoryT = 0.0f;
    m_victoryName = def.name;
    PostUiSound("ui.levelup");
    ctx.game->AddShake(0.6f);
    ctx.Toast(std::string(def.name) + " has been calmed!", 0xFF6BD6FFu);
}

void DungeonSystem::UpdateFight(GameContext& ctx, float dt)
{
    if (m_fight.state == FightState::None)
    {
        if (ctx.stats && ctx.stats->fainted) return;
        for (size_t i = 0; i < m_sites.size(); ++i)
        {
            Site& s = *m_sites[i];
            if (s.active && !s.cleared && s.analysed && s.arena.valid && s.arena.Inside(m_playerPos, 1.5f))
            {
                StartFight(ctx, static_cast<int>(i));
                break;
            }
        }
        return;
    }
    if (m_fight.site < 0 || m_fight.site >= static_cast<int>(m_sites.size()))
    {
        m_fight = Fight{};
        return;
    }
    Site& s = *m_sites[static_cast<size_t>(m_fight.site)];
    m_fight.t += dt;
    m_fight.phaseFlash = std::max(0.0f, m_fight.phaseFlash - dt * 1.5f);
    if (m_fight.state == FightState::Victory)
    {
        // a shower of confetti sparkles over the arena
        if (m_fight.t < 4.0f && Rand01() < 0.7f)
        {
            static const uint32_t cols[] = {0xFFD36B, 0xF4A6B5, 0xA8DDB5, 0xA7D3F3, 0xC9B6F0};
            float c[4];
            ParticleColor(cols[static_cast<int>(Rand01() * 5.0f) % 5], 1.8f, 1.0f, c);
            const Vec3 at(Lerp(s.arena.minX, s.arena.maxX, Rand01()), s.arena.topY - 1.0f, Lerp(s.arena.minZ, s.arena.maxZ, Rand01()));
            ctx.particles->SpawnBurst(ParticleType::Sparkle, at, 3, c, 1.0f, 0.1f, 2.5f, -1.0f, 0.5f);
            if (Rand01() < 0.25f) ctx.particles->SpawnBurst(ParticleType::Petal, at, 2, c, 0.8f, 0.12f, 3.0f, -0.5f, 0.5f);
        }
        if (m_fight.t > 6.0f) m_fight = Fight{};
        return;
    }
    Entity* e = m_fight.boss ? ctx.entities->Get(m_fight.boss) : nullptr;
    BossEntity* boss = dynamic_cast<BossEntity*>(e);
    if (!boss)
    {
        EndFight(ctx, false);
        return;
    }
    if (m_fight.state == FightState::Intro && m_fight.t >= FIGHT_INTRO) m_fight.state = FightState::Fighting;

    // leaving the arena (or teleporting away) resets the fight
    if (!s.arena.Inside(m_playerPos, -3.0f))
    {
        ctx.Toast("The guardian settles back to sleep... (the fight was reset)", 0xFFB0B0FFu);
        EndFight(ctx, false);
        return;
    }
    const float frac = Saturate(boss->health / std::max(1.0f, boss->maxHealth));
    m_fight.barHp = frac;
    m_fight.barTrail = frac >= m_fight.barTrail ? frac : std::max(frac, m_fight.barTrail - dt * 0.25f);

    // arena hazard from phase 2 on
    if (m_fight.state == FightState::Fighting && boss->Phase() >= 2 && !boss->IsDying())
    {
        m_fight.hazardT -= dt;
        if (m_fight.hazardT <= 0.0f)
        {
            const BossDef& def = GetBossDef(m_fight.id);
            const LayerTheme& th = ThemeFor(ctx.dimension);
            const int n = boss->Phase() >= 3 ? 2 : 1;
            for (int k = 0; k < n; ++k)
            {
                Vec3 at = Rand01() < 0.5f ? m_playerPos + Vec3(Rand01() * 6.0f - 3.0f, 0.0f, Rand01() * 6.0f - 3.0f)
                                          : Vec3(Lerp(s.arena.minX, s.arena.maxX, Rand01()), 0.0f, Lerp(s.arena.minZ, s.arena.maxZ, Rand01()));
                at = s.arena.Clamp(at, 1.0f);
                at.y = s.arena.floorY;
                SpawnEruption(at, 1.4f, 1.3f, def.damage * th.damage * 0.6f, th.hazard);
            }
            m_fight.hazardT = boss->Phase() >= 3 ? 1.7f : 3.0f;
        }
    }
    if (boss->IsDead())
    {
        boss->alive = false;
        Victory(ctx, s);
    }
}

void DungeonSystem::OnEvent(GameContext& ctx, const GameEvent& e)
{
    if (e.type == GameEventType::PlayerFainted && m_fight.state != FightState::None && m_fight.state != FightState::Victory)
        EndFight(ctx, false);
}

int DungeonSystem::SpawnMinions(GameContext& ctx, const Vec3& at, int count)
{
    auto* combat = ctx.System<ICombat>("CombatSystem");
    const Arena* arena = FightArena();
    if (!combat || !arena) return 0;
    const BossDef& def = GetBossDef(m_fight.id);
    int n = 0;
    for (int k = 0; k < count; ++k)
    {
        const float a = Rand01() * 2.0f * PI;
        Vec3 p = arena->Clamp(at + Vec3(std::cos(a) * 3.0f, 0.0f, std::sin(a) * 3.0f), 1.5f);
        p.y = arena->floorY;
        Entity* m = combat->SpawnMob(ctx, def.minion, p, ThemeFor(ctx.dimension).mobLevel);
        if (!m) m = combat->SpawnMob(ctx, "slime", p, ThemeFor(ctx.dimension).mobLevel);
        if (!m) continue;
        ++n;
        float col[4];
        ParticleColor(def.glow, 1.5f, 1.0f, col);
        ctx.particles->SpawnBurst(ParticleType::Glow, p + Vec3(0, 0.5f, 0), 14, col, 2.0f, 0.12f, 0.9f, 1.0f, 0.4f);
    }
    return n;
}

// =============================================================================================
// Render / HUD
// =============================================================================================
void DungeonSystem::CollectRender(const GameContext& ctx, RenderList& out)
{
    if (!ctx.player) return;
    const LayerTheme& th = ThemeFor(ctx.dimension);
    for (size_t i = 0; i < m_sites.size(); ++i)
    {
        const Site& s = *m_sites[i];
        if (s.hollow) DrawHollowDoor(ctx, s, out);
        if (!s.active || s.DistXZ(m_playerPos) > DRAW_DIST) continue;
        DrawDoors(ctx, s, static_cast<int>(i), out);
        for (const Trap& t : s.traps)
            if (Length(t.center - m_playerPos) < 48.0f) DrawTrap(ctx, t, out);
        for (const Puzzle& p : s.puzzles)
            if (Length(p.center - m_playerPos) < 48.0f) DrawPuzzle(ctx, p, out);
        // way-out beams: the arena exit after the boss, the hollow's stairs back to the Surface
        for (int k = 0; k < 2; ++k)
        {
            const bool show = k == 0 ? (s.cleared && s.hasExit) : (s.hollow && s.hasEntrance);
            if (!show) continue;
            const Vec3 b = k == 0 ? s.exit : s.entrance;
            if (Length(b - m_playerPos) > 64.0f) continue;
            const float pulse = 0.85f + 0.15f * std::sin(m_time * 2.3f + k);
            const uint32_t c = k == 0 ? th.glow : 0xFFE6A0;
            const Mat34 base = Mat34::Translate(b) * Mat34::RotateY(m_time * 0.7f);
            RenderBox& shell = PushGlow(out.boxes, base, Vec3(0, 3.0f, 0), Vec3(1.8f, 6.0f, 1.8f), c, 0.45f, 0.16f);
            shell.pixelDensity = 0.0f;
            RenderBox& core = PushGlow(out.boxes, base, Vec3(0, 3.0f, 0), Vec3(0.6f, 6.0f, 0.6f), c, pulse, 0.42f);
            core.pixelDensity = 0.0f;
            for (int r = 0; r < 3; ++r)
            {
                const float h = std::fmod(m_time * 1.4f + r * 2.0f, 6.0f);
                const float fade = std::sin(h / 6.0f * PI);
                RenderBox& ring = PushGlow(out.boxes, Mat34::Translate(b + Vec3(0, h, 0)) * Mat34::RotateY(-m_time + r),
                                           Vec3(), Vec3(2.3f, 0.07f, 2.3f), c, 0.8f * fade, 0.35f * fade);
                ring.pixelDensity = 0.0f;
            }
            PushLight(out, b + Vec3(0, 1.5f, 0), 9.0f, LightRgb(c, 2.4f * pulse));
        }
    }
    DrawFx(ctx, out);
}

void DungeonSystem::DrawHud(const GameContext& ctx, UiDrawList& ui)
{
    UiPainter p;
    p.Begin(&ui, ctx.screenW, ctx.screenH);
    const float W = p.Width(), H = p.Height();
    using namespace UiColor;

    // dungeon entry banner
    if (m_bannerT < BANNER_TIME && !InBossFight())
    {
        const float a = Saturate(m_bannerT / 0.5f) * Saturate((BANNER_TIME - m_bannerT) / 0.8f);
        const float y = H * 0.16f;
        const float tw = p.TextW(m_bannerName, 2.0f);
        p.Rect(UiRect{W * 0.5f - tw * 0.5f - 22.0f, y - 8.0f, tw + 44.0f, 44.0f}, Rgb(0x0A0A18, static_cast<uint32_t>(110 * a)), 10.0f);
        p.Text(W * 0.5f, y, m_bannerName, 2.0f, UiRgb(0xFFE6B0, a), 1, Rgb(0x000000, static_cast<uint32_t>(150 * a)));
        p.Text(W * 0.5f, y + 22.0f, m_bannerSub, 0.75f, UiRgb(0xE8DCC8, a), 1, Rgb(0x000000, static_cast<uint32_t>(120 * a)));
    }

    // boss title card + health bar
    if (m_fight.state == FightState::Intro || m_fight.state == FightState::Fighting)
    {
        const BossDef& def = GetBossDef(m_fight.id);
        const uint32_t glow = def.glow;
        const float t = m_fight.t;
        if (t < TITLE_TIME)
        {
            const float a = Saturate((t - 0.6f) / 0.5f) * Saturate((TITLE_TIME - t) / 0.8f);
            const float y = H * 0.27f;
            const float slide = (1.0f - Saturate((t - 0.6f) / 0.5f)) * 10.0f;
            const float tw = p.TextW(def.name, 3.0f);
            p.Rect(UiRect{0.0f, y - 18.0f, W, 70.0f}, Rgb(0x05050C, static_cast<uint32_t>(120 * a)));
            const float lw = tw * 0.5f + 30.0f;
            p.Rect(UiRect{W * 0.5f - lw, y - 8.0f, lw * 2.0f, 1.5f}, UiRgb(glow, 0.8f * a));
            p.Text(W * 0.5f + slide, y, def.name, 3.0f, UiRgb(0xFFF4E0, a), 1, Rgb(0x000000, static_cast<uint32_t>(180 * a)));
            p.Rect(UiRect{W * 0.5f - lw, y + 30.0f, lw * 2.0f, 1.5f}, UiRgb(glow, 0.8f * a));
            p.Text(W * 0.5f - slide, y + 36.0f, def.title, 1.0f, UiRgb(glow, a), 1, Rgb(0x000000, static_cast<uint32_t>(160 * a)));
        }
        const float a = Saturate((t - 1.2f) / 0.6f);
        if (a > 0.0f)
        {
            const float bw = std::min(320.0f, W * 0.5f), bh = 9.0f, bx = (W - bw) * 0.5f, by = 22.0f;
            const UiRect plate{bx - 10.0f, by - 15.0f, bw + 20.0f, bh + 22.0f};
            p.Shadow(plate, 6.0f, 6.0f, Rgb(0x000000, static_cast<uint32_t>(90 * a)), 2.0f);
            p.Rect(plate, Rgb(0x1A1222, static_cast<uint32_t>(200 * a)), 6.0f, UiRgb(glow, 0.55f * a + 0.4f * m_fight.phaseFlash), 1.0f,
                   Rgb(0x0E0A14, static_cast<uint32_t>(200 * a)));
            p.Text(W * 0.5f, by - 11.0f, def.name, 0.75f, UiRgb(0xFFF0DC, a), 1, Rgb(0x000000, static_cast<uint32_t>(160 * a)));
            // phase pips
            for (int k = 0; k < 3; ++k)
            {
                const bool on = k < m_fight.phase;
                p.Rect(UiRect{bx + bw - 26.0f + k * 9.0f, by - 10.0f, 6.0f, 6.0f}, on ? UiRgb(glow, a) : Rgb(0x55505A, static_cast<uint32_t>(200 * a)), 3.0f);
            }
            p.Rect(UiRect{bx, by, bw, bh}, Rgb(0x2E2436, static_cast<uint32_t>(230 * a)), 4.0f);
            p.Rect(UiRect{bx, by, bw * m_fight.barTrail, bh}, Rgb(0xFFF2D8, static_cast<uint32_t>(200 * a)), 4.0f);
            const uint32_t top = Mix(Rgb(0xFF7A6A), UiRgb(glow, 1.0f), 0.35f), bottom = Rgb(0xB8323A);
            p.Rect(UiRect{bx, by, bw * m_fight.barHp, bh}, Alpha(top, a), 4.0f, 0, 0.0f, Alpha(bottom, a));
            p.Rect(UiRect{bx + 2.0f, by + 1.0f, std::max(0.0f, bw * m_fight.barHp - 4.0f), 2.0f}, Rgb(0xFFFFFF, static_cast<uint32_t>(70 * a)), 1.0f);
            for (int k = 1; k <= 2; ++k) // phase thresholds
                p.Rect(UiRect{bx + bw * (k == 1 ? 0.33f : 0.66f) - 0.75f, by - 1.0f, 1.5f, bh + 2.0f}, Rgb(0xFFF4E0, static_cast<uint32_t>(170 * a)));
            if (m_fight.phaseFlash > 0.0f)
                p.Rect(UiRect{bx - 2.0f, by - 2.0f, bw + 4.0f, bh + 4.0f}, 0, 5.0f, UiRgb(0xFFFFFF, m_fight.phaseFlash), 1.5f);
        }
    }

    // victory banner
    if (m_victoryT < 5.0f)
    {
        const float a = Saturate(m_victoryT / 0.4f) * Saturate((5.0f - m_victoryT) / 1.0f);
        const float y = H * 0.24f;
        const float pop = 1.0f + 0.25f * (1.0f - Saturate(m_victoryT / 0.35f));
        p.Rect(UiRect{0.0f, y - 14.0f, W, 62.0f}, Rgb(0x0A0814, static_cast<uint32_t>(110 * a)));
        p.Text(W * 0.5f, y, "GUARDIAN CALMED", 3.0f * pop, UiRgb(0xFFD66B, a), 1, Rgb(0x3A2000, static_cast<uint32_t>(200 * a)));
        p.Text(W * 0.5f, y + 32.0f, m_victoryName + " rests peacefully once more", 1.0f, UiRgb(0xFFF4E0, a), 1,
               Rgb(0x000000, static_cast<uint32_t>(150 * a)));
    }

    // way-out beam charge
    bool charging = false;
    for (const auto& s : m_sites) charging |= s->exitCharge > 0.0f;
    if (charging)
    {
        const float k = Saturate(m_exitCharge);
        p.Rect(UiRect{0, 0, W, H}, UiRgb(0xFFF0C8, k * k * 0.6f));
        const float bw = 110.0f, bx = (W - bw) * 0.5f, by = H * 0.5f + 24.0f;
        p.Bar(UiRect{bx, by, bw, 5.0f}, k, UiTheme::butter, UiTheme::gold);
        p.Text(W * 0.5f, by + 9.0f, "Leaving the dungeon...", 0.75f, Rgb(0xFFFFFF), 1, UiTheme::textShadow);
    }
}

// =============================================================================================
// IDungeon / talk / save
// =============================================================================================
bool DungeonSystem::InDungeon(const Vec3& p) const
{
    for (const auto& s : m_sites)
        if (s->Contains(p, 0.0f)) return true;
    return false;
}

void DungeonSystem::GetTalkOptions(GameContext& ctx, const NpcInfo& npc, std::vector<NpcTalkOption>& out)
{
    (void)ctx;
    NpcTalkOption o;
    o.label = "Heard any dungeon rumours?";
    o.priority = -1;
    const std::string who = npc.name;
    o.onPick = [this, who](GameContext& c) {
        const Site* best = nullptr;
        float bestD = 1e9f;
        for (const auto& s : m_sites)
        {
            if (s->cleared) continue;
            const float d = s->DistXZ(m_playerPos);
            if (d < bestD) bestD = d, best = s.get();
        }
        char buf[256];
        if (best)
        {
            const Vec3 at(static_cast<float>(best->info.x), 0, static_cast<float>(best->info.z));
            std::snprintf(buf, sizeof(buf), "%s: \"They say %s lies about %d blocks to the %s. Bring snacks!\"", who.c_str(),
                          best->info.name.c_str(), static_cast<int>(bestD), DirectionName(at.x - m_playerPos.x, at.z - m_playerPos.z));
        }
        else if (c.dimension == Dimension::Surface)
            std::snprintf(buf, sizeof(buf), "%s: \"Old temples hide sealed rune doors... something grumbles beneath them at night.\"", who.c_str());
        else
            std::snprintf(buf, sizeof(buf), "%s: \"Every layer of the world has its guardian. You've calmed %d so far!\"", who.c_str(), m_bossesCalmed);
        c.Toast(buf, 0xFFE6D2B0u);
    };
    out.push_back(std::move(o));
}

void DungeonSystem::Save(SaveWriter& w) const
{
    w.U32(1); // version
    w.U32(static_cast<uint32_t>(m_cleared.size()));
    for (uint32_t id : m_cleared) w.U32(id);
    w.U32(static_cast<uint32_t>(m_flags.size()));
    for (const std::string& f : m_flags) w.Str(f);
    w.I32(m_bossesCalmed);
}

void DungeonSystem::Load(SaveReader& r, GameContext& ctx)
{
    const uint32_t version = r.U32();
    if (version < 1) return;
    m_cleared.clear();
    m_flags.clear();
    const uint32_t nc = r.U32();
    for (uint32_t i = 0; i < nc && r.Ok(); ++i) m_cleared.insert(r.U32());
    const uint32_t nf = r.U32();
    for (uint32_t i = 0; i < nf && r.Ok(); ++i) m_flags.insert(r.Str());
    m_bossesCalmed = r.I32();
    // forget the analysed dungeons: they are rebuilt with the loaded progress
    for (size_t i = 0; i < m_sites.size(); ++i)
        if (m_sites[i]->active) Deactivate(ctx, static_cast<int>(i));
    m_fight = Fight{};
    m_sites.clear();
    m_siteById.clear();
    m_scannedCells.clear();
    ClearFx();
}

// =============================================================================================
// Debug demo
// =============================================================================================
void DungeonSystem::UpdateDemo(GameContext& ctx)
{
    if (m_demo.empty()) return;
    if (ctx.stats) ctx.stats->invuln = std::max(ctx.stats->invuln, 0.5f); // screenshots: keep the demo player standing
    if (m_demoStage >= 3 || m_frames < 8) return;
    const bool boss = StartsWith(m_demo, "boss");
    const bool traps = StartsWith(m_demo, "traps");
    std::string want; // optional kind: traps:flames, puzzle:mirrors
    const size_t colon = m_demo.find(':');
    if (colon != std::string::npos) want = m_demo.substr(colon + 1);
    const char* prefix = boss ? "boss" : (traps ? "trap:" : "puzzle:");
    auto matches = [&](const Site& s) {
        if (boss) return s.info.FindAnchor("arena_center") != nullptr;
        for (const StructureAnchor& a : s.info.anchors)
            if (StartsWith(a.name, prefix) && (want.empty() || a.name.compare(std::strlen(prefix), want.size(), want) == 0))
                return true;
        return false;
    };

    if (m_demoStage == 0)
    {
        // scan wide (a few cells per frame) and take the nearest matching dungeon
        for (int k = 0; k < 4; ++k)
            if (!Discover(ctx, 900.0f)) break;
        bool done = true;
        {
            const int px = FloorToInt(m_playerPos.x), pz = FloorToInt(m_playerPos.z);
            for (int cz = FloorDiv(pz - 900, SCAN_CELL); cz <= FloorDiv(pz + 900, SCAN_CELL) && done; ++cz)
                for (int cx = FloorDiv(px - 900, SCAN_CELL); cx <= FloorDiv(px + 900, SCAN_CELL); ++cx)
                    if (!m_scannedCells.count(CellKey(cx, cz)))
                    {
                        done = false;
                        break;
                    }
        }
        if (!done) return;
        float bestD = 1e9f;
        m_demoSite = -1;
        for (size_t i = 0; i < m_sites.size(); ++i)
        {
            const Site& s = *m_sites[i];
            if (!matches(s)) continue;
            const float d = s.DistXZ(m_playerPos);
            if (d < bestD) bestD = d, m_demoSite = static_cast<int>(i);
        }
        if (m_demoSite < 0)
        {
            LogInfo("DungeonSystem demo: no matching dungeon within 900 blocks");
            m_demoStage = 3;
            return;
        }
        Site& s = *m_sites[static_cast<size_t>(m_demoSite)];
        LogInfo("DungeonSystem demo: going to '%s' (%.0f blocks)", s.info.name.c_str(), bestD);
        // hover over the thing to show (not the arena, whose entry would start the fight)
        const StructureAnchor* a = boss ? s.info.FindAnchor("arena_center") : nullptr;
        if (!boss)
            for (const StructureAnchor& an : s.info.anchors)
                if (StartsWith(an.name, prefix) && (want.empty() || an.name.compare(std::strlen(prefix), want.size(), want) == 0))
                {
                    a = &an;
                    break;
                }
        const Vec3 to = a ? Vec3(a->x + 0.5f, static_cast<float>(a->y) + 0.5f, a->z + 0.5f)
                          : Vec3(static_cast<float>(s.info.x), static_cast<float>(s.info.y), static_cast<float>(s.info.z));
        ctx.game->Teleport(to, 0.0f);
        ctx.player->SetFlying(true); // hover until the dungeon is loaded and analysed
        m_demoStage = 1;
        m_demoWait = 0.0f;
        return;
    }
    if (m_demoSite < 0 || m_demoSite >= static_cast<int>(m_sites.size()))
    {
        m_demoStage = 0;
        return;
    }
    Site& s = *m_sites[static_cast<size_t>(m_demoSite)];
    if (!s.active) return;
    Vec3 at;
    float yaw = PI * 0.5f;
    if (boss)
    {
        if (!s.arena.valid) return;
        at = Vec3(s.arena.minX + 4.0f, s.arena.floorY, s.arena.center.z);
        yaw = PI * 0.5f; // facing +X, into the arena
    }
    else
    {
        Vec3 c;
        const Room* r = nullptr;
        if (traps)
        {
            for (const StructureAnchor& an : s.info.anchors)
                if (StartsWith(an.name, "trap:") && (want.empty() || an.name.compare(5, want.size(), want) == 0) && an.param >= 0 &&
                    an.param < static_cast<int>(s.rooms.size()) && s.rooms[static_cast<size_t>(an.param)].ok)
                {
                    r = &s.rooms[static_cast<size_t>(an.param)];
                    break;
                }
        }
        else
            for (const StructureAnchor& an : s.info.anchors)
                if (StartsWith(an.name, "puzzle:") && (want.empty() || an.name.compare(7, want.size(), want) == 0) && an.param >= 0 &&
                    an.param < static_cast<int>(s.rooms.size()) && s.rooms[static_cast<size_t>(an.param)].ok)
                {
                    r = &s.rooms[static_cast<size_t>(an.param)];
                    break;
                }
        if (!r)
        {
            m_demoStage = 3;
            return;
        }
        // puzzle elements stand at the room corners: look down the middle between them
        at = Vec3(r->minX + 0.5f, static_cast<float>(r->fy), traps ? r->cz - 2.5f : r->cz + 0.5f);
        yaw = traps ? PI * 0.5f - 0.35f : PI * 0.5f;
    }
    ctx.game->Teleport(at, yaw);
    ctx.player->SetYawPitch(yaw, boss ? -0.05f : -0.32f);
    m_demoStage = 3;
    LogInfo("DungeonSystem demo: in place at %.1f %.1f %.1f", at.x, at.y, at.z);
}
