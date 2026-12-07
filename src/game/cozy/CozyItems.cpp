#include "game/cozy/CozyItems.h"

#include <string>

namespace Cozy
{
const ToolMaterialInfo kToolMaterials[TOOL_MATERIALS] = {{"basic", "Stone", 0},    {"copper", "Copper", 1},
                                                         {"iron", "Iron", 2},      {"gold", "Gold", 3},
                                                         {"crystal", "Crystal", 4}, {"magmite", "Magmite", 5},
                                                         {"starlight", "Starlight", 6}};

int WateringCapacity(int tier)
{
    static const int cap[] = {12, 20, 30, 45, 60, 60, 60};
    return cap[tier < 0 ? 0 : (tier > 6 ? 6 : tier)];
}

const char* TierName(int tier)
{
    if (tier <= 0) return "stone";
    return kToolMaterials[tier > 6 ? 6 : tier].key;
}

namespace
{
ItemId Reg(const std::string& key, const std::string& name, const std::string& desc, ItemCategory cat, IconFn icon,
           int sell, int stack = 99, uint32_t flags = ITEMF_GIFTABLE, int rarity = 0)
{
    if (Items::Find(key) != ITEM_NONE) return Items::Find(key);
    ItemDef d;
    d.key = key;
    d.name = name;
    d.description = desc;
    d.category = cat;
    d.paintIcon = icon;
    d.sellPrice = sell;
    d.maxStack = stack;
    d.flags = flags;
    d.rarity = static_cast<uint8_t>(rarity);
    return Items::Register(d);
}

void RegisterTool(ToolKind kind, ToolType type, const char* typeKey, const char* label, int mat)
{
    const ToolMaterialInfo& mi = kToolMaterials[mat];
    const bool weapon = type == ToolType::Sword || type == ToolType::Bow;
    const std::string key = std::string(weapon ? "weapon." : "tool.") + typeKey + "." + mi.key;
    if (Items::Find(key) != ITEM_NONE) return;
    std::string adj = mi.name;
    if (mat == 0)
    {
        if (type == ToolType::WateringCan) adj = "Tin";
        else if (type == ToolType::FishingRod || type == ToolType::Sword || type == ToolType::Bow) adj = "Wooden";
        else if (type == ToolType::BugNet) adj = "Simple";
    }
    ItemDef d;
    d.key = key;
    d.name = adj + " " + label;
    d.category = weapon ? ItemCategory::Weapon : ItemCategory::Tool;
    d.maxStack = 1;
    d.tool = type;
    d.toolTier = mat;
    d.paintIcon = ToolIcon(kind, mat);
    d.sellPrice = 20 + mat * mat * 30;
    d.rarity = static_cast<uint8_t>(mat <= 1 ? 0 : (mat <= 3 ? 1 : mat - 2));
    d.flags = ITEMF_NONE | (mat >= 4 ? ITEMF_GLOWS : 0u) | (type == ToolType::Bow ? ITEMF_TWO_HANDED : 0u);
    d.useCooldown = type == ToolType::Sword ? 0.4f : 0.45f - 0.03f * static_cast<float>(mat);
    switch (type)
    {
    case ToolType::Pickaxe:
        d.description = mat == 0 ? "Breaks stone, coal and copper. Hold the left button." : "Mines ores up to its tier faster.";
        d.energy = 0.35f;
        d.damage = 2.0f + mat;
        break;
    case ToolType::Axe:
        d.description = "Chops wood. A whole tree comes down with one felling.";
        d.energy = 0.5f;
        d.damage = 2.5f + mat;
        break;
    case ToolType::Shovel:
        d.description = "Digs dirt, sand, gravel and snow quickly.";
        d.energy = 0.2f;
        d.damage = 1.5f + mat;
        break;
    case ToolType::Hoe:
        d.description = "Right-click grass or dirt to till farmland.";
        d.energy = 1.0f;
        d.damage = 1.0f + mat * 0.5f;
        break;
    case ToolType::WateringCan:
        d.description = "Right-click farmland to water it, right-click water to refill.";
        d.energy = 0.3f;
        break;
    case ToolType::FishingRod:
        d.description = "Cast it into the water and wait for a bite.";
        d.energy = 0.0f;
        break;
    case ToolType::BugNet:
        d.description = "Swing at butterflies and beetles.";
        d.energy = 0.3f;
        break;
    case ToolType::Sword:
        d.description = "A cozy blade: for bonking slimes and clearing brambles.";
        d.damage = 4.0f + 2.5f * static_cast<float>(mat);
        d.energy = 0.0f;
        break;
    case ToolType::Bow:
        d.description = "Hold to draw, release to shoot.";
        d.damage = 3.0f + 2.0f * static_cast<float>(mat);
        d.useCooldown = 0.6f;
        break;
    default: break;
    }
    Items::Register(d);
}
} // namespace

void RegisterItems()
{
    struct Kind
    {
        ToolKind kind;
        ToolType type;
        const char* key;
        const char* label;
        int tiers;
    };
    static const Kind kinds[] = {
        {ToolKind::Pickaxe, ToolType::Pickaxe, "pickaxe", "Pickaxe", 7},
        {ToolKind::Axe, ToolType::Axe, "axe", "Axe", 7},
        {ToolKind::Shovel, ToolType::Shovel, "shovel", "Shovel", 7},
        {ToolKind::Hoe, ToolType::Hoe, "hoe", "Hoe", 7},
        {ToolKind::WateringCan, ToolType::WateringCan, "wateringcan", "Watering Can", 4},
        {ToolKind::FishingRod, ToolType::FishingRod, "fishingrod", "Fishing Rod", 3},
        {ToolKind::BugNet, ToolType::BugNet, "bugnet", "Bug Net", 3},
        {ToolKind::Sword, ToolType::Sword, "sword", "Sword", 7},
        {ToolKind::Bow, ToolType::Bow, "bow", "Bow", 5},
    };
    static const int bowMats[] = {0, 2, 3, 4, 6};
    for (const Kind& k : kinds)
        for (int t = 0; t < k.tiers; ++t)
            RegisterTool(k.kind, k.type, k.key, k.label, k.kind == ToolKind::Bow ? bowMats[t] : t);

    const uint32_t gem = ITEMF_GIFTABLE | ITEMF_DONATABLE;
    // ---- ores, gems, ingots ----
    Reg("ore.coal", "Coal", "Fuel for furnaces and stoves.", ItemCategory::Ore, MiscIconFn(MiscIcon::OreCoal), 4);
    Reg("ore.copper", "Copper Ore", "Smelt it into copper ingots.", ItemCategory::Ore, MiscIconFn(MiscIcon::OreCopper), 8);
    Reg("ore.iron", "Iron Ore", "Smelt it into iron ingots.", ItemCategory::Ore, MiscIconFn(MiscIcon::OreIron), 14);
    Reg("ore.gold", "Gold Ore", "Glitters in the dark.", ItemCategory::Ore, MiscIconFn(MiscIcon::OreGold), 30, 99, ITEMF_GIFTABLE, 1);
    Reg("ore.magmite", "Magmite Ore", "Still warm from the magma depths.", ItemCategory::Ore,
        MiscIconFn(MiscIcon::OreMagmite), 90, 99, ITEMF_GIFTABLE | ITEMF_GLOWS, 3);
    Reg("ore.starlight", "Starlight Ore", "A fallen star, half-buried.", ItemCategory::Ore,
        MiscIconFn(MiscIcon::OreStarlight), 160, 99, ITEMF_GIFTABLE | ITEMF_GLOWS, 4);
    Reg("gem.crystal", "Crystal Shard", "Hums softly when you hold it.", ItemCategory::Gem, MiscIconFn(MiscIcon::GemCrystal), 60, 99,
        gem | ITEMF_GLOWS, 2);
    Reg("gem.moonstone", "Moonstone", "Pale light, like the moon on water.", ItemCategory::Gem,
        MiscIconFn(MiscIcon::GemMoonstone), 75, 99, gem | ITEMF_GLOWS, 2);
    Reg("gem.jade", "Jade", "Smooth and green, from the lost jungle.", ItemCategory::Gem, MiscIconFn(MiscIcon::GemJade), 70, 99, gem, 2);
    Reg("gem.skyglass", "Skyglass", "A piece of cloud turned to glass.", ItemCategory::Gem, MiscIconFn(MiscIcon::GemSkyglass), 55, 99,
        gem | ITEMF_GLOWS, 2);
    Reg("ingot.copper", "Copper Ingot", "Warm orange metal.", ItemCategory::Material, MiscIconFn(MiscIcon::IngotCopper), 20);
    Reg("ingot.iron", "Iron Ingot", "Strong and dependable.", ItemCategory::Material, MiscIconFn(MiscIcon::IngotIron), 36);
    Reg("ingot.gold", "Gold Ingot", "Soft, shiny and valuable.", ItemCategory::Material, MiscIconFn(MiscIcon::IngotGold), 80, 99,
        ITEMF_GIFTABLE, 1);
    Reg("ingot.magmite", "Magmite Ingot", "Glows like a banked fire.", ItemCategory::Material, MiscIconFn(MiscIcon::IngotMagmite), 220,
        99, ITEMF_GIFTABLE | ITEMF_GLOWS, 3);
    Reg("ingot.starlight", "Starlight Ingot", "Shimmers with tiny stars.", ItemCategory::Material,
        MiscIconFn(MiscIcon::IngotStarlight), 400, 99, ITEMF_GIFTABLE | ITEMF_GLOWS, 4);

    // ---- raw materials ----
    Reg("material.wood", "Wood", "A good piece of timber.", ItemCategory::Material, MiscIconFn(MiscIcon::Wood), 2);
    Reg("material.stick", "Stick", "Handy for handles.", ItemCategory::Material, MiscIconFn(MiscIcon::Stick), 1);
    Reg("material.stone", "Stone", "A plain grey rock.", ItemCategory::Material, MiscIconFn(MiscIcon::Stone), 1);
    Reg("material.fibre", "Plant Fibre", "Stringy and soft.", ItemCategory::Material, MiscIconFn(MiscIcon::Fibre), 1);
    Reg("material.clay", "Clay", "Cool and squishy.", ItemCategory::Material, MiscIconFn(MiscIcon::Clay), 3);
    Reg("material.sap", "Tree Sap", "Sticky amber goo.", ItemCategory::Material, MiscIconFn(MiscIcon::Sap), 5);
    Reg("material.cloth", "Cloth", "A soft woven square.", ItemCategory::Material, MiscIconFn(MiscIcon::Cloth), 12);
    Reg("material.string", "String", "Twisted fibre.", ItemCategory::Material, MiscIconFn(MiscIcon::String), 3);
    Reg("material.feather", "Feather", "Light as a breeze.", ItemCategory::Material, MiscIconFn(MiscIcon::Feather), 4);
    Reg("material.sapling", "Sapling", "A tiny tree, waiting for a home.", ItemCategory::Material, MiscIconFn(MiscIcon::Sapling), 6);

    // ---- foods ----
    struct Food
    {
        const char* key;
        const char* name;
        const char* desc;
        MiscIcon icon;
        float energy, health;
        int sell;
    };
    static const Food foods[] = {
        {"food.berries", "Wild Berries", "Sweet and a little tart.", MiscIcon::Berries, 6.0f, 2.0f, 6},
        {"food.apple", "Apple", "Crisp and juicy.", MiscIcon::Apple, 12.0f, 4.0f, 10},
        {"food.bread", "Bread", "A warm, filling loaf.", MiscIcon::Bread, 28.0f, 6.0f, 18},
        {"food.baked_apple", "Baked Apple", "Soft and sticky with sap.", MiscIcon::BakedApple, 24.0f, 10.0f, 30},
        {"food.herbal_tea", "Herbal Tea", "Daisies and cornflowers. Very calming.", MiscIcon::Tea, 12.0f, 16.0f, 26},
        {"food.fruit_salad", "Fruit Salad", "A bowl of sunshine.", MiscIcon::FruitSalad, 26.0f, 12.0f, 34},
        {"food.mushroom_soup", "Mushroom Soup", "Earthy and comforting.", MiscIcon::Soup, 36.0f, 16.0f, 40},
        {"food.forager_stew", "Forager's Stew", "Everything the forest gave you.", MiscIcon::Stew, 50.0f, 22.0f, 64},
        {"food.berry_pie", "Berry Pie", "The cosiest thing in the world.", MiscIcon::Pie, 60.0f, 28.0f, 90},
    };
    for (const Food& f : foods)
    {
        if (Items::Find(f.key) != ITEM_NONE) continue; // another system's version wins
        ItemDef d;
        d.key = f.key;
        d.name = f.name;
        d.description = f.desc;
        d.category = ItemCategory::Food;
        d.paintIcon = MiscIconFn(f.icon);
        d.sellPrice = f.sell;
        d.energy = f.energy;
        d.health = f.health;
        d.rarity = f.sell > 60 ? 1 : 0;
        d.flags = ITEMF_GIFTABLE | ITEMF_EDIBLE;
        Items::Register(d);
    }
}
} // namespace Cozy
