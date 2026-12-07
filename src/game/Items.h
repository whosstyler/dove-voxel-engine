#pragma once
#include <cstdint>
#include <string>

#include "world/Block.h"

// ---------------------------------------------------------------------------------------------
// Item registry. Every carryable thing (blocks, tools, seeds, crops, fish, bugs, relics, food, furniture...)
// is an ItemDef registered once at startup, looked up by a stable string key ("fish.koi", "tool.pickaxe.iron",
// "block.stone"). Saves store keys, never numeric ids (ids depend on registration order).
// Systems register their content in GameSystem::RegisterContent(); block items are registered by
// Items::RegisterBlockItems() ("block.<blockname lowercased, spaces -> _>") before any system.
// ---------------------------------------------------------------------------------------------
using ItemId = uint16_t;
constexpr ItemId ITEM_NONE = 0;

enum class ItemCategory : uint8_t
{
    Block,
    Tool,
    Weapon,
    Seed,
    Crop,
    Fish,
    Bug,
    Relic,
    Food,
    Ingredient,
    Material,
    Ore,
    Gem,
    Furniture,
    Decor,
    Forage,
    Quest,
    Misc,
    Count
};
const char* ItemCategoryName(ItemCategory c);

enum class ToolType : uint8_t
{
    None,
    Pickaxe,
    Axe,
    Shovel,
    Hoe,
    WateringCan,
    FishingRod,
    BugNet,
    Sword,
    Bow,
    Staff
};

enum ItemFlags : uint32_t
{
    ITEMF_NONE = 0,
    ITEMF_GIFTABLE = 1 << 0,   // can be given to NPCs (most non-tools)
    ITEMF_DONATABLE = 1 << 1,  // museum accepts it (fish, bugs, relics, gems)
    ITEMF_EDIBLE = 1 << 2,     // RMB eats it (energy / health)
    ITEMF_TWO_HANDED = 1 << 3,
    ITEMF_UNIQUE = 1 << 4,     // quest / key item, cannot be sold or dropped
    ITEMF_GLOWS = 1 << 5       // icon / held model glows
};

// Season bits for ItemDef::seasons (crops, fish, bugs, forage). 0 = any season.
constexpr uint8_t SEASON_BIT_SPRING = 1, SEASON_BIT_SUMMER = 2, SEASON_BIT_AUTUMN = 4, SEASON_BIT_WINTER = 8;

struct ItemDef
{
    std::string key;         // stable id, e.g. "fish.koi"
    std::string name;        // display name
    std::string description; // one-line flavour / hint (UI tooltips, collections log)
    ItemCategory category = ItemCategory::Misc;
    int maxStack = 99;
    int sellPrice = 0; // coins when sold to a shop
    int buyPrice = 0;  // shop price (0 = not sold in shops)

    // ---- Icon: iconBlock (isometric block icon) if set, else paintIcon (procedural sprite), else iconColor ----
    BlockId iconBlock = BlockId::Air;
    void (*paintIcon)(uint32_t* rgba, int size) = nullptr; // fills size*size sRGB RGBA8 (0xAABBGGRR), transparent bg
    uint32_t iconColor = 0xFFFFFFFFu;                      // fallback blob colour

    // ---- Use ----
    BlockId placesBlock = BlockId::Air; // RMB places this block (block items, some furniture)
    ToolType tool = ToolType::None;
    int toolTier = 0;          // 0 wood/basic, 1 copper, 2 iron, 3 gold, 4 crystal, 5 magma, 6 starlight
    float damage = 0.0f;       // weapon / tool damage
    float useCooldown = 0.25f; // seconds between uses
    float energy = 0.0f;       // food: energy restored (tools: energy cost per use, positive)
    float health = 0.0f;       // food: health restored
    uint8_t seasons = 0;       // SEASON_BIT_* availability (0 = all year)
    uint16_t furnitureId = 0;  // HomeSystem furniture definition index (Furniture/Decor items)
    uint8_t rarity = 0;        // 0 common, 1 uncommon, 2 rare, 3 epic, 4 legendary (UI colour)
    uint32_t flags = ITEMF_GIFTABLE;
};

namespace Items
{
// Registers a definition (key must be unique; re-registering a key returns the existing id and logs).
ItemId Register(const ItemDef& def);
// ITEM_NONE if unknown.
ItemId Find(const std::string& key);
// Never null: unknown ids return a placeholder definition.
const ItemDef& Get(ItemId id);
int Count(); // number of ids including ITEM_NONE (valid ids are 1..Count()-1)
// Item that places this block, ITEM_NONE if the block has no item (air, water, bedrock...).
ItemId ForBlock(BlockId block);
// Registers "block.*" items for every placeable block. Called once by Game before systems register.
void RegisterBlockItems();
// Convenience: id of key, logging once if missing.
ItemId Require(const std::string& key);
} // namespace Items
