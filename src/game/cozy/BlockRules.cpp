#include "game/cozy/BlockRules.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <string>

namespace Cozy
{
namespace
{
std::array<BlockRule, 256> g_rules;
bool g_built = false;

std::string Lower(const char* s)
{
    std::string r;
    for (; *s; ++s) r += static_cast<char>(*s >= 'A' && *s <= 'Z' ? *s - 'A' + 'a' : *s);
    return r;
}

void AddDrop(BlockRule& r, const char* key, int mn, int mx, float chance = 1.0f)
{
    ItemId id = Items::Find(key);
    if (id == ITEM_NONE || r.dropCount >= 4) return;
    r.drops[r.dropCount++] = {id, mn, mx, chance};
}
void AddSelf(BlockRule& r, BlockId b, int mn = 1, int mx = 1, float chance = 1.0f)
{
    ItemId id = Items::ForBlock(b);
    if (id == ITEM_NONE || r.dropCount >= 4) return;
    r.drops[r.dropCount++] = {id, mn, mx, chance};
}

struct OreInfo
{
    const char* name;  // lower-case block name
    float hardness;
    int tier;
    const char* item;
    int mn, mx;
};
const OreInfo kOres[] = {
    {"coal ore", 2.4f, 0, "ore.coal", 1, 2},         {"copper ore", 2.8f, 0, "ore.copper", 1, 2},
    {"iron ore", 3.2f, 1, "ore.iron", 1, 1},         {"gold ore", 3.6f, 2, "ore.gold", 1, 1},
    {"crystal ore", 3.8f, 3, "gem.crystal", 1, 3},   {"moonstone ore", 3.8f, 3, "gem.moonstone", 1, 2},
    {"jade ore", 4.0f, 3, "gem.jade", 1, 2},         {"magmite ore", 4.5f, 4, "ore.magmite", 1, 2},
    {"starlight ore", 5.0f, 5, "ore.starlight", 1, 2}, {"skyglass ore", 3.0f, 2, "gem.skyglass", 1, 2},
};

bool Has(const std::string& n, const char* s) { return n.find(s) != std::string::npos; }

BlockRule MakeRule(BlockId id)
{
    BlockRule r;
    const BlockInfo& bi = GetBlockInfo(id);
    const std::string n = Lower(bi.name);

    if (id == BlockId::Air || id == BlockId::Water || id == BlockId::Bedrock || bi.render == RenderType::None ||
        bi.render == RenderType::Water || Has(n, "bedrock") || Has(n, "unbreakable"))
    {
        r.cls = BlockClass::Fixed;
        r.breakable = false;
        return r;
    }

    // ---- plants (cross / flat quads) ----
    if (bi.render == RenderType::Cross || bi.render == RenderType::Flat)
    {
        r.cls = BlockClass::Plant;
        r.tool = ToolType::None;
        r.hardness = 0.05f;
        r.energy = 0.0f;
        if (Has(n, "tall grass") || Has(n, "grass tuft") || n == "fern" || Has(n, "reeds") || Has(n, "vines"))
        {
            AddDrop(r, "material.fibre", 1, Has(n, "reeds") ? 2 : 1, Has(n, "vines") ? 0.8f : 0.55f);
            if (r.dropCount == 0) AddSelf(r, id);
        }
        else if (n == "bush")
        {
            AddDrop(r, "material.fibre", 1, 2, 0.6f);
            AddDrop(r, "food.berries", 1, 3, 0.55f);
            AddDrop(r, "material.stick", 1, 1, 0.35f);
        }
        else
            AddSelf(r, id); // flowers, mushrooms, lily pads, petals: pick them up
        return r;
    }

    // ---- leaves ----
    if (Has(n, "leaves"))
    {
        r.cls = BlockClass::Leaves;
        r.tool = ToolType::Axe;
        r.hardness = 0.25f;
        r.leaves = true;
        r.energy = 0.0f;
        AddDrop(r, "material.stick", 1, 1, 0.16f);
        AddDrop(r, "material.sapling", 1, 1, 0.07f);
        if (Has(n, "oak") || Has(n, "maple") || Has(n, "orange") || Has(n, "yellow") || Has(n, "red"))
            AddDrop(r, "food.apple", 1, 1, 0.05f);
        return r;
    }

    // ---- ores ----
    if (n.size() > 4 && n.compare(n.size() - 4, 4, " ore") == 0)
    {
        r.cls = BlockClass::Stone;
        r.ore = true;
        r.energy = 0.45f;
        bool known = false;
        for (const OreInfo& o : kOres)
            if (n == o.name)
            {
                r.hardness = o.hardness;
                r.minTier = o.tier;
                AddDrop(r, o.item, o.mn, o.mx);
                if (o.mx > o.mn || std::strstr(o.item, "gem.")) AddDrop(r, o.item, 1, 1, 0.2f);
                known = true;
            }
        if (!known)
        {
            r.hardness = 3.0f;
            r.minTier = 1;
            AddSelf(r, id);
        }
        if (r.dropCount == 0) AddSelf(r, id);
        return r;
    }

    // ---- trunks and wooden things ----
    if (Has(n, " log") || n == "log" || Has(n, "bamboo") || Has(n, "trunk"))
    {
        r.cls = BlockClass::Wood;
        r.tool = ToolType::Axe;
        r.hardness = Has(n, "fallen") ? 1.8f : 2.5f;
        r.log = !Has(n, "fallen");
        r.energy = 0.5f;
        AddDrop(r, "material.wood", 2, 3);
        if (r.dropCount == 0) AddSelf(r, id);
        return r;
    }
    if (Has(n, "plank") || Has(n, "wood") || n == "workbench" || n == "chest" || n == "loom" || Has(n, "door") ||
        Has(n, "fence") || Has(n, "table") || Has(n, "chair") || Has(n, "shelf") || Has(n, "bed") || Has(n, "crate") ||
        Has(n, "barrel") || Has(n, "thatch") || Has(n, "roof"))
    {
        r.cls = BlockClass::Wood;
        r.tool = ToolType::Axe;
        r.hardness = n == "chest" ? 1.6f : 2.0f;
        r.energy = 0.4f;
        AddSelf(r, id);
        return r;
    }

    // ---- earth ----
    const bool grassy = n.size() >= 5 && n.compare(n.size() - 5, 5, "grass") == 0;
    if (grassy || n == "dirt" || n == "mud" || Has(n, "farmland") || n == "sand" || n == "gravel" || n == "snow" ||
        n == "clay" || Has(n, "podzol") || Has(n, "soil") || Has(n, "moss block"))
    {
        r.cls = BlockClass::Earth;
        r.tool = ToolType::Shovel;
        r.energy = 0.15f;
        r.hardness = n == "snow" ? 0.3f : (n == "sand" ? 0.55f : (n == "clay" ? 0.8f : 0.65f));
        if (grassy || Has(n, "farmland") || Has(n, "podzol")) AddSelf(r, BlockId::Dirt);
        else if (n == "clay") AddDrop(r, "material.clay", 2, 4);
        else AddSelf(r, id);
        if (r.dropCount == 0) AddSelf(r, id);
        return r;
    }

    // ---- stone and everything else ----
    r.cls = BlockClass::Stone;
    r.energy = 0.35f;
    if (n == "stone" || n == "mossy stone")
    {
        r.hardness = 1.5f;
        AddDrop(r, "material.stone", 1, 2);
        if (r.dropCount == 0) AddSelf(r, id);
    }
    else if (n == "cobblestone")
    {
        r.hardness = 1.9f;
        AddSelf(r, id);
    }
    else if (n == "glass" || Has(n, "glass pane"))
    {
        r.cls = BlockClass::Glass;
        r.tool = ToolType::None;
        r.hardness = 0.35f;
        r.energy = 0.0f;
        AddSelf(r, id);
    }
    else if (n == "ice")
    {
        r.hardness = 0.7f;
        AddSelf(r, id);
    }
    else if (Has(n, "obsidian"))
    {
        r.hardness = 9.0f;
        r.minTier = 4;
        AddSelf(r, id);
    }
    else if (n == "furnace" || n == "cooking stove" || n == "anvil")
    {
        r.hardness = 2.6f;
        AddSelf(r, id);
    }
    else if (n == "glowstone" || Has(n, "crystal") || Has(n, "lantern"))
    {
        r.hardness = 1.0f;
        AddSelf(r, id);
    }
    else
    {
        r.hardness = Has(n, "sandstone") ? 1.4f : 1.8f;
        AddSelf(r, id);
    }
    return r;
}
} // namespace

void InitBlockRules()
{
    for (int b = 0; b < static_cast<int>(BlockId::Count); ++b) g_rules[static_cast<size_t>(b)] = MakeRule(static_cast<BlockId>(b));
    g_built = true;
}

const BlockRule& GetBlockRule(BlockId id)
{
    if (!g_built) InitBlockRules();
    return g_rules[static_cast<uint8_t>(id)];
}

float BreakSeconds(const BlockRule& rule, ItemId tool, bool exhausted)
{
    const ItemDef& def = Items::Get(tool);
    float speed = 0.6f; // bare hands / wrong tool
    if (tool != ITEM_NONE && rule.tool != ToolType::None && def.tool == rule.tool)
        speed = 2.0f + 0.75f * static_cast<float>(def.toolTier);
    else if (rule.tool == ToolType::None || rule.cls == BlockClass::Plant || rule.cls == BlockClass::Leaves)
        speed = 1.2f;
    if (exhausted) speed *= 0.5f;
    const float minTime = rule.cls == BlockClass::Plant ? 0.12f : 0.2f;
    return std::max(minTime, rule.hardness / speed);
}

bool CanMine(const BlockRule& rule, ItemId tool)
{
    if (!rule.breakable) return false;
    if (rule.minTier <= 0) return true;
    const ItemDef& def = Items::Get(tool);
    return tool != ITEM_NONE && def.tool == ToolType::Pickaxe && def.toolTier >= rule.minTier;
}
} // namespace Cozy
