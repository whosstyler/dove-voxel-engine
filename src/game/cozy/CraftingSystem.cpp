#include "game/cozy/CraftingSystem.h"

#include <cstdio>
#include <cstdlib>

#include "audio/SoundCue.h"
#include "game/Game.h"
#include "game/GameState.h"
#include "game/Player.h"
#include "game/SaveFile.h"
#include "game/cozy/CraftingScreen.h"
#include "ui/Screen.h"
#include "world/World.h"

REGISTER_GAME_SYSTEM(CraftingSystem, SYS_ORDER_CRAFTING);

namespace Crafting
{
bool IsUnlocked(const GameContext& ctx, const Recipe& r)
{
    if (r.unlockedByDefault) return true;
    return ctx.collections && ctx.collections->IsDiscovered("recipe." + r.key);
}

int Craft(GameContext& ctx, const Recipe& r, int times)
{
    if (!Recipes::IsValid(r) || times <= 0 || !ctx.inventory) return 0;
    Inventory& inv = *ctx.inventory;
    times = std::min(times, Recipes::MaxCrafts(r, inv));
    if (times <= 0)
    {
        ctx.Toast("You are missing ingredients", 0xFF8CB4FFu);
        PostUiSound("ui.error", 0.7f);
        return 0;
    }
    const ItemId out = Items::Find(r.output);
    // Make room by what the inputs free up: simulate on a copy of the inventory.
    Inventory trial = inv;
    for (const RecipeInput& in : r.inputs) trial.Remove(Items::Find(in.itemKey), in.count * times);
    while (times > 0 && trial.RoomFor(out) < r.count * times)
    {
        --times;
        trial = inv;
        for (const RecipeInput& in : r.inputs) trial.Remove(Items::Find(in.itemKey), in.count * times);
    }
    if (times <= 0)
    {
        ctx.Toast("Your bag is full!", 0xFF8080FFu);
        PostUiSound("ui.error", 0.7f);
        return 0;
    }
    for (const RecipeInput& in : r.inputs) inv.Remove(Items::Find(in.itemKey), in.count * times);
    ctx.game->GiveItem(out, r.count * times, true);
    const bool cooking = r.station == "stove";
    ctx.Post(cooking ? GameEventType::ItemCooked : GameEventType::ItemCrafted, r.key, 0, out, r.count * times);
    if (ctx.collections && ctx.collections->Discover("recipe." + r.key) && !r.unlockedByDefault)
        ctx.Toast("Recipe learned: " + Items::Get(out).name, 0xFFB0FFB0u);
    PostUiSound(cooking ? "item.cook" : "item.craft", 0.9f);
    return times;
}
} // namespace Crafting

void CraftingSystem::RegisterContent() { Recipes::RegisterDefaults(); }

void CraftingSystem::Init(GameContext& ctx)
{
    ctx.ui->RegisterScreen("crafting", [] { return MakeCraftingScreen("hand"); });
    for (const char* st : {"workbench", "furnace", "stove", "anvil", "loom"})
    {
        const std::string station = st;
        ctx.ui->RegisterScreen("crafting." + station, [station] { return MakeCraftingScreen(station); });
    }
}

void CraftingSystem::OpenStation(GameContext& ctx, const std::string& station)
{
    ctx.ui->Open(MakeCraftingScreen(station), ctx);
}

ChestData& CraftingSystem::Chest(const GameContext& ctx, int x, int y, int z)
{
    return m_chests[Key{static_cast<int>(ctx.dimension), x, y, z}];
}

bool CraftingSystem::ChestHasItems(const GameContext& ctx, int x, int y, int z) const
{
    auto it = m_chests.find(Key{static_cast<int>(ctx.dimension), x, y, z});
    return it != m_chests.end() && !it->second.Empty();
}

void CraftingSystem::OpenChest(GameContext& ctx, int x, int y, int z)
{
    ctx.ui->Open(MakeChestScreen(&Chest(ctx, x, y, z)), ctx);
    PostSound("world.chest", Vec3(x + 0.5f, y + 0.5f, z + 0.5f));
}

void CraftingSystem::Update(GameContext& ctx, float dt)
{
    (void)dt;
    // R opens the hand crafting screen.
    if (ctx.input && ctx.input->keyPressed['R'] && !ctx.ui->IsOpen()) ctx.ui->OpenByName("crafting", ctx);

    // Debug aid: COZY_DEMO=craft / craft.<station> opens a crafting screen on its own (screenshots).
    static const char* demo = std::getenv("COZY_DEMO");
    static bool done = false;
    if (demo && !done && ctx.time > 1.0f && std::string(demo).rfind("craft", 0) == 0)
    {
        done = true;
        const std::string d = demo;
        const size_t dot = d.find('.');
        if (dot == std::string::npos) ctx.ui->OpenByName("crafting", ctx);
        else OpenStation(ctx, d.substr(dot + 1));
    }
}

bool CraftingSystem::OnUse(GameContext& ctx, UseAction& use)
{
    if (use.button != 1 || !use.pressed || use.entity) return false;
    if (use.hasBlock)
    {
        const int x = use.block[0], y = use.block[1], z = use.block[2];
        const BlockId b = ctx.world->GetBlock(x, y, z);
        if (b == BlockId::Chest)
        {
            OpenChest(ctx, x, y, z);
            return true;
        }
        const char* station = Recipes::StationOfBlock(b);
        if (*station)
        {
            OpenStation(ctx, station);
            PostSound("world.door", Vec3(x + 0.5f, y + 0.5f, z + 0.5f), 0.5f, 1.4f);
            return true;
        }
        return false;
    }
    // Empty hand, aimed at nothing: the hand crafting screen.
    if (use.item == ITEM_NONE)
    {
        ctx.ui->OpenByName("crafting", ctx);
        return true;
    }
    return false;
}

void CraftingSystem::Save(SaveWriter& w) const
{
    int n = 0;
    for (const auto& [k, c] : m_chests)
        if (!c.Empty()) ++n;
    w.I32(n);
    for (const auto& [k, c] : m_chests)
    {
        if (c.Empty()) continue;
        for (int v : k) w.I32(v);
        for (const ItemStack& s : c.slots)
        {
            if (s.Empty())
            {
                w.Str("");
                continue;
            }
            w.Str(Items::Get(s.id).key);
            w.I32(s.count);
            w.U32(s.data);
        }
    }
}

void CraftingSystem::Load(SaveReader& r, GameContext& ctx)
{
    (void)ctx;
    m_chests.clear();
    const int n = r.I32();
    for (int i = 0; i < n && r.Ok(); ++i)
    {
        Key k;
        for (int& v : k) v = r.I32();
        ChestData& c = m_chests[k];
        for (ItemStack& s : c.slots)
        {
            const std::string key = r.Str();
            if (key.empty()) continue;
            const int count = r.I32();
            const uint32_t data = r.U32();
            const ItemId id = Items::Find(key);
            if (id != ITEM_NONE) s = {id, count, data};
        }
    }
}
