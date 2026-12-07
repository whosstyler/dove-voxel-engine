// Stock rules and prices of the village shops. Items come from the Items registry by category / key prefix, so
// content registered by other systems appears on the shelves automatically.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "game/shops/ShopCommon.h"

namespace Shops
{
// ---------------------------------------------------------------------------------------------
// Kinds
// ---------------------------------------------------------------------------------------------
const char* KindAnchor(Kind k)
{
    static const char* n[] = {"shop:general", "shop:blacksmith", "shop:tailor", "shop:fishmonger", "shop:cafe", "museum"};
    return n[static_cast<int>(k)];
}
const char* KindTitle(Kind k)
{
    static const char* n[] = {"General Store", "Blacksmith", "Tailor & Home Goods", "Fishmonger", "Cafe", "Museum"};
    return n[static_cast<int>(k)];
}
const char* KindKeeperTitle(Kind k)
{
    static const char* n[] = {"Shopkeeper", "Smith", "Tailor", "Fishmonger", "Barista", "Curator"};
    return n[static_cast<int>(k)];
}
uint32_t KindColor(Kind k)
{
    static const uint32_t c[] = {0xFF5AB4E8u, 0xFF5A66B8u, 0xFFB46CD0u, 0xFFC8A04Au, 0xFF6E8CE0u, 0xFFD8C8A0u};
    return c[static_cast<int>(k)];
}
bool KindFromRole(const std::string& role, Kind& out)
{
    for (int i = 0; i < static_cast<int>(Kind::Count); ++i)
        if (role == KindAnchor(static_cast<Kind>(i)))
        {
            out = static_cast<Kind>(i);
            return true;
        }
    return false;
}
bool KindFromName(const std::string& name, Kind& out)
{
    static const char* n[] = {"general", "blacksmith", "tailor", "fishmonger", "cafe", "museum"};
    for (int i = 0; i < 6; ++i)
        if (name == n[i])
        {
            out = static_cast<Kind>(i);
            return true;
        }
    return false;
}

// ---------------------------------------------------------------------------------------------
// Hashing
// ---------------------------------------------------------------------------------------------
uint32_t HashString(const std::string& s)
{
    uint32_t h = 2166136261u;
    for (unsigned char c : s) h = (h ^ c) * 16777619u;
    return h;
}
uint32_t HashMix(uint32_t a, uint32_t b)
{
    uint32_t h = a * 0x9E3779B1u + b * 0x85EBCA6Bu + 0x7F4A7C15u;
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    h *= 0x297A2D39u;
    h ^= h >> 15;
    return h;
}
float Rand01(uint32_t h) { return static_cast<float>(h & 0xFFFFFFu) / 16777216.0f; }

std::string StockEntry::StockKey(const Session& s) const
{
    return std::to_string(s.villageId) + ":" + std::to_string(static_cast<int>(s.kind)) + ":" + Items::Get(item).key;
}

namespace
{
bool Starts(const std::string& s, const char* p) { return s.compare(0, std::strlen(p), p) == 0; }
bool InList(const std::string& key, std::initializer_list<const char*> l)
{
    for (const char* k : l)
        if (key == k) return true;
    return false;
}
} // namespace

// ---------------------------------------------------------------------------------------------
// Prices
// ---------------------------------------------------------------------------------------------
int BasePrice(const ItemDef& d)
{
    if (d.buyPrice > 0) return d.buyPrice;
    if (d.sellPrice <= 0 || d.rarity >= 3 || (d.flags & ITEMF_UNIQUE)) return 0;
    float mult = 0.0f;
    switch (d.category)
    {
    case ItemCategory::Tool:
    case ItemCategory::Weapon: mult = 3.0f; break;
    case ItemCategory::Seed: mult = 2.5f; break;
    case ItemCategory::Food:
    case ItemCategory::Ingredient: mult = 2.4f; break;
    case ItemCategory::Material: mult = 2.8f; break;
    case ItemCategory::Ore: mult = 2.6f; break;
    case ItemCategory::Furniture:
    case ItemCategory::Decor: mult = 2.6f; break;
    case ItemCategory::Misc: mult = 2.5f; break;
    default: return 0;
    }
    return std::max(2, static_cast<int>(static_cast<float>(d.sellPrice) * mult + 0.5f));
}

bool Sellable(const ItemDef& d) { return d.sellPrice > 0 && !(d.flags & ITEMF_UNIQUE); }

int SellPrice(Kind k, const ItemDef& d, int hearts)
{
    if (!Sellable(d)) return 0;
    float mult = 1.0f;
    switch (k)
    {
    case Kind::Fishmonger:
        if (d.category == ItemCategory::Fish) mult = 1.2f;
        else if (Starts(d.key, "bait.")) mult = 1.1f;
        break;
    case Kind::Blacksmith:
        if (d.category == ItemCategory::Ore || d.category == ItemCategory::Tool || d.category == ItemCategory::Weapon ||
            Starts(d.key, "ingot."))
            mult = 1.1f;
        break;
    case Kind::Tailor:
        if (d.category == ItemCategory::Furniture || d.category == ItemCategory::Decor ||
            InList(d.key, {"material.cloth", "material.string", "material.fibre", "material.feather"}))
            mult = 1.1f;
        break;
    case Kind::Cafe:
        if (d.category == ItemCategory::Food || d.category == ItemCategory::Ingredient) mult = 1.1f;
        break;
    case Kind::General:
        if (d.category == ItemCategory::Seed || d.category == ItemCategory::Crop || d.category == ItemCategory::Forage) mult = 1.1f;
        break;
    default: break;
    }
    mult += 0.01f * static_cast<float>(std::min(hearts, 10)); // friends get better rates
    return std::max(1, static_cast<int>(static_cast<float>(d.sellPrice) * mult + 0.5f));
}

// ---------------------------------------------------------------------------------------------
// Stock rules
// ---------------------------------------------------------------------------------------------
namespace
{
struct Rule
{
    bool ok = false;
    bool core = false; // always on the shelf (when in season)
    int limit = -1;    // units per day
};

bool ShopTool(ToolType t)
{
    return t == ToolType::Pickaxe || t == ToolType::Axe || t == ToolType::Shovel || t == ToolType::Hoe ||
           t == ToolType::WateringCan || t == ToolType::Sword || t == ToolType::Bow;
}

Rule RuleFor(Kind kind, const ItemDef& d)
{
    Rule r;
    const std::string& key = d.key;
    const bool explicitPrice = d.buyPrice > 0;
    switch (kind)
    {
    case Kind::General:
        if (d.category == ItemCategory::Seed || Starts(key, "seed.") || Starts(key, "sapling."))
            r = {true, true, -1};
        else if (d.category == ItemCategory::Food && !Starts(key, "food.cafe_") && !Starts(key, "drink.") &&
                 !Starts(key, "food.fish_snack") && d.rarity <= 1)
            r = InList(key, {"food.bread", "food.apple", "food.berries"}) ? Rule{true, true, -1} : Rule{true, false, 6};
        else if (d.category == ItemCategory::Ingredient)
            r = {true, false, 10};
        else if (InList(key, {"material.wood", "material.stone", "material.stick", "material.fibre"}))
            r = {true, true, -1};
        else if (InList(key, {"material.clay", "material.sap", "material.sapling", "material.string"}))
            r = {true, false, 20};
        else if (d.category == ItemCategory::Block && explicitPrice)
            r = {true, true, -1};
        else if (d.category == ItemCategory::Misc && explicitPrice && !Starts(key, "bait.") && !Starts(key, "drink."))
            r = {true, false, 4};
        break;
    case Kind::Blacksmith:
        if ((d.category == ItemCategory::Tool || d.category == ItemCategory::Weapon) && ShopTool(d.tool))
        {
            if (d.toolTier <= 1) r = {true, true, 1};
            else if (d.toolTier == 2 || explicitPrice) r = {true, false, 1};
        }
        else if (d.category == ItemCategory::Ore)
        {
            if (InList(key, {"ore.coal", "ore.copper", "ore.iron"})) r = {true, true, 30};
            else if (key == "ore.gold" || explicitPrice) r = {true, false, 6};
        }
        else if (Starts(key, "ingot."))
        {
            if (InList(key, {"ingot.copper", "ingot.iron"})) r = {true, true, 12};
            else if (key == "ingot.gold" || explicitPrice) r = {true, false, 5};
        }
        break;
    case Kind::Tailor:
        if (d.category == ItemCategory::Furniture || d.category == ItemCategory::Decor) r = {true, false, 2};
        else if (InList(key, {"material.cloth", "material.string", "material.fibre"})) r = {true, true, -1};
        else if (key == "material.feather") r = {true, false, 20};
        break;
    case Kind::Fishmonger:
        if (Starts(key, "bait."))
            r = {true, d.rarity == 0, d.rarity == 0 ? -1 : (d.rarity == 1 ? 12 : 3)};
        else if (d.tool == ToolType::FishingRod || d.tool == ToolType::BugNet)
        {
            if (d.toolTier <= 1) r = {true, true, 1};
            else if (d.toolTier == 2 || explicitPrice) r = {true, false, 1};
        }
        else if (key == "food.fish_snack")
            r = {true, true, -1};
        else if (key == "material.string")
            r = {true, true, -1};
        break;
    case Kind::Cafe:
        if (Starts(key, "drink.") || Starts(key, "food.cafe_"))
            r = d.rarity == 0 ? Rule{true, true, -1} : Rule{true, false, 8};
        else if (InList(key, {"food.herbal_tea", "food.bread", "food.fruit_salad", "food.berry_pie"}))
            r = {true, false, 6};
        break;
    default: break;
    }
    if (r.ok && BasePrice(d) <= 0) r.ok = false;
    return r;
}

int ShelfCap(Kind k)
{
    switch (k)
    {
    case Kind::General: return 20;
    case Kind::Blacksmith: return 16;
    case Kind::Tailor: return 16;
    case Kind::Fishmonger: return 14;
    default: return 14;
    }
}

float HeartDiscount(int hearts) { return hearts >= 8 ? 0.90f : (hearts >= 5 ? 0.95f : 1.0f); }
} // namespace

void BuildStock(const Session& s, int totalDays, Season season, const std::function<int(const std::string&)>& sold,
                std::vector<StockEntry>& out)
{
    out.clear();
    if (s.kind == Kind::Museum) return;
    struct Cand
    {
        ItemId id;
        Rule rule;
        uint32_t order;
    };
    std::vector<Cand> core, rotating;
    const uint32_t daySeed = HashMix(s.villageId * 31u + static_cast<uint32_t>(static_cast<int>(s.kind)), static_cast<uint32_t>(totalDays));
    for (int i = 1; i < Items::Count(); ++i)
    {
        const ItemId id = static_cast<ItemId>(i);
        const ItemDef& d = Items::Get(id);
        if (d.key.empty()) continue;
        if (d.seasons != 0 && !(d.seasons & SeasonBit(season))) continue;
        const Rule r = RuleFor(s.kind, d);
        if (!r.ok) continue;
        Cand c{id, r, HashMix(daySeed, HashString(d.key))};
        (r.core ? core : rotating).push_back(c);
    }
    std::sort(rotating.begin(), rotating.end(), [](const Cand& a, const Cand& b) { return a.order < b.order; });
    std::vector<Cand> chosen = core;
    const int cap = ShelfCap(s.kind);
    // Rotating goods: roughly 70% of the remaining shelf space each day, so the selection changes.
    int room = std::max(0, cap - static_cast<int>(core.size()));
    int take = std::min(static_cast<int>(rotating.size()), std::max(room, 4));
    for (int i = 0; i < take; ++i) chosen.push_back(rotating[static_cast<size_t>(i)]);

    // One discounted "special" a day (prefers a rotating item).
    int specialIdx = -1;
    if (!chosen.empty())
    {
        const uint32_t h = HashMix(daySeed, 0x5EC1A1u);
        if (!rotating.empty() && take > 0) specialIdx = static_cast<int>(core.size()) + static_cast<int>(h % static_cast<uint32_t>(take));
        else specialIdx = static_cast<int>(h % chosen.size());
    }

    const float heart = HeartDiscount(s.hearts);
    for (size_t i = 0; i < chosen.size(); ++i)
    {
        const Cand& c = chosen[i];
        const ItemDef& d = Items::Get(c.id);
        StockEntry e;
        e.item = c.id;
        e.basePrice = BasePrice(d);
        float p = static_cast<float>(e.basePrice) * heart;
        e.limit = c.rule.limit;
        if (static_cast<int>(i) == specialIdx)
        {
            e.special = true;
            p *= s.kind == Kind::Cafe ? 0.75f : 0.8f;
            if (e.limit < 0 || e.limit > 5) e.limit = 5;
        }
        e.price = std::max(1, static_cast<int>(p + 0.5f));
        e.left = e.limit < 0 ? -1 : std::max(0, e.limit - (sold ? sold(e.StockKey(s)) : 0));
        out.push_back(e);
    }
    std::stable_sort(out.begin(), out.end(), [](const StockEntry& a, const StockEntry& b) {
        const ItemDef& da = Items::Get(a.item);
        const ItemDef& db = Items::Get(b.item);
        if (a.special != b.special) return a.special;
        if (da.category != db.category) return da.category < db.category;
        return a.price < b.price;
    });
}

// ---------------------------------------------------------------------------------------------
// Tool upgrades
// ---------------------------------------------------------------------------------------------
bool FindUpgrade(ItemId tool, Upgrade& up)
{
    if (tool == ITEM_NONE) return false;
    const ItemDef& d = Items::Get(tool);
    if ((d.category != ItemCategory::Tool && d.category != ItemCategory::Weapon) || d.tool == ToolType::None) return false;
    ItemId best = ITEM_NONE;
    int bestTier = 99;
    for (int i = 1; i < Items::Count(); ++i)
    {
        const ItemDef& o = Items::Get(static_cast<ItemId>(i));
        if (o.tool == d.tool && o.category == d.category && o.toolTier > d.toolTier && o.toolTier < bestTier)
        {
            best = static_cast<ItemId>(i);
            bestTier = o.toolTier;
        }
    }
    if (best == ITEM_NONE) return false;
    static const char* ingots[] = {"", "ingot.copper", "ingot.iron", "ingot.gold", "gem.crystal", "ingot.magmite", "ingot.starlight"};
    const int t = std::min(std::max(bestTier, 1), 6);
    const ItemId ingot = Items::Find(ingots[t]);
    if (ingot == ITEM_NONE) return false;
    int n = 4;
    if (d.tool == ToolType::WateringCan || d.tool == ToolType::FishingRod || d.tool == ToolType::BugNet) n = 3;
    if (d.tool == ToolType::Sword || d.tool == ToolType::Bow) n = 5;
    if (t >= 4) n += 1;
    up.from = tool;
    up.to = best;
    up.ingot = ingot;
    up.ingotCount = n;
    up.coins = 50 * t * t;
    return true;
}

// ---------------------------------------------------------------------------------------------
// Lines
// ---------------------------------------------------------------------------------------------
std::string KeeperLine(Kind k, int line, uint32_t seed)
{
    static const char* greet[6][3] = {
        {"Welcome in! Fresh stock this morning.", "Looking for anything special today?", "Come in, come in - mind the cat!"},
        {"Mind the sparks! What can I forge for you?", "Good steel never goes out of style.", "Bring me ingots and I'll make magic."},
        {"Ah, a customer! Lovely to see you.", "Cosy home, cosy heart. Have a look around.", "Everything is stitched with love."},
        {"Fresh catch today! Smell that sea air.", "Nothing but the best from the water.", "Caught this morning, I swear!"},
        {"Welcome! Table for one? Or just a treat?", "The coffee is hot and the cake is fresh.", "Today's special is a real delight."},
        {"Welcome to the museum.", "Ah, a fellow lover of curiosities!", "Shh... the specimens are sleeping."}};
    static const char* bought[6][2] = {{"Thank you! Enjoy!", "A fine choice!"}, {"She'll serve you well.", "Quality work, that."},
                                       {"It'll look wonderful!", "Oh, that suits you."}, {"Fresh as can be!", "Tight lines to you!"},
                                       {"Enjoy every sip!", "Bon appetit!"}, {"Thank you!", "Wonderful."}};
    static const char* sold[6][2] = {{"Nice goods! Here you go.", "I'll find a spot for that."}, {"Good material. Fair price.", "Ha, solid work."},
                                     {"Such lovely things.", "I know just who'd want this."}, {"A beauty! Fair price.", "Look at the shine on that scale!"},
                                     {"Mmm, I can use that.", "Delicious. Here you go."}, {"Interesting...", "Thank you."}};
    static const char* nomoney[2] = {"Hmm, you're a few coins short.", "Come back when your pockets are heavier!"};
    static const char* idle[4] = {"Take your time.", "No rush at all.", "Anything catching your eye?", "Click an item to see its details."};
    static const char* full[2] = {"Your bag looks full!", "That one's sold out for today."};
    const uint32_t h = HashMix(seed, static_cast<uint32_t>(line) * 7919u);
    const int ki = static_cast<int>(k);
    switch (line)
    {
    case 0: return greet[ki][h % 3];
    case 1: return bought[ki][h % 2];
    case 2: return sold[ki][h % 2];
    case 3: return nomoney[h % 2];
    case 5: return full[h % 2];
    default: return idle[h % 4];
    }
}

std::string CuratorThanks(ItemCategory c, const std::string& itemName, uint32_t seed)
{
    static const char* fish[] = {"A magnificent specimen! The %s will swim in our tanks for all to admire.",
                                 "Splendid! Look at those scales - the %s goes straight into the aquarium."};
    static const char* bug[] = {"How delicate! The %s will be pinned in our best display case.",
                                "Marvellous! The %s is a fine addition to the insect hall."};
    static const char* relic[] = {"Remarkable... the %s must be centuries old. It deserves a pedestal and a spotlight!",
                                  "Oh my! The %s is a true treasure. Thank you!"};
    static const char* other[] = {"How it glitters! The %s will shine in our gallery.", "Wonderful! The %s is a lovely addition."};
    const char** table = other;
    switch (c)
    {
    case ItemCategory::Fish: table = fish; break;
    case ItemCategory::Bug: table = bug; break;
    case ItemCategory::Relic: table = relic; break;
    default: break;
    }
    char buf[256];
    std::snprintf(buf, sizeof(buf), table[HashMix(seed, 11u) % 2], itemName.c_str());
    return buf;
}

const std::vector<Milestone>& Milestones()
{
    static const std::vector<Milestone> m = {
        {10, 300, "food.fruit_salad", 3, "Museum Friend"},
        {25, 1000, "gem.crystal", 2, "Museum Patron"},
        {50, 3000, "ingot.gold", 5, "Grand Benefactor"},
    };
    return m;
}
} // namespace Shops
