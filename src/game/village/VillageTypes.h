#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "game/Items.h"
#include "world/Dimension.h"

// ---------------------------------------------------------------------------------------------
// Static, deterministic description of a villager: generated from (world seed, village id) by NpcGen.cpp, never
// saved (only progress is saved, by key). The look drives VillagerModel.cpp and the dialogue portrait.
// ---------------------------------------------------------------------------------------------
namespace village
{
enum class Personality : uint8_t
{
    Cheerful,
    Grumpy,
    Shy,
    Dreamy,
    Sporty,
    Scholarly,
    Count
};
const char* PersonalityName(Personality p);
Personality PersonalityFromName(const std::string& s);

enum class Outfit : uint8_t
{
    Kimono,     // cherry villages
    Parka,      // snow / taiga
    DesertWrap, // desert / savanna
    Beach,
    Jungle,
    Swamp,
    Meadow,
    Forest
};

enum class HairStyle : uint8_t
{
    Short,
    Bob,
    Long,
    Buns,
    Ponytail,
    Spiky,
    Braids,
    Count
};

enum class Hat : uint8_t
{
    None,
    Straw,
    Beanie,
    Hood,      // parka hood with a fur trim
    Earmuffs,
    Headwrap,
    SunHat,
    LeafCrown,
    FlowerCrown,
    RainHat,   // yellow sou'wester
    Beret,
    Mushroom,  // forest mushroom cap
    TopHat,    // the mayor
    Kanzashi,  // hairpin with dangling blossoms
    Explorer,  // pith helmet
    Bandana,
    Cap,
    ChefHat
};

enum LookExtras : uint16_t
{
    EX_NONE = 0,
    EX_GLASSES = 1 << 0,
    EX_APRON = 1 << 1,
    EX_SCARF = 1 << 2,
    EX_MUSTACHE = 1 << 3,
    EX_BOWTIE = 1 << 4,
    EX_FRECKLES = 1 << 5,
    EX_SASH = 1 << 6,     // the mayor's sash
    EX_SATCHEL = 1 << 7,
    EX_LEI = 1 << 8,      // flower necklace (beach)
    EX_CAPE = 1 << 9,     // cosy hooded cloak (forest)
    EX_DRESS = 1 << 10,   // skirt / dress instead of trousers
    EX_LEATHER = 1 << 11, // blacksmith's leather apron + gloves
    EX_BLUSH = 1 << 12
};

struct Look
{
    uint32_t skin = 0, hair = 0, eye = 0;
    uint32_t top = 0, top2 = 0;    // main garment, its accent (sash / trim / collar)
    uint32_t bottom = 0, shoes = 0;
    uint32_t hat = 0, hat2 = 0;    // hat colour + band / flower accent
    uint32_t umbrella = 0;          // canopy colour for rainy days
    Outfit outfit = Outfit::Meadow;
    HairStyle hairStyle = HairStyle::Short;
    Hat hatKind = Hat::None;
    uint16_t extras = EX_NONE;
    float scale = 1.0f; // overall height
    float width = 1.0f; // chubbiness
    bool brows = false; // grumpy eyebrows
    bool sleepyEyes = false;
};

struct Tastes
{
    std::vector<std::string> loves, likes, dislikes; // item keys
    int loveCat = -1, likeCat = -1, dislikeCat = -1; // ItemCategory or -1
};

// Gift reaction (GameEvent::id of GiftGiven).
enum class Reaction : int
{
    Dislike = -1,
    Neutral = 0,
    Like = 1,
    Love = 2
};

struct NpcProfile
{
    std::string key;        // "npc.<village>.<name>"
    std::string name;       // display name ("Mayor Tuck")
    std::string first;      // "Tuck"
    std::string role;       // "shop:general" ... "museum", "mayor", "villager"
    std::string workAnchor; // anchor the role works at ("shop:cafe", "museum", "taskboard", "" = none)
    Personality personality = Personality::Cheerful;
    uint32_t villageId = 0;
    std::string villageName;
    Region theme = Region::Plains;
    int home = -1;          // home:<n> / bed:<n> index (-1 = none)
    int birthSeason = 0, birthDay = 1;
    float wakeHour = 7.0f, bedHour = 22.0f;
    uint32_t seed = 0;
    Look look;
    Tastes tastes;
};

// Display title of a role ("General Store", "Blacksmith", "Museum Curator", "Mayor", "Villager").
const char* RoleTitle(const std::string& role);

// Fills `out` with the villagers of a village structure (deterministic for (seed, structure)).
void GenerateVillageNpcs(const StructureInfo& village, uint32_t worldSeed, std::vector<NpcProfile>& out);
// How the NPC feels about an item.
Reaction ReactionTo(const NpcProfile& p, ItemId item);

uint32_t Hash32(uint32_t a, uint32_t b = 0, uint32_t c = 0);
} // namespace village
