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

// Cross plant that spans its whole block (vines hang down, reeds stack): no random height.
BlockInfo TallPlant(const char* name, T tex)
{
    BlockInfo b = Plant(name, tex);
    b.fullHeight = true;
    return b;
}

// One horizontal quad on the block floor.
BlockInfo FlatPlant(const char* name, T tex, bool waving = false)
{
    BlockInfo b = Cube(name, RenderType::Flat, tex, false);
    b.waving = waving;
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

    // ---- round 2: new trees, plants and ground ----
    set(BlockId::CherryLog, Column("Cherry Log", T::CherryLogSide, T::CherryLogTop, T::CherryLogTop));
    set(BlockId::CherryLeaves, Leaves("Cherry Leaves", T::CherryLeaves));
    set(BlockId::MapleLeavesOrange, Leaves("Orange Maple Leaves", T::MapleLeavesOrange));
    set(BlockId::MapleLeavesRed, Leaves("Red Maple Leaves", T::MapleLeavesRed));
    set(BlockId::MapleLeavesYellow, Leaves("Yellow Maple Leaves", T::MapleLeavesYellow));
    set(BlockId::WillowLeaves, Leaves("Willow Leaves", T::WillowLeaves));
    set(BlockId::AcaciaLog, Column("Acacia Log", T::AcaciaLogSide, T::OakLogTop, T::OakLogTop));
    set(BlockId::AcaciaLeaves, Leaves("Acacia Leaves", T::AcaciaLeaves));
    set(BlockId::Vines, TallPlant("Vines", T::Vines));
    set(BlockId::LilyPad, FlatPlant("Lily Pad", T::LilyPad));
    set(BlockId::Reeds, TallPlant("Reeds", T::Reeds));
    set(BlockId::ReedsTop, TallPlant("Reeds", T::ReedsTop));
    set(BlockId::Fern, Plant("Fern", T::Fern));
    set(BlockId::Bush, Plant("Bush", T::Bush));
    set(BlockId::MushroomRed, Plant("Red Mushroom", T::MushroomRed));
    set(BlockId::MushroomBrown, Plant("Brown Mushroom", T::MushroomBrown));
    BlockInfo glowShroom = Plant("Glow Mushroom", T::GlowMushroom);
    glowShroom.emission = 10;
    set(BlockId::GlowMushroom, glowShroom);
    set(BlockId::Cornflower, Plant("Cornflower", T::Cornflower));
    set(BlockId::Daisy, Plant("Daisy", T::Daisy));
    set(BlockId::Allium, Plant("Allium", T::Allium));
    set(BlockId::Tulip, Plant("Pink Tulip", T::Tulip));
    set(BlockId::PinkPetals, FlatPlant("Pink Petals", T::PinkPetals));
    set(BlockId::Mud, Cube("Mud", RenderType::Opaque, T::Mud));

    BlockInfo logX = Cube("Fallen Log", RenderType::Opaque, T::OakLogSideH);
    logX.tex[FACE_POS_X] = logX.tex[FACE_NEG_X] = T::OakLogTop;
    set(BlockId::FallenLogX, logX);
    BlockInfo logZ = Cube("Fallen Log", RenderType::Opaque, T::OakLogSideH);
    logZ.tex[FACE_POS_Z] = logZ.tex[FACE_NEG_Z] = T::OakLogTop;
    logZ.tex[FACE_POS_Y] = logZ.tex[FACE_NEG_Y] = T::OakLogSide;
    set(BlockId::FallenLogZ, logZ);

    auto grassVariant = [&](BlockId id, const char* name, T side, T top)
    {
        BlockInfo g = Column(name, side, top, T::Dirt);
        g.foliageFaces = 1u << FACE_POS_Y;
        set(id, g);
    };
    grassVariant(BlockId::AutumnGrass, "Autumn Grass", T::AutumnGrassSide, T::AutumnGrassTop);
    grassVariant(BlockId::DryGrass, "Dry Grass", T::DryGrassSide, T::DryGrassTop);
    grassVariant(BlockId::SwampGrass, "Swamp Grass", T::SwampGrassSide, T::SwampGrassTop);
    set(BlockId::DryTallGrass, Plant("Dry Grass Tuft", T::DryTallGrass));

    // ---- Surface3 (surface biomes, villages, monuments) ----
    set(BlockId::JungleLog, Column("Jungle Log", T::JungleLogSide, T::OakLogTop, T::OakLogTop));
    set(BlockId::JungleLeaves, Leaves("Jungle Leaves", T::JungleLeaves));
    grassVariant(BlockId::JungleGrass, "Jungle Grass", T::JungleGrassSide, T::JungleGrassTop);
    set(BlockId::Bamboo, TallPlant("Bamboo", T::Bamboo));
    set(BlockId::PalmLog, Column("Palm Log", T::PalmLogSide, T::OakLogTop, T::OakLogTop));
    set(BlockId::PalmLeaves, Leaves("Palm Leaves", T::PalmLeaves));
    // Corals are full opaque blocks: water renders no faces against them (a cross plant would show an air pocket).
    set(BlockId::CoralPink, Cube("Pink Coral", RenderType::Opaque, T::CoralPink));
    set(BlockId::CoralOrange, Cube("Orange Coral", RenderType::Opaque, T::CoralOrange));
    set(BlockId::CoralBlue, Cube("Blue Coral", RenderType::Opaque, T::CoralBlue));
    set(BlockId::Seashells, FlatPlant("Seashells", T::Seashells));
    BlockInfo deadBush = Plant("Dead Bush", T::DeadBush);
    deadBush.foliageFaces = 0; // dry twigs keep their colour
    set(BlockId::DeadBush, deadBush);
    set(BlockId::PowderSnow, Cube("Powder Snow", RenderType::Opaque, T::PowderSnow));
    set(BlockId::PackedIce, Cube("Packed Ice", RenderType::Opaque, T::PackedIce));
    set(BlockId::ChiseledSandstone, Column("Chiseled Sandstone", T::ChiseledSandstone, T::SandstoneTop, T::SandstoneTop));
    set(BlockId::SandstoneBricks, Cube("Sandstone Bricks", RenderType::Opaque, T::SandstoneBricks));
    set(BlockId::MangroveRoots, Cube("Mangrove Roots", RenderType::Cutout, T::MangroveRoots));
    BlockInfo glowWorms = TallPlant("Glow Worms", T::GlowWorms);
    glowWorms.waving = false;
    glowWorms.foliageFaces = 0;
    glowWorms.emission = 8;
    set(BlockId::GlowWorms, glowWorms);
    set(BlockId::CopperOre, Cube("Copper Ore", RenderType::Opaque, T::CopperOre));
    set(BlockId::GoldOre, Cube("Gold Ore", RenderType::Opaque, T::GoldOre));
    set(BlockId::StoneBricks, Cube("Stone Bricks", RenderType::Opaque, T::StoneBricks));
    set(BlockId::Bricks, Cube("Bricks", RenderType::Opaque, T::Bricks));
    set(BlockId::Plaster, Cube("Plaster", RenderType::Opaque, T::Plaster));
    set(BlockId::DarkPlanks, Cube("Dark Planks", RenderType::Opaque, T::DarkPlanks));
    set(BlockId::CherryPlanks, Cube("Cherry Planks", RenderType::Opaque, T::CherryPlanks));
    set(BlockId::Thatch, Cube("Thatch", RenderType::Opaque, T::Thatch));
    set(BlockId::RoofRed, Cube("Red Roof Tiles", RenderType::Opaque, T::RoofRed));
    set(BlockId::RoofBlue, Cube("Blue Roof Tiles", RenderType::Opaque, T::RoofBlue));
    set(BlockId::RoofPink, Cube("Pink Roof Tiles", RenderType::Opaque, T::RoofPink));
    set(BlockId::DirtPath, Column("Dirt Path", T::Dirt, T::PathTop, T::Dirt));
    // Cutout furniture: the side textures paint posts / legs / rails with see-through gaps.
    BlockInfo fence = Column("Fence", T::FenceSide, T::FenceTop, T::FenceTop);
    fence.render = RenderType::Cutout;
    fence.opaque = false;
    set(BlockId::Fence, fence);
    BlockInfo lantern = Cube("Lantern", RenderType::Cross, T::Lantern, false);
    lantern.fullHeight = true;
    lantern.emission = 14;
    set(BlockId::Lantern, lantern);
    BlockInfo paperLantern = Cube("Paper Lantern", RenderType::Opaque, T::PaperLantern);
    paperLantern.emission = 13;
    set(BlockId::PaperLantern, paperLantern);
    set(BlockId::Bed, Column("Bed", T::BedSide, T::BedTop, T::Planks));
    BlockInfo table = Column("Table", T::TableSide, T::Planks, T::Planks);
    table.render = RenderType::Cutout;
    table.opaque = false;
    set(BlockId::Table, table);
    set(BlockId::Bookshelf, Column("Bookshelf", T::Bookshelf, T::Planks, T::Planks));
    BlockInfo board = Column("Task Board", T::TaskBoard, T::DarkPlanks, T::DarkPlanks);
    board.render = RenderType::Cutout;
    board.opaque = false;
    set(BlockId::TaskBoard, board);
    set(BlockId::AncientChest, Column("Ancient Chest", T::ChestSide, T::DarkPlanks, T::DarkPlanks));
    BlockInfo mailbox = Cube("Mailbox", RenderType::Cross, T::Mailbox, false);
    mailbox.fullHeight = true;
    set(BlockId::Mailbox, mailbox);
    set(BlockId::Barrel, Column("Barrel", T::BarrelSide, T::Planks, T::Planks));
    set(BlockId::HayBale, Cube("Hay Bale", RenderType::Opaque, T::HaySide));
    BlockInfo bench = Column("Bench", T::BenchSide, T::Planks, T::Planks);
    bench.render = RenderType::Cutout;
    bench.opaque = false;
    set(BlockId::Bench, bench);
    set(BlockId::Awning, Cube("Striped Awning", RenderType::Opaque, T::Awning));
    set(BlockId::Marble, Cube("Marble", RenderType::Opaque, T::Marble));
    set(BlockId::MarblePillar, Column("Marble Pillar", T::PillarSide, T::Marble, T::Marble));
    set(BlockId::AncientBricks, Cube("Ancient Bricks", RenderType::Opaque, T::AncientBricks));
    BlockInfo rune = Cube("Rune Stone", RenderType::Opaque, T::RuneStone);
    rune.emission = 7;
    set(BlockId::RuneStone, rune);
    set(BlockId::LoreTablet, Column("Lore Tablet", T::LoreTablet, T::AncientBricks, T::AncientBricks));
    BlockInfo spire = Cube("Spire Crystal", RenderType::Opaque, T::SpireCrystal);
    spire.emission = 11;
    set(BlockId::SpireCrystal, spire);
    set(BlockId::RedLacquer, Cube("Red Lacquered Wood", RenderType::Opaque, T::RedLacquer));
    BlockInfo riftStone = Cube("Rift Stone", RenderType::Opaque, T::RiftStone);
    riftStone.emission = 9;
    set(BlockId::RiftStone, riftStone);

    // ---- Underworld (caves, crystal, lost jungle, magma, dream, sky) ----
    // Glowing blocks keep their painted palette (no foliage tint) and light their surroundings.
    auto glowing = [&](BlockId id, BlockInfo b, uint8_t emission)
    {
        b.emission = emission;
        b.foliageFaces = 0;
        set(id, b);
    };
    auto sprite = [&](BlockId id, const char* name, T tex, uint8_t emission, bool waving, bool tall)
    {
        BlockInfo b = tall ? TallPlant(name, tex) : Plant(name, tex);
        b.waving = waving;
        glowing(id, b, emission);
    };
    // crystal caverns
    set(BlockId::Shale, Cube("Shale", RenderType::Opaque, T::Shale));
    glowing(BlockId::CrystalCyan, Cube("Cyan Crystal", RenderType::Opaque, T::CrystalCyan), 12);
    glowing(BlockId::CrystalViolet, Cube("Violet Crystal", RenderType::Opaque, T::CrystalViolet), 12);
    glowing(BlockId::CrystalPink, Cube("Pink Crystal", RenderType::Opaque, T::CrystalPink), 12);
    sprite(BlockId::CrystalShard, "Crystal Shard", T::CrystalShard, 9, false, false);
    glowing(BlockId::Amethyst, Cube("Amethyst", RenderType::Opaque, T::Amethyst), 4);
    set(BlockId::Calcite, Cube("Calcite", RenderType::Opaque, T::Calcite));
    glowing(BlockId::GlowMoss, Cube("Glow Moss", RenderType::Opaque, T::GlowMoss), 6);
    set(BlockId::CrystalOre, Cube("Crystal Ore", RenderType::Opaque, T::CrystalOre));
    set(BlockId::MoonstoneOre, Cube("Moonstone Ore", RenderType::Opaque, T::MoonstoneOre));
    // lost jungle and the ancient city
    BlockInfo jungleMoss = Column("Jungle Moss", T::JungleMossSide, T::JungleMossTop, T::Dirt);
    jungleMoss.foliageFaces = 1u << FACE_POS_Y;
    set(BlockId::JungleMoss, jungleMoss);
    sprite(BlockId::GlowVines, "Glow Vines", T::GlowVines, 8, true, true);
    sprite(BlockId::GlowFlower, "Glow Flower", T::GlowFlower, 10, true, false);
    set(BlockId::MushroomStem, Cube("Mushroom Stem", RenderType::Opaque, T::MushroomStem));
    glowing(BlockId::GlowCapBlue, Cube("Blue Glowcap", RenderType::Opaque, T::GlowCapBlue), 13);
    glowing(BlockId::GlowCapPink, Cube("Pink Glowcap", RenderType::Opaque, T::GlowCapPink), 13);
    set(BlockId::AncientRoot, Cube("Ancient Root", RenderType::Opaque, T::RootSide));
    BlockInfo jungleLeaves = Leaves("Glowing Jungle Leaves", T::GlowJungleLeaves);
    jungleLeaves.foliageFaces = 0;
    set(BlockId::GlowJungleLeaves, jungleLeaves);
    set(BlockId::JadeOre, Cube("Jade Ore", RenderType::Opaque, T::JadeOre));
    set(BlockId::AncientBrick, Cube("Ancient Brick", RenderType::Opaque, T::AncientBrick));
    set(BlockId::AncientTile, Cube("Ancient Tile", RenderType::Opaque, T::AncientTile));
    set(BlockId::AncientPillar, Column("Ancient Pillar", T::AncientPillar, T::AncientTile, T::AncientTile));
    // magma depths
    set(BlockId::Basalt, Column("Basalt", T::BasaltSide, T::BasaltTop, T::BasaltTop));
    set(BlockId::Blackstone, Cube("Blackstone", RenderType::Opaque, T::Blackstone));
    glowing(BlockId::Lava, Cube("Lava", RenderType::Opaque, T::Lava), 15);
    glowing(BlockId::MagmaRock, Cube("Magma Rock", RenderType::Opaque, T::MagmaRock), 7);
    set(BlockId::Obsidian, Cube("Obsidian", RenderType::Opaque, T::Obsidian));
    set(BlockId::Ash, Cube("Ash", RenderType::Opaque, T::Ash));
    glowing(BlockId::EmberVent, Column("Ember Vent", T::Blackstone, T::EmberVentTop, T::Blackstone), 10);
    set(BlockId::MagmiteOre, Cube("Magmite Ore", RenderType::Opaque, T::MagmiteOre));
    // dream realm
    set(BlockId::StarSand, Cube("Star Sand", RenderType::Opaque, T::StarSand));
    set(BlockId::DreamGrass, Column("Dream Grass", T::DreamGrassSide, T::DreamGrassTop, T::StarSand));
    set(BlockId::DreamStone, Cube("Dream Stone", RenderType::Opaque, T::DreamStone));
    glowing(BlockId::NebulaCrystal, Cube("Nebula Crystal", RenderType::Opaque, T::NebulaCrystal), 12);
    set(BlockId::MoonwoodLog, Column("Moonwood Log", T::MoonwoodSide, T::Calcite, T::Calcite));
    BlockInfo dreamLeaves = Leaves("Dream Leaves", T::DreamLeaves);
    glowing(BlockId::DreamLeaves, dreamLeaves, 9);
    sprite(BlockId::DreamFlower, "Dream Flower", T::DreamFlower, 7, true, false);
    set(BlockId::StarlightOre, Cube("Starlight Ore", RenderType::Opaque, T::StarlightOre));
    // sky islands
    set(BlockId::Cloud, Cube("Cloud", RenderType::Opaque, T::Cloud));
    set(BlockId::SkyglassOre, Cube("Skyglass Ore", RenderType::Opaque, T::SkyglassOre));
    // RuneStone, Marble and RiftStone are defined in the Surface3 section.

    // ---- Gameplay (crops, furniture, ores, dungeon blocks) ----
    set(BlockId::Farmland, Column("Farmland", T::Dirt, T::FarmlandTop, T::Dirt));
    set(BlockId::WetFarmland, Column("Wet Farmland", T::Dirt, T::FarmlandWetTop, T::Dirt));
    set(BlockId::Workbench, Column("Workbench", T::WorkbenchSide, T::WorkbenchTop, T::Planks));
    BlockInfo furnace = Column("Furnace", T::FurnaceFront, T::FurnaceTop, T::FurnaceTop);
    furnace.emission = 6;
    set(BlockId::Furnace, furnace);
    BlockInfo stove = Column("Cooking Stove", T::StoveSide, T::StoveTop, T::StoveTop);
    stove.emission = 5;
    set(BlockId::CookingStove, stove);
    set(BlockId::Anvil, Column("Anvil", T::AnvilSide, T::AnvilTop, T::AnvilTop));
    set(BlockId::Loom, Column("Loom", T::LoomSide, T::LoomTop, T::Planks));
    set(BlockId::Chest, Column("Chest", T::StorageChestSide, T::ChestTop, T::ChestTop));

    return t;
}
} // namespace

const BlockInfo& GetBlockInfo(BlockId id)
{
    static const auto table = BuildTable();
    size_t i = static_cast<size_t>(id);
    return i < table.size() ? table[i] : table[0];
}
