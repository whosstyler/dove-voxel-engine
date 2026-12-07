#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "world/Chunk.h"
#include "world/Dimension.h"

// ---------------------------------------------------------------------------------------------
// Reusable dungeon generator (every layer uses it; the Surface can too). A dungeon is a grid of rooms joined
// by corridors (a random spanning tree plus a few loops), entered through a spiral stair shaft that starts at
// ground level, with the deepest room enlarged into the boss arena. Everything is a pure function of the seed
// and the entrance position:
//   DungeonLayout layout = BuildDungeonLayout(seed, x, groundY, z, floorY, facing);
//   StampDungeon(layout, palette, chunk);          // in ChunkGenerator::Generate, once per chunk it touches
//   DescribeDungeon(layout, ..., structures);       // in ChunkGenerator::FindStructures
// Anchors follow the Dimension.h conventions: "entrance", "room:<n>", "trap:<kind>:<n>", "puzzle:<kind>:<n>",
// "chest:<n>", "boss", "arena_center", "arena_min", "arena_max", "exit" (all at feet level, y = first air).
// The walls are a closed shell, so a dungeon can be carved into rock or stand in open air.
// ---------------------------------------------------------------------------------------------

struct DungeonBox
{
    int minX = 0, minY = 0, minZ = 0, maxX = 0, maxY = 0, maxZ = 0; // inclusive
    DungeonBox Grow(int n) const { return {minX - n, minY - n, minZ - n, maxX + n, maxY + n, maxZ + n}; }
    int CenterX() const { return (minX + maxX) / 2; }
    int CenterZ() const { return (minZ + maxZ) / 2; }
};

enum class DungeonRoomKind : uint8_t
{
    Entrance, // the stair shaft ends here
    Hall,     // plain room (mobs later)
    Trap,
    Puzzle,
    Treasure, // dead ends: a chest on a dais
    Boss      // the arena
};

struct DungeonRoom
{
    DungeonBox box; // interior air
    DungeonRoomKind kind = DungeonRoomKind::Hall;
    int depth = 0;  // rooms from the entrance
};

struct DungeonParams
{
    int gridLength = 4;     // rooms away from the entrance (along `facing`)
    int gridWidth = 3;      // rooms across
    int cellSize = 20;      // distance between room centres
    int roomHeight = 6;
    int arenaHeight = 11;
    int corridorHeight = 4;
    int extraLoops = 1;     // corridors added on top of the spanning tree
    std::vector<std::string> trapKinds = {"spikes", "darts", "flames"};
    std::vector<std::string> puzzleKinds = {"plates", "levers", "crystals"};
};

// Blocks a dungeon is built from.
struct DungeonPalette
{
    BlockId wall = BlockId::Cobblestone;
    BlockId wallAccent = BlockId::MossyStone; // a band along the walls, the entrance arch, pedestals
    BlockId floor = BlockId::Cobblestone;
    BlockId floorAccent = BlockId::Planks;    // borders, arena rings, the treasure dais
    BlockId pillar = BlockId::Cobblestone;
    BlockId light = BlockId::Glowstone;       // set into the walls (block light)
};

struct DungeonLayout
{
    int entranceX = 0, groundY = 0, entranceZ = 0; // top of the stair shaft (groundY = feet level outside)
    int floorY = 0;                                // feet level inside every room
    int facing = 0;                                // 0 +X, 1 +Z, 2 -X, 3 -Z: direction the rooms extend in
    uint32_t seed = 0;
    std::vector<DungeonRoom> rooms;                // rooms[0] = entrance room
    std::vector<DungeonBox> corridors;
    DungeonBox shaft;                              // stair shaft interior, floorY .. groundY + 4
    int bossRoom = -1;
    DungeonBox bounds;                             // everything, walls and the entrance arch included
    std::vector<StructureAnchor> anchors;
};

// floorY must be at least 8 below groundY (the shaft needs room for its spiral) and >= 3.
DungeonLayout BuildDungeonLayout(uint32_t seed, int entranceX, int groundY, int entranceZ, int floorY, int facing,
                                 const DungeonParams& params = DungeonParams{});
// Writes the part of the dungeon (shell, rooms, stairs, entrance arch) that lies inside `chunk`.
void StampDungeon(const DungeonLayout& layout, const DungeonPalette& palette, Chunk& chunk);
// Appends a Dungeon (all anchors) and a DungeonEntrance ("entrance", "dungeon" anchors) StructureInfo.
void DescribeDungeon(const DungeonLayout& layout, uint32_t worldSeed, Dimension dim, const std::string& name,
                     Region theme, std::vector<StructureInfo>& out);
