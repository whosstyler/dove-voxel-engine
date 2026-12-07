#pragma once
#include "game/Items.h"
#include "game/cozy/ItemIcons.h"

// ---------------------------------------------------------------------------------------------
// Content of the core gameplay layer: tools of every tier, ores / gems / ingots, raw materials and basic foods.
// Keys follow the shared scheme ("tool.pickaxe.copper", "ore.iron", "ingot.gold", "material.wood", "food.bread"...).
// ---------------------------------------------------------------------------------------------
namespace Cozy
{
struct ToolMaterialInfo
{
    const char* key;  // "basic", "copper"...
    const char* name; // display adjective
    int tier;
};
extern const ToolMaterialInfo kToolMaterials[TOOL_MATERIALS];

// Registers every item (skips keys other systems already registered). Safe to call once at startup.
void RegisterItems();

// Watering can capacity (charges) by tier.
int WateringCapacity(int tier);
// Name of the pickaxe tier needed to mine a tier-`tier` ore ("copper", "iron"...).
const char* TierName(int tier);
} // namespace Cozy
