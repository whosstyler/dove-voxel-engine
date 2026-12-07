#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "game/GameState.h"
#include "game/Items.h"
#include "world/Dimension.h"

// ---------------------------------------------------------------------------------------------
// Shared vocabulary of the shop / museum feature (ShopSystem): shop kinds, a "session" (which shop, which
// keeper), stock generation and price rules. Pure data + functions, no UI.
// ---------------------------------------------------------------------------------------------
namespace Shops
{
enum class Kind : uint8_t
{
    General,
    Blacksmith,
    Tailor,
    Fishmonger,
    Cafe,
    Museum,
    Count
};

const char* KindAnchor(Kind k);  // "shop:general" ... "museum"
const char* KindTitle(Kind k);   // "General Store"
const char* KindKeeperTitle(Kind k); // "Shopkeeper", "Smith", "Curator" ...
uint32_t KindColor(Kind k);      // header accent (0xAABBGGRR)
bool KindFromRole(const std::string& role, Kind& out);
bool KindFromName(const std::string& name, Kind& out); // "general", "blacksmith" ... "museum"

// Which shop the player is dealing with.
struct Session
{
    Kind kind = Kind::General;
    uint32_t villageId = 0;
    std::string villageName = "Buttercup Vale";
    Region theme = Region::Meadow;
    std::string keeperKey;   // NPC key (empty without an NPC)
    std::string keeperName;
    int hearts = 0;          // friendship hearts with the keeper
    int startTab = 0;
};

struct StockEntry
{
    ItemId item = ITEM_NONE;
    int price = 0;      // what the player pays (discounts applied)
    int basePrice = 0;  // before special / friendship discounts
    int limit = -1;     // units per day (-1 unlimited)
    int left = -1;      // units left today (-1 unlimited)
    bool special = false;
    std::string StockKey(const Session& s) const;
};

uint32_t HashString(const std::string& s);
uint32_t HashMix(uint32_t a, uint32_t b);
float Rand01(uint32_t h);

// Shop price of an item (explicit ItemDef::buyPrice, else derived from sellPrice by category); 0 = never sold.
int BasePrice(const ItemDef& d);
// Rebuilds today's stock for the session (rotation seeded by village id + day, in-season items only).
// `sold(stockKey)` returns how many units of an entry were sold today.
void BuildStock(const Session& s, int totalDays, Season season, const std::function<int(const std::string&)>& sold,
                std::vector<StockEntry>& out);

// What the shop pays for one unit (>= 1), 0 if it does not buy it.
int SellPrice(Kind k, const ItemDef& d, int hearts);
bool Sellable(const ItemDef& d);

// Blacksmith tool upgrades: next tier of the same tool for ingots + coins.
struct Upgrade
{
    ItemId from = ITEM_NONE, to = ITEM_NONE, ingot = ITEM_NONE;
    int ingotCount = 0;
    int coins = 0;
};
bool FindUpgrade(ItemId tool, Upgrade& out);

// A line the keeper says: kind of line 0 greeting, 1 bought, 2 sold, 3 no money, 4 farewell/idle, 5 sold out / full bag.
std::string KeeperLine(Kind k, int line, uint32_t seed);

// Curator thank-you for a donated item.
std::string CuratorThanks(ItemCategory c, const std::string& itemName, uint32_t seed);

// Museum milestone rewards (donation counts).
struct Milestone
{
    int donations;
    int coins;
    const char* itemKey; // may be missing from the registry
    int itemCount;
    const char* title;
};
const std::vector<Milestone>& Milestones();

// Procedural icon painter for a museum "specimen" fallback etc. lives in ShopIcons.cpp.
void RegisterShopItems(); // drink.*, food.cafe_*, bait.* (+ demo specimens when VOXEL_MUSEUM_DEMO is set)
} // namespace Shops
