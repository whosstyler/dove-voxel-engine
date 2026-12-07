#include "game/cozy/ToolsSystem.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <unordered_set>

#include "audio/SoundCue.h"
#include "core/Log.h"
#include "game/Game.h"
#include "game/GameState.h"
#include "game/Particles.h"
#include "game/Player.h"
#include "game/SaveFile.h"
#include "game/Weather.h"
#include "game/cozy/BlockRules.h"
#include "game/cozy/CozyItems.h"
#include "game/cozy/CraftingSystem.h"
#include "render/TextureGen.h"
#include "ui/Screen.h"
#include "ui/UiDraw.h"

namespace
{
using namespace Cozy;

uint64_t PackCell(int x, int y, int z)
{
    return (static_cast<uint64_t>(x + 0x100000) << 30) | (static_cast<uint64_t>((z + 0x100000) & 0x1FFFFF) << 9) |
           static_cast<uint64_t>(y & 0x1FF);
}

void BlockColor(BlockId id, float out[4])
{
    float avg[3];
    GetTextureAverageColor(static_cast<int>(GetBlockInfo(id).tex[FACE_POS_Z]), avg);
    for (int i = 0; i < 3; ++i) out[i] = avg[i];
    out[3] = 1.0f;
}

bool IsPlantBlock(BlockId id)
{
    const RenderType r = GetBlockInfo(id).render;
    return r == RenderType::Cross || r == RenderType::Flat;
}

// A RenderBox from an origin and three full-length edge vectors (any orientation).
RenderBox MakeBox(const Vec3& center, const Vec3& e0, const Vec3& e1, const Vec3& e2, uint32_t color, uint8_t flags)
{
    RenderBox b;
    b.m[0][0] = e0.x, b.m[1][0] = e0.y, b.m[2][0] = e0.z;
    b.m[0][1] = e1.x, b.m[1][1] = e1.y, b.m[2][1] = e1.z;
    b.m[0][2] = e2.x, b.m[1][2] = e2.y, b.m[2][2] = e2.z;
    b.m[0][3] = center.x, b.m[1][3] = center.y, b.m[2][3] = center.z;
    b.color = color;
    b.flags = flags;
    b.pixelDensity = 0.0f;
    return b;
}
} // namespace

REGISTER_GAME_SYSTEM(ToolsSystem, SYS_ORDER_TOOLS);

float ToolsSystem::Rand01()
{
    m_rng ^= m_rng << 13;
    m_rng ^= m_rng >> 17;
    m_rng ^= m_rng << 5;
    return static_cast<float>(m_rng & 0xFFFFFF) / 16777216.0f;
}

void ToolsSystem::RegisterContent() { Cozy::RegisterItems(); }

void ToolsSystem::Init(GameContext& ctx)
{
    (void)ctx;
    InitBlockRules();
    for (int b = 1; b < static_cast<int>(BlockId::Count); ++b)
    {
        const BlockInfo& bi = GetBlockInfo(static_cast<BlockId>(b));
        std::string n;
        for (const char* p = bi.name; *p; ++p) n += static_cast<char>(*p >= 'A' && *p <= 'Z' ? *p - 'A' + 'a' : *p);
        const bool grass = n.size() >= 5 && n.compare(n.size() - 5, 5, "grass") == 0;
        m_tillable[b] = bi.render == RenderType::Opaque && (n == "dirt" || (grass && n.find("snow") == std::string::npos));
    }
}

void ToolsSystem::OnNewGame(GameContext& ctx)
{
    Inventory& inv = *ctx.inventory;
    // Tools go to the hotbar first; whatever the game and other systems already handed out follows.
    std::vector<ItemStack> existing;
    for (int i = 0; i < Inventory::SLOTS; ++i)
        if (!inv.Slot(i).Empty()) existing.push_back(inv.Slot(i));
    inv.Clear();
    const char* kit[] = {"tool.pickaxe.basic", "tool.axe.basic",         "tool.shovel.basic",  "tool.hoe.basic",
                         "tool.wateringcan.basic", "tool.fishingrod.basic", "tool.bugnet.basic", "weapon.sword.basic"};
    for (const char* key : kit)
    {
        ItemId id = Items::Find(key);
        if (id != ITEM_NONE) inv.Add(id, 1);
    }
    if (ItemId bread = Items::Find("food.bread")) inv.Add(bread, 10);
    for (const ItemStack& s : existing) inv.Add(s.id, s.count, s.data);
    // A cosy start: a workbench, a furnace and a chest to place at home.
    for (const char* key : {"block.workbench", "block.furnace", "block.chest"})
        if (ItemId id = Items::Find(key)) inv.Add(id, 1);
    // Seeds, when the farming system registered any (and nobody handed them out yet).
    bool hasSeeds = false;
    for (int i = 0; i < Inventory::SLOTS; ++i)
        if (!inv.Slot(i).Empty() && Items::Get(inv.Slot(i).id).category == ItemCategory::Seed) hasSeeds = true;
    if (!hasSeeds)
    {
        int kinds = 0;
        for (int id = 1; id < Items::Count() && kinds < 3; ++id)
            if (Items::Get(static_cast<ItemId>(id)).category == ItemCategory::Seed)
            {
                inv.Add(static_cast<ItemId>(id), 6);
                ++kinds;
            }
    }
    inv.Select(0);
    m_lastHeld = ITEM_NONE;
}

