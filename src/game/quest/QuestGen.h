#pragma once
#include <string>
#include <vector>

#include "game/GameState.h"
#include "game/LifeSimApi.h"
#include "game/quest/QuestTypes.h"

// ---------------------------------------------------------------------------------------------
// Quest generators: the daily task boards (3 notes per village per day), villagers' personal requests and the
// chapters of the Heartstone story. Everything is deterministic from (seed, village / npc, day); the situation
// (biome, season, weather, which systems and items exist) only shapes what gets picked.
// ---------------------------------------------------------------------------------------------
namespace quest
{
struct BoardContext
{
    uint32_t seed = 0;
    uint32_t village = 0;
    std::string villageName;
    Region theme = Region::Plains;
    int day = 0;
    Season season = Season::Spring;
    int weather = 0; // WeatherKind
    bool hasMuseum = false, hasSmithy = false;
    bool combat = false, shops = false, wildlife = true;
    const Collections* collections = nullptr;
    std::vector<NpcInfo> npcs; // NPCs of this village (may be empty)
};

constexpr int BOARD_TASKS = 3;
// Today's three notes (ids "b.<village>.<day>.<slot>").
void GenerateBoard(const BoardContext& bc, std::vector<Quest>& out);
// A villager's personal request for today, if they have one (about one villager in four per day).
bool MakeRequest(uint32_t seed, const NpcInfo& npc, int day, Season season, const Collections* collections, Quest& out);

// ---- the Heartstone story ----
struct ChapterDef
{
    const char* title;
    StructureType landmark;
    int layerDim;          // Dimension to enter, -1 = none (prologue)
    bool caves;            // the layer is the Caves region of the Surface
    const char* layerName; // "caves", "crystal", ...
    const char* layerTitle;
    const char* bossTag;   // BossDefeated tag
    const char* bossName;
    const char* openFlag;  // story flag set on completion (without "flag.")
    const char* heartstone; // reward item key
    int coins;
    const char* summary;
    const char* pages[4];   // the mayor's words (null-terminated)
    const char* lore;       // journal page found at the landmark
    const char* returnPages[3]; // prologue only: what the mayor says when you come back (null-terminated)
};
int ChapterCount();
const ChapterDef& Chapter(int i);
Quest MakeChapterQuest(int chapter);
// Display name of a landmark type for hints ("a Shrine").
const char* LandmarkNoun(StructureType t);

// Item pools (built on first use from the registry).
const std::vector<ItemId>& ItemsOfCategory(ItemCategory c);
} // namespace quest
