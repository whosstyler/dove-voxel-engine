#include "game/Items.h"

#include <unordered_map>
#include <vector>

#include "core/Log.h"

namespace
{
struct Registry
{
    std::vector<ItemDef> defs;
    std::unordered_map<std::string, ItemId> byKey;
    ItemId byBlock[256] = {};
    Registry()
    {
        ItemDef none;
        none.key = "none";
        none.name = "Nothing";
        none.maxStack = 0;
        defs.push_back(none);
    }
};
Registry& R()
{
    static Registry r;
    return r;
}

std::string BlockKey(const char* name)
{
    std::string k = "block.";
    for (const char* p = name; *p; ++p)
    {
        char c = *p;
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        else if (c == ' ' || c == '-') c = '_';
        k += c;
    }
    return k;
}
} // namespace

const char* ItemCategoryName(ItemCategory c)
{
    static const char* N[] = {"Block",      "Tool",     "Weapon", "Seed", "Crop",      "Fish",  "Bug",
                              "Relic",      "Food",     "Ingredient", "Material", "Ore", "Gem",   "Furniture",
                              "Decor",      "Forage",   "Quest",  "Misc"};
    static_assert(sizeof(N) / sizeof(N[0]) == static_cast<size_t>(ItemCategory::Count));
    size_t i = static_cast<size_t>(c);
    return i < static_cast<size_t>(ItemCategory::Count) ? N[i] : "?";
}

namespace Items
{
ItemId Register(const ItemDef& def)
{
    Registry& r = R();
    auto it = r.byKey.find(def.key);
    if (it != r.byKey.end())
    {
        LogInfo("Items: duplicate key '%s' ignored", def.key.c_str());
        return it->second;
    }
    if (r.defs.size() >= 0xFFFF)
    {
        LogError("Items: registry full");
        return ITEM_NONE;
    }
    ItemId id = static_cast<ItemId>(r.defs.size());
    r.defs.push_back(def);
    r.byKey[def.key] = id;
    if (def.placesBlock != BlockId::Air && def.category == ItemCategory::Block &&
        r.byBlock[static_cast<uint8_t>(def.placesBlock)] == ITEM_NONE)
        r.byBlock[static_cast<uint8_t>(def.placesBlock)] = id;
    return id;
}

ItemId Find(const std::string& key)
{
    auto it = R().byKey.find(key);
    return it == R().byKey.end() ? ITEM_NONE : it->second;
}

const ItemDef& Get(ItemId id)
{
    Registry& r = R();
    return id < r.defs.size() ? r.defs[id] : r.defs[0];
}

int Count() { return static_cast<int>(R().defs.size()); }

ItemId ForBlock(BlockId block) { return R().byBlock[static_cast<uint8_t>(block)]; }

ItemId Require(const std::string& key)
{
    ItemId id = Find(key);
    if (id == ITEM_NONE)
    {
        static std::unordered_map<std::string, bool> warned;
        if (!warned[key]) LogInfo("Items: missing item '%s'", key.c_str());
        warned[key] = true;
    }
    return id;
}

void RegisterBlockItems()
{
    for (int b = 1; b < static_cast<int>(BlockId::Count); ++b)
    {
        BlockId id = static_cast<BlockId>(b);
        const BlockInfo& bi = GetBlockInfo(id);
        if (id == BlockId::Water || id == BlockId::Bedrock || bi.render == RenderType::None) continue;
        ItemDef d;
        d.key = BlockKey(bi.name);
        d.name = bi.name;
        d.category = ItemCategory::Block;
        d.maxStack = 99;
        d.sellPrice = 1;
        d.iconBlock = id;
        d.placesBlock = id;
        Register(d);
    }
}
} // namespace Items