void ToolsSystem::OnDimensionChanged(GameContext& ctx)
{
    (void)ctx;
    m_mining = false;
    m_progress = 0.0f;
    m_jobActive = false;
    m_job = FellJob{};
    m_farmCursor = 0;
}

// ---------------------------------------------------------------------------------------------- helpers
void ToolsSystem::StartSwing(SwingKind kind, float duration)
{
    m_pose.swing = 0.0f;
    m_pose.kind = kind;
    m_swingDuration = std::max(0.15f, duration);
    m_impactDone = false;
}

void ToolsSystem::AddTally(ItemId item, int count)
{
    if (item == ITEM_NONE || count <= 0) return;
    for (Tally& t : m_tally)
        if (t.item == item)
        {
            t.count += count;
            m_tallyTimer = 0.55f;
            return;
        }
    m_tally.push_back({item, count});
    m_tallyTimer = 0.55f;
}

void ToolsSystem::SpendEnergy(GameContext& ctx, float amount)
{
    if (amount > 0.0f && ctx.stats) ctx.stats->energy = std::max(0.0f, ctx.stats->energy - amount);
}

void ToolsSystem::TrackFarm(Dimension d, int x, int y, int z, int wetDay)
{
    std::vector<FarmCell>& cells = Farm(d);
    for (FarmCell& c : cells)
        if (c.x == x && c.y == y && c.z == z)
        {
            if (wetDay != -2) c.wetDay = wetDay;
            return;
        }
    cells.push_back({x, y, z, wetDay == -2 ? -1 : wetDay});
}

// ---------------------------------------------------------------------------------------------- breaking
void ToolsSystem::BreakBlock(GameContext& ctx, int x, int y, int z, bool effects)
{
    World& world = *ctx.world;
    const BlockId id = world.GetBlock(x, y, z);
    if (id == BlockId::Air) return;
    const BlockRule& rule = GetBlockRule(id);
    if (!rule.breakable) return;

    if (id == BlockId::ReedsTop && world.GetBlock(x, y - 1, z) == BlockId::Reeds) world.SetBlock(x, y - 1, z, BlockId::Air);
    world.SetBlock(x, y, z, BlockId::Air);
    const Vec3 center(x + 0.5f, y + 0.5f, z + 0.5f);
    if (effects)
    {
        ctx.particles->SpawnBlockBreak(x, y, z, id);
        if (rule.cls != BlockClass::Plant) ctx.player->PostEvent(PlayerEventType::Break, id, center, 1.0f);
    }

    for (int i = 0; i < rule.dropCount; ++i)
    {
        const BlockDrop& d = rule.drops[i];
        if (d.chance < 1.0f && Rand01() > d.chance) continue;
        const int n = d.minCount + static_cast<int>(Rand01() * static_cast<float>(d.maxCount - d.minCount + 1));
        const int count = std::min(d.maxCount, std::max(d.minCount, n));
        const int left = ctx.game->GiveItem(d.item, count, false);
        AddTally(d.item, count - left);
    }
    GameEvent e;
    e.type = GameEventType::BlockBroken;
    e.id = static_cast<int64_t>(id);
    e.x = static_cast<float>(x), e.y = static_cast<float>(y), e.z = static_cast<float>(z);
    ctx.Post(e);

    // Plants standing on top come off with it.
    const BlockId above = world.GetBlock(x, y + 1, z);
    if (above != BlockId::Air && above != BlockId::Vines && IsPlantBlock(above)) BreakBlock(ctx, x, y + 1, z, effects);

    // Farmland that disappears is forgotten lazily by UpdateFarm.
}

