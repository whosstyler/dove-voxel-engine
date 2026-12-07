#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "core/MathTypes.h"
#include "world/Dimension.h"

struct GameContext;

// ---------------------------------------------------------------------------------------------
// Contracts between the life-sim systems (villages / NPCs, shops & museum, quests, home, farming, catching).
// Systems find each other by name: ctx.System<INpcDirectory>("VillageSystem") etc. (null if absent).
//
// Item key namespaces (register only your own; check Items::Find first for keys another system may own):
//   VillageSystem: letter.*          ShopSystem: drink.*, food.cafe_*, bait.*      QuestSystem: quest.*
//   HomeSystem: furniture.*, decor.*  FarmingSystem: seed.*, crop.*, forage.*, relic.*, sapling.*
//   CatchingSystem: fish.*, bug.*    (CozyCore already owns tool.*, weapon.*, ore.*, ingot.*, material.*, food.*)
// Story / unlock flags live in Collections::discovered as "flag.<name>" (e.g. "flag.rift_caves_open").
// ---------------------------------------------------------------------------------------------

// ---- NPCs (implemented by the system named "VillageSystem") ----
struct NpcInfo
{
    std::string key;          // stable, e.g. "npc.buttercup.mayor_tuck"
    std::string name;         // "Mayor Tuck"
    std::string role;         // anchor role of their workplace: "shop:general", "shop:blacksmith", "shop:tailor",
                              // "shop:fishmonger", "shop:cafe", "museum", "mayor", "villager"
    std::string personality;  // "cheerful", "grumpy", "shy", "dreamy", "sporty", "scholarly", ...
    uint32_t villageId = 0;   // StructureInfo::id of their village
    std::string villageName;
    Region theme = Region::Plains;
    Vec3 pos;                 // current feet position (valid when present)
    bool present = false;     // spawned in the loaded world right now
    int friendship = 0;       // points, 0..1000 (100 per heart)
    int Hearts() const { return friendship / 100; }
};

class INpcDirectory
{
public:
    virtual ~INpcDirectory() = default;
    // Every NPC of every village known so far (generated villages register their NPCs when first found).
    virtual void GetNpcs(std::vector<NpcInfo>& out) const = 0;
    virtual bool GetNpc(const std::string& key, NpcInfo& out) const = 0;
    // Adds (or removes, if negative) friendship points; shows a heart toast on a new heart.
    virtual void AddFriendship(GameContext& ctx, const std::string& key, int points) = 0;
    // The village whose bounds contain the point, 0 if none.
    virtual uint32_t VillageAt(const Vec3& p) const = 0;
};

// ---- Extra choices when talking to an NPC ----
// When the player talks to an NPC, VillageSystem asks each system listed in NPC_TALK_PROVIDERS (FindSystem +
// dynamic_cast) for options and appends their labels as dialogue choices ("Shop", "Donate", "About your
// request...", "Upgrade my house"). onPick runs after the dialogue closed (it may open its own screen).
struct NpcTalkOption
{
    std::string label;
    std::function<void(GameContext&)> onPick;
    int priority = 0; // higher first
};

class INpcTalkProvider
{
public:
    virtual ~INpcTalkProvider() = default;
    virtual void GetTalkOptions(GameContext& ctx, const NpcInfo& npc, std::vector<NpcTalkOption>& out) = 0;
    // Optional line the NPC says first instead of small talk (quest hand-in, story beat). Return false for none.
    virtual bool GetTalkOverride(GameContext& ctx, const NpcInfo& npc, std::vector<std::string>& pages)
    {
        (void)ctx, (void)npc, (void)pages;
        return false;
    }
};

inline constexpr const char* NPC_TALK_PROVIDERS[] = {"ShopSystem", "QuestSystem", "HomeSystem", "FarmingSystem",
                                                     "CatchingSystem", "CombatSystem", "DungeonSystem"};

// ---- Home (implemented by "HomeSystem") ----
class IHome
{
public:
    virtual ~IHome() = default;
    virtual int HomeLevel() const = 0; // 0 = starter cottage
    // Number of placed furniture pieces (quests: "decorate your home").
    virtual int FurnitureCount() const = 0;
};
