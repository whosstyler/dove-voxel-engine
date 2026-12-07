#include "world/Dimension.h"

#include "world/WorldGen.h"
#include "world/gen/LayerGen.h"

const char* DimensionName(Dimension d)
{
    switch (d)
    {
    case Dimension::Surface: return "Surface";
    case Dimension::Crystal: return "Crystal Caverns";
    case Dimension::LostJungle: return "Lost Jungle";
    case Dimension::Magma: return "Magma Depths";
    case Dimension::Dream: return "Dream Realm";
    case Dimension::Sky: return "Sky Islands";
    default: return "?";
    }
}

Dimension DimensionBelow(Dimension d)
{
    switch (d)
    {
    case Dimension::Sky: return Dimension::Surface;
    case Dimension::Surface: return Dimension::Crystal;
    case Dimension::Crystal: return Dimension::LostJungle;
    case Dimension::LostJungle: return Dimension::Magma;
    case Dimension::Magma: return Dimension::Dream;
    default: return Dimension::Dream;
    }
}

Dimension DimensionAbove(Dimension d)
{
    switch (d)
    {
    case Dimension::Surface: return Dimension::Sky;
    case Dimension::Crystal: return Dimension::Surface;
    case Dimension::LostJungle: return Dimension::Crystal;
    case Dimension::Magma: return Dimension::LostJungle;
    case Dimension::Dream: return Dimension::Magma;
    default: return Dimension::Sky;
    }
}

const char* RegionName(Region r)
{
    static const char* names[] = {"Ocean",          "Beach",          "Plains",       "Meadow",      "Forest",
                                  "Birch Forest",   "Autumn Forest",  "Cherry Grove", "Jungle",      "Bamboo Jungle",
                                  "Swamp",          "Desert",         "Savanna",      "Taiga",       "Snowfields",
                                  "Snowy Peaks",    "Mountains",      "River",        "Lake",        "Caves",
                                  "Crystal Caverns", "Lost Jungle",   "Ancient City", "Magma Depths", "Dream Realm",
                                  "Sky Islands"};
    static_assert(sizeof(names) / sizeof(names[0]) == static_cast<size_t>(Region::Count), "one name per region");
    size_t i = static_cast<size_t>(r);
    return i < static_cast<size_t>(Region::Count) ? names[i] : "?";
}

const char* StructureTypeName(StructureType t)
{
    static const char* names[] = {"Village", "Home",     "Temple",           "Giant Tree", "Crystal Spire",
                                  "Ruined Tower", "Shrine", "Statue",       "Lighthouse", "Dungeon Entrance",
                                  "Dungeon", "Rift",     "Ancient City",     "Camp"};
    static_assert(sizeof(names) / sizeof(names[0]) == static_cast<size_t>(StructureType::Count), "one name per type");
    size_t i = static_cast<size_t>(t);
    return i < static_cast<size_t>(StructureType::Count) ? names[i] : "?";
}

std::unique_ptr<ChunkGenerator> CreateGenerator(Dimension d, uint32_t seed)
{
    if (d == Dimension::Surface) return std::make_unique<WorldGen>(seed);
    return CreateLayerGenerator(d, seed);
}
