#pragma once
#include <array>
#include <map>

#include "game/GameSystem.h"
#include "game/cozy/Recipes.h"

// Contents of one placed chest.
struct ChestData
{
    static constexpr int SLOTS = 27;
    ItemStack slots[SLOTS];
    bool Empty() const
    {
        for (const ItemStack& s : slots)
            if (!s.Empty()) return false;
        return true;
    }
};

namespace Crafting
{
// Crafts `times` batches of the recipe from the player's inventory (inputs removed, output given, events
// posted, "recipe.<key>" discovered). Returns the number of batches made (0 on failure, with a toast).
int Craft(GameContext& ctx, const Recipe& recipe, int times = 1);
// Whether the player may use the recipe now (default-unlocked or discovered).
bool IsUnlocked(const GameContext& ctx, const Recipe& recipe);
} // namespace Crafting

// Crafting stations (workbench, furnace, stove, anvil, loom), the hand crafting screen ("crafting", also on R)
// and chests.
class CraftingSystem : public GameSystem
{
public:
    const char* Name() const override { return "CraftingSystem"; }
    void RegisterContent() override;
    void Init(GameContext& ctx) override;
    void Update(GameContext& ctx, float dt) override;
    bool OnUse(GameContext& ctx, UseAction& use) override;
    void Save(SaveWriter& w) const override;
    void Load(SaveReader& r, GameContext& ctx) override;

    // Opens the crafting screen of a station ("hand", "workbench", "furnace", "stove", "anvil", "loom").
    void OpenStation(GameContext& ctx, const std::string& station);
    // Chest storage at a block position of the current dimension (created on first use).
    ChestData& Chest(const GameContext& ctx, int x, int y, int z);
    bool ChestHasItems(const GameContext& ctx, int x, int y, int z) const;
    void OpenChest(GameContext& ctx, int x, int y, int z);

private:
    using Key = std::array<int, 4>; // dimension, x, y, z
    std::map<Key, ChestData> m_chests;
};
