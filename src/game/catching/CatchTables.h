#pragma once
// Data tables of the catching module: every fish and bug (habitat, season, time of day, weather, size, price, art
// parameters for the procedural icons and the box models).
#include <cstdint>

#include "game/Items.h"
#include "world/Dimension.h"

namespace Catch
{
constexpr uint32_t Rgb(uint32_t rrggbb, uint32_t a = 255)
{
    return (a << 24) | ((rrggbb & 0xFFu) << 16) | (rrggbb & 0xFF00u) | ((rrggbb >> 16) & 0xFFu);
}

// Habitat bits: where (what kind of water / land) a fish or a bug lives. See HabitatMask().
enum Hab : uint32_t
{
    H_PLAINS = 1u << 0,     // Plains, Meadow, Savanna
    H_FOREST = 1u << 1,     // Forest, BirchForest, AutumnForest
    H_CHERRY = 1u << 2,
    H_JUNGLE = 1u << 3,     // Jungle, BambooJungle (and the Lost Jungle dimension)
    H_SWAMP = 1u << 4,
    H_DESERT = 1u << 5,
    H_SNOW = 1u << 6,       // Snow, SnowyPeaks, Taiga
    H_MOUNTAIN = 1u << 7,
    H_BEACH = 1u << 8,
    H_OCEAN = 1u << 9,
    H_RIVER = 1u << 10,
    H_LAKE = 1u << 11,
    H_CAVE = 1u << 12,      // the Caves region
    H_CRYSTAL = 1u << 13,
    H_LOSTJUNGLE = 1u << 14,
    H_MAGMA = 1u << 15,
    H_DREAM = 1u << 16,
    H_SKY = 1u << 17
};
constexpr uint32_t H_ANY = 0x3FFFFu;
constexpr uint32_t H_FRESH = H_PLAINS | H_FOREST | H_CHERRY | H_JUNGLE | H_SWAMP | H_DESERT | H_SNOW | H_MOUNTAIN | H_RIVER | H_LAKE;
constexpr uint32_t H_TEMPERATE = H_PLAINS | H_FOREST | H_CHERRY | H_MOUNTAIN | H_RIVER | H_LAKE;
constexpr uint32_t H_SALT = H_OCEAN | H_BEACH;

// Habitat of a place (a single bit, or two for the Lost Jungle).
uint32_t HabitatMask(Dimension dim, Region region);

// ---- fish ----
enum class FishShape : uint8_t { Std, Long, Round, Flat, Jelly, Angler, Tall };
enum class FishPattern : uint8_t { None, Stripes, Spots, Band, Belly, Speckle };
enum class WeatherPref : uint8_t { Any, Rain, Clear }; // Rain: bites more in the rain; Clear: shy in the rain

struct FishDef
{
    const char* key;  // "fish.koi"
    const char* name;
    const char* desc;
    uint32_t hab;
    uint8_t seasons;  // SEASON_BIT_*, 0 = all year
    int8_t hour0, hour1; // active window (hours, may wrap past midnight); -1 = any time
    WeatherPref weather;
    float sizeMin, sizeMax; // cm
    uint8_t rarity;   // 0..4
    int price;
    float difficulty; // 0..1 reel minigame
    FishShape shape;
    FishPattern pattern;
    uint32_t body, belly, fin, accent;
    bool glow;
    ItemId item = ITEM_NONE; // filled at registration
};

// ---- bugs ----
enum class BugArt : uint8_t { Butterfly, Moth, Dragonfly, Damselfly, Beetle, Stag, Ladybug, Grasshopper, Cricket, Mantis,
                              Firefly, Cicada, Snail, Bee, Skater, Glowworm, Scarab, Flea };
enum class BugMove : uint8_t { Flutter, Dart, Skate, Crawl, Hop, Buzz, Drift, Hang };
enum class DayPart : uint8_t { Any, Day, Night };
enum class BugWeather : uint8_t { Any, Dry, Wet }; // Dry: leaves in rain, Wet: only out in the rain

struct BugDef
{
    const char* key;  // "bug.monarch"
    const char* name;
    const char* desc;
    BugArt art;
    BugMove move;
    float size;       // body scale (1 = a butterfly-sized bug, about 0.3 blocks)
    uint32_t c1, c2, c3; // main / secondary / accent colours
    uint32_t hab;
    uint8_t seasons;
    DayPart time;
    BugWeather weather;
    bool glow;
    uint8_t rarity;
    int price;
    float weight;     // spawn weight
    ItemId item = ITEM_NONE;
};

const FishDef* FishTable(int& count);
const BugDef* BugTable(int& count);
FishDef* FishTableMutable();
BugDef* BugTableMutable();
int FishCount();
int BugCount();

// Upper bounds of the tables (icon painters are instantiated per slot).
constexpr int FISH_MAX = 64;
constexpr int BUG_MAX = 48;

// Registered item -> table index (-1 if not one of ours).
int FishIndexOf(ItemId item);
int BugIndexOf(ItemId item);

// Item registration (called by the systems' RegisterContent) and the matching icon painters.
void RegisterFishItems();
void RegisterBugItems();

// Is `hour` (0..24) inside the window [h0, h1) (wrapping)? h0 < 0 means always.
inline bool HourInWindow(float hour, int h0, int h1)
{
    if (h0 < 0) return true;
    const float a = static_cast<float>(h0), b = static_cast<float>(h1);
    return a <= b ? (hour >= a && hour < b) : (hour >= a || hour < b);
}
} // namespace Catch
