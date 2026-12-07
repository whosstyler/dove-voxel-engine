// Daily task boards and villagers' personal requests. Deterministic from (seed, village / npc, day); the
// village's biome, the season and the weather only shape which notes get pinned up. Only items that are
// registered are ever asked for, so the boards adapt to whichever content systems are present.
#include <algorithm>
#include <string>
#include <vector>

#include "game/cozy/Recipes.h"
#include "game/quest/QuestGen.h"

namespace quest
{
// ---------------------------------------------------------------------------------------------
// Item pools
// ---------------------------------------------------------------------------------------------
const std::vector<ItemId>& ItemsOfCategory(ItemCategory c)
{
    static std::vector<ItemId> pools[static_cast<int>(ItemCategory::Count)];
    static int builtAt = -1;
    if (builtAt != Items::Count()) // rebuilt if more items were registered since
    {
        for (auto& p : pools) p.clear();
        for (int i = 1; i < Items::Count(); ++i)
        {
            const ItemDef& d = Items::Get(static_cast<ItemId>(i));
            if (d.flags & ITEMF_UNIQUE) continue;
            if (d.key.rfind("quest.", 0) == 0) continue;
            pools[static_cast<int>(d.category)].push_back(static_cast<ItemId>(i));
        }
        builtAt = Items::Count();
    }
    return pools[static_cast<int>(c) % static_cast<int>(ItemCategory::Count)];
}

namespace
{
std::vector<ItemId> InSeason(ItemCategory c, Season s)
{
    std::vector<ItemId> out;
    for (ItemId id : ItemsOfCategory(c))
    {
        const ItemDef& d = Items::Get(id);
        if (d.seasons == 0 || (d.seasons & SeasonBit(s))) out.push_back(id);
    }
    return out;
}

std::string Cat(ItemCategory c) { return "cat:" + std::to_string(static_cast<int>(c)); }
const std::string& NameOf(ItemId id) { return Items::Get(id).name; }
const std::string& KeyOf(ItemId id) { return Items::Get(id).key; }

std::string Plural(int n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

bool Coastal(Region r) { return r == Region::Beach || r == Region::Ocean || r == Region::River || r == Region::Lake; }
bool Snowy(Region r) { return r == Region::Snow || r == Region::SnowyPeaks || r == Region::Taiga; }
bool Wooded(Region r)
{
    return r == Region::Forest || r == Region::BirchForest || r == Region::AutumnForest || r == Region::CherryGrove ||
           r == Region::Taiga || r == Region::BambooJungle;
}
bool Warm(Region r)
{
    return r == Region::Desert || r == Region::Savanna || r == Region::Jungle || r == Region::BambooJungle;
}
bool Lush(Region r) { return r == Region::Swamp || r == Region::Jungle || r == Region::Meadow || r == Region::CherryGrove; }

// 0 Clear, 1 Rain, 2 Storm, 3 Cloudy, 4 Snow, 5 Fog, 6 Sandstorm (WeatherKind)
bool Rainy(int w) { return w == 1 || w == 2; }

// A recipe the player can make right now (station filter), or null.
const Recipe* PickRecipe(Rng& rng, const Collections* col, bool cooking)
{
    std::vector<const Recipe*> pool;
    for (const Recipe& r : Recipes::All())
    {
        const bool stove = r.station == "stove";
        if (stove != cooking) continue;
        if (!cooking && r.station == "furnace") continue;
        if (!Recipes::IsValid(r)) continue;
        if (!r.unlockedByDefault && (!col || !col->IsDiscovered("recipe." + r.key))) continue;
        if (Items::Get(Items::Find(r.output)).category == ItemCategory::Tool) continue; // tools are a one-off
        pool.push_back(&r);
    }
    if (pool.empty()) return nullptr;
    return pool[rng.Next() % pool.size()];
}

// Bonus reward items: something homely that exists.
void MaybeBonus(Rng& rng, Reward& rw, float chance)
{
    if (rng.F() >= chance) return;
    static const char* kBonus[] = {"food.bread",     "food.berry_pie", "food.herbal_tea", "food.baked_apple",
                                   "food.apple",     "material.cloth", "material.string", "gem.jade",
                                   "gem.moonstone",  "ingot.copper",   "food.fruit_salad", "material.feather"};
    for (int tries = 0; tries < 4; ++tries)
    {
        const char* k = rng.Pick(kBonus);
        if (Items::Find(k) != ITEM_NONE)
        {
            rw.items.emplace_back(k, k[0] == 'g' ? 1 : rng.Range(1, 2));
            return;
        }
    }
}

const char* kFallbackGivers[] = {"Old Bramble", "Pip the Postie", "Auntie Clove", "Fern",      "Mossy",
                                 "Juniper",     "Captain Gull",   "Hazel",        "Wren",      "Grandpa Oak",
                                 "Little Bea",  "Sorrel"};

struct Giver
{
    std::string name, key;
};
Giver PickGiver(Rng& rng, const BoardContext& bc)
{
    if (!bc.npcs.empty())
    {
        const NpcInfo& n = bc.npcs[rng.Next() % bc.npcs.size()];
        return {n.name, n.key};
    }
    return {rng.Pick(kFallbackGivers), {}};
}

// Opening words shaped by weather / season / place.
std::string Mood(Rng& rng, const BoardContext& bc)
{
    if (Rainy(bc.weather) && rng.F() < 0.6f) return rng.Pick({std::string("Rainy days are cosy days! "),
                                                                std::string("Since it's pouring anyway... "),
                                                                std::string("Puddles everywhere! ")});
    if (bc.weather == 4 && rng.F() < 0.6f) return rng.Pick({std::string("Brr, snow! "), std::string("Mittens on! ")});
    if (bc.weather == 5 && rng.F() < 0.5f) return "Foggy morning... ";
    switch (bc.season)
    {
    case Season::Spring: return rng.F() < 0.25f ? "Spring is here! " : "";
    case Season::Summer: return rng.F() < 0.25f ? "What a sunny day! " : "";
    case Season::Autumn: return rng.F() < 0.25f ? "The leaves are turning! " : "";
    default: return rng.F() < 0.25f ? "Cold out, isn't it? " : "";
    }
}

enum class T : uint8_t
{
    FishAny, FishOne, BugAny, BugOne, Harvest, Deliver, Cook, Craft, Ore, Logs, Stone, Forage, Donate, Gift,
    TalkRound, Befriend, Mobs, Sell, Hearts, Count
};

struct Pools
{
    std::vector<ItemId> fish, bugs, crops, forage, food, materials, ore;
};

float Weight(T t, const BoardContext& bc, const Pools& p)
{
    const Region r = bc.theme;
    const bool rain = Rainy(bc.weather);
    switch (t)
    {
    case T::FishAny: return p.fish.empty() ? 0.0f : (Coastal(r) ? 3.0f : 1.2f) * (rain ? 1.8f : 1.0f);
    case T::FishOne: return p.fish.empty() ? 0.0f : (Coastal(r) ? 2.0f : 0.6f) * (rain ? 1.5f : 1.0f);
    case T::BugAny:
        return p.bugs.empty() ? 0.0f
                              : (Wooded(r) || Lush(r) ? 2.0f : 1.0f) * (rain ? 0.5f : 1.0f) *
                                    (bc.season == Season::Summer ? 1.6f : bc.season == Season::Winter ? 0.4f : 1.0f);
    case T::BugOne: return p.bugs.empty() ? 0.0f : (rain ? 0.3f : 0.8f) * (bc.season == Season::Winter ? 0.3f : 1.0f);
    case T::Harvest: return p.crops.empty() ? 0.0f : (Warm(r) || Lush(r) ? 2.2f : 1.4f) * (bc.season == Season::Autumn ? 1.6f : 1.0f);
    case T::Deliver: return 1.6f;
    case T::Cook: return (Snowy(r) || bc.weather == 4 || bc.season == Season::Winter) ? 2.4f : 1.2f;
    case T::Craft: return 0.9f;
    case T::Ore: return (bc.hasSmithy ? 1.6f : 0.9f) * (Snowy(r) || r == Region::Mountains ? 1.6f : 1.0f);
    case T::Logs: return Wooded(r) ? 2.2f : 0.9f;
    case T::Stone: return r == Region::Mountains || r == Region::SnowyPeaks ? 1.4f : 0.5f;
    case T::Forage: return p.forage.empty() ? 0.0f : (Wooded(r) || Lush(r) ? 2.0f : 1.0f) * (rain ? 1.4f : 1.0f);
    case T::Donate: return bc.hasMuseum && !(p.fish.empty() && p.bugs.empty()) ? 0.8f : 0.0f;
    case T::Gift: return bc.npcs.size() >= 2 ? 1.0f : 0.0f;
    case T::TalkRound: return bc.npcs.size() >= 3 ? 1.1f : 0.0f;
    case T::Befriend: return bc.wildlife ? (r == Region::Meadow || r == Region::Plains ? 1.2f : 0.7f) : 0.0f;
    case T::Mobs: return bc.combat ? (rain || bc.weather == 5 ? 1.4f : 0.7f) : 0.0f;
    case T::Sell: return bc.shops ? 0.7f : 0.0f;
    case T::Hearts: return bc.npcs.empty() ? 0.0f : 0.4f;
    default: return 0.0f;
    }
}

Objective Obj1(Obj kind, std::string key, std::string label, int target)
{
    Objective o;
    o.kind = kind;
    o.key = std::move(key);
    o.label = std::move(label);
    o.target = std::max(1, target);
    return o;
}

// Fills the quest from a template; false if it can't be made after all.
bool Build(T t, Rng& rng, const BoardContext& bc, const Pools& p, Quest& q)
{
    const std::string mood = Mood(rng, bc);
    const std::string& vname = bc.villageName.empty() ? std::string("the village") : bc.villageName;
    auto& rw = q.reward;
    switch (t)
    {
    case T::FishAny:
    {
        const int n = rng.Range(2, 4);
        q.title = rng.Pick({std::string("Fish Fry Friday"), std::string("Something Fishy"), std::string("Dinner Bells")});
        q.desc = mood + "The pond's been bubbling all morning. Catch " + Plural(n, "fish", "fish") +
                 " for tonight's supper, any kind will do!";
        q.doodle = Doodle::Fish;
        q.objs.push_back(Obj1(Obj::CatchFish, Cat(ItemCategory::Fish), "Catch " + Plural(n, "fish", "fish"), n));
        rw.coins = 60 + 25 * n;
        return true;
    }
    case T::FishOne:
    {
        const ItemId f = rng.Pick(p.fish);
        q.title = "Wanted: " + NameOf(f);
        q.desc = mood + "I've heard the " + NameOf(f) + " are about. I'd love to see one with my own eyes!";
        q.doodle = Doodle::Fish;
        q.objs.push_back(Obj1(Obj::CatchFish, KeyOf(f), "Catch a " + NameOf(f), 1));
        rw.coins = 80 + Items::Get(f).sellPrice * 2;
        return true;
    }
    case T::BugAny:
    {
        const int n = rng.Range(2, 4);
        q.title = rng.Pick({std::string("Buzz Buzz!"), std::string("Little Critters"), std::string("Garden Guests")});
        q.desc = mood + "The children are making a bug book. Could you catch " + Plural(n, "bug", "bugs") + " for them?";
        q.doodle = Doodle::Bug;
        q.objs.push_back(Obj1(Obj::CatchBug, Cat(ItemCategory::Bug), "Catch " + Plural(n, "bug", "bugs"), n));
        rw.coins = 60 + 25 * n;
        return true;
    }
    case T::BugOne:
    {
        const ItemId b = rng.Pick(p.bugs);
        q.title = "Spotted: " + NameOf(b);
        q.desc = mood + "Someone saw a " + NameOf(b) + " near " + vname + ". Catch it before it flutters off!";
        q.doodle = Doodle::Bug;
        q.objs.push_back(Obj1(Obj::CatchBug, KeyOf(b), "Catch a " + NameOf(b), 1));
        rw.coins = 80 + Items::Get(b).sellPrice * 2;
        return true;
    }
    case T::Harvest:
    {
        const ItemId c = rng.Pick(p.crops);
        const int n = rng.Range(3, 8);
        q.title = rng.Pick({std::string("Harvest Helper"), std::string("Basket Day"), std::string("Green Thumbs")});
        q.desc = mood + "The market stall looks bare. Harvest " + std::to_string(n) + " " + NameOf(c) +
                 " from your farm and it'll be bursting again!";
        q.doodle = Doodle::Sprout;
        q.objs.push_back(Obj1(Obj::Harvest, KeyOf(c), "Harvest " + std::to_string(n) + " " + NameOf(c), n));
        rw.coins = 50 + Items::Get(c).sellPrice * n;
        return true;
    }
    case T::Deliver:
    {
        // Something portable that exists: favour the village's theme.
        std::vector<ItemId> pool;
        auto add = [&](const std::vector<ItemId>& v) { pool.insert(pool.end(), v.begin(), v.end()); };
        if (Coastal(bc.theme)) add(p.fish);
        if (Wooded(bc.theme) || Lush(bc.theme)) add(p.forage);
        add(p.crops);
        add(p.food);
        add(p.materials);
        if (pool.empty()) return false;
        const ItemId it = rng.Pick(pool);
        const ItemDef& d = Items::Get(it);
        const int n = d.sellPrice >= 60 ? 1 : d.sellPrice >= 20 ? rng.Range(1, 3) : rng.Range(3, 8);
        q.title = rng.Pick({std::string("Special Delivery"), std::string("A Little Favour"), std::string("Parcel Post")});
        q.desc = mood + "Could someone bring " + std::to_string(n) + " " + d.name + " to the board? Leave them here and " +
                 "I'll pay you back with interest!";
        q.doodle = Doodle::Parcel;
        Objective o = Obj1(Obj::Deliver, d.key, "Bring " + std::to_string(n) + " " + d.name, n);
        q.objs.push_back(o);
        rw.coins = 40 + static_cast<int>(static_cast<float>(d.sellPrice * n) * 1.6f);
        return true;
    }
    case T::Cook:
    {
        const Recipe* r = PickRecipe(rng, bc.collections, true);
        if (!r) return false;
        const ItemDef& d = Items::Get(Items::Find(r->output));
        q.title = rng.Pick({std::string("Something Warm"), std::string("Potluck Supper"), std::string("Kitchen Magic")});
        q.desc = mood + "Nothing beats a home-cooked " + d.name + ". Cook one up at a stove - the smell alone will " +
                 "cheer everyone up!";
        q.doodle = Doodle::Pot;
        q.objs.push_back(Obj1(Obj::Cook, d.key, "Cook " + d.name, 1));
        rw.coins = 70 + d.sellPrice;
        return true;
    }
    case T::Craft:
    {
        const Recipe* r = PickRecipe(rng, bc.collections, false);
        if (!r) return false;
        const ItemDef& d = Items::Get(Items::Find(r->output));
        q.title = rng.Pick({std::string("Handmade With Love"), std::string("Busy Hands"), std::string("Tinker Time")});
        q.desc = mood + "We could use a " + d.name + " around here. Could you craft one?";
        q.doodle = Doodle::Hammer;
        q.objs.push_back(Obj1(Obj::Craft, d.key, "Craft " + d.name, 1));
        rw.coins = 70 + d.sellPrice;
        return true;
    }
    case T::Ore:
    {
        const int n = rng.Range(4, 8);
        q.title = rng.Pick({std::string("Rocks and Riches"), std::string("Glitter in the Dark"), std::string("Ore Run")});
        q.desc = mood + (bc.hasSmithy ? "The smithy's forge is hungry. " : "The tool rack needs mending. ") + "Mine " +
                 std::to_string(n) + " ore veins down in the caves.";
        q.doodle = Doodle::Pickaxe;
        q.objs.push_back(Obj1(Obj::Mine, "ore", "Mine " + std::to_string(n) + " ore", n));
        rw.coins = 60 + 20 * n;
        return true;
    }
    case T::Logs:
    {
        const int n = rng.Range(6, 12);
        q.title = rng.Pick({std::string("Firewood for Winter"), std::string("Timber!"), std::string("Cosy Hearths")});
        q.desc = mood + "The woodpile by the well is running low. Chop " + std::to_string(n) + " logs, would you?";
        q.doodle = Doodle::Axe;
        q.objs.push_back(Obj1(Obj::Mine, "log", "Chop " + std::to_string(n) + " logs", n));
        rw.coins = 40 + 8 * n;
        return true;
    }
    case T::Stone:
    {
        const int n = rng.Range(16, 30);
        q.title = "Mending the Paths";
        q.desc = mood + "The garden paths are full of holes. We need about " + std::to_string(n) + " stones.";
        q.doodle = Doodle::Pickaxe;
        q.objs.push_back(Obj1(Obj::Mine, "stone", "Break " + std::to_string(n) + " stone", n));
        rw.coins = 40 + 3 * n;
        return true;
    }
    case T::Forage:
    {
        const int n = rng.Range(3, 6);
        q.title = rng.Pick({std::string("Forager's Stroll"), std::string("Hedgerow Treasures"), std::string("Wild Pickings")});
        q.desc = mood + "Take a walk and gather " + std::to_string(n) + " wild things - mushrooms, berries, flowers, " +
                 "whatever the hedges are offering today.";
        q.doodle = Doodle::Leaf;
        q.objs.push_back(Obj1(Obj::Forage, "", "Forage " + std::to_string(n) + " wild goods", n));
        rw.coins = 40 + 15 * n;
        return true;
    }
    case T::Donate:
    {
        q.title = "For the Museum";
        q.desc = mood + "The museum has an empty display case that looks so sad. Donate something new to fill it!";
        q.doodle = Doodle::Star;
        q.objs.push_back(Obj1(Obj::Donate, "", "Donate to the museum", 1));
        rw.coins = 120;
        return true;
    }
    case T::Gift:
    {
        const int n = rng.Range(2, 3);
        q.title = rng.Pick({std::string("Spread Some Joy"), std::string("Little Kindnesses")});
        q.desc = mood + "A small gift can turn someone's whole day around. Give gifts to " + std::to_string(n) +
                 " villagers!";
        q.doodle = Doodle::Heart;
        q.objs.push_back(Obj1(Obj::Gift, "", "Give gifts to " + std::to_string(n) + " villagers", n));
        rw.coins = 50 + 30 * n;
        return true;
    }
    case T::TalkRound:
    {
        q.title = rng.Pick({std::string("Morning Rounds"), std::string("Say Hello!"), std::string("Village Gossip")});
        q.desc = mood + "Have you met everyone in " + vname + " yet? Say hello to three neighbours today.";
        q.doodle = Doodle::Scroll;
        q.objs.push_back(Obj1(Obj::Talk, "", "Chat with 3 villagers", 3));
        rw.coins = 60;
        return true;
    }
    case T::Befriend:
    {
        q.title = rng.Pick({std::string("Furry Friends"), std::string("Paws and Feathers")});
        q.desc = mood + "The wild animals around " + vname + " are a bit shy. Win one of them over with a snack!";
        q.doodle = Doodle::Paw;
        q.objs.push_back(Obj1(Obj::Befriend, "", "Befriend a wild animal", 1));
        rw.coins = 90;
        return true;
    }
    case T::Mobs:
    {
        const int n = rng.Range(4, 8);
        q.title = rng.Pick({std::string("Night Watch"), std::string("Pest Control"), std::string("Keep Us Safe")});
        q.desc = mood + "Something's been rattling the fences at night. Chase off " + std::to_string(n) +
                 " monsters lurking nearby.";
        q.doodle = Doodle::Sword;
        q.objs.push_back(Obj1(Obj::KillMob, "", "Defeat " + std::to_string(n) + " monsters", n));
        rw.coins = 60 + 25 * n;
        return true;
    }
    case T::Sell:
    {
        const int n = rng.Range(3, 6);
        q.title = "Market Day";
        q.desc = mood + "The shopkeepers need stock! Sell " + std::to_string(n) + " things at any shop in " + vname + ".";
        q.doodle = Doodle::Star;
        q.objs.push_back(Obj1(Obj::Sell, "", "Sell " + std::to_string(n) + " items", n));
        rw.coins = 50 + 10 * n;
        return true;
    }
    case T::Hearts:
    {
        const NpcInfo& n = bc.npcs[rng.Next() % bc.npcs.size()];
        if (n.Hearts() >= 10) return false;
        const int target = n.Hearts() + 1;
        q.title = "Getting Closer";
        q.desc = mood + n.name + " seems a bit lonely lately. Spend time together until you're friends at " +
                 std::to_string(target) + (target == 1 ? " heart." : " hearts.");
        q.doodle = Doodle::Heart;
        Objective o = Obj1(Obj::Hearts, n.key, "Reach " + std::to_string(target) + " hearts with " + n.name, target);
        o.progress = n.Hearts();
        q.objs.push_back(o);
        q.giver = n.name;
        q.giverKey = n.key;
        rw.coins = 100;
        return true;
    }
    default: return false;
    }
}
} // namespace

void GenerateBoard(const BoardContext& bc, std::vector<Quest>& out)
{
    out.clear();
    Pools p;
    p.fish = InSeason(ItemCategory::Fish, bc.season);
    p.bugs = InSeason(ItemCategory::Bug, bc.season);
    p.crops = InSeason(ItemCategory::Crop, bc.season);
    p.forage = InSeason(ItemCategory::Forage, bc.season);
    p.food = ItemsOfCategory(ItemCategory::Food);
    for (ItemId id : ItemsOfCategory(ItemCategory::Material)) // plain materials only (no saplings etc.)
        if (Items::Get(id).sellPrice > 0) p.materials.push_back(id);
    p.ore = ItemsOfCategory(ItemCategory::Ore);

    Rng rng(HashMix(HashMix(bc.seed, bc.village), static_cast<uint64_t>(bc.day) * 7919u + 17u));
    float weights[static_cast<int>(T::Count)];
    for (int i = 0; i < static_cast<int>(T::Count); ++i) weights[i] = Weight(static_cast<T>(i), bc, p);

    for (int slot = 0; slot < BOARD_TASKS; ++slot)
    {
        for (int attempt = 0; attempt < 8; ++attempt)
        {
            float total = 0.0f;
            for (float w : weights) total += w;
            if (total <= 0.0f) return;
            float pick = rng.F() * total;
            int ti = 0;
            for (; ti < static_cast<int>(T::Count) - 1; ++ti)
            {
                if (pick < weights[ti]) break;
                pick -= weights[ti];
            }
            weights[ti] = 0.0f; // without replacement: three different kinds of task
            Quest q;
            const Giver g = PickGiver(rng, bc);
            q.giver = g.name;
            q.giverKey = g.key;
            if (!Build(static_cast<T>(ti), rng, bc, p, q)) continue;
            q.id = "b." + std::to_string(bc.village) + "." + std::to_string(bc.day) + "." + std::to_string(slot);
            q.source = Source::Board;
            q.village = bc.village;
            q.day = bc.day;
            if (!q.giverKey.empty())
            {
                q.reward.npc = q.giverKey;
                q.reward.friendship = 30;
            }
            MaybeBonus(rng, q.reward, 0.35f);
            out.push_back(std::move(q));
            break;
        }
    }
}

// ---------------------------------------------------------------------------------------------
// Personal requests
// ---------------------------------------------------------------------------------------------
namespace
{
std::string Opening(const std::string& personality)
{
    if (personality == "cheerful") return "Ooh, perfect timing! ";
    if (personality == "grumpy") return "Hmph. Since you're here... ";
    if (personality == "shy") return "Um... if it's not too much trouble... ";
    if (personality == "dreamy") return "I had the loveliest dream last night... and it gave me an idea. ";
    if (personality == "sporty") return "Hey hey! Quick favour! ";
    if (personality == "scholarly") return "Ah, just the person. For my research, ";
    return "Oh, hello! ";
}

ItemId PickFrom(Rng& rng, std::initializer_list<const std::vector<ItemId>*> pools)
{
    std::vector<ItemId> all;
    for (const auto* p : pools) all.insert(all.end(), p->begin(), p->end());
    if (all.empty()) return ITEM_NONE;
    return all[rng.Next() % all.size()];
}

// A locked recipe the player hasn't learnt (a lovely reward), or "".
std::string LockedRecipe(Rng& rng, const Collections* col)
{
    std::vector<const Recipe*> pool;
    for (const Recipe& r : Recipes::All())
        if (!r.unlockedByDefault && Recipes::IsValid(r) && (!col || !col->IsDiscovered("recipe." + r.key))) pool.push_back(&r);
    if (pool.empty()) return {};
    return pool[rng.Next() % pool.size()]->key;
}
} // namespace

bool MakeRequest(uint32_t seed, const NpcInfo& npc, int day, Season season, const Collections* collections, Quest& out)
{
    if (npc.role == "mayor") return false; // the mayor has the Heartstones on their mind
    Rng rng(HashMix(HashMix(seed, HashStr(npc.key)), static_cast<uint64_t>(day) * 104729u + 3u));
    if (rng.F() > 0.25f) return false;

    const std::vector<ItemId> fish = InSeason(ItemCategory::Fish, season);
    const std::vector<ItemId> bugs = InSeason(ItemCategory::Bug, season);
    const std::vector<ItemId> crops = InSeason(ItemCategory::Crop, season);
    const std::vector<ItemId> forage = InSeason(ItemCategory::Forage, season);
    const std::vector<ItemId>& food = ItemsOfCategory(ItemCategory::Food);
    const std::vector<ItemId>& ore = ItemsOfCategory(ItemCategory::Ore);
    const std::vector<ItemId>& gems = ItemsOfCategory(ItemCategory::Gem);
    std::vector<ItemId> cloth;
    for (const char* k : {"material.cloth", "material.fibre", "material.string", "material.feather"})
        if (ItemId id = Items::Find(k)) cloth.push_back(id);
    std::vector<ItemId> materials;
    for (ItemId id : ItemsOfCategory(ItemCategory::Material))
        if (Items::Get(id).sellPrice > 0) materials.push_back(id);

    Quest q;
    q.giver = npc.name;
    q.giverKey = npc.key;
    q.source = Source::Npc;
    q.village = npc.villageId;
    q.day = day;
    q.needsReturn = true;
    q.title = npc.name + "'s Request";
    q.reward.npc = npc.key;
    q.reward.friendship = 80;
    const std::string hello = Opening(npc.personality);

    auto deliver = [&](ItemId it, int n, const std::string& why, Doodle dd) {
        const ItemDef& d = Items::Get(it);
        q.desc = hello + "Could you bring me " + (n == 1 ? "a " + d.name : std::to_string(n) + " " + d.name) + "? " + why;
        q.doodle = dd;
        Objective o;
        o.kind = Obj::Deliver;
        o.key = d.key;
        o.target = n;
        o.label = "Bring " + std::to_string(n) + " " + d.name + " to " + npc.name;
        q.objs.push_back(o);
        q.reward.coins = 50 + static_cast<int>(static_cast<float>(d.sellPrice * n) * 1.8f);
    };

    const std::string& role = npc.role;
    if (role == "shop:fishmonger")
    {
        if (ItemId f = PickFrom(rng, {&fish}))
            deliver(f, 1, "A customer's been asking all week and my ice box is empty!", Doodle::Fish);
        else
            return false;
    }
    else if (role == "shop:cafe")
    {
        if (ItemId f = PickFrom(rng, {&crops, &food}))
            deliver(f, Items::Get(f).sellPrice >= 40 ? 1 : rng.Range(2, 4), "It's for today's special!", Doodle::Pot);
        else
            return false;
    }
    else if (role == "shop:blacksmith")
    {
        if (ItemId f = PickFrom(rng, {&ore}))
            deliver(f, rng.Range(3, 6), "The forge is roaring and I've nothing to feed it.", Doodle::Hammer);
        else
            return false;
    }
    else if (role == "shop:tailor")
    {
        if (ItemId f = PickFrom(rng, {&cloth}))
            deliver(f, rng.Range(2, 5), "I'm stitching a quilt for the festival!", Doodle::Scroll);
        else
            return false;
    }
    else if (role == "museum")
    {
        if (!bugs.empty())
        {
            const ItemId b = bugs[rng.Next() % bugs.size()];
            const ItemDef& d = Items::Get(b);
            q.desc = hello + "I'd love to sketch a live " + d.name + " for the museum journal. Catch one and come " +
                     "tell me all about it?";
            q.doodle = Doodle::Bug;
            Objective o;
            o.kind = Obj::CatchBug;
            o.key = d.key;
            o.label = "Catch a " + d.name;
            q.objs.push_back(o);
            q.reward.coins = 90 + d.sellPrice;
        }
        else if (ItemId g = PickFrom(rng, {&gems}))
            deliver(g, 1, "It would make a splendid centrepiece.", Doodle::Gem);
        else
            return false;
    }
    else
    {
        ItemId f = PickFrom(rng, {&forage, &crops, &fish, &food});
        if (f == ITEM_NONE) f = PickFrom(rng, {&materials});
        if (f == ITEM_NONE) return false;
        const ItemDef& d = Items::Get(f);
        deliver(f, d.sellPrice >= 40 ? 1 : rng.Range(1, 3),
                rng.Pick({std::string("I've been craving one all week."), std::string("It's for a surprise!"),
                          std::string("Don't ask why. It's a secret.")}),
                Doodle::Parcel);
    }

    if (rng.F() < 0.3f) q.reward.recipe = LockedRecipe(rng, collections);
    else
        MaybeBonus(rng, q.reward, 0.4f);
    q.id = "r." + npc.key + "." + std::to_string(day);
    out = std::move(q);
    return true;
}
} // namespace quest
