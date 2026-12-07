#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "core/MathTypes.h"
#include "world/Chunk.h"

// ---------------------------------------------------------------------------------------------
// Dimensions (Terraria-style layers). Each dimension is a separate, full-height (256) World with its own
// generator. Caves (layer 2) are part of the Surface dimension below the terrain. Travel:
//   - down: falling below y = 2 through a Rift (a hole in the bedrock floor, see StructureType::Rift)
//     lands the player at the top of DimensionBelow(d) (generator->FindArrival(x, z, true)).
//   - up: Rift structures in a lower dimension also contain an "ascend" anchor (a light column); standing
//     in it returns to DimensionAbove(d). From the Surface, flying/climbing above y = 250 enters Sky.
// ---------------------------------------------------------------------------------------------
enum class Dimension : uint8_t
{
    Surface = 0,    // overworld + caves
    Crystal = 1,    // crystal caverns: refractive glowing crystals, underground lakes
    LostJungle = 2, // bioluminescent underground jungle, ruins and the ancient city
    Magma = 3,      // magma depths: lava flows, embers, heat haze
    Dream = 4,      // the final otherworldly void / starlight / dream realm
    Sky = 5,        // sky islands and the cloud realm (above the Surface)
    Count
};

const char* DimensionName(Dimension d);
Dimension DimensionBelow(Dimension d); // Surface->Crystal->LostJungle->Magma->Dream (Dream: itself); Sky->Surface
Dimension DimensionAbove(Dimension d); // Crystal->Surface, ..., Dream->Magma, Surface->Sky, Sky->Sky

// Shared biome/region vocabulary across all dimensions (particles, wildlife, mobs, audio, music, shaders
// switch on this). Surface biomes map onto it; underground space in the Surface dimension is Caves.
enum class Region : uint8_t
{
    Ocean,
    Beach,
    Plains,
    Meadow,
    Forest,
    BirchForest,
    AutumnForest,
    CherryGrove,
    Jungle,
    BambooJungle,
    Swamp,
    Desert,
    Savanna,
    Taiga,
    Snow,
    SnowyPeaks,
    Mountains,
    River,
    Lake,
    Caves,
    CrystalCaverns,
    LostJungle,
    AncientCity,
    MagmaDepths,
    DreamRealm,
    SkyIslands,
    Count
};
const char* RegionName(Region r);

// ---- Structures: villages, monuments, dungeons, rifts. Deterministic from (seed, dimension). ----
enum class StructureType : uint8_t
{
    Village,
    PlayerHome,      // the player's house (near the first village)
    Temple,          // ancient temple
    GiantTree,
    CrystalSpire,
    RuinedTower,
    Shrine,
    Statue,
    Lighthouse,
    DungeonEntrance, // a surface/underground doorway leading into a Dungeon
    Dungeon,         // rooms, traps, puzzles, treasure and a boss arena
    Rift,            // passage to the dimension below (and the ascend beam back up)
    AncientCity,
    Camp,            // small wild camps / outposts (mild mobs, loot)
    Count
};
const char* StructureTypeName(StructureType t);

// Named points inside a structure. Conventions (systems look these up by name):
//   Village:   "plaza", "taskboard", "shop:general", "shop:blacksmith", "shop:tailor", "shop:fishmonger",
//              "shop:cafe", "museum", "home:<n>" (door, outside), "bed:<n>", "farm", "well", "bench:<n>",
//              "lamp:<n>" (param = RGB light colour 0xRRGGBB)
//   PlayerHome:"door", "bed", "interior_min", "interior_max", "mailbox", "farm_min", "farm_max"
//   Monuments: "lore" (lore tablet / plaque, param = lore index), "light:<n>" (param = 0xRRGGBB), "chest:<n>",
//              "dungeon_entrance", "viewpoint"
//   Dungeon:   "entrance", "room:<n>", "trap:<kind>:<n>", "puzzle:<kind>:<n>", "chest:<n>", "boss",
//              "arena_center", "arena_min", "arena_max", "exit"
//   Rift:      "rift" (top of the hole down), "ascend" (beam to go up)
struct StructureAnchor
{
    std::string name;
    int x = 0, y = 0, z = 0;
    int param = 0;
};

struct StructureInfo
{
    StructureType type = StructureType::Village;
    uint32_t id = 0;     // stable hash of (dimension, type, origin): use as save key / quest reference
    std::string name;    // display name, e.g. "Willowbrook", "Temple of the Dawn"
    Region theme = Region::Plains; // biome/region the structure is themed for
    int x = 0, y = 0, z = 0;       // origin (centre, ground level)
    int minX = 0, minY = 0, minZ = 0, maxX = 0, maxY = 0, maxZ = 0; // bounds, inclusive
    std::vector<StructureAnchor> anchors;

    const StructureAnchor* FindAnchor(const char* anchorName) const
    {
        for (const auto& a : anchors)
            if (a.name == anchorName) return &a;
        return nullptr;
    }
};

// ---- Generators ----
class ChunkGenerator
{
public:
    virtual ~ChunkGenerator() = default;
    // Fills `chunk` (chunk.coord set; blocks/meta overwritten). Pure function of (seed, coord); thread-safe.
    virtual void Generate(Chunk& chunk) const = 0;
    // Display name of the biome / area at column (x, z), e.g. "Cherry Grove", "Crystal Caverns".
    virtual const char* BiomeName(int x, int z) const = 0;
    // Region at a point (3D: the Surface returns Caves deep underground). Thread-safe, cheap-ish (noise).
    virtual Region GetRegion(int x, int y, int z) const = 0;
    // Appends every structure whose XZ bounds overlap [minX,maxX] x [minZ,maxZ]. Deterministic; thread-safe.
    virtual void FindStructures(int minX, int minZ, int maxX, int maxZ, std::vector<StructureInfo>& out) const
    {
        (void)minX, (void)minZ, (void)maxX, (void)maxZ, (void)out;
    }
    // Feet position for a player arriving at column (x, z): fromAbove = came down a rift (land on the floor
    // of a cavern / island), else came up (stand at the base of the dimension's ascend beam / surface).
    // May search nearby columns. Uses only the generator (chunks need not be loaded).
    virtual Vec3 FindArrival(int x, int z, bool fromAbove) const = 0;
    // Water level used for oceans (lakes may be higher); -1 if none.
    virtual int SeaLevel() const { return SEA_LEVEL; }
};

// Surface -> WorldGen; every other dimension -> CreateLayerGenerator (world/gen/LayerGen.h).
std::unique_ptr<ChunkGenerator> CreateGenerator(Dimension d, uint32_t seed);
