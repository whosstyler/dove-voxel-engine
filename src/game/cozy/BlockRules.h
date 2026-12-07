#pragma once
#include <cstdint>

#include "game/Items.h"
#include "world/Block.h"

// ---------------------------------------------------------------------------------------------
// How every block behaves under tools: hardness, the tool that suits it, the pickaxe tier an ore demands and
// what it drops. Rules are derived from the block NAME at startup (so blocks added by other systems and
// generators work without a compile-time dependency); anything unknown breaks like stone and drops itself.
// ---------------------------------------------------------------------------------------------
namespace Cozy
{
struct BlockDrop
{
    ItemId item = ITEM_NONE;
    int minCount = 1, maxCount = 1;
    float chance = 1.0f;
};

enum class BlockClass : uint8_t
{
    Stone,   // pickaxe
    Wood,    // axe
    Earth,   // shovel
    Plant,   // instant by hand
    Leaves,
    Glass,
    Fixed    // cannot be broken
};

struct BlockRule
{
    BlockClass cls = BlockClass::Stone;
    ToolType tool = ToolType::Pickaxe; // the tool that mines it fast
    float hardness = 1.5f;             // seconds with a speed-1 tool
    int minTier = 0;                   // pickaxe tier required (ores); 0 = anything breaks it
    bool breakable = true;
    bool log = false;                  // part of a tree trunk (axes fell the whole tree)
    bool leaves = false;
    bool ore = false;
    float energy = 0.25f;              // energy cost per block with the right tool
    BlockDrop drops[4];
    int dropCount = 0;
};

// Builds the table; call after all items are registered. Cheap to call again.
void InitBlockRules();
const BlockRule& GetBlockRule(BlockId id);

// Seconds to break a block with `tool` (an item id, or ITEM_NONE for bare hands) at the given energy level.
float BreakSeconds(const BlockRule& rule, ItemId tool, bool exhausted);
// True when the item's tool type and tier can mine the block at all.
bool CanMine(const BlockRule& rule, ItemId tool);
} // namespace Cozy
