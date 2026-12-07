#include "game/farming/FarmData.h"

#include <cstring>
#include <initializer_list>
#include <string>

namespace Farm
{
namespace
{
constexpr uint8_t SP = SEASON_BIT_SPRING, SU = SEASON_BIT_SUMMER, AU = SEASON_BIT_AUTUMN, WI = SEASON_BIT_WINTER;

constexpr uint32_t M(std::initializer_list<Region> rs)
{
    uint32_t m = 0;
    for (Region r : rs) m |= RegionBit(r);
    return m;
}

std::string SeasonList(uint8_t s)
{
    std::string out;
    const char* names[4] = {"spring", "summer", "autumn", "winter"};
    for (int i = 0; i < 4; ++i)
        if (s & (1 << i))
        {
            if (!out.empty()) out += "/";
            out += names[i];
        }
    return out.empty() ? "all year" : out;
}

std::string SeedName(const CropDef& c)
{
    if (c.tree) return std::string(c.name) + " Sapling";
    if (!std::strcmp(c.id, "tulip")) return "Tulip Bulbs";
    if (!std::strcmp(c.id, "potato")) return "Seed Potato";
    if (!std::strcmp(c.id, "grapes")) return "Grape Cuttings";
    return std::string(c.name) + " Seeds";
}

// id, name, desc, seasons, days, regrow, sell, seedPrice, yMin, yMax, energy, health, kind, variant,
// leaf, leaf2, fruit, fruit2, flower, height, icon, ic1, ic2, ic3, glowIcon, tree
std::vector<CropDef> BuildCrops()
{
    using K = ModelKind;
    using S = IconShape;
    return {
        // ---- spring (order matters: the first three seeds are the starter pack) ----
        {"strawberry", "Strawberry", "Sweet red berries that keep coming back.", SP, 6, 3, 40, 25, 1, 2, 8, 2, K::Bush, 0,
         0x3F9A3A, 0x63BE4B, 0xE0282F, 0xFF6A6A, 0xFFFFFF, 0.45f, S::Berry, 0xE0282F, 0xFF8A8A, 0x3F9A3A, false, false},
        {"carrot", "Carrot", "Crunchy and orange. Rabbits agree.", SP, 4, 0, 30, 15, 1, 2, 6, 1, K::Root, 0,
         0x4FA83A, 0x74C856, 0xF08A24, 0xFFB45A, 0xFFFFFF, 0.40f, S::Root, 0xF08A24, 0x4FA83A, 0xFFC27A, false, false},
        {"lettuce", "Lettuce", "A fresh, leafy head. Quick to grow.", SP, 3, 0, 25, 12, 1, 1, 5, 1, K::Rosette, 0,
         0x6BBE45, 0xA6E26A, 0xA6E26A, 0xD8F4A0, 0xFFFFFF, 0.30f, S::Leafy, 0x6BBE45, 0xA6E26A, 0xE6F8C0, false, false},
        {"radish", "Radish", "Peppery little pink roots.", SP, 4, 0, 28, 14, 1, 2, 5, 1, K::Root, 1,
         0x3F9A3A, 0x63BE4B, 0xE0407A, 0xFFFFFF, 0xFFFFFF, 0.32f, S::Bulb, 0xE0407A, 0x4FA03A, 0xFF9AB8, false, false},
        {"tulip", "Tulip", "A cheerful spring bloom. Lovely as a gift.", SP, 5, 0, 45, 30, 1, 1, 0, 0, K::Flower, 0,
         0x3F9A3A, 0x63BE4B, 0xE8407A, 0xFFB0CC, 0xFFD84A, 0.50f, S::Tulip, 0xE8407A, 0xB02A5A, 0x3F9A3A, false, false},
        // ---- summer ----
        {"tomato", "Tomato", "Juicy vine tomatoes on a tall stake.", SU, 7, 3, 45, 35, 1, 3, 9, 2, K::Tomato, 0,
         0x3E8E3A, 0x5DB04A, 0xE8382A, 0xFF7A5A, 0xFFE14A, 0.95f, S::Round, 0xE8382A, 0xFF9A8A, 0x3E8E3A, false, false},
        {"corn", "Corn", "Golden cobs that tower over the garden.", SU | AU, 8, 4, 60, 40, 1, 2, 10, 1, K::Corn, 0,
         0x58A83C, 0x7CC456, 0xF2D040, 0xE8B020, 0xD8B05A, 1.55f, S::Corn, 0xF2D040, 0x7CC456, 0x4E8E34, false, false},
        {"melon", "Melon", "Big, striped and ridiculously refreshing.", SU, 9, 0, 110, 60, 1, 1, 14, 3, K::Gourd, 1,
         0x3E8E3A, 0x5DB04A, 0x4DAA4A, 0x2F7A38, 0xFFE14A, 0.50f, S::Gourd, 0x4DAA4A, 0x2F7A38, 0x6B5A2A, false, false},
        {"blueberry", "Blueberry", "Tiny blue jewels, heavy on the bush.", SU, 7, 3, 50, 40, 2, 3, 6, 2, K::Bush, 1,
         0x357E3C, 0x4E9E4A, 0x3F4FC8, 0x8A9AF0, 0xFFFFFF, 0.60f, S::Berry, 0x3F4FC8, 0x9AA8FF, 0x357E3C, false, false},
        {"sunflower", "Sunflower", "Faces the sun all day long.", SU | AU, 8, 0, 70, 30, 1, 1, 0, 0, K::Sunflower, 0,
         0x3E8E3A, 0x5DB04A, 0xFFC81E, 0x6A3E1C, 0xFFE060, 1.70f, S::Sunflower, 0xFFC81E, 0x6A3E1C, 0x3E8E3A, false, false},
        {"chili", "Chili", "A little pepper with a big kick.", SU, 5, 3, 38, 25, 1, 3, 5, 0, K::Bush, 2,
         0x3E8E3A, 0x5DB04A, 0xD82020, 0xFF6030, 0xFFFFFF, 0.60f, S::Pepper, 0xD82020, 0xFF7A5A, 0x3E8E3A, false, false},
        // ---- autumn ----
        {"pumpkin", "Pumpkin", "The pride of every autumn patch.", AU, 9, 0, 120, 65, 1, 1, 0, 0, K::Gourd, 0,
         0x3E7E34, 0x5A9A44, 0xF28A1E, 0xC85A10, 0xFFC81E, 0.55f, S::Gourd, 0xF28A1E, 0xC25A10, 0x4E7A2A, false, false},
        {"potato", "Potato", "Hearty and reliable.", AU, 5, 0, 32, 18, 1, 3, 0, 0, K::Root, 2,
         0x4E8E3A, 0x6EAE4A, 0xC9A26A, 0xA8824C, 0xFFFFFF, 0.38f, S::Tuber, 0xC9A26A, 0x9A7440, 0xE8CC96, false, false},
        {"wheat", "Wheat", "Golden grain that sways in the breeze.", AU, 4, 0, 20, 10, 1, 2, 0, 0, K::Wheat, 0,
         0x8DB84A, 0xB8D060, 0xE2B24A, 0xF2D27A, 0xE2B24A, 1.00f, S::Ear, 0xE2B24A, 0xF2D27A, 0x9A8A3A, false, false},
        {"grapes", "Grapes", "Purple clusters hanging from a trellis.", AU, 8, 3, 75, 55, 2, 4, 8, 2, K::Trellis, 0,
         0x4E8E3A, 0x6EAE4A, 0x7A3FB0, 0xB27AE0, 0xFFFFFF, 1.60f, S::Grapes, 0x7A3FB0, 0xC49AF0, 0x4E8E3A, false, false},
        {"eggplant", "Eggplant", "Glossy purple and wonderfully plump.", AU, 5, 3, 45, 30, 1, 2, 0, 0, K::Bush, 3,
         0x3E8E3A, 0x5DB04A, 0x5A2A8A, 0x8A52C0, 0xC8A0F0, 0.65f, S::Round, 0x5A2A8A, 0xA878E0, 0x3E8E3A, false, false},
        {"cranberry", "Cranberry", "Tart red berries that love the cold.", AU, 7, 2, 55, 40, 2, 3, 5, 1, K::Bush, 4,
         0x2F6E3A, 0x4A8E4A, 0xC8203A, 0xFF6A7A, 0xFFFFFF, 0.40f, S::Berry, 0xC8203A, 0xFF8090, 0x2F6E3A, false, false},
        // ---- winter ----
        {"snowberry", "Snowberry", "Frosty white berries that glimmer in the cold.", WI, 6, 3, 65, 45, 2, 3, 6, 3, K::Bush, 5,
         0x4E8E7A, 0x7ECAB0, 0xF4F8FF, 0xBCE0FF, 0xFFFFFF, 0.55f, S::Berry, 0xD8E8FF, 0xFFFFFF, 0x4E9E8A, false, false},
        {"frostlily", "Frost Lily", "A glowing icy bloom. Magical at night.", WI, 6, 0, 90, 55, 1, 1, 0, 0, K::Flower, 1,
         0x4E9E9A, 0x7ECAC0, 0xA0E8FF, 0xFFFFFF, 0xE0FAFF, 0.55f, S::Bloom, 0xA0E8FF, 0xFFFFFF, 0x4E9E9A, true, false},
        {"turnip", "Turnip", "Purple-topped and plump.", WI, 4, 0, 30, 15, 1, 2, 5, 1, K::Root, 3,
         0x5A9E4A, 0x7ABE5A, 0xEADCF0, 0xB060C0, 0xFFFFFF, 0.34f, S::Bulb, 0xEADCF0, 0x5A9E4A, 0xB060C0, false, false},
        {"kale", "Kale", "Hardy dark leaves. Loves the frost.", WI, 4, 0, 28, 14, 1, 2, 5, 2, K::Rosette, 1,
         0x2F7A4A, 0x4E9E5E, 0x4E9E5E, 0x7ECA8A, 0xFFFFFF, 0.38f, S::Leafy, 0x2F7A4A, 0x4E9E5E, 0xA0D0A0, false, false},
        // ---- fruit trees (saplings; grow without watering, bear fruit in their season once mature) ----
        {"apple", "Apple", "Crisp and sweet, straight from the branch.", AU, 8, 3, 35, 300, 2, 4, 10, 2, K::Tree, 0,
         0x3E8E34, 0x58AA40, 0xD82A2A, 0xFF7A6A, 0xFFE8F0, 2.4f, S::Round, 0xD82A2A, 0xFF9A8A, 0x3E8E34, false, true},
        {"cherry", "Cherry", "Little red pairs of sweetness.", SP, 8, 3, 40, 320, 2, 4, 6, 1, K::Tree, 1,
         0x4EA03E, 0x6CC050, 0xC01030, 0xFF5A70, 0xFFB8D0, 2.4f, S::Round, 0xC01030, 0xFF7088, 0x4EA03E, false, true},
        {"peach", "Peach", "Soft, fuzzy and fragrant.", SU, 8, 3, 45, 340, 2, 4, 10, 2, K::Tree, 2,
         0x4A9A3A, 0x68B84E, 0xFFA878, 0xFFD0A8, 0xFFC0C8, 2.3f, S::Round, 0xFFA878, 0xFFD8B8, 0x3E8E34, false, true},
    };
}

std::vector<ForageDef> BuildForage()
{
    using F = ForageModel;
    using S = IconShape;
    using R = Region;
    // id, name, desc, regions, seasons, weight, sell, energy, health, rarity, model, c1, c2, c3, glow, icon, underground
    return {
        {"mushroom", "Wild Mushroom", "A brown-capped mushroom from the forest floor.", M({R::Forest, R::BirchForest, R::AutumnForest, R::Taiga, R::Swamp, R::Jungle}), SP | AU, 3.0f, 20, 6, 0, 0, F::Mushroom, 0xC8683A, 0xF0E4C8, 0xFFF0D8, false, S::Mushroom, false},
        {"chanterelle", "Chanterelle", "A golden, trumpet-shaped treat.", M({R::Forest, R::BirchForest, R::Taiga, R::CherryGrove}), SU | AU, 1.5f, 35, 8, 1, 1, F::Mushroom, 0xF0B030, 0xF8D878, 0xFFE8A0, false, S::Mushroom, false},
        {"morel", "Morel", "A honeycomb-capped spring delicacy.", M({R::Forest, R::Meadow, R::BirchForest}), SP, 1.2f, 45, 8, 1, 1, F::Mushroom, 0x8A6A4A, 0xE8D8B8, 0x5A4028, false, S::Mushroom, false},
        {"wild_garlic", "Wild Garlic", "Broad leaves with a gentle bite.", M({R::Forest, R::BirchForest, R::Meadow}), SP, 2.0f, 14, 4, 0, 0, F::Herb, 0x6BBE55, 0xDFF4D0, 0x4E8E3A, false, S::Herb, false},
        {"fiddlehead", "Fiddlehead", "A curled young fern frond.", M({R::Forest, R::Jungle, R::Swamp, R::Taiga}), SP, 1.8f, 18, 4, 0, 0, F::Shoot, 0x5CAA4A, 0xA0DC80, 0x3A7A32, false, S::Shoot, false},
        {"food.berries", "Wild Berries", "", M({R::Forest, R::BirchForest, R::Meadow, R::Plains, R::Taiga, R::Jungle}), SU | AU, 3.0f, 0, 0, 0, 0, F::Bush, 0x3F7A3A, 0xC8283A, 0xFF7A8A, false, S::Berry, false},
        {"mint", "Wild Mint", "Cool, fragrant leaves.", M({R::Meadow, R::Plains, R::River, R::Lake, R::Swamp}), SP | SU, 2.0f, 16, 4, 0, 0, F::Herb, 0x58C890, 0xB0F0D0, 0x3E9E70, false, S::Herb, false},
        {"lavender", "Lavender", "Soothing purple spikes.", M({R::Plains, R::Meadow, R::Savanna}), SU, 2.0f, 24, 0, 0, 0, F::Spikes, 0x9A7AD8, 0xC8B0F0, 0x5E8E4A, false, S::Herb, false},
        {"sage", "Sage", "Silvery-green leaves for cooking.", M({R::Plains, R::Savanna, R::Desert, R::Mountains}), SP | AU, 1.6f, 18, 4, 0, 0, F::Herb, 0x8EA88A, 0xC8DCC0, 0x6A8A60, false, S::Herb, false},
        {"dandelion", "Dandelion", "A sunny little weed.", M({R::Plains, R::Meadow, R::Savanna}), SP | SU, 3.0f, 8, 0, 0, 0, F::Flower, 0xFFD030, 0xFFF080, 0x4E9E3A, false, S::Bloom, false},
        {"daisy", "Daisy", "White petals around a sunny heart.", M({R::Plains, R::Meadow, R::BirchForest}), SP | SU, 3.0f, 10, 0, 0, 0, F::Flower, 0xFFFFFF, 0xFFD040, 0x4E9E3A, false, S::Bloom, false},
        {"cornflower", "Cornflower", "A deep blue wildflower.", M({R::Plains, R::Meadow}), SU, 2.0f, 12, 0, 0, 0, F::Flower, 0x4A6AE0, 0x8AA0FF, 0x4E9E3A, false, S::Bloom, false},
        {"poppy", "Poppy", "A scarlet bloom with a dark heart.", M({R::Plains, R::Meadow, R::Savanna}), SU, 2.0f, 12, 0, 0, 0, F::Flower, 0xE8302A, 0x302020, 0x4E9E3A, false, S::Bloom, false},
        {"cherry_blossom", "Cherry Blossom", "A fallen blossom spray, soft as a sigh.", M({R::CherryGrove}), SP, 4.0f, 30, 0, 0, 1, F::Blossom, 0xFFB8D4, 0xFFE0EC, 0x7A4A3A, false, S::Bloom, false},
        {"maple_leaf", "Maple Leaf", "Fiery red and orange.", M({R::AutumnForest, R::Forest, R::BirchForest}), AU, 3.5f, 12, 0, 0, 0, F::Leaf, 0xE8501A, 0xFFB030, 0x7A2A10, false, S::Leaf, false},
        {"acorn", "Acorn", "Squirrels hoard these.", M({R::Forest, R::AutumnForest, R::BirchForest}), AU, 3.0f, 10, 3, 0, 0, F::Nut, 0x9A6A3A, 0xC09050, 0xE0B070, false, S::Acorn, false},
        {"nut", "Hazelnut", "A crunchy woodland nut.", M({R::Forest, R::Taiga, R::AutumnForest, R::Jungle}), AU, 2.5f, 14, 4, 0, 0, F::Nut, 0xB88A50, 0xD8AE70, 0xF0D090, false, S::Acorn, false},
        {"pinecone", "Pinecone", "Scaly and resinous.", M({R::Taiga, R::Snow, R::Forest, R::Mountains}), 0, 2.5f, 10, 0, 0, 0, F::Cone, 0x8A5A32, 0xB88A58, 0x5A3A22, false, S::Cone, false},
        {"holly", "Holly Berries", "Bright berries on prickly leaves.", M({R::Taiga, R::Snow, R::Forest}), WI, 2.5f, 22, 0, 0, 0, F::Bush, 0x2E6E3A, 0xD82A2A, 0xFF7A7A, false, S::Berry, false},
        {"snow_crystal", "Snow Crystal", "A perfect, glittering snowflake.", M({R::Snow, R::SnowyPeaks, R::Taiga}), WI, 2.0f, 40, 0, 0, 1, F::Crystal, 0xB8E8FF, 0xFFFFFF, 0x7AB8E8, true, S::Crystal, false},
        {"winter_root", "Winter Root", "A starchy root dug from frosty soil.", M({R::Snow, R::Taiga, R::Mountains}), WI, 2.0f, 16, 5, 0, 0, F::Herb, 0x6E9E5A, 0xA0C890, 0xA88060, false, S::Root, false},
        {"seashell", "Seashell", "Polished smooth by the tide.", M({R::Beach}), 0, 4.0f, 15, 0, 0, 0, F::Shell, 0xF4D8C8, 0xFFF0E8, 0xD8A890, false, S::Shell, false},
        {"starfish", "Starfish", "Five arms and a lot of charm.", M({R::Beach, R::Ocean}), 0, 2.0f, 25, 0, 0, 0, F::Star, 0xF08050, 0xFFB890, 0xFFE0C0, false, S::Starfish, false},
        {"clam", "Clam", "Closed up tight. Maybe a pearl inside?", M({R::Beach, R::River, R::Lake}), 0, 2.0f, 20, 0, 0, 0, F::Shell, 0xB8B0C8, 0xE8E0F0, 0x8A82A0, false, S::Shell, false},
        {"coral", "Coral Fragment", "A pink branch washed ashore.", M({R::Beach}), 0, 1.0f, 35, 0, 0, 1, F::Spikes, 0xF06A8A, 0xFFA0B8, 0xB84060, false, S::Crystal, false},
        {"cactus_fruit", "Cactus Fruit", "A sweet pink prickly pear.", M({R::Desert, R::Savanna}), SU | AU, 2.5f, 22, 6, 0, 0, F::Bush, 0x4E9A4A, 0xE04A8A, 0xFF8AB8, false, S::Pad, false},
        {"cactus_flower", "Cactus Flower", "Blooms for just a few days.", M({R::Desert}), SP | SU, 2.0f, 28, 0, 0, 0, F::Flower, 0xFF8AC0, 0xFFE060, 0x4E9A4A, false, S::Bloom, false},
        {"desert_rose", "Desert Rose", "Sand crystals shaped like petals.", M({R::Desert}), 0, 1.0f, 45, 0, 0, 1, F::Blossom, 0xE8A890, 0xF8D8C8, 0xB87860, false, S::Bloom, false},
        {"cattail", "Cattail", "A fuzzy brown spike by the water.", M({R::Swamp, R::River, R::Lake}), 0, 3.0f, 10, 0, 0, 0, F::Reed, 0x4E8E3A, 0x6A4028, 0xA07048, false, S::Reed, false},
        {"orchid", "Jungle Orchid", "An elegant tropical bloom.", M({R::Jungle, R::BambooJungle, R::Swamp}), 0, 1.5f, 40, 0, 0, 1, F::Flower, 0xE060E0, 0xFFF0A0, 0x3E8E3A, false, S::Bloom, false},
        {"bamboo_shoot", "Bamboo Shoot", "Tender and tasty.", M({R::BambooJungle, R::Jungle}), SP, 3.0f, 18, 5, 0, 0, F::Shoot, 0xD8C088, 0xF0E0B0, 0x8A7040, false, S::Shoot, false},
        {"passion_fruit", "Passion Fruit", "Wrinkly purple outside, tangy inside.", M({R::Jungle, R::BambooJungle}), SU | AU, 1.5f, 28, 7, 1, 0, F::Bush, 0x3E8E3A, 0x8A3A9A, 0xC890D0, false, S::Round, false},
        {"alpine_flower", "Alpine Flower", "A hardy blue flower from high places.", M({R::Mountains, R::SnowyPeaks, R::Taiga}), SU, 2.0f, 35, 0, 0, 1, F::Flower, 0xA0C8FF, 0xFFFFFF, 0x5E9E6A, false, S::Bloom, false},
        {"glow_mushroom", "Glow Cap", "A softly glowing cave mushroom.", M({R::Caves, R::LostJungle, R::AncientCity}), 0, 4.0f, 30, 6, 2, 1, F::Mushroom, 0x40E0C0, 0xC8FFF0, 0xFFFFFF, true, S::Mushroom, true},
        {"quartz", "Rose Quartz Cluster", "A blushing crystal cluster.", M({R::Caves}), 0, 1.5f, 50, 0, 0, 1, F::Crystal, 0xF0A8C8, 0xFFE0F0, 0xB87090, false, S::Crystal, true},
        {"crystal_bloom", "Crystal Bloom", "A flower grown from pure crystal.", M({R::CrystalCaverns}), 0, 3.0f, 70, 0, 0, 2, F::Crystal, 0x80C8FF, 0xE0F4FF, 0x4880D0, true, S::Crystal, true},
        {"lumifern", "Lumifern", "A fern that glows green in the dark.", M({R::LostJungle}), 0, 3.0f, 40, 4, 0, 1, F::Herb, 0x60FF90, 0xC0FFD8, 0x30A860, true, S::Herb, true},
        {"ember_cap", "Ember Cap", "Warm to the touch, like a coal.", M({R::MagmaDepths}), 0, 3.0f, 60, 0, 0, 2, F::Mushroom, 0xFF6A20, 0xFFC060, 0xFFE8A0, true, S::Mushroom, true},
        {"sulfur_flower", "Sulfur Bloom", "Yellow petals dusted with sulfur.", M({R::MagmaDepths}), 0, 2.0f, 55, 0, 0, 1, F::Flower, 0xF0E040, 0xFFFFA0, 0x8A7A20, true, S::Bloom, true},
        {"dream_bloom", "Dream Bloom", "It hums a lullaby when you hold it.", M({R::DreamRealm}), 0, 3.0f, 90, 0, 0, 3, F::Flower, 0xC8A0FF, 0xFFFFFF, 0x7A60C0, true, S::Bloom, true},
        {"stardust", "Stardust Orb", "A fallen wisp of starlight.", M({R::DreamRealm}), 0, 1.5f, 120, 0, 0, 3, F::Orb, 0xFFE8A0, 0xFFFFFF, 0xC8A0FF, true, S::Crystal, true},
        {"cloud_blossom", "Cloud Blossom", "A fluffy flower that floats on air.", M({R::SkyIslands}), 0, 3.0f, 80, 0, 0, 2, F::Blossom, 0xFFFFFF, 0xC8E8FF, 0xFFD8F0, true, S::Bloom, false},
    };
}

std::vector<RelicDef> BuildRelics()
{
    using S = IconShape;
    using R = Region;
    // id, name, desc, sell, rarity, regions, weight, icon, c1, c2, c3, glow
    return {
        {"ancient_coin", "Ancient Coin", "Stamped with a long-forgotten king.", 60, 0, 0, 3.0f, S::Coin, 0xC8A040, 0xF0D880, 0x6A5020, false},
        {"fossil_fern", "Fossil Fern", "A fern pressed into stone for ages.", 90, 1, M({R::Mountains, R::Caves, R::Desert, R::Forest, R::Taiga}), 2.0f, S::Fossil, 0x9A8A78, 0xC8B8A0, 0x5A4A3A, false},
        {"amber", "Amber", "Golden resin with a tiny bug inside.", 120, 2, M({R::Forest, R::Taiga, R::Jungle, R::BirchForest}), 1.2f, S::Amber, 0xE8A020, 0xFFD870, 0x5A3A10, false},
        {"old_compass", "Old Compass", "The needle still points somewhere.", 110, 1, 0, 1.6f, S::Compass, 0xA87838, 0xF0E8D0, 0x303030, false},
        {"dream_shard", "Dream Shard", "A sliver of a dream, humming softly.", 400, 4, M({R::DreamRealm, R::SkyIslands}), 0.5f, S::Shard, 0xC8A0FF, 0xF0E0FF, 0x7050C0, true},
        {"clay_tablet", "Clay Tablet", "Covered in tiny, careful writing.", 80, 1, M({R::Desert, R::Savanna, R::Plains, R::AncientCity}), 2.0f, S::Tablet, 0xC88A5A, 0xE8B888, 0x6A4A30, false},
        {"arrowhead", "Arrowhead", "Chipped by hand, long ago.", 50, 0, 0, 3.0f, S::Arrowhead, 0x8A8A8A, 0xC8C8C8, 0x505050, false},
        {"bronze_mirror", "Bronze Mirror", "Dull, but it still reflects a face.", 150, 2, 0, 1.0f, S::Mirror, 0xB87A38, 0xA8E0E8, 0x6A4018, false},
        {"jade_comb", "Jade Comb", "Carved from a single piece of jade.", 130, 2, M({R::BambooJungle, R::Jungle, R::CherryGrove}), 1.2f, S::Comb, 0x58C890, 0xA8F0D0, 0x2E8A5E, false},
        {"golden_idol", "Golden Idol", "Heavier than it looks, and smiling.", 300, 3, M({R::Jungle, R::LostJungle, R::Desert, R::AncientCity}), 0.6f, S::Idol, 0xF0C030, 0xFFE880, 0x9A7010, false},
        {"trilobite", "Trilobite Fossil", "An ancient sea creature in stone.", 100, 1, M({R::Beach, R::Mountains, R::Caves, R::River}), 2.0f, S::Fossil, 0x706860, 0xA89888, 0x403830, false},
        {"pearl_necklace", "Pearl Necklace", "A string of perfect pearls.", 220, 3, M({R::Beach, R::Ocean, R::River, R::Lake}), 0.7f, S::Pearls, 0xF8F0F0, 0xA07A5A, 0xFFFFFF, false},
        {"rune_stone", "Rune Stone", "Its rune glows when you hold it.", 140, 2, M({R::Mountains, R::Caves, R::AncientCity, R::Taiga, R::Snow}), 1.0f, S::Rune, 0x7A7A8A, 0x60E0FF, 0x40404A, true},
        {"music_box", "Music Box", "It still plays a faint lullaby.", 250, 3, 0, 0.5f, S::MusicBox, 0x8A5A32, 0xE8C060, 0x4A2E18, false},
        {"painted_vase", "Painted Vase", "Fine clay with a blue pattern.", 90, 1, 0, 2.0f, S::Vase, 0xC8784A, 0x3A6AA8, 0x6A3A20, false},
        {"dino_tooth", "Giant Tooth", "From something that was very, very big.", 180, 2, M({R::Savanna, R::Desert, R::Mountains, R::Caves, R::Swamp}), 0.9f, S::Tooth, 0xE8E0C8, 0xFFFFFF, 0xA89878, false},
        {"star_chart", "Star Chart", "Maps the constellations of long ago.", 170, 2, M({R::Mountains, R::SnowyPeaks, R::SkyIslands, R::AncientCity}), 0.9f, S::StarChart, 0xE0D0A0, 0x3A4A8A, 0x8A7A50, false},
    };
}
} // namespace

std::vector<CropDef>& Crops()
{
    static std::vector<CropDef> v = BuildCrops();
    return v;
}
std::vector<ForageDef>& ForageDefs()
{
    static std::vector<ForageDef> v = BuildForage();
    return v;
}
std::vector<RelicDef>& Relics()
{
    static std::vector<RelicDef> v = BuildRelics();
    return v;
}

void RegisterCropContent()
{
    for (CropDef& c : Crops())
    {
        std::string seasons = SeasonList(c.seasons);
        // Seed / sapling
        ItemDef seed;
        seed.key = std::string(c.tree ? "sapling." : "seed.") + c.id;
        seed.name = SeedName(c);
        seed.category = ItemCategory::Seed;
        if (c.tree)
            seed.description = std::string("Plant on grass. Grows into a ") + c.name + " tree and bears fruit in " + seasons + ".";
        else
            seed.description = std::string("Plant in tilled soil in ") + seasons + ". Ripe after " + std::to_string(c.days) + " watered days" +
                               (c.regrow > 0 ? ", then regrows." : ".");
        seed.maxStack = 99;
        seed.buyPrice = c.seedPrice;
        seed.sellPrice = c.seedPrice / 2;
        seed.seasons = c.seasons;
        seed.rarity = c.tree ? 1 : 0;
        seed.iconColor = c.fruit | 0xFF000000u;
        seed.paintIcon = c.tree ? MakeFarmIcon(IconShape::Herb, c.leaf2, c.leaf, 0x7A5230)
                                : MakeFarmIcon(IconShape::Seeds, c.fruit, 0xE8D8B0, 0x5A3A1A);
        seed.flags = ITEMF_GIFTABLE;
        c.seedItem = Items::Register(seed);

        // Harvested crop
        ItemDef crop;
        crop.key = std::string("crop.") + c.id;
        crop.name = c.name;
        crop.description = c.desc;
        crop.category = ItemCategory::Crop;
        crop.maxStack = 99;
        crop.sellPrice = c.sell;
        crop.seasons = c.seasons;
        crop.rarity = c.sell >= 100 ? 1 : 0;
        crop.energy = c.energy;
        crop.health = c.health;
        crop.iconColor = c.fruit | 0xFF000000u;
        crop.paintIcon = MakeFarmIcon(c.icon, c.ic1, c.ic2, c.ic3, c.glowIcon);
        crop.flags = ITEMF_GIFTABLE | (c.energy > 0 ? ITEMF_EDIBLE : 0u) | (c.glowIcon ? ITEMF_GLOWS : 0u);
        c.cropItem = Items::Register(crop);
    }
}

int CropIndexForSeed(ItemId seed)
{
    if (seed == ITEM_NONE) return -1;
    const auto& v = Crops();
    for (size_t i = 0; i < v.size(); ++i)
        if (v[i].seedItem == seed) return static_cast<int>(i);
    return -1;
}

void RegisterForageContent()
{
    for (ForageDef& f : ForageDefs())
    {
        if (std::strchr(f.id, '.') || !std::strcmp(f.id, "food.berries"))
        {
            f.item = Items::Find(f.id);
            if (f.item != ITEM_NONE) continue;
        }
        std::string key = std::strchr(f.id, '.') ? std::string(f.id) : std::string("forage.") + f.id;
        ItemDef d;
        d.key = key;
        d.name = f.name;
        d.description = f.desc;
        d.category = ItemCategory::Forage;
        d.maxStack = 99;
        d.sellPrice = f.sell;
        d.seasons = f.seasons;
        d.rarity = f.rarity;
        d.energy = f.energy;
        d.health = f.health;
        d.iconColor = f.c1 | 0xFF000000u;
        d.paintIcon = MakeFarmIcon(f.icon, f.c1, f.c2, f.c3, f.glow);
        d.flags = ITEMF_GIFTABLE | (f.energy > 0 ? ITEMF_EDIBLE : 0u) | (f.glow ? ITEMF_GLOWS : 0u);
        f.item = Items::Register(d);
    }
}

void RegisterRelicContent()
{
    for (RelicDef& r : Relics())
    {
        ItemDef d;
        d.key = std::string("relic.") + r.id;
        d.name = r.name;
        d.description = r.desc;
        d.category = ItemCategory::Relic;
        d.maxStack = 20;
        d.sellPrice = r.sell;
        d.rarity = r.rarity;
        d.iconColor = r.c1 | 0xFF000000u;
        d.paintIcon = MakeFarmIcon(r.icon, r.c1, r.c2, r.c3, r.glow);
        d.flags = ITEMF_GIFTABLE | ITEMF_DONATABLE | (r.glow ? ITEMF_GLOWS : 0u);
        r.item = Items::Register(d);
    }
}
} // namespace Farm
