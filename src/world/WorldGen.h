#pragma once
#include <cstdint>
#include <memory>

#include "world/Chunk.h"
#include "world/Dimension.h"

// ---------------------------------------------------------------------------------------------
// Procedural terrain generator. Generate() is a pure function of (seed, chunk coordinate): chunks
// generated in any order, on any thread, match seamlessly at their borders. Features that cross chunk
// borders (trees, boulders, waterfalls and their streams/pools) are evaluated deterministically for
// every chunk they can reach, and each chunk writes only its own blocks.
//
// Layers: continentalness / erosion / peaks-valleys noise -> base height (oceans, coasts, plains,
// hills, plateaus, ridged mountains), terraces (cliffs), river valleys and canyons cut to sea level,
// lakes in natural basins (mountain tarns may spill over their rim), biomes from temperature/humidity,
// surface layers, caves (spaghetti + cheese + cliff undercuts), ores, bedrock, then features:
// pre-simulated waterfalls (cliff springs, channels over cliff edges, lake spillways, plunge pools),
// trees (oaks, birches, spruces, cherries, maples, willows, acacias, jungle trees, palms, mangroves, giant trees),
// fallen logs, boulders, ice spikes, cacti, bamboo, grass, flowers, ferns, mushrooms, reeds, lily pads, coral, shells,
// cliff vines, cave mushrooms and glow worms. Finally surface structures (villages, the player's home, monuments, rifts;
// see world/gen/surface/SurfaceStructures.h) flatten the terrain columns they stand on and are built into every chunk
// they overlap.
// ---------------------------------------------------------------------------------------------

enum class Biome : uint8_t
{
    Ocean,
    Beach,
    Plains,
    Forest,
    BirchForest,
    Desert,
    Taiga,
    SnowyTaiga,
    Mountains,
    SnowyPeaks,
    River,
    Lake,
    CherryGrove,  // pink cherry trees, petals
    AutumnForest, // orange / red / yellow maples
    FlowerMeadow, // dense mixed flowers
    Swamp,        // sea-level mud flats with shallow pools, willows, vines, lily pads
    Savanna,      // dry grass, flat-topped acacias
    Jungle,       // hot and wet: tall jungle trees, giants trailing vines, ferns, bushes
    BambooJungle, // jungle with dense bamboo thickets (panda habitat)
    SnowyPlains,  // open snowfields with powder snow, packed-ice spikes and a few spruces
    Count
};

const char* BiomeName(Biome b);

// Terrain column before features (waterfalls, trees) are applied.
struct ColumnSample
{
    int height = 0;     // y of the topmost terrain block
    int waterTop = -1;  // y of the topmost static water block (ocean / river / lake), -1 if dry
    Biome biome = Biome::Plains;
    float temperature = 0.0f; // ~[-1, 1]
    float humidity = 0.0f;    // ~[-1, 1]
    float mountain = 0.0f;    // 0..1 mountain influence (cliffs, undercuts)
    bool frozen = false;      // the top water block is ice
};

// Maps a surface biome onto the shared Region vocabulary.
Region BiomeToRegion(Biome b);

// The Surface dimension's generator.
class WorldGen final : public ChunkGenerator
{
public:
    explicit WorldGen(uint32_t seed);
    ~WorldGen() override;
    WorldGen(const WorldGen&) = delete;
    WorldGen& operator=(const WorldGen&) = delete;

    // Fills `chunk` (chunk.coord must be set; blocks/meta are overwritten). Thread-safe.
    void Generate(Chunk& chunk) const override;
    const char* BiomeName(int x, int z) const override;
    Region GetRegion(int x, int y, int z) const override;
    void FindStructures(int minX, int minZ, int maxX, int maxZ, std::vector<StructureInfo>& out) const override;
    Vec3 FindArrival(int x, int z, bool fromAbove) const override;

    // Terrain column at block (x, z), without features. Thread-safe; for maps, tests and spawning.
    ColumnSample SampleColumn(int x, int z) const;

    uint32_t Seed() const;

    struct Impl;

private:
    std::unique_ptr<Impl> m;
};
