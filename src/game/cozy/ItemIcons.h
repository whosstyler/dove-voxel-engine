#pragma once
#include <cstdint>

#include "game/Items.h"

// ---------------------------------------------------------------------------------------------
// Procedural pixel-art item sprites (16x16 logical pixels, nearest-scaled to the requested size). Every sprite
// is a plain function matching ItemDef::paintIcon; the held-item model extrudes the same sprite into boxes.
// ---------------------------------------------------------------------------------------------
namespace Cozy
{
constexpr int TOOL_MATERIALS = 7; // basic, copper, iron, gold, crystal, magmite, starlight (= tool tiers 0..6)

enum class ToolKind : int // order of the sprite table
{
    Pickaxe,
    Axe,
    Shovel,
    Hoe,
    WateringCan,
    FishingRod,
    BugNet,
    Sword,
    Bow,
    Count
};

enum class MiscIcon : int
{
    IngotCopper, IngotIron, IngotGold, IngotMagmite, IngotStarlight,
    OreCoal, OreCopper, OreIron, OreGold, OreMagmite, OreStarlight,
    GemCrystal, GemMoonstone, GemJade, GemSkyglass,
    Wood, Stick, Stone, Fibre, Clay, Sap, Cloth, String, Feather, Sapling,
    Berries, Apple, Bread, Soup, Stew, Tea, Pie, FruitSalad, BakedApple,
    Count
};

using IconFn = void (*)(uint32_t* rgba, int size);
IconFn ToolIcon(ToolKind kind, int material); // material 0..6
IconFn MiscIconFn(MiscIcon icon);

// Material colour (sRGB 0..255) used for tool heads / UI tints: 0 basic .. 6 starlight.
uint32_t ToolMaterialColor(int material);
} // namespace Cozy
