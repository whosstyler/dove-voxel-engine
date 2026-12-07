#include "world/Block.h"

#include <array>

namespace
{
using T = TextureId;

BlockInfo Cube(const char* name, RenderType render, T all, bool solid = true)
{
    BlockInfo b;
    b.name = name;
    b.render = render;
    b.solid = solid;
    b.opaque = (render == RenderType::Opaque);
    for (auto& t : b.tex) t = all;
    return b;
}

BlockInfo Column(const char* name, T side, T top, T bottom)
{
    BlockInfo b = Cube(name, RenderType::Opaque, side);
    b.tex[FACE_POS_Y] = top;
    b.tex[FACE_NEG_Y] = bottom;
    return b;
}

BlockInfo Plant(const char* name, T tex)
{
    BlockInfo b = Cube(name, RenderType::Cross, tex, false);
    b.waving = true;
    b.foliageFaces = 0x3F;
    return b;
}

BlockInfo Leaves(const char* name, T tex)
{
    BlockInfo b = Cube(name, RenderType::Cutout, tex);
    b.waving = true;
    b.foliageFaces = 0x3F;
    return b;
}

std::array<BlockInfo, static_cast<size_t>(BlockId::Count)> BuildTable()
{
    std::array<BlockInfo, static_cast<size_t>(BlockId::Count)> t{};
    auto set = [&](BlockId id, const BlockInfo& info) { t[static_cast<size_t>(id)] = info; };

    set(BlockId::Air, BlockInfo{});
    set(BlockId::Stone, Cube("Stone", RenderType::Opaque, T::Stone));
    set(BlockId::Dirt, Cube("Dirt", RenderType::Opaque, T::Dirt));
    BlockInfo grass = Column("Grass", T::GrassSide, T::GrassTop, T::Dirt);
    grass.foliageFaces = 1u << FACE_POS_Y;
    set(BlockId::Grass, grass);
    set(BlockId::Sand, Cube("Sand", RenderType::Opaque, T::Sand));
    set(BlockId::Gravel, Cube("Gravel", RenderType::Opaque, T::Gravel));

    BlockInfo water = Cube("Water", RenderType::Water, T::Water, false);
    set(BlockId::Water, water);

    set(BlockId::OakLog, Column("Oak Log", T::OakLogSide, T::OakLogTop, T::OakLogTop));
    set(BlockId::OakLeaves, Leaves("Oak Leaves", T::OakLeaves));
    set(BlockId::Snow, Cube("Snow", RenderType::Opaque, T::Snow));
    set(BlockId::SnowyGrass, Column("Snowy Grass", T::SnowyGrassSide, T::Snow, T::Dirt));
    set(BlockId::Ice, Cube("Ice", RenderType::Opaque, T::Ice));
    set(BlockId::Sandstone, Column("Sandstone", T::Sandstone, T::SandstoneTop, T::SandstoneTop));
    set(BlockId::Clay, Cube("Clay", RenderType::Opaque, T::Clay));
    set(BlockId::Cobblestone, Cube("Cobblestone", RenderType::Opaque, T::Cobblestone));
    set(BlockId::Planks, Cube("Planks", RenderType::Opaque, T::Planks));
    set(BlockId::Glass, Cube("Glass", RenderType::Cutout, T::Glass));
    set(BlockId::TallGrass, Plant("Tall Grass", T::TallGrass));
    set(BlockId::FlowerRed, Plant("Red Flower", T::FlowerRed));
    set(BlockId::FlowerYellow, Plant("Yellow Flower", T::FlowerYellow));
    set(BlockId::Cactus, Column("Cactus", T::CactusSide, T::CactusTop, T::CactusTop));
    set(BlockId::BirchLog, Column("Birch Log", T::BirchLogSide, T::OakLogTop, T::OakLogTop));
    set(BlockId::BirchLeaves, Leaves("Birch Leaves", T::BirchLeaves));
    set(BlockId::SpruceLog, Column("Spruce Log", T::SpruceLogSide, T::OakLogTop, T::OakLogTop));
    set(BlockId::SpruceLeaves, Leaves("Spruce Leaves", T::SpruceLeaves));
    set(BlockId::CoalOre, Cube("Coal Ore", RenderType::Opaque, T::CoalOre));
    set(BlockId::IronOre, Cube("Iron Ore", RenderType::Opaque, T::IronOre));
    set(BlockId::Bedrock, Cube("Bedrock", RenderType::Opaque, T::Bedrock));

    BlockInfo glow = Cube("Glowstone", RenderType::Opaque, T::Glowstone);
    glow.emission = 15;
    set(BlockId::Glowstone, glow);

    set(BlockId::MossyStone, Cube("Mossy Stone", RenderType::Opaque, T::MossyStone));
    return t;
}
} // namespace

const BlockInfo& GetBlockInfo(BlockId id)
{
    static const auto table = BuildTable();
    size_t i = static_cast<size_t>(id);
    return i < table.size() ? table[i] : table[0];
}
