// Surface "hollows": the Surface generates no Dungeon structures, so a dungeon (a DungeonLayout) is carved deep
// under the sealed rune door of temples / ruined towers ("dungeon_entrance" anchor). Clicking the rune door takes the
// player down to the stair platform; the beam there brings them back up. Carving uses non-persistent SetBlock edits,
// one chunk per frame, re-applied whenever a chunk is reloaded.
#include <algorithm>
#include <cmath>
#include <memory>

#include "core/Log.h"
#include "game/Game.h"
#include "game/dungeon/DungeonSystem.h"
#include "world/World.h"

using namespace dungeon;

namespace
{
constexpr int HOLLOW_FLOOR_Y = 14;
constexpr int HOLLOW_GROUND_Y = 25;
} // namespace

void DungeonSystem::AddHollow(GameContext& ctx, const StructureInfo& mon, const StructureAnchor& door)
{
    (void)ctx;
    const uint32_t id = Hash32(mon.id ^ 0x40110Bu);
    if (m_siteById.count(id)) return;
    auto h = std::make_unique<Hollow>();
    h->door = Vec3(door.x + 0.5f, static_cast<float>(door.y), door.z + 0.5f);
    DungeonParams params;
    params.gridLength = 3;
    params.gridWidth = 3;
    h->layout = BuildDungeonLayout(Hash32(id), door.x, HOLLOW_GROUND_Y, door.z, HOLLOW_FLOOR_Y, static_cast<int>(Hash32(id) & 3u), params);
    h->palette.wall = BlockId::StoneBricks;
    h->palette.pillar = BlockId::StoneBricks;
    const DungeonBox& b = h->layout.bounds;
    for (int cz = FloorDiv(b.minZ, CHUNK_SIZE_Z); cz <= FloorDiv(b.maxZ, CHUNK_SIZE_Z); ++cz)
        for (int cx = FloorDiv(b.minX, CHUNK_SIZE_X); cx <= FloorDiv(b.maxX, CHUNK_SIZE_X); ++cx) h->chunks.push_back(ChunkCoord{cx, cz});
    h->carved.assign(h->chunks.size(), 0);

    std::vector<StructureInfo> desc;
    DescribeDungeon(h->layout, 0u, Dimension::Surface, "The Hollow beneath " + mon.name, Region::Caves, desc);
    if (desc.empty()) return;
    StructureInfo info = desc.front();
    info.id = id;
    AddSite(info);
    auto it = m_siteById.find(id);
    if (it == m_siteById.end()) return;
    m_sites[static_cast<size_t>(it->second)]->hollow = std::move(h);
}

void DungeonSystem::UpdateHollow(GameContext& ctx, Site& s)
{
    Hollow& h = *s.hollow;
    World& w = *ctx.world;
    // chunks that were unloaded lost the (non-persistent) carving
    for (size_t i = 0; i < h.chunks.size(); ++i)
        if (h.carved[i] && !w.IsChunkLoaded(h.chunks[i])) h.carved[i] = 0;

    if (!h.runeFound && w.IsBlockLoaded(FloorToInt(h.door.x), FloorToInt(h.door.z)))
    {
        const int x0 = FloorToInt(h.door.x), y0 = FloorToInt(h.door.y), z0 = FloorToInt(h.door.z);
        for (int dy = 0; dy <= 3 && !h.runeFound; ++dy)
            for (int dz = -2; dz <= 2 && !h.runeFound; ++dz)
                for (int dx = -2; dx <= 2; ++dx)
                    if (w.GetBlock(x0 + dx, y0 + dy, z0 + dz) == BlockId::RuneStone)
                    {
                        h.runeX = x0 + dx, h.runeY = y0 + dy, h.runeZ = z0 + dz;
                        h.runeFound = true;
                        break;
                    }
    }

    // carve one loaded chunk per call
    for (size_t i = 0; i < h.chunks.size(); ++i)
    {
        if (h.carved[i] || !w.IsChunkLoaded(h.chunks[i])) continue;
        static std::unique_ptr<Chunk> tmp; // reused scratch chunk (sentinel = BlockId::Count: "not written")
        if (!tmp) tmp = std::make_unique<Chunk>();
        tmp->blocks.fill(BlockId::Count);
        tmp->coord = h.chunks[i];
        StampDungeon(h.layout, h.palette, *tmp);
        const int y0 = std::max(1, h.layout.bounds.minY - 1), y1 = std::min(CHUNK_HEIGHT - 1, std::max(h.layout.bounds.maxY, h.layout.groundY + 6));
        const int wx = tmp->WorldX(), wz = tmp->WorldZ();
        int changed = 0;
        for (int y = y0; y <= y1; ++y)
            for (int z = 0; z < CHUNK_SIZE_Z; ++z)
                for (int x = 0; x < CHUNK_SIZE_X; ++x)
                {
                    const BlockId id = tmp->Get(x, y, z);
                    if (id == BlockId::Count) continue;
                    if (w.GetBlock(wx + x, y, wz + z) == id) continue;
                    w.SetBlock(wx + x, y, wz + z, id, 0, false);
                    ++changed;
                }
        h.carved[i] = 1;
        if (h.Ready()) LogInfo("DungeonSystem: hollow '%s' carved", s.info.name.c_str());
        (void)changed;
        break;
    }
}

void DungeonSystem::DrawHollowDoor(const GameContext& ctx, const Site& s, RenderList& out) const
{
    (void)ctx;
    const Hollow& h = *s.hollow;
    if (!h.runeFound) return;
    const Vec3 c(h.runeX + 0.5f, h.runeY + 0.5f, h.runeZ + 0.5f);
    if (Length(c - m_playerPos) > 48.0f) return;
    const uint32_t col = s.cleared ? 0xA8FFC8 : 0xFFB060;
    const float pulse = 0.6f + 0.4f * std::sin(m_time * 2.2f);
    RenderBox& shell = PushGlow(out.boxes, Mat34::Translate(c), Vec3(), Vec3(1.12f, 1.12f, 1.12f), col, 0.5f * pulse, 0.22f);
    shell.pixelDensity = 0.0f;
    // motes drifting around the seal
    for (int k = 0; k < 5; ++k)
    {
        const float a = m_time * 0.9f + static_cast<float>(k) * (2.0f * PI / 5.0f);
        const float y = std::fmod(m_time * 0.4f + static_cast<float>(k) * 0.37f, 1.0f) * 2.4f - 1.0f;
        PushGlow(out.boxes, Mat34::Translate(c), Vec3(std::cos(a) * 1.0f, y, std::sin(a) * 1.0f), Vec3(0.08f, 0.08f, 0.08f), col, 0.9f);
    }
    PushLight(out, c, 6.0f, LightRgb(col, 1.4f * pulse), 0.2f);
}
