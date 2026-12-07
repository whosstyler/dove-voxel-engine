#pragma once
#include <cstdint>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

#include "game/Items.h"
#include "world/Dimension.h"

class SaveWriter;
class SaveReader;

// ---------------------------------------------------------------------------------------------
// Data-driven quest model shared by the daily task boards, NPC requests and the Heartstone story.
// A quest is a list of objectives (all at once, or one after the other when `sequential`) driven by
// GameEvents or polled state, plus a reward. Quests are plain data: they are saved field by field, so
// generated quests survive reloads even if the generator changes.
// ---------------------------------------------------------------------------------------------
namespace quest
{
enum class Obj : uint8_t
{
    CatchFish,   // FishCaught          key: item filter
    CatchBug,    // BugCaught           key: item filter
    Harvest,     // CropHarvested       key: item filter (counts e.count)
    Cook,        // ItemCooked          key: item filter
    Craft,       // ItemCrafted         key: item filter
    Mine,        // BlockBroken         key: block group ("ore", "log", "stone", "crystal", "block:<id>", "" = any)
    Forage,      // ForageCollected     key: item filter
    Collect,     // ItemGained          key: item filter
    Donate,      // ItemDonated         key: item filter
    Sell,        // ItemSold            key: item filter
    Gift,        // GiftGiven           key: npc filter (each NPC counts once)
    Talk,        // NpcTalked           key: npc filter (each NPC counts once)
    Discover,    // LandmarkDiscovered  (any new landmark)
    Visit,       // stand inside a structure       key: "type:<StructureType>"
    EnterDim,    // be in a dimension              key: "<Dimension>"
    ReachRegion, // be in a region                 key: "<Region>"
    Boss,        // BossDefeated        key: tag filter ("boss.caves")
    KillMob,     // MobKilled           key: tag filter
    Deliver,     // carry items, removed on hand-in   key: exact item key
    Befriend,    // AnimalBefriended    key: tag filter
    Hearts,      // friendship with an NPC (polled)   key: npc key, target = hearts
    Count
};

enum class Source : uint8_t
{
    Board, // village task board
    Npc,   // personal request of a villager (hand in by talking to them)
    Main   // the Heartstone story
};

// Ink doodles on board notes / the HUD tracker (QuestArt.cpp).
enum class Doodle : uint8_t
{
    Fish,
    Bug,
    Sprout,
    Pot,
    Hammer,
    Pickaxe,
    Axe,
    Parcel,
    Heart,
    Star,
    Paw,
    Sword,
    Leaf,
    Scroll,
    Compass,
    Gem,
    Count
};

struct Objective
{
    Obj kind = Obj::Collect;
    std::string key;   // filter, see the Obj comments
    std::string label; // "Catch 3 fish"
    int target = 1;
    int progress = 0;
    std::string seen;  // Talk / Gift: ';'-separated NPC keys already counted
    // Optional location hint (HUD arrow, world beacon).
    bool hasLoc = false;
    uint8_t locDim = 0;
    float lx = 0, ly = 0, lz = 0;
    std::string locName;

    bool Done() const { return progress >= target; }
    // Objectives the player finishes by handing something in (progress may go down again).
    bool IsHandIn() const { return kind == Obj::Deliver; }
};

struct Reward
{
    int coins = 0;
    std::vector<std::pair<std::string, int>> items; // item key, count
    std::string npc;    // friendship target
    int friendship = 0; // points (100 = one heart)
    std::string recipe; // recipe key (discovers "recipe.<key>")
    std::string flag;   // story flag name (discovers "flag.<name>")
    std::string lore;   // collections key "lore.<n>"

    std::string Describe() const; // "120 coins, Bread x2, a recipe"
};

struct Quest
{
    std::string id;      // unique: "b.<village>.<day>.<slot>", "r.<npc>.<day>", "m.<chapter>", "d.<n>"
    std::string title, desc;
    std::string giver;    // display name
    std::string giverKey; // npc key (requests hand in to them; board tasks get friendship)
    Source source = Source::Board;
    Doodle doodle = Doodle::Scroll;
    std::vector<Objective> objs;
    bool sequential = false; // only objs[stage] is active
    int stage = 0;
    bool needsReturn = false; // talk to the giver once the objectives are done
    uint32_t village = 0;
    int day = 0;     // day accepted (Calendar::TotalDays)
    int chapter = -1; // main story
    Reward reward;
    bool done = false;
    int dayDone = 0;

    bool HasHandIn() const;
    // All objectives done (Deliver ones count as done when progress reached the target).
    bool ObjectivesDone() const;
    // Objective the HUD should point at (current stage / first unfinished), null if none.
    const Objective* Focus() const;
    Objective* Focus() { return const_cast<Objective*>(static_cast<const Quest*>(this)->Focus()); }
    bool IsActive(size_t objIndex) const { return !sequential || static_cast<int>(objIndex) == stage; }
};

// ---- filters ----
// Item filter: "" any, "cat:<ItemCategory int>", "<prefix>*", or an exact key.
bool MatchItem(const std::string& filter, ItemId id);
// Tag filter: "" any, "<prefix>*", or exact.
bool MatchTag(const std::string& filter, const std::string& tag);
// Block group filter (Obj::Mine).
bool MatchBlock(const std::string& filter, BlockId b);

void WriteQuest(SaveWriter& w, const Quest& q);
bool ReadQuest(SaveReader& r, Quest& q);

// Small deterministic RNG (splitmix64) for the generators.
struct Rng
{
    uint64_t s = 0;
    explicit Rng(uint64_t seed) : s(seed) {}
    uint32_t Next()
    {
        s += 0x9E3779B97F4A7C15ull;
        uint64_t z = s;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return static_cast<uint32_t>((z ^ (z >> 31)) >> 32);
    }
    float F() { return static_cast<float>(Next() >> 8) / 16777216.0f; }
    int Range(int lo, int hi) { return hi <= lo ? lo : lo + static_cast<int>(Next() % static_cast<uint32_t>(hi - lo + 1)); }
    template <class T> const T& Pick(const std::vector<T>& v) { return v[Next() % v.size()]; }
    template <class T, size_t N> const T& Pick(const T (&a)[N]) { return a[Next() % N]; }
    template <class T> T Pick(std::initializer_list<T> l) { return *(l.begin() + Next() % l.size()); }
};
uint64_t HashMix(uint64_t a, uint64_t b);
uint64_t HashStr(const std::string& s);
} // namespace quest