bool ToolsSystem::TryFell(GameContext& ctx, int x, int y, int z)
{
    if (m_jobActive) return true;
    World& w = *ctx.world;
    auto isLog = [&](int a, int b, int c) { return GetBlockRule(w.GetBlock(a, b, c)).log; };
    auto isLeaf = [&](int a, int b, int c) { return GetBlockRule(w.GetBlock(a, b, c)).leaves; };

    std::vector<Cell> logs{{x, y, z}};
    std::unordered_set<uint64_t> logSet{PackCell(x, y, z)};
    for (size_t i = 0; i < logs.size() && logs.size() < 220; ++i)
    {
        const Cell c = logs[i];
        for (int dy = -1; dy <= 1; ++dy)
            for (int dz = -1; dz <= 1; ++dz)
                for (int dx = -1; dx <= 1; ++dx)
                {
                    if (!dx && !dy && !dz) continue;
                    const int nx = c.x + dx, ny = c.y + dy, nz = c.z + dz;
                    if (std::abs(nx - x) > 20 || std::abs(nz - z) > 20 || ny < 1) continue;
                    if (!isLog(nx, ny, nz) || !logSet.insert(PackCell(nx, ny, nz)).second) continue;
                    logs.push_back({nx, ny, nz});
                }
    }
    // Only real trees (a trunk with foliage) come down in one piece; log cabins and fallen logs break by block.
    bool natural = false;
    for (const Cell& c : logs)
    {
        for (int dy = -1; dy <= 1 && !natural; ++dy)
            for (int dz = -1; dz <= 1 && !natural; ++dz)
                for (int dx = -1; dx <= 1 && !natural; ++dx)
                    if (isLeaf(c.x + dx, c.y + dy, c.z + dz)) natural = true;
        if (natural) break;
    }
    if (logs.size() < 2 || !natural) return false;

    // Foliage within a few blocks of the trunk (but not leaves that belong to another tree's logs).
    struct LeafCell
    {
        Cell c;
        int d;
    };
    std::vector<LeafCell> leaves;
    std::unordered_set<uint64_t> leafSet;
    auto tryLeaf = [&](int a, int b, int c, int d) {
        if (leaves.size() >= 700 || !isLeaf(a, b, c) || !leafSet.insert(PackCell(a, b, c)).second) return;
        leaves.push_back({{a, b, c}, d});
    };
    for (const Cell& c : logs)
        for (int dy = -1; dy <= 1; ++dy)
            for (int dz = -1; dz <= 1; ++dz)
                for (int dx = -1; dx <= 1; ++dx) tryLeaf(c.x + dx, c.y + dy, c.z + dz, 1);
    for (size_t i = 0; i < leaves.size(); ++i)
    {
        const LeafCell lc = leaves[i];
        if (lc.d >= 5) continue;
        const int nb[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
        for (const auto& n : nb) tryLeaf(lc.c.x + n[0], lc.c.y + n[1], lc.c.z + n[2], lc.d + 1);
    }

    FellJob job;
    struct Keyed
    {
        Cell c;
        float key;
    };
    std::vector<Keyed> order;
    for (const Cell& c : logs)
        if (c.x != x || c.y != y || c.z != z) order.push_back({c, static_cast<float>(c.y) + Rand01() * 1.4f + 0.3f});
    for (const LeafCell& lc : leaves)
    {
        bool foreign = false; // touches a log that is not part of this tree
        for (int dy = -1; dy <= 1 && !foreign; ++dy)
            for (int dz = -1; dz <= 1 && !foreign; ++dz)
                for (int dx = -1; dx <= 1 && !foreign; ++dx)
                    if (isLog(lc.c.x + dx, lc.c.y + dy, lc.c.z + dz) &&
                        logSet.count(PackCell(lc.c.x + dx, lc.c.y + dy, lc.c.z + dz)) == 0)
                        foreign = true;
        if (!foreign) order.push_back({lc.c, static_cast<float>(lc.c.y) + Rand01() * 2.2f});
    }
    std::sort(order.begin(), order.end(), [](const Keyed& a, const Keyed& b) { return a.key > b.key; });
    for (const Keyed& k : order) job.cells.push_back(k.c);
    job.cells.push_back({x, y, z});
    job.logs = static_cast<int>(logs.size());
    job.delay = std::min(0.03f, 1.5f / static_cast<float>(job.cells.size()));
    m_job = std::move(job);
    m_jobActive = true;

    SpendEnergy(ctx, std::min(14.0f, 0.4f * static_cast<float>(logs.size())));
    ctx.game->AddShake(0.2f);
    PostSound("tool.axe", Vec3(x + 0.5f, y + 0.5f, z + 0.5f), 1.0f, 0.75f);
    return true;
}

// ---------------------------------------------------------------------------------------------- use
bool ToolsSystem::OnUse(GameContext& ctx, UseAction& use)
{
    if (use.button == 0) return Primary(ctx, use);
    return Secondary(ctx, use);
}

bool ToolsSystem::Primary(GameContext& ctx, UseAction& use)
{
    if (use.entity || !use.hasBlock) return false;
    World& world = *ctx.world;
    const int x = use.block[0], y = use.block[1], z = use.block[2];
    const BlockId id = world.GetBlock(x, y, z);
    const BlockRule& rule = GetBlockRule(id);
    if (!rule.breakable) return false;
    const ItemDef& def = Items::Get(use.item);

    if (!CanMine(rule, use.item))
    {
        if (m_gateToast <= 0.0f)
        {
            char buf[96];
            std::snprintf(buf, sizeof(buf), "Needs a %s pickaxe or better", TierName(rule.minTier));
            ctx.Toast(buf, 0xFF8CB4FFu);
            PostSound("tool.pickaxe", Vec3(x + 0.5f, y + 0.5f, z + 0.5f), 0.7f, 1.6f);
            m_gateToast = 1.4f;
        }
        if (m_pose.swing < 0.0f) StartSwing(SwingKind::Chop, 0.5f);
        m_mining = false;
        m_progress = 0.0f;
        return true;
    }
    if (id == BlockId::Chest)
        if (auto* craft = ctx.System<CraftingSystem>("CraftingSystem"))
            if (craft->ChestHasItems(ctx, x, y, z))
            {
                if (m_gateToast <= 0.0f)
                {
                    ctx.Toast("Empty the chest first", 0xFF8CB4FFu);
                    m_gateToast = 1.4f;
                }
                return true;
            }

    if (!m_mining || x != m_mx || y != m_my || z != m_mz || id != m_mBlock)
    {
        m_mx = x, m_my = y, m_mz = z;
        m_mBlock = id;
        m_progress = 0.0f;
        BlockColor(id, m_hitColor);
    }
    m_mining = true;
    m_miningFrame = true;
    for (int i = 0; i < 3; ++i) m_normal[i] = use.normal[i];

    const bool tired = ctx.stats && ctx.stats->energy <= 0.5f && rule.energy > 0.0f;
    if (tired && m_tiredToast <= 0.0f)
    {
        ctx.Toast("You are worn out... eat something or get some sleep", 0xFFA0C8FFu);
        m_tiredToast = 12.0f;
    }
    m_progress += ctx.dt / BreakSeconds(rule, use.item, tired);
    if (m_pose.swing < 0.0f)
        StartSwing(def.tool == ToolType::Hoe ? SwingKind::Hoe : SwingKind::Chop, std::max(0.32f, def.tool == ToolType::None ? 0.5f : def.useCooldown));

    if (m_progress >= 1.0f)
    {
        m_progress = 0.0f;
        m_mining = false;
        if (rule.log && def.tool == ToolType::Axe && TryFell(ctx, x, y, z)) return true;
        if (rule.dropCount > 0 && rule.drops[0].chance >= 1.0f && ctx.inventory->RoomFor(rule.drops[0].item) <= 0)
        {
            ctx.Toast("Your bag is full!", 0xFF8080FFu);
            return true;
        }
        BreakBlock(ctx, x, y, z, true);
        const bool matching = def.tool == rule.tool && use.item != ITEM_NONE;
        SpendEnergy(ctx, rule.energy * (matching ? 1.0f : 0.4f));
        if (use.item != ITEM_NONE && def.tool != ToolType::None) ctx.Post(GameEventType::ItemUsed, def.key, 0, use.item);
    }
    return true;
}

bool ToolsSystem::Secondary(GameContext& ctx, UseAction& use)
{
    const ItemDef& def = Items::Get(use.item);
    if (def.tool == ToolType::Hoe) return TryTill(ctx, use);
    if (def.tool == ToolType::WateringCan) return TryWater(ctx, use);
    // Anything else: a little arm movement when something is eaten or placed (the game does the actual work).
    if (use.pressed && m_pose.swing < 0.0f && use.item != ITEM_NONE)
    {
        if (def.flags & ITEMF_EDIBLE) StartSwing(SwingKind::Eat, 0.5f);
        else if (def.placesBlock != BlockId::Air && use.hasBlock) StartSwing(SwingKind::Poke, 0.28f);
    }
    return false;
}

bool ToolsSystem::TryTill(GameContext& ctx, UseAction& use)
{
    if (!use.hasBlock || m_useTimer > 0.0f) return use.hasBlock;
    World& world = *ctx.world;
    const int x = use.block[0], y = use.block[1], z = use.block[2];
    const BlockId id = world.GetBlock(x, y, z);
    if (!m_tillable[static_cast<uint8_t>(id)]) return false;
    const BlockId above = world.GetBlock(x, y + 1, z);
    if (above != BlockId::Air)
    {
        if (!IsPlantBlock(above)) return false;
        BreakBlock(ctx, x, y + 1, z, true);
    }
    const ItemDef& def = Items::Get(use.item);
    world.SetBlock(x, y, z, BlockId::Farmland);
    TrackFarm(ctx.dimension, x, y, z, -1);
    const float soil[4] = {0.18f, 0.1f, 0.06f, 1.0f};
    ctx.particles->SpawnBurst(ParticleType::Debris, Vec3(x + 0.5f, y + 1.0f, z + 0.5f), 10, soil, 2.2f, 0.09f, 0.7f, 1.6f, 0.3f);
    PostSound("tool.hoe", Vec3(x + 0.5f, y + 0.5f, z + 0.5f));
    SpendEnergy(ctx, def.energy);
    m_useTimer = 0.32f;
    StartSwing(SwingKind::Hoe, 0.42f);
    ctx.Post(GameEventType::ItemUsed, def.key, 0, use.item);
    return true;
}

bool ToolsSystem::TryWater(GameContext& ctx, UseAction& use)
{
    if (!use.pressed && !use.held) return false;
    World& world = *ctx.world;
    ItemStack& stack = *use.stack;
    const ItemDef& def = Items::Get(use.item);
    const int cap = WateringCapacity(def.toolTier);
    const int left = std::max(0, cap - static_cast<int>(stack.data));

    // Refill: water along the line of sight (the block raycast ignores water).
    for (float t = 0.5f; t <= 4.5f; t += 0.15f)
    {
        const Vec3 p = use.eye + use.dir * t;
        const BlockId b = world.GetBlock(FloorToInt(p.x), FloorToInt(p.y), FloorToInt(p.z));
        if (b == BlockId::Water)
        {
            if (use.pressed && m_useTimer <= 0.0f)
            {
                if (stack.data > 0)
                {
                    stack.data = 0;
                    ctx.Toast("Watering can refilled!", 0xFFE8D090u);
                    PostSound("tool.water", p, 0.9f, 1.2f);
                    const float spray[4] = {0.7f, 0.85f, 1.0f, 0.9f};
                    ctx.particles->SpawnBurst(ParticleType::Droplet, p, 8, spray, 1.8f, 0.06f, 0.6f, 1.2f, 0.2f);
                    StartSwing(SwingKind::Poke, 0.4f);
                }
                else
                    ctx.Toast("The watering can is already full", 0xFFFFFFFFu);
                m_useTimer = 0.4f;
            }
            return true;
        }
        if (GetBlockInfo(b).solid) break;
    }

    if (!use.hasBlock || m_useTimer > 0.0f) return use.hasBlock;
    int x = use.block[0], y = use.block[1], z = use.block[2];
    if (IsPlantBlock(world.GetBlock(x, y, z))) --y; // aimed at the crop: the soil is below it
    const BlockId target = world.GetBlock(x, y, z);
    m_useTimer = 0.28f;
    StartSwing(SwingKind::Pour, 0.7f);
    const Vec3 spot(x + 0.5f, y + 1.05f, z + 0.5f);
    const float drop[4] = {0.65f, 0.82f, 1.0f, 0.85f};
    if (target != BlockId::Farmland && target != BlockId::WetFarmland)
    {
        ctx.particles->SpawnBurst(ParticleType::Droplet, spot, 3, drop, 1.0f, 0.05f, 0.5f, 0.0f, 0.25f);
        return true;
    }
    if (left <= 0)
    {
        ctx.Toast("The can is empty. Dip it in water!", 0xFF8CB4FFu);
        PostSound("ui.error", spot, 0.6f);
        return true;
    }
    int wetted = 0;
    const int today = ctx.calendar ? ctx.calendar->TotalDays() : 0;
    for (int dz = -1; dz <= 1; ++dz)
        for (int dx = -1; dx <= 1; ++dx)
        {
            const BlockId b = world.GetBlock(x + dx, y, z + dz);
            if (b == BlockId::Farmland)
            {
                world.SetBlock(x + dx, y, z + dz, BlockId::WetFarmland);
                TrackFarm(ctx.dimension, x + dx, y, z + dz, today);
                GameEvent e;
                e.type = GameEventType::CropWatered;
                e.x = static_cast<float>(x + dx), e.y = static_cast<float>(y), e.z = static_cast<float>(z + dz);
                ctx.Post(e);
                ++wetted;
            }
            if (b == BlockId::Farmland || b == BlockId::WetFarmland)
                ctx.particles->SpawnBurst(ParticleType::Droplet, Vec3(x + dx + 0.5f, y + 1.3f, z + dz + 0.5f), 3, drop, 0.8f, 0.05f,
                                          0.55f, -0.5f, 0.3f);
        }
    PostSound("tool.water", spot, 0.9f);
    if (wetted > 0)
    {
        ++stack.data;
        SpendEnergy(ctx, def.energy);
        ctx.Post(GameEventType::ItemUsed, def.key, 0, use.item);
    }
    return true;
}

// ---------------------------------------------------------------------------------------------- farmland upkeep
void ToolsSystem::UpdateFarm(GameContext& ctx)
{
    std::vector<FarmCell>& cells = Farm(ctx.dimension);
    if (cells.empty()) return;
    World& world = *ctx.world;
    const bool raining = ctx.dimension == Dimension::Surface && ctx.weather && ctx.weather->Rain() > 0.35f;
    const int today = ctx.calendar ? ctx.calendar->TotalDays() : 0;
    for (int step = 0; step < 6 && !cells.empty(); ++step)
    {
        if (m_farmCursor >= cells.size()) m_farmCursor = 0;
        FarmCell& c = cells[m_farmCursor];
        if (!world.IsBlockLoaded(c.x, c.z))
        {
            ++m_farmCursor;
            continue;
        }
        const BlockId b = world.GetBlock(c.x, c.y, c.z);
        if (b != BlockId::Farmland && b != BlockId::WetFarmland)
        {
            c = cells.back(); // trampled, dug up or built over
            cells.pop_back();
            continue;
        }
        const bool sky = world.GetSurfaceHeight(c.x, c.z) <= c.y + 2;
        if (b == BlockId::Farmland && raining && sky)
        {
            world.SetBlock(c.x, c.y, c.z, BlockId::WetFarmland);
            c.wetDay = today;
        }
        else if (b == BlockId::WetFarmland && c.wetDay < m_dryDay && !(raining && sky))
        {
            world.SetBlock(c.x, c.y, c.z, BlockId::Farmland);
            c.wetDay = -1;
        }
        else if (b == BlockId::WetFarmland && c.wetDay < 0)
            c.wetDay = today; // watered by something else: starts counting now
        ++m_farmCursor;
    }
}

void ToolsSystem::OnEvent(GameContext& ctx, const GameEvent& e)
{
    // Farming (earlier in the order) has already looked at the soil of the finished day; now it dries out.
    if (e.type == GameEventType::DayStarted && ctx.calendar) m_dryDay = ctx.calendar->TotalDays();
}

// ---------------------------------------------------------------------------------------------- frame update
void ToolsSystem::Update(GameContext& ctx, float dt)
{
    m_time += dt;
    ++m_frame;
    m_useTimer = std::max(0.0f, m_useTimer - dt);
    m_gateToast = std::max(0.0f, m_gateToast - dt);
    m_tiredToast = std::max(0.0f, m_tiredToast - dt);
    m_pose.time = m_time;

    // ---- held item changes: raise the new item ----
    const ItemStack& sel = ctx.inventory->Selected();
    const ItemId held = sel.Empty() ? ITEM_NONE : sel.id;
    if (held != m_lastHeld)
    {
        m_lastHeld = held;
        m_pose.equip = 0.0f;
        m_pose.swing = -1.0f;
        m_mining = false;
        m_progress = 0.0f;
    }
    m_pose.equip = std::min(1.0f, m_pose.equip + dt * 4.5f);

    // ---- mining progress decays when the button is released or the target is lost ----
    if (!m_miningFrame && m_progress > 0.0f)
    {
        m_progress = std::max(0.0f, m_progress - dt * 2.0f);
        if (m_progress <= 0.0f) m_mining = false;
    }

    // ---- swing ----
    if (m_pose.swing >= 0.0f)
    {
        m_pose.swing += dt / m_swingDuration;
        if (!m_impactDone && m_pose.swing >= SWING_IMPACT)
        {
            m_impactDone = true;
            if (m_mining && m_miningFrame && m_progress > 0.0f)
            {
                const Vec3 p(m_mx + 0.5f + m_normal[0] * 0.5f, m_my + 0.5f + m_normal[1] * 0.5f, m_mz + 0.5f + m_normal[2] * 0.5f);
                ctx.particles->SpawnBurst(ParticleType::Debris, p, 4, m_hitColor, 2.4f, 0.07f, 0.55f, 1.0f, 0.18f);
                const BlockRule& r = GetBlockRule(m_mBlock);
                const char* cue = r.cls == BlockClass::Stone ? "tool.pickaxe" : (r.cls == BlockClass::Wood ? "tool.axe" : (r.cls == BlockClass::Earth ? "tool.shovel" : "tool.hand"));
                PostSound(cue, Vec3(m_mx + 0.5f, m_my + 0.5f, m_mz + 0.5f), 0.8f, 0.9f + 0.3f * Rand01());
                ctx.game->AddShake(0.02f);
            }
        }
        if (m_pose.swing >= 1.0f) m_pose.swing = -1.0f;
    }

    // ---- bob and sway ----
    {
        const Vec3 v = ctx.player->Velocity();
        const float speed = std::sqrt(v.x * v.x + v.z * v.z);
        const float target = ctx.player->OnGround() && speed > 0.5f ? std::min(1.0f, speed / 5.0f) : 0.0f;
        m_pose.bobAmp += (target - m_pose.bobAmp) * std::min(1.0f, dt * 8.0f);
        m_pose.bobPhase += dt * (5.0f + speed * 0.9f) * (target > 0.0f ? 1.0f : 0.0f);
        float tx = 0.0f, ty = 0.0f;
        if (ctx.input && ctx.input->captured)
        {
            tx = Clamp(-ctx.input->mouseDX * 0.0016f, -0.07f, 0.07f);
            ty = Clamp(ctx.input->mouseDY * 0.0016f, -0.05f, 0.05f);
        }
        const float k = std::min(1.0f, dt * 9.0f);
        m_swayX += (tx - m_swayX) * k;
        m_swayY += (ty - m_swayY) * k;
        m_pose.swayX = m_swayX;
        m_pose.swayY = m_swayY;
    }

    // ---- tree falling: blocks come down one after another, crown first ----
    if (m_jobActive)
    {
        m_job.elapsed += dt;
        World& world = *ctx.world;
        int logSounds = 0;
        while (m_job.next < m_job.cells.size() && m_job.elapsed >= static_cast<float>(m_job.next) * m_job.delay)
        {
            const Cell c = m_job.cells[m_job.next++];
            const BlockId id = world.GetBlock(c.x, c.y, c.z);
            const BlockRule& r = GetBlockRule(id);
            if (!r.breakable) continue;
            const Vec3 p(c.x + 0.5f, c.y + 0.5f, c.z + 0.5f);
            if (r.log)
            {
                BreakBlock(ctx, c.x, c.y, c.z, true);
                if (logSounds++ == 0 && (m_job.next % 3) == 0) PostSound("tool.axe", p, 0.7f, 0.8f + 0.5f * Rand01());
            }
            else
            {
                BreakBlock(ctx, c.x, c.y, c.z, false);
                if (Rand01() < 0.5f)
                {
                    float col[4];
                    BlockColor(id, col);
                    for (int i = 0; i < 3; ++i) col[i] = std::min(1.0f, col[i] * 1.6f);
                    ctx.particles->SpawnBurst(ParticleType::Leaf, p, 2, col, 1.6f, 0.13f, 1.6f, 0.2f, 0.4f);
                }
            }
        }
        if (m_job.next >= m_job.cells.size())
        {
            m_jobActive = false;
            ctx.game->AddShake(0.25f);
            PostSound("world.thud", ctx.player->Position(), 0.8f, 0.7f);
            m_job = FellJob{};
        }
    }

    // ---- batched pickup toasts ----
    if (!m_tally.empty())
    {
        m_tallyTimer -= dt;
        if (m_tallyTimer <= 0.0f)
        {
            for (const Tally& t : m_tally)
            {
                char buf[96];
                std::snprintf(buf, sizeof(buf), "+%d %s", t.count, Items::Get(t.item).name.c_str());
                ctx.Toast(buf);
            }
            PostUiSound("item.pickup", 0.6f);
            m_tally.clear();
        }
    }

    UpdateFarm(ctx);
    if (m_demoStage >= 0) RunDemo(ctx);
}

// ---------------------------------------------------------------------------------------------- rendering
void ToolsSystem::CollectRender(const GameContext& ctx, RenderList& out)
{
    // Held item in first person.
    {
        const ItemStack& sel = ctx.inventory->Selected();
        const Vec3 eye = ctx.game->EyePosition();
        Cozy::BuildHeldItem(m_pose, sel.Empty() ? ITEM_NONE : sel.id, out, eye, ctx.player->Yaw(), ctx.player->Pitch());
    }

    // Cracks on the block being mined: a dark veil that deepens plus a few crack lines on the struck face.
    if (m_mining && m_progress > 0.03f)
    {
        const Vec3 c(m_mx + 0.5f, m_my + 0.5f, m_mz + 0.5f);
        const float p = Saturate(m_progress);
        const uint8_t a = static_cast<uint8_t>(18.0f + 80.0f * p);
        out.boxes.push_back(MakeBox(c, Vec3(1.006f, 0, 0), Vec3(0, 1.006f, 0), Vec3(0, 0, 1.006f), RGBA8(10, 6, 4, a),
                                    BOX_UNLIT | BOX_NO_SHADOW));
        const Vec3 n(static_cast<float>(m_normal[0]), static_cast<float>(m_normal[1]), static_cast<float>(m_normal[2]));
        if (Length(n) > 0.5f)
        {
            const Vec3 t1 = std::fabs(n.y) > 0.5f ? Vec3(1, 0, 0) : Vec3(0, 1, 0);
            const Vec3 t2 = Cross(n, t1);
            const int lines = 1 + static_cast<int>(p * 7.0f);
            for (int i = 0; i < lines; ++i)
            {
                auto h = [&](int s) {
                    uint32_t v = static_cast<uint32_t>(m_mx * 73856093 ^ m_my * 19349663 ^ m_mz * 83492791) + static_cast<uint32_t>(i * 2654435761u + s * 40503u);
                    v = (v ^ (v >> 15)) * 2246822519u;
                    v ^= v >> 13;
                    return static_cast<float>(v & 0xFFFF) / 65535.0f;
                };
                const float ang = h(1) * PI, len = 0.25f + 0.35f * h(2);
                const float u = (h(3) - 0.5f) * 0.7f, v2 = (h(4) - 0.5f) * 0.7f;
                const Vec3 dir = t1 * std::cos(ang) + t2 * std::sin(ang);
                const Vec3 side = t1 * -std::sin(ang) + t2 * std::cos(ang);
                const Vec3 pos = c + n * 0.504f + t1 * u + t2 * v2;
                out.boxes.push_back(MakeBox(pos, dir * len, side * 0.035f, n * 0.004f, RGBA8(18, 12, 10, 235), BOX_UNLIT | BOX_NO_SHADOW));
            }
        }
    }
}

void ToolsSystem::DrawHud(const GameContext& ctx, UiDrawList& ui)
{
    // Water level of the watering can.
    const ItemStack& sel = ctx.inventory->Selected();
    if (sel.Empty()) return;
    const ItemDef& def = Items::Get(sel.id);
    if (def.tool != ToolType::WateringCan) return;
    const int cap = WateringCapacity(def.toolTier);
    const int left = std::max(0, cap - static_cast<int>(sel.data));
    const float w = 140.0f, h = 14.0f;
    const float x = static_cast<float>(ctx.screenW) - w - 28.0f, y = static_cast<float>(ctx.screenH) - 54.0f;
    ui.Rect(x - 4.0f, y - 22.0f, w + 8.0f, h + 30.0f, 0x90261C14u, 8.0f);
    ui.Text(x, y - 16.0f, "Water", 1.0f, 0xFFE8D6B8u, 0);
    ui.Rect(x, y, w, h, 0xC0402A1Cu, 5.0f);
    if (left > 0) ui.Rect(x + 1.0f, y + 1.0f, (w - 2.0f) * static_cast<float>(left) / static_cast<float>(cap), h - 2.0f, 0xFFE8B070u, 4.0f, 0, 0, 0xFFF0D090u);
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%d/%d", left, cap);
    ui.Text(x + w - 4.0f, y - 16.0f, buf, 1.0f, 0xFFFFFFFFu, 2);
}

// ---------------------------------------------------------------------------------------------- saving
void ToolsSystem::Save(SaveWriter& w) const
{
    w.I32(m_dryDay);
    w.I32(static_cast<int32_t>(m_farm.size()));
    for (const auto& [dim, cells] : m_farm)
    {
        w.I32(dim);
        w.I32(static_cast<int32_t>(cells.size()));
        for (const FarmCell& c : cells)
        {
            w.I32(c.x), w.I32(c.y), w.I32(c.z), w.I32(c.wetDay);
        }
    }
}

void ToolsSystem::Load(SaveReader& r, GameContext& ctx)
{
    (void)ctx;
    m_farm.clear();
    m_dryDay = r.I32();
    const int dims = r.I32();
    for (int d = 0; d < dims && r.Ok(); ++d)
    {
        const int dim = r.I32();
        const int n = r.I32();
        std::vector<FarmCell>& cells = m_farm[dim];
        for (int i = 0; i < n && r.Ok(); ++i)
        {
            FarmCell c;
            c.x = r.I32(), c.y = r.I32(), c.z = r.I32(), c.wetDay = r.I32();
            cells.push_back(c);
        }
    }
    m_farmCursor = 0;
}

// ---------------------------------------------------------------------------------------------- debug demo
// COZY_DEMO=fell|till|stations|chest|all (and craft[.station], handled by the CraftingSystem) makes a screenshot run
// (--frames N --screenshot) show a feature without input.
void ToolsSystem::RunDemo(GameContext& ctx)
{
    static const char* env = std::getenv("COZY_DEMO");
    if (!env || !*env)
    {
        m_demoStage = -1;
        return;
    }
    if (m_frame < 40) return; // give the streaming a moment to load the terrain around the player
    const std::string mode = env;
    World& world = *ctx.world;
    const Vec3 feet = ctx.player->Position();
    const Vec3 look = ctx.player->LookDir();
    Vec3 flat = Normalize(Vec3(look.x, 0.0f, look.z));
    if (m_demoStage == 0)
    {
        m_demoStage = 1;
        if (mode == "fell" || mode == "all")
        {
            // Chop the nearest trunk around the player (searching down from the surface of each column).
            for (int r = 1; r < 24; ++r)
                for (int dz = -r; dz <= r; ++dz)
                    for (int dx = -r; dx <= r; ++dx)
                    {
                        if (std::max(std::abs(dx), std::abs(dz)) != r) continue;
                        const int bx = FloorToInt(feet.x) + dx, bz = FloorToInt(feet.z) + dz;
                        for (int by = world.GetSurfaceHeight(bx, bz); by > 0 && by > world.GetSurfaceHeight(bx, bz) - 14; --by)
                            if (GetBlockRule(world.GetBlock(bx, by, bz)).log && TryFell(ctx, bx, by, bz)) return;
                    }
        }
        if (mode == "till" || mode == "all")
        {
            for (int dz = -2; dz <= 2; ++dz)
                for (int dx = -3; dx <= 3; ++dx)
                {
                    const int bx = FloorToInt(feet.x + flat.x * 3.0f) + dx, bz = FloorToInt(feet.z + flat.z * 3.0f) + dz;
                    const int by = world.GetSurfaceHeight(bx, bz);
                    if (by < 0) continue;
                    BlockId top = world.GetBlock(bx, by, bz);
                    int ty = by;
                    if (IsPlantBlock(top)) --ty;
                    if (m_tillable[static_cast<uint8_t>(world.GetBlock(bx, ty, bz))])
                    {
                        if (ty != by) world.SetBlock(bx, by, bz, BlockId::Air);
                        const bool wet = dz >= 0 && dz <= 1;
                        world.SetBlock(bx, ty, bz, wet ? BlockId::WetFarmland : BlockId::Farmland);
                        TrackFarm(ctx.dimension, bx, ty, bz, wet ? ctx.calendar->TotalDays() : -1);
                    }
                }
        }
        if (mode == "stations" || mode == "all")
        {
            // A row of the six stations on the ground ahead of the player (replacing a plant on top).
            const BlockId st[] = {BlockId::Workbench, BlockId::Furnace, BlockId::CookingStove, BlockId::Anvil, BlockId::Loom, BlockId::Chest};
            for (int i = 0; i < 6; ++i)
            {
                const int bx = FloorToInt(feet.x + flat.x * 3.0f) - 3 + i, bz = FloorToInt(feet.z + flat.z * 3.0f);
                const int by = world.GetSurfaceHeight(bx, bz);
                if (by < 0) continue;
                world.SetBlock(bx, IsPlantBlock(world.GetBlock(bx, by, bz)) ? by : by + 1, bz, st[i]);
            }
        }
        if (mode == "chest")
            if (auto* craft = ctx.System<CraftingSystem>("CraftingSystem")) craft->OpenChest(ctx, FloorToInt(feet.x), FloorToInt(feet.y) + 1, FloorToInt(feet.z));
    }
}
