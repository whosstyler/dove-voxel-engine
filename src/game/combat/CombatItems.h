#pragma once
#include <cstdint>

#include "game/Items.h"

// ---------------------------------------------------------------------------------------------
// CombatSystem content: loot.* (mob drops, sold for coins), armor.* (one-slot outfits per metal tier),
// charm.* (two accessory slots) and ammo.arrow, their pixel icons and their recipes (anvil / workbench /
// loom / hand). Gear stats are looked up by item id through GetGear().
// ---------------------------------------------------------------------------------------------
namespace Combat
{
enum class GearSlot : uint8_t
{
    None,
    Outfit,
    Charm
};

enum class CharmEffect : uint8_t
{
    None,
    Bounce, // slime: quicker, longer dodge rolls
    Wing,   // bat wing: +12% move speed
    Ember,  // +15% damage
    Prism,  // +10% critical chance
    Guard,  // +8% defence
    Star,   // slowly heals when out of combat
    Gale    // +25% bow damage, faster arrows
};

struct GearInfo
{
    GearSlot slot = GearSlot::None;
    float defense = 0.0f;  // outfits: fraction of damage removed
    CharmEffect effect = CharmEffect::None;
    int tier = 0;          // outfits: 0 padded .. 6 starlight
};

void RegisterItems();   // skips keys that already exist
void RegisterRecipes(); // armour at the anvil, charms at the workbench, arrows by hand
GearInfo GetGear(ItemId id);
const char* CharmEffectText(CharmEffect e);
// Trim / accent colour of an outfit tier (sRGB RGBA8) for the HUD and the gear screen.
uint32_t OutfitColor(int tier);
} // namespace Combat
