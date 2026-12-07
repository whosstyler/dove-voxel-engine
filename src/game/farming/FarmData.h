#pragma once
#include <cstdint>
#include <vector>

#include "game/Items.h"
#include "game/farming/FarmIcons.h"
#include "world/Dimension.h"

// ---------------------------------------------------------------------------------------------
// Static content of the farming / foraging systems: crops (with seeds and saplings), wild forage and relics.
// Tables are plain data; the item ids are filled in by Register*Content (called from the systems'
// RegisterContent). Colours are 0xRRGGBB.
// ---------------------------------------------------------------------------------------------
namespace Farm
{
constexpr uint32_t RegionBit(Region r) { return 1u << static_cast<int>(r); }

// ---- crops ----
enum class ModelKind : uint8_t
{
    Rosette,   // lettuce, kale                    (variant 0 / 1)
    Root,      // carrot, radish, potato, turnip   (variant 0..3)
    Bush,      // strawberry, blueberry, cranberry, snowberry, chili, eggplant (variant 0..5)
    Tomato,    // staked vine
    Corn,
    Wheat,
    Sunflower,
    Gourd,     // pumpkin / melon                  (variant 0 / 1)
    Flower,    // tulip / frost lily               (variant 0 / 1)
    Trellis,   // grapes
    Tree       // apple / cherry / peach           (variant 0..2)
};

struct CropDef
{
    const char* id;   // "strawberry" -> seed.strawberry / crop.strawberry
    const char* name;
    const char* desc;
    uint8_t seasons;  // SEASON_BIT_* it can grow / bear fruit in
    int days;         // days of watering until ripe (trees: days until mature)
    int regrow;       // 0 = harvested once; else days until the next harvest
    int sell, seedPrice;
    int yieldMin, yieldMax;
    float energy, health; // edible when energy > 0
    ModelKind kind;
    int variant;
    uint32_t leaf, leaf2, fruit, fruit2, flower;
    float height;     // full-grown model height (picking box)
    IconShape icon;
    uint32_t ic1, ic2, ic3;
    bool glowIcon;
    bool tree;        // sapling.* item, planted in grass / dirt, grows without water
    ItemId seedItem = ITEM_NONE, cropItem = ITEM_NONE;
};

std::vector<CropDef>& Crops();
void RegisterCropContent();
// Index into Crops() of the crop planted by this seed / sapling item, -1 if none.
int CropIndexForSeed(ItemId seed);

// ---- forage ----
enum class ForageModel : uint8_t
{
    Mushroom, Flower, Spikes, Herb, Bush, Shell, Star, Crystal, Cone, Nut, Leaf, Pad, Shoot, Reed, Blossom, Orb
};

struct ForageDef
{
    const char* id;        // "forage.<id>" (or the whole key when it contains a '.', e.g. "food.berries" = existing item)
    const char* name;
    const char* desc;
    uint32_t regions;      // RegionBit mask
    uint8_t seasons;       // 0 = any
    float weight;
    int sell;
    float energy, health;  // edible when energy > 0
    uint8_t rarity;
    ForageModel model;
    uint32_t c1, c2, c3;   // model colours (also the icon colours)
    bool glow;             // emissive model + icon twinkle (+ a point light for the cave ones)
    IconShape icon;
    bool underground;      // appears in cave layers instead of on the surface
    ItemId item = ITEM_NONE;
};

std::vector<ForageDef>& ForageDefs();
void RegisterForageContent();

// ---- relics ----
struct RelicDef
{
    const char* id;        // "relic.<id>"
    const char* name;
    const char* desc;
    int sell;
    uint8_t rarity;
    uint32_t regions;      // 0 = anywhere
    float weight;
    IconShape icon;
    uint32_t c1, c2, c3;
    bool glow;
    ItemId item = ITEM_NONE;
};

std::vector<RelicDef>& Relics();
void RegisterRelicContent();
} // namespace Farm
