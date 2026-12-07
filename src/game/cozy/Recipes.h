#pragma once
#include <string>
#include <vector>

#include "game/Inventory.h"
#include "game/Items.h"

// ---------------------------------------------------------------------------------------------
// Recipe registry shared by every system (crafting, cooking, furniture, smelting...). Recipes refer to items by
// their stable string keys so they can be registered before (or without) the content of other systems; a recipe
// whose items are not registered is simply hidden / not craftable.
//
//   Recipes::Register({"bread", "food.bread", 1, {{"crop.wheat", 3}}, "stove", true});
//
// Stations: "hand" (anywhere), "workbench", "furnace" (smelting), "stove" (cooking), "anvil", "loom".
// The workbench screen also lists the "hand" recipes. unlockedByDefault = false recipes appear once
// Collections::Discover("recipe.<key>") has been called (a quest reward, a book, a villager...).
// ---------------------------------------------------------------------------------------------
struct RecipeInput
{
    std::string itemKey;
    int count = 1;
};

struct Recipe
{
    std::string key;      // unique id, e.g. "pickaxe_copper"; discovery key is "recipe.<key>"
    std::string output;   // item key
    int count = 1;        // output stack size
    std::vector<RecipeInput> inputs;
    std::string station = "hand";
    bool unlockedByDefault = true;
};

namespace Recipes
{
// Adds a recipe (a repeated key replaces the older recipe).
void Register(const Recipe& r);
const Recipe* Find(const std::string& key);
const std::vector<Recipe>& All();
// Registers the built-in recipes once (idempotent).
void RegisterDefaults();

// True when every item of the recipe (inputs and output) exists in the item registry.
bool IsValid(const Recipe& r);
// True when the inventory holds all inputs at least once.
bool HasInputs(const Recipe& r, const Inventory& inv);
// Number of times the recipe can be crafted from the inventory right now.
int MaxCrafts(const Recipe& r, const Inventory& inv);
// Station a block provides ("" if none).
const char* StationOfBlock(BlockId b);
const char* StationTitle(const std::string& station);
} // namespace Recipes
