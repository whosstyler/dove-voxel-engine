#pragma once
#include <cstdint>

// Face order used everywhere (meshing, textures, vertex normal index, shaders):
enum Face : uint8_t
{
    FACE_POS_X = 0,
    FACE_NEG_X = 1,
    FACE_POS_Y = 2, // top
    FACE_NEG_Y = 3, // bottom
    FACE_POS_Z = 4,
    FACE_NEG_Z = 5,
    FACE_COUNT = 6
};

// One layer of the block texture array per id (layer index == enum value).
enum class TextureId : uint8_t
{
    Stone,
    Dirt,
    GrassTop,
    GrassSide,
    Sand,
    Gravel,
    Water,
    OakLogSide,
    OakLogTop,
    OakLeaves,
    Snow,
    SnowyGrassSide,
    Ice,
    Sandstone,
    SandstoneTop,
    Clay,
    Cobblestone,
    Planks,
    Glass,
    TallGrass,
    FlowerRed,
    FlowerYellow,
    CactusSide,
    CactusTop,
    BirchLogSide,
    BirchLeaves,
    SpruceLogSide,
    SpruceLeaves,
    CoalOre,
    IronOre,
    Bedrock,
    Glowstone,
    MossyStone,
    // ---- round 2 ----
    CherryLeaves,
    CherryLogSide,
    CherryLogTop,
    MapleLeavesOrange,
    MapleLeavesRed,
    MapleLeavesYellow,
    WillowLeaves,
    AcaciaLogSide,
    AcaciaLeaves,
    Vines,
    LilyPad,
    Reeds,
    ReedsTop,
    Fern,
    Bush,
    MushroomRed,
    MushroomBrown,
    GlowMushroom,
    Cornflower,
    Daisy,
    Allium,
    Tulip,
    PinkPetals,
    Mud,
    OakLogSideH, // bark turned 90 degrees (fallen logs)
    AutumnGrassTop,
    AutumnGrassSide,
    DryGrassTop,
    DryGrassSide,
    SwampGrassTop,
    SwampGrassSide,
    DryTallGrass,

    // ---- Surface3 (surface biomes, villages, monuments) ----

    // ---- Underworld (caves, crystal, lost jungle, magma, dream, sky) ----

    // ---- Gameplay (crops, furniture, ores, dungeon blocks) ----

    Count
};

enum class BlockId : uint8_t
{
    Air = 0,
    Stone,
    Dirt,
    Grass,
    Sand,
    Gravel,
    Water,
    OakLog,
    OakLeaves,
    Snow,
    SnowyGrass,
    Ice,
    Sandstone,
    Clay,
    Cobblestone,
    Planks,
    Glass,
    TallGrass,
    FlowerRed,
    FlowerYellow,
    Cactus,
    BirchLog,
    BirchLeaves,
    SpruceLog,
    SpruceLeaves,
    CoalOre,
    IronOre,
    Bedrock,
    Glowstone,
    MossyStone,
    // ---- round 2 ----
    CherryLog,
    CherryLeaves,
    MapleLeavesOrange,
    MapleLeavesRed,
    MapleLeavesYellow,
    WillowLeaves,
    AcaciaLog,
    AcaciaLeaves,
    Vines,
    LilyPad,
    Reeds,
    ReedsTop,
    Fern,
    Bush,
    MushroomRed,
    MushroomBrown,
    GlowMushroom,
    Cornflower,
    Daisy,
    Allium,
    Tulip,
    PinkPetals,
    Mud,
    FallenLogX, // oak log lying along X
    FallenLogZ, // oak log lying along Z
    AutumnGrass,
    DryGrass,
    SwampGrass,
    DryTallGrass,

    // ---- Surface3 (surface biomes, villages, monuments) ----

    // ---- Underworld (caves, crystal, lost jungle, magma, dream, sky) ----

    // ---- Gameplay (crops, furniture, ores, dungeon blocks) ----

    Count
};

enum class RenderType : uint8_t
{
    None,   // air: never meshed
    Opaque, // full cube, opaque pass
    Cutout, // full cube with alpha-tested holes (leaves, glass): cutout pass, faces between two
            // identical cutout blocks are culled for glass but kept for leaves
    Cross,  // two diagonal quads (plants), cutout pass, no collision
    Flat,   // one horizontal quad lying on the block floor (lily pads, petals), cutout pass, no collision
    Water   // liquid: water pass (translucent), height from meta
};

struct BlockInfo
{
    const char* name = "Air";
    RenderType render = RenderType::None;
    bool solid = false;   // collides with the player / can be stood on
    bool opaque = false;  // fully hides neighbouring faces and blocks light
    bool waving = false;  // sways in the wind (leaves, plants)
    uint8_t emission = 0; // block light 0..15
    bool fullHeight = false; // Cross only: spans the whole block height without jitter (vines, reeds stack seamlessly)
    uint8_t foliageFaces = 0; // bitmask (1 << Face) of faces that get natural foliage colour variation (VBIT_FOLIAGE)
    TextureId tex[FACE_COUNT] = {}; // per face in Face order
};

const BlockInfo& GetBlockInfo(BlockId id);

// ---- Water metadata (per-block meta byte, only meaningful for BlockId::Water) ----
// bits 0-2: level. 0 = source (full block), 1..7 = flowing, each step further from the source is lower.
// bit 3   : falling. Water fed from directly above (a waterfall column). Rendered full height with
//           a vertical flow; spreads horizontally only when it lands.
constexpr uint8_t WATER_LEVEL_MASK = 0x07;
constexpr uint8_t WATER_FALLING = 0x08;
constexpr int WATER_MAX_LEVEL = 7;

inline int WaterLevel(uint8_t meta) { return meta & WATER_LEVEL_MASK; }
inline bool WaterIsSource(uint8_t meta) { return (meta & (WATER_LEVEL_MASK | WATER_FALLING)) == 0; }
inline bool WaterIsFalling(uint8_t meta) { return (meta & WATER_FALLING) != 0; }
inline uint8_t MakeWaterMeta(int level, bool falling)
{
    return static_cast<uint8_t>((level & WATER_LEVEL_MASK) | (falling ? WATER_FALLING : 0));
}
// Height of the water surface inside its block (0..1) for a non-falling water block.
inline float WaterSurfaceHeight(uint8_t meta)
{
    if (WaterIsFalling(meta)) return 1.0f;
    return (8.0f - static_cast<float>(WaterLevel(meta))) / 9.0f; // source = 0.889
}
