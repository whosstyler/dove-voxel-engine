#include "game/cozy/Recipes.h"

#include <algorithm>

namespace
{
std::vector<Recipe>& Book()
{
    static std::vector<Recipe> book;
    return book;
}

void R(const char* key, const char* out, int n, std::vector<RecipeInput> in, const char* station = "hand",
       bool unlocked = true)
{
    Recipe r;
    r.key = key;
    r.output = out;
    r.count = n;
    r.inputs = std::move(in);
    r.station = station;
    r.unlockedByDefault = unlocked;
    Recipes::Register(r);
}
} // namespace

namespace Recipes
{
void Register(const Recipe& r)
{
    for (Recipe& old : Book())
        if (old.key == r.key)
        {
            old = r;
            return;
        }
    Book().push_back(r);
}

const Recipe* Find(const std::string& key)
{
    for (const Recipe& r : Book())
        if (r.key == key) return &r;
    return nullptr;
}

const std::vector<Recipe>& All() { return Book(); }

bool IsValid(const Recipe& r)
{
    if (Items::Find(r.output) == ITEM_NONE) return false;
    for (const RecipeInput& in : r.inputs)
        if (Items::Find(in.itemKey) == ITEM_NONE) return false;
    return true;
}

bool HasInputs(const Recipe& r, const Inventory& inv) { return MaxCrafts(r, inv) > 0; }

int MaxCrafts(const Recipe& r, const Inventory& inv)
{
    int best = 1 << 20;
    for (const RecipeInput& in : r.inputs)
    {
        ItemId id = Items::Find(in.itemKey);
        if (id == ITEM_NONE || in.count <= 0) return 0;
        best = std::min(best, inv.CountOf(id) / in.count);
    }
    return best == (1 << 20) ? 0 : best;
}

const char* StationOfBlock(BlockId b)
{
    switch (b)
    {
    case BlockId::Workbench: return "workbench";
    case BlockId::Furnace: return "furnace";
    case BlockId::CookingStove: return "stove";
    case BlockId::Anvil: return "anvil";
    case BlockId::Loom: return "loom";
    default: return "";
    }
}

const char* StationTitle(const std::string& s)
{
    if (s == "workbench") return "Workbench";
    if (s == "furnace") return "Furnace";
    if (s == "stove") return "Cooking Stove";
    if (s == "anvil") return "Anvil";
    if (s == "loom") return "Loom";
    return "Crafting";
}

void RegisterDefaults()
{
    static bool done = false;
    if (done) return;
    done = true;

    // ---- by hand: the basics ----
    R("stick", "material.stick", 4, {{"material.wood", 1}});
    R("planks", "block.planks", 4, {{"material.wood", 1}});
    R("log_block", "block.oak_log", 1, {{"material.wood", 3}});
    R("cobblestone", "block.cobblestone", 1, {{"material.stone", 2}});
    R("string", "material.string", 2, {{"material.fibre", 3}});
    R("cloth", "material.cloth", 1, {{"material.fibre", 4}});
    R("clay_block", "block.clay", 1, {{"material.clay", 4}});
    R("torch_glow", "block.glowstone", 1, {{"gem.crystal", 1}, {"material.sap", 2}});
    R("workbench", "block.workbench", 1, {{"material.wood", 4}, {"material.stone", 2}});
    R("chest", "block.chest", 1, {{"material.wood", 8}});
    R("furnace", "block.furnace", 1, {{"material.stone", 8}});
    R("wooden_sword", "weapon.sword.basic", 1, {{"material.wood", 3}, {"material.stick", 1}});
    R("herbal_tea", "food.herbal_tea", 1, {{"block.daisy", 1}, {"block.cornflower", 1}});
    R("fruit_salad", "food.fruit_salad", 1, {{"food.apple", 1}, {"food.berries", 2}});

    // ---- workbench: tools and stations ----
    static const char* mats[] = {"basic", "copper", "iron", "gold", "crystal", "magmite", "starlight"};
    static const char* matItem[] = {"material.stone", "ingot.copper", "ingot.iron", "ingot.gold", "gem.crystal", "ingot.magmite", "ingot.starlight"};
    struct ToolRecipe
    {
        const char* type;   // key part
        const char* label;
        int head;           // head material units
        int sticks;
        int tiers;          // how many material tiers exist (basic, copper, iron...)
    };
    static const ToolRecipe tools[] = {{"pickaxe", "pickaxe", 3, 2, 7}, {"axe", "axe", 3, 2, 7},
                                       {"shovel", "shovel", 1, 2, 7}, {"hoe", "hoe", 2, 2, 7},
                                       {"wateringcan", "can", 4, 0, 4}, {"fishingrod", "rod", 1, 2, 3},
                                       {"bugnet", "net", 1, 2, 3}};
    for (const ToolRecipe& t : tools)
        for (int m = 0; m < t.tiers; ++m)
        {
            const std::string type = t.type;
            const std::string key = std::string(t.label) + "_" + mats[m];
            const std::string out = "tool." + type + "." + mats[m];
            const bool light = type == "fishingrod" || type == "bugnet"; // wooden frames; the tier adds a fitting
            std::vector<RecipeInput> in;
            in.push_back({m > 0 ? matItem[m] : (light ? "material.wood" : "material.stone"), t.head});
            if (t.sticks > 0) in.push_back({"material.stick", t.sticks});
            if (light) in.push_back({"material.string", 2});
            R(key.c_str(), out.c_str(), 1, in, "workbench", true);
        }
    // Swords: the anvil forges the metal ones.
    for (int m = 1; m < 7; ++m)
    {
        std::string key = std::string("sword_") + mats[m];
        R(key.c_str(), (std::string("weapon.sword.") + mats[m]).c_str(), 1, {{matItem[m], 3}, {"material.stick", 1}}, "anvil");
    }
    static const int bowTier[] = {0, 2, 3, 4, 6};
    for (int m : bowTier)
    {
        std::string key = std::string("bow_") + mats[m];
        std::vector<RecipeInput> in = {{"material.wood", 3}, {"material.string", 3}};
        if (m > 0) in.push_back({matItem[m], 2});
        R(key.c_str(), (std::string("weapon.bow.") + mats[m]).c_str(), 1, in, "workbench");
    }
    R("loom", "block.loom", 1, {{"material.wood", 6}, {"material.string", 4}}, "workbench");
    R("cooking_stove", "block.cooking_stove", 1, {{"material.stone", 6}, {"ingot.iron", 2}}, "workbench");
    R("anvil", "block.anvil", 1, {{"ingot.iron", 6}}, "workbench");
    R("glass", "block.glass", 2, {{"block.sand", 2}}, "furnace");

    // ---- furnace: smelting (coal is the fuel) ----
    R("smelt_copper", "ingot.copper", 1, {{"ore.copper", 2}, {"ore.coal", 1}}, "furnace");
    R("smelt_iron", "ingot.iron", 1, {{"ore.iron", 2}, {"ore.coal", 1}}, "furnace");
    R("smelt_gold", "ingot.gold", 1, {{"ore.gold", 2}, {"ore.coal", 1}}, "furnace");
    R("smelt_magmite", "ingot.magmite", 1, {{"ore.magmite", 2}, {"ore.coal", 2}}, "furnace");
    R("smelt_starlight", "ingot.starlight", 1, {{"ore.starlight", 2}, {"ore.coal", 2}}, "furnace");
    R("charcoal", "ore.coal", 1, {{"material.wood", 4}}, "furnace");
    R("kiln_stone", "material.stone", 1, {{"block.cobblestone", 1}}, "furnace");

    // ---- stove: cooking ----
    R("cook_bread", "food.bread", 2, {{"crop.wheat", 3}}, "stove");
    R("cook_baked_apple", "food.baked_apple", 1, {{"food.apple", 1}, {"material.sap", 1}}, "stove");
    R("cook_mushroom_soup", "food.mushroom_soup", 1, {{"block.brown_mushroom", 2}, {"block.red_mushroom", 1}}, "stove");
    R("cook_forager_stew", "food.forager_stew", 1,
      {{"block.brown_mushroom", 1}, {"food.berries", 2}, {"material.fibre", 2}}, "stove");
    R("cook_berry_pie", "food.berry_pie", 1, {{"food.berries", 4}, {"crop.wheat", 2}, {"material.sap", 1}}, "stove");

    // ---- loom ----
    R("loom_cloth", "material.cloth", 2, {{"material.string", 3}}, "loom");
}
} // namespace Recipes
