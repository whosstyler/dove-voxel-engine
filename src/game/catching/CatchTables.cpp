#include "game/catching/CatchTables.h"

#include <iterator>

namespace Catch
{
uint32_t HabitatMask(Dimension dim, Region r)
{
    switch (dim)
    {
    case Dimension::Crystal: return H_CRYSTAL;
    case Dimension::LostJungle: return H_LOSTJUNGLE | H_JUNGLE;
    case Dimension::Magma: return H_MAGMA;
    case Dimension::Dream: return H_DREAM;
    case Dimension::Sky: return H_SKY;
    default: break;
    }
    switch (r)
    {
    case Region::Ocean: return H_OCEAN;
    case Region::Beach: return H_BEACH;
    case Region::Plains:
    case Region::Meadow:
    case Region::Savanna: return H_PLAINS;
    case Region::Forest:
    case Region::BirchForest:
    case Region::AutumnForest: return H_FOREST;
    case Region::CherryGrove: return H_CHERRY;
    case Region::Jungle:
    case Region::BambooJungle: return H_JUNGLE;
    case Region::Swamp: return H_SWAMP;
    case Region::Desert: return H_DESERT;
    case Region::Taiga:
    case Region::Snow:
    case Region::SnowyPeaks: return H_SNOW;
    case Region::Mountains: return H_MOUNTAIN;
    case Region::River: return H_RIVER;
    case Region::Lake: return H_LAKE;
    case Region::Caves: return H_CAVE;
    case Region::CrystalCaverns: return H_CRYSTAL;
    case Region::LostJungle:
    case Region::AncientCity: return H_LOSTJUNGLE | H_JUNGLE;
    case Region::MagmaDepths: return H_MAGMA;
    case Region::DreamRealm: return H_DREAM;
    case Region::SkyIslands: return H_SKY;
    default: return H_PLAINS;
    }
}

namespace
{
constexpr uint8_t SP = SEASON_BIT_SPRING, SU = SEASON_BIT_SUMMER, AU = SEASON_BIT_AUTUMN, WI = SEASON_BIT_WINTER;
constexpr auto Std = FishShape::Std;
constexpr auto Long = FishShape::Long;
constexpr auto Round = FishShape::Round;
constexpr auto Flat = FishShape::Flat;
constexpr auto Jelly = FishShape::Jelly;
constexpr auto Angler = FishShape::Angler;
constexpr auto Tall = FishShape::Tall;
constexpr auto NoPat = FishPattern::None;
constexpr auto Stripes = FishPattern::Stripes;
constexpr auto Spots = FishPattern::Spots;
constexpr auto Band = FishPattern::Band;
constexpr auto Belly = FishPattern::Belly;
constexpr auto Speckle = FishPattern::Speckle;
constexpr auto WAny = WeatherPref::Any;
constexpr auto WRain = WeatherPref::Rain;
constexpr auto WClear = WeatherPref::Clear;

FishDef g_fish[] = {
    // ---- fresh water ----
    {"fish.silver_minnow", "Silver Minnow", "A tiny shimmering fish that darts in the shallows.", H_FRESH, 0, -1, -1, WAny, 3, 8, 0, 20, 0.15f,
     Std, NoPat, Rgb(0xA9B8C4), Rgb(0xE8EEF2), Rgb(0x8FA2B2), Rgb(0x6E8496), false},
    {"fish.bluegill", "Bluegill", "A round little pond fish with a sky-blue chin.", H_PLAINS | H_FOREST | H_CHERRY | H_LAKE | H_RIVER, 0, -1, -1,
     WAny, 10, 24, 0, 45, 0.30f, Tall, Band, Rgb(0x6C8F5A), Rgb(0xE6C25A), Rgb(0x5B7A4C), Rgb(0x3E5A8A), false},
    {"fish.carp", "Carp", "Big, gold-scaled and always hungry.", H_PLAINS | H_FOREST | H_LAKE | H_RIVER | H_SWAMP | H_CHERRY, 0, -1, -1, WAny, 30,
     80, 0, 75, 0.35f, Std, Speckle, Rgb(0xC79A4A), Rgb(0xEAD7A0), Rgb(0xB57F3A), Rgb(0x8F5E26), false},
    {"fish.perch", "Perch", "Green stripes and a spiky back fin.", H_LAKE | H_RIVER | H_FOREST | H_PLAINS | H_MOUNTAIN, 0, -1, -1, WAny, 15, 40, 0,
     60, 0.35f, Std, Stripes, Rgb(0x8AAE4E), Rgb(0xF0E6A4), Rgb(0xE08A3C), Rgb(0x4B6B2C), false},
    {"fish.river_trout", "River Trout", "Speckled and quick, it loves cold, fast water.", H_RIVER | H_MOUNTAIN | H_FOREST | H_SNOW, SP | SU | AU, -1,
     -1, WAny, 25, 60, 1, 95, 0.45f, Std, Spots, Rgb(0x9DB07A), Rgb(0xF2E4C0), Rgb(0xC98A5A), Rgb(0xC0504A), false},
    {"fish.salmon", "Salmon", "Swims upstream in autumn, strong and silver-pink.", H_RIVER | H_LAKE | H_SNOW | H_OCEAN, AU, -1, -1, WAny, 50, 100, 2,
     170, 0.55f, Std, Belly, Rgb(0xD97E78), Rgb(0xF6C9BE), Rgb(0xB85C58), Rgb(0x8E3E3E), false},
    {"fish.pike", "Pike", "A long ambush hunter with a toothy grin.", H_LAKE | H_RIVER | H_SWAMP | H_FOREST, 0, 17, 9, WAny, 60, 130, 2, 190, 0.60f,
     Long, Spots, Rgb(0x6B8A4A), Rgb(0xDCE0B0), Rgb(0x5A7A3C), Rgb(0xD6D08A), false},
    {"fish.catfish", "Catfish", "Whiskered night prowler of muddy waters.", H_LAKE | H_RIVER | H_SWAMP | H_JUNGLE, 0, 18, 6, WAny, 40, 110, 2, 210,
     0.50f, Std, NoPat, Rgb(0x6F6458), Rgb(0xC9BCA6), Rgb(0x55493E), Rgb(0x3E352C), false},
    {"fish.koi", "Koi", "A graceful pond jewel in white, orange and red.", H_CHERRY | H_PLAINS | H_LAKE, 0, -1, -1, WAny, 25, 70, 3, 380, 0.50f,
     Std, Spots, Rgb(0xF4EEE4), Rgb(0xFFFFFF), Rgb(0xF0A060), Rgb(0xE0503A), false},
    {"fish.goldfish", "Goldfish", "A shiny orange charmer with flowing fins.", H_PLAINS | H_CHERRY | H_LAKE, 0, -1, -1, WAny, 8, 20, 2, 130, 0.30f,
     Tall, NoPat, Rgb(0xF5A02E), Rgb(0xFFD27A), Rgb(0xF58A2A), Rgb(0xD9701C), false},
    {"fish.sturgeon", "Sturgeon", "An ancient giant of the deep river bends.", H_RIVER | H_LAKE, SP | AU, -1, -1, WAny, 100, 230, 3, 650, 0.80f,
     Long, Band, Rgb(0x7B8590), Rgb(0xD9D4C6), Rgb(0x5E6872), Rgb(0xA8A090), false},
    {"fish.grayling", "Mountain Grayling", "A sail-finned beauty of the chilly streams.", H_MOUNTAIN | H_SNOW | H_RIVER, 0, -1, -1, WAny, 20, 45, 1,
     130, 0.40f, Std, Spots, Rgb(0x8E9AAE), Rgb(0xDDE2EA), Rgb(0x7C5FA8), Rgb(0x5A4684), false},
    // ---- swamp ----
    {"fish.mudfish", "Mudfish", "Sleepy and slimy, it hides in the swamp mud.", H_SWAMP, 0, -1, -1, WAny, 15, 45, 0, 40, 0.30f, Std, Speckle,
     Rgb(0x6E6A3C), Rgb(0xB5AE72), Rgb(0x58542E), Rgb(0x44401E), false},
    {"fish.bog_eel", "Bog Eel", "Wriggles about the swamp after dark.", H_SWAMP | H_JUNGLE, 0, 19, 5, WAny, 40, 110, 1, 160, 0.55f, Long, Belly,
     Rgb(0x4E5A3A), Rgb(0xC4BE80), Rgb(0x3E4A2C), Rgb(0x8A9A5A), false},
    {"fish.marsh_gar", "Marsh Gar", "Rain-loving relic with an armoured, spotted hide.", H_SWAMP | H_LAKE | H_LOSTJUNGLE, 0, -1, -1, WRain, 70, 150,
     3, 290, 0.70f, Long, Spots, Rgb(0x5C7048), Rgb(0xD6D2A0), Rgb(0x48583A), Rgb(0x2E3A22), false},
    // ---- snow ----
    {"fish.ice_char", "Ice Char", "Pale and hardy, it thrives in freezing water.", H_SNOW, 0, -1, -1, WAny, 20, 50, 1, 110, 0.40f, Std, Belly,
     Rgb(0x8EB4D0), Rgb(0xF4F8FC), Rgb(0xB8D4E8), Rgb(0xF08A7A), false},
    {"fish.frostfin", "Frostfin", "Its fins glitter like frost on a winter window.", H_SNOW | H_MOUNTAIN, WI, -1, -1, WAny, 15, 35, 2, 270, 0.55f,
     Tall, Band, Rgb(0xBEE0F4), Rgb(0xFFFFFF), Rgb(0x8CCBF0), Rgb(0x6AA8E0), false},
    {"fish.aurora_trout", "Aurora Trout", "Glows in ribbons of green and violet under the night sky.", H_SNOW, 0, 19, 5, WAny, 30, 60, 3, 520, 0.65f,
     Std, Stripes, Rgb(0x5FD6B0), Rgb(0xC9F6E8), Rgb(0xB57AF0), Rgb(0x7AF0C8), true},
    // ---- jungle ----
    {"fish.piranha", "Piranha", "Small, red-bellied and extremely snappy.", H_JUNGLE | H_LOSTJUNGLE, 0, -1, -1, WAny, 15, 35, 1, 150, 0.55f, Tall,
     Belly, Rgb(0x6A7A8A), Rgb(0xE05A3C), Rgb(0x50606E), Rgb(0xD04A30), false},
    {"fish.arapaima", "Arapaima", "A colossal river monster with scarlet-edged scales.", H_JUNGLE | H_LOSTJUNGLE, 0, -1, -1, WAny, 150, 300, 3, 720,
     0.85f, Long, Speckle, Rgb(0x6A8A7A), Rgb(0xD8C0A0), Rgb(0xB84A3A), Rgb(0xC8503C), false},
    {"fish.neon_tetra", "Neon Tetra", "A flash of electric blue and ruby.", H_JUNGLE | H_LOSTJUNGLE, 0, -1, -1, WAny, 2, 5, 1, 95, 0.25f, Std, Stripes,
     Rgb(0x3A8CF0), Rgb(0xF2F2F6), Rgb(0xA8C4E0), Rgb(0xF0384A), true},
    {"fish.jewel_cichlid", "Jewel Cichlid", "Scales that shimmer like polished gems.", H_JUNGLE | H_LOSTJUNGLE, 0, -1, -1, WAny, 10, 25, 2, 250, 0.50f,
     Tall, Spots, Rgb(0xE0503C), Rgb(0xF2A890), Rgb(0xB83A2E), Rgb(0x6AE0E0), false},
    // ---- desert ----
    {"fish.oasis_tilapia", "Oasis Tilapia", "Tough little fish of the desert pools.", H_DESERT, 0, -1, -1, WAny, 15, 40, 0, 80, 0.30f, Std, NoPat,
     Rgb(0xC8B48A), Rgb(0xF0E4C0), Rgb(0xB89E6C), Rgb(0xE0A050), false},
    {"fish.sun_pupfish", "Sun Pupfish", "A rare golden sparkle that only bites in full sun.", H_DESERT, 0, 9, 17, WClear, 3, 6, 2, 220, 0.45f, Round,
     Band, Rgb(0xF2C84A), Rgb(0xFFF0B0), Rgb(0xE8A82E), Rgb(0x5A9AE0), false},
    // ---- ocean ----
    {"fish.sardine", "Sardine", "Silvery and quick, always in a crowd.", H_SALT, 0, -1, -1, WAny, 12, 25, 0, 30, 0.20f, Std, Stripes, Rgb(0x8EA8C0),
     Rgb(0xE8F0F8), Rgb(0x6E88A0), Rgb(0x4A6480), false},
    {"fish.mackerel", "Mackerel", "Wavy stripes on a streamlined back.", H_SALT, 0, -1, -1, WAny, 25, 50, 0, 65, 0.30f, Std, Stripes, Rgb(0x4E8EA8),
     Rgb(0xE8F0F0), Rgb(0x3E7890), Rgb(0x24485C), false},
    {"fish.sea_bass", "Sea Bass", "A solid, tasty catch from the coastal swell.", H_SALT, 0, -1, -1, WAny, 40, 90, 1, 115, 0.40f, Std, NoPat,
     Rgb(0x7A8A98), Rgb(0xDDE4E8), Rgb(0x5E6E7C), Rgb(0x48565F), false},
    {"fish.tuna", "Tuna", "A powerful summer swimmer built for speed.", H_OCEAN, SU, -1, -1, WAny, 100, 250, 3, 520, 0.80f, Std, Band, Rgb(0x3A5A8A),
     Rgb(0xDCE4EC), Rgb(0xF0D04A), Rgb(0xF0D04A), false},
    {"fish.clownfish", "Clownfish", "Orange with white bands, at home among the reefs.", H_OCEAN | H_BEACH, 0, 8, 18, WAny, 8, 14, 2, 170, 0.35f,
     Tall, Band, Rgb(0xF2742A), Rgb(0xF8A060), Rgb(0xE8601E), Rgb(0xFFFFFF), false},
    {"fish.pufferfish", "Pufferfish", "Round and prickly when startled.", H_SALT, 0, -1, -1, WAny, 15, 40, 2, 230, 0.50f, Round, Spots, Rgb(0xE6C46A),
     Rgb(0xFCF0C8), Rgb(0xD4A850), Rgb(0x8A6A2E), false},
    {"fish.swordfish", "Swordfish", "The legend of the open sea.", H_OCEAN, 0, -1, -1, WAny, 150, 300, 4, 820, 0.90f, Long, Belly, Rgb(0x4A5E8A),
     Rgb(0xE4EAF2), Rgb(0x34466A), Rgb(0x8A9AB8), false},
    {"fish.stingray", "Stingray", "Glides along the sea floor after dark.", H_OCEAN | H_BEACH, 0, 19, 5, WAny, 60, 200, 3, 380, 0.60f, Flat, Spots,
     Rgb(0x8A7A9A), Rgb(0xE8E0EE), Rgb(0x6E6080), Rgb(0xC8B8DA), false},
    {"fish.anglerfish", "Anglerfish", "Lures its dinner with a little lantern.", H_OCEAN, 0, 20, 4, WAny, 30, 100, 3, 620, 0.70f, Angler, Spots,
     Rgb(0x5A4A5A), Rgb(0x8A7088), Rgb(0x453848), Rgb(0xFFE070), true},
    // ---- caves ----
    {"fish.cave_blindfish", "Cave Blindfish", "Pale and eyeless, it feels its way through the dark.", H_CAVE | H_CRYSTAL, 0, -1, -1, WAny, 6, 14, 1,
     120, 0.35f, Std, NoPat, Rgb(0xE6C8C0), Rgb(0xF8EAE4), Rgb(0xD8B4AC), Rgb(0xE6C8C0), false},
    {"fish.glow_cavefish", "Glow Cavefish", "A soft blue lantern in the underground pools.", H_CAVE, 0, -1, -1, WAny, 8, 20, 2, 280, 0.50f, Std,
     Stripes, Rgb(0x5AB8F0), Rgb(0xB8E4FA), Rgb(0x8AD0FA), Rgb(0x4A8AE0), true},
    {"fish.stone_loach", "Stone Loach", "Mottled like the rocks it hides beneath.", H_CAVE | H_CRYSTAL, 0, -1, -1, WAny, 10, 25, 0, 90, 0.30f, Long,
     Speckle, Rgb(0x8A8070), Rgb(0xCEC4AA), Rgb(0x6E6458), Rgb(0x58503E), false},
    {"fish.ghost_catfish", "Ghost Catfish", "See-through and silent. Almost not there at all.", H_CAVE | H_LOSTJUNGLE, 0, -1, -1, WAny, 30, 70, 3, 410,
     0.65f, Std, NoPat, Rgb(0xD4E4F0), Rgb(0xF4FAFF), Rgb(0xB8CCDC), Rgb(0xA0B8CC), true},
    // ---- crystal caverns ----
    {"fish.crystal_guppy", "Crystal Guppy", "Its tail refracts light like a tiny prism.", H_CRYSTAL, 0, -1, -1, WAny, 3, 8, 2, 260, 0.40f, Std,
     Stripes, Rgb(0xC878F0), Rgb(0xF0D0FF), Rgb(0x7AE0F0), Rgb(0xFFFFFF), true},
    {"fish.prism_carp", "Prism Carp", "Scales of living crystal glitter in every colour.", H_CRYSTAL, 0, -1, -1, WAny, 25, 60, 3, 540, 0.65f, Std,
     Speckle, Rgb(0x78D8F0), Rgb(0xE8F8FF), Rgb(0xF080D0), Rgb(0xFFF080), true},
    // ---- lost jungle ----
    {"fish.emerald_gar", "Emerald Gar", "A relic of the ancient swamps, green as an emerald.", H_LOSTJUNGLE, 0, -1, -1, WAny, 60, 140, 3, 470, 0.70f,
     Long, Speckle, Rgb(0x2FA868), Rgb(0xBFE8B0), Rgb(0x1E8050), Rgb(0xA8F0C0), false},
    // ---- magma ----
    {"fish.lava_eel", "Lava Eel", "Swims through molten rock as if it were water.", H_MAGMA, 0, -1, -1, WAny, 80, 200, 3, 700, 0.80f, Long, Stripes,
     Rgb(0x6A2A1E), Rgb(0xF0702A), Rgb(0xE05020), Rgb(0xFFC040), true},
    {"fish.ember_minnow", "Ember Minnow", "A tiny spark that darts through the lava.", H_MAGMA, 0, -1, -1, WAny, 4, 9, 1, 150, 0.40f, Std, NoPat,
     Rgb(0xF0602A), Rgb(0xFFC060), Rgb(0xFF8A30), Rgb(0xFFE080), true},
    {"fish.cinder_carp", "Cinder Carp", "Grey as ash with a smouldering heart.", H_MAGMA, 0, -1, -1, WAny, 25, 60, 2, 380, 0.60f, Std, Speckle,
     Rgb(0x4A4440), Rgb(0xE06A30), Rgb(0x6A3A2A), Rgb(0xFF9A40), true},
    {"fish.obsidian_piranha", "Obsidian Piranha", "Glassy black, with eyes like embers.", H_MAGMA, 0, -1, -1, WAny, 15, 30, 3, 600, 0.75f, Tall,
     Belly, Rgb(0x201828), Rgb(0x5A2A5A), Rgb(0x3A2A48), Rgb(0xFF5030), true},
    // ---- dream realm ----
    {"fish.dream_fish", "Dream Fish", "Drifts between waking and sleep, trailing starlight.", H_DREAM, 0, -1, -1, WAny, 20, 50, 3, 750, 0.60f, Tall,
     Stripes, Rgb(0xB89AF0), Rgb(0xF0E0FF), Rgb(0xF0A0E0), Rgb(0x9AE0F0), true},
    {"fish.starlight_guppy", "Starlight Guppy", "Tiny, glittering and impossible to catch twice.", H_DREAM, 0, -1, -1, WAny, 3, 7, 2, 330, 0.45f, Std,
     Speckle, Rgb(0x6A7AE0), Rgb(0xD0D8FF), Rgb(0xFFE890), Rgb(0xFFFFFF), true},
    // ---- sky islands ----
    {"fish.sky_jelly", "Sky Jelly", "A floating bell of cloud that sings in the wind.", H_SKY, 0, -1, -1, WAny, 10, 60, 3, 650, 0.55f, Jelly, NoPat,
     Rgb(0xA8E4F8), Rgb(0xE8F8FF), Rgb(0xFFFFFF), Rgb(0xF0B8E8), true},
    {"fish.cloud_koi", "Cloud Koi", "Fluffy as a cumulus, it swims through the sky ponds.", H_SKY, 0, -1, -1, WAny, 30, 80, 3, 700, 0.60f, Std,
     Spots, Rgb(0xF8FCFF), Rgb(0xFFFFFF), Rgb(0xBEE4FA), Rgb(0xF8C8E0), true},
};

constexpr auto Flutter = BugMove::Flutter;
constexpr auto Dart = BugMove::Dart;
constexpr auto Skate = BugMove::Skate;
constexpr auto Crawl = BugMove::Crawl;
constexpr auto Hop = BugMove::Hop;
constexpr auto Buzz = BugMove::Buzz;
constexpr auto Drift = BugMove::Drift;
constexpr auto Hang = BugMove::Hang;
constexpr auto AnyT = DayPart::Any;
constexpr auto Day = DayPart::Day;
constexpr auto Night = DayPart::Night;
constexpr auto WxAny = BugWeather::Any;
constexpr auto Dry = BugWeather::Dry;
constexpr auto Wet = BugWeather::Wet;
using A = BugArt;

BugDef g_bugs[] = {
    // ---- butterflies and moths ----
    {"bug.monarch", "Monarch Butterfly", "Orange wings edged in black. It flutters from flower to flower.", A::Butterfly, Flutter, 1.0f, Rgb(0xF08A22),
     Rgb(0x2A1A10), Rgb(0xFFFFFF), H_PLAINS | H_FOREST | H_CHERRY | H_MOUNTAIN, SP | SU | AU, Day, Dry, false, 1, 140, 3.0f},
    {"bug.cabbage_white", "Cabbage White", "A common little white butterfly that loves sunny fields.", A::Butterfly, Flutter, 0.8f, Rgb(0xF4F4EC),
     Rgb(0xD8D8C8), Rgb(0x403830), H_PLAINS | H_FOREST | H_CHERRY | H_MOUNTAIN | H_RIVER | H_LAKE, SP | SU | AU, Day, Dry, false, 0, 60, 4.0f},
    {"bug.azure_blue", "Azure Blue", "Its wings are the colour of a clear summer sky.", A::Butterfly, Flutter, 0.8f, Rgb(0x5AA0F0), Rgb(0xB8D8FA),
     Rgb(0x30406A), H_PLAINS | H_MOUNTAIN | H_RIVER | H_LAKE, SP | SU, Day, Dry, false, 1, 110, 2.5f},
    {"bug.sakura_swallowtail", "Sakura Swallowtail", "Pink wings and graceful tails; it follows the blossoms.", A::Butterfly, Flutter, 1.1f,
     Rgb(0xF8A8C8), Rgb(0xFFE0EC), Rgb(0x6A3A58), H_CHERRY, SP | SU, Day, Dry, false, 3, 420, 2.2f},
    {"bug.sulphur", "Sulphur Butterfly", "A buttery yellow flyer that swarms in autumn.", A::Butterfly, Flutter, 0.85f, Rgb(0xF4DC3C), Rgb(0xFFF4A0),
     Rgb(0xC87A2A), H_PLAINS | H_DESERT | H_FOREST, SU | AU, Day, Dry, false, 0, 80, 3.0f},
    {"bug.morpho", "Blue Morpho", "Huge, dazzling blue wings flash through the jungle.", A::Butterfly, Flutter, 1.4f, Rgb(0x2A6AF0), Rgb(0x7AB8FF),
     Rgb(0x1C1C2E), H_JUNGLE | H_LOSTJUNGLE, 0, Day, Dry, true, 3, 640, 1.6f},
    {"bug.luna_moth", "Luna Moth", "Pale green wings with long tails glimmer in the moonlight.", A::Moth, Flutter, 1.3f, Rgb(0xB4E8A4), Rgb(0xE8F8D8),
     Rgb(0x8A5A7A), H_FOREST | H_CHERRY | H_JUNGLE | H_PLAINS, SP | SU, Night, Dry, true, 3, 480, 1.8f},
    {"bug.tiger_moth", "Tiger Moth", "Warm stripes of orange and cream. It circles lanterns.", A::Moth, Flutter, 0.9f, Rgb(0xE88A3A), Rgb(0xFAEAC8),
     Rgb(0x4A2A1A), H_FOREST | H_PLAINS | H_SWAMP | H_MOUNTAIN, SU | AU, Night, Dry, false, 1, 120, 2.5f},
    {"bug.crystal_moth", "Crystal Moth", "Its wings sparkle with tiny crystals.", A::Moth, Flutter, 1.0f, Rgb(0x9AD8FA), Rgb(0xE8F4FF), Rgb(0xC878F0),
     H_CRYSTAL | H_CAVE, 0, AnyT, WxAny, true, 3, 520, 2.5f},
    {"bug.dream_moth", "Dream Moth", "A drifting wisp of lavender dust and starlight.", A::Moth, Drift, 1.2f, Rgb(0xC8A8F8), Rgb(0xFFE4FA), Rgb(0x8AD8F0),
     H_DREAM, 0, AnyT, WxAny, true, 3, 560, 2.5f},
    {"bug.cloud_skipper", "Cloud Skipper", "A fluffy white butterfly that bounces on the wind.", A::Butterfly, Flutter, 1.0f, Rgb(0xFAFCFF), Rgb(0xBEE0FA),
     Rgb(0xF8B8D8), H_SKY, 0, AnyT, WxAny, false, 2, 300, 2.5f},
    {"bug.honey_bee", "Honey Bee", "Busy, buzzing and fond of flowers.", A::Bee, Buzz, 0.55f, Rgb(0xF4C020), Rgb(0x2A2018), Rgb(0xE8F4FF),
     H_PLAINS | H_FOREST | H_CHERRY | H_MOUNTAIN, SP | SU | AU, Day, Dry, false, 0, 70, 3.0f},
    // ---- dragonflies ----
    {"bug.emperor_dragonfly", "Emperor Dragonfly", "A shimmering green and blue patrolling flyer.", A::Dragonfly, Dart, 1.2f, Rgb(0x3AC8A0), Rgb(0x2A78E0),
     Rgb(0xD8F0FF), H_RIVER | H_LAKE | H_SWAMP | H_PLAINS | H_JUNGLE, SP | SU, Day, Dry, false, 2, 260, 2.0f},
    {"bug.red_darter", "Red Darter", "A scarlet dragonfly that appears when the leaves turn.", A::Dragonfly, Dart, 0.9f, Rgb(0xE8402E), Rgb(0xA82820),
     Rgb(0xFFE8D8), H_RIVER | H_LAKE | H_FOREST | H_PLAINS | H_SWAMP, AU, Day, Dry, false, 1, 130, 2.2f},
    {"bug.jade_damselfly", "Jade Damselfly", "A slender emerald darter that rests on reeds.", A::Damselfly, Dart, 0.8f, Rgb(0x30D890), Rgb(0x208868),
     Rgb(0xE0FFF0), H_RIVER | H_LAKE | H_JUNGLE | H_SWAMP | H_CHERRY, SP | SU, Day, Dry, false, 1, 150, 2.0f},
    {"bug.pond_skater", "Pond Skater", "Walks on water like it's solid ground.", A::Skater, Skate, 0.7f, Rgb(0x4A4036), Rgb(0x6A5A48), Rgb(0xC8E4F4),
     H_RIVER | H_LAKE | H_SWAMP | H_FOREST | H_PLAINS | H_CHERRY | H_JUNGLE, SP | SU | AU, Day, WxAny, false, 0, 50, 2.5f},
    // ---- beetles and crawlers ----
    {"bug.ladybug", "Ladybug", "Red with black spots. Said to bring good luck.", A::Ladybug, Crawl, 0.5f, Rgb(0xE83428), Rgb(0x201814), Rgb(0xFFFFFF),
     H_PLAINS | H_FOREST | H_CHERRY | H_MOUNTAIN, SP | SU, Day, Dry, false, 0, 90, 3.0f},
    {"bug.stag_beetle", "Stag Beetle", "Mighty antler-like jaws make it the king of the logs.", A::Stag, Crawl, 1.0f, Rgb(0x4A2A1E), Rgb(0x2A1810),
     Rgb(0x8A5A3A), H_FOREST | H_JUNGLE | H_CHERRY, SU, Night, WxAny, false, 2, 320, 1.6f},
    {"bug.rhino_beetle", "Rhino Beetle", "A hefty beetle with one great horn.", A::Stag, Crawl, 1.15f, Rgb(0x3A2A24), Rgb(0x201814), Rgb(0xB8783E),
     H_JUNGLE | H_LOSTJUNGLE, SU | AU, AnyT, WxAny, false, 3, 600, 1.2f},
    {"bug.ground_beetle", "Ground Beetle", "A shiny dark scurrier under stones and leaves.", A::Beetle, Crawl, 0.65f, Rgb(0x2A3A4A), Rgb(0x1C2430),
     Rgb(0x6A8AA8), H_PLAINS | H_FOREST | H_MOUNTAIN | H_CAVE | H_SWAMP | H_SNOW, 0, AnyT, WxAny, false, 0, 40, 3.0f},
    {"bug.jewel_beetle", "Jewel Beetle", "Its wing cases shine like polished metal.", A::Beetle, Crawl, 0.7f, Rgb(0x30D890), Rgb(0x2A78E0), Rgb(0xF0D040),
     H_JUNGLE | H_DESERT | H_FOREST | H_LOSTJUNGLE, SP | SU, Day, Dry, false, 2, 280, 1.5f},
    {"bug.ember_beetle", "Ember Beetle", "A smouldering beetle that glows like a coal.", A::Beetle, Crawl, 0.8f, Rgb(0x3A2420), Rgb(0xF05A20), Rgb(0xFFC040),
     H_MAGMA, 0, AnyT, WxAny, true, 3, 520, 3.0f},
    {"bug.ice_beetle", "Ice Beetle", "A frosty blue beetle that doesn't mind the cold.", A::Beetle, Crawl, 0.7f, Rgb(0x8AC8F0), Rgb(0xD8F0FF),
     Rgb(0x4A7AB8), H_SNOW, 0, AnyT, WxAny, false, 2, 240, 2.0f},
    {"bug.golden_scarab", "Golden Scarab", "Sacred to the desert and gleaming like a coin.", A::Scarab, Crawl, 0.85f, Rgb(0xF2C23A), Rgb(0xC8901E),
     Rgb(0x3AA0C8), H_DESERT, 0, Day, WxAny, false, 3, 460, 2.0f},
    {"bug.garden_snail", "Garden Snail", "Slow and steady, it comes out when it rains.", A::Snail, Crawl, 0.7f, Rgb(0xC8A06A), Rgb(0xE8D4A8), Rgb(0x9AA070),
     H_PLAINS | H_FOREST | H_SWAMP | H_CHERRY | H_JUNGLE, SP | SU | AU, AnyT, Wet, false, 0, 55, 4.0f},
    // ---- hoppers ----
    {"bug.grasshopper", "Grasshopper", "Springs away at the slightest rustle.", A::Grasshopper, Hop, 0.9f, Rgb(0x7AC83A), Rgb(0xC8E87A), Rgb(0x4A7A28),
     H_PLAINS | H_FOREST | H_CHERRY | H_DESERT, SU | AU, Day, Dry, false, 0, 65, 3.5f},
    {"bug.field_cricket", "Field Cricket", "Sings its chirpy song after sunset.", A::Cricket, Hop, 0.8f, Rgb(0x5A3A24), Rgb(0x8A6240), Rgb(0x2A1A10),
     H_PLAINS | H_FOREST | H_CHERRY | H_MOUNTAIN, SU | AU, Night, Dry, false, 0, 70, 3.0f},
    {"bug.cave_cricket", "Cave Cricket", "Pale, long-legged and always jumping in the dark.", A::Cricket, Hop, 0.8f, Rgb(0xC8B49A), Rgb(0xE8DCC8),
     Rgb(0x8A7A62), H_CAVE | H_CRYSTAL, 0, AnyT, WxAny, false, 1, 120, 3.0f},
    {"bug.snow_flea", "Snow Flea", "A speck that springs about on the snow.", A::Flea, Hop, 0.45f, Rgb(0x30303C), Rgb(0x585868), Rgb(0xE8F0FF), H_SNOW,
     WI, Day, WxAny, false, 1, 100, 3.0f},
    {"bug.praying_mantis", "Praying Mantis", "Patient and green, it waits with folded arms.", A::Mantis, Crawl, 1.2f, Rgb(0x6AC04A), Rgb(0xA8E888),
     Rgb(0x3A6A28), H_FOREST | H_JUNGLE | H_PLAINS | H_CHERRY, SU | AU, Day, Dry, false, 2, 300, 1.5f},
    {"bug.cicada", "Cicada", "Its song is the sound of summer.", A::Cicada, Buzz, 1.0f, Rgb(0x4A5A3A), Rgb(0x2A3220), Rgb(0xB8E8D0),
     H_FOREST | H_PLAINS | H_JUNGLE | H_CHERRY, SU, Day, Dry, false, 1, 130, 2.5f},
    // ---- glowing ----
    {"bug.firefly", "Firefly", "A tiny lantern drifting through summer nights.", A::Firefly, Drift, 0.5f, Rgb(0x2A2418), Rgb(0xFFF080), Rgb(0xB8F060),
     H_PLAINS | H_FOREST | H_CHERRY | H_MOUNTAIN | H_RIVER | H_LAKE | H_JUNGLE, SP | SU | AU, Night, Dry, true, 1, 150, 5.0f},
    {"bug.swamp_lantern", "Swamp Lantern", "A greenish firefly that haunts the bog at night.", A::Firefly, Drift, 0.55f, Rgb(0x1E2A1C), Rgb(0x9AF080),
     Rgb(0x70F0A0), H_SWAMP, 0, Night, WxAny, true, 2, 260, 5.0f},
    {"bug.starlight_firefly", "Starlight Firefly", "Twinkles in violet and gold like a falling star.", A::Firefly, Drift, 0.6f, Rgb(0x2A2038), Rgb(0xE0A8FF),
     Rgb(0xFFE890), H_DREAM, 0, AnyT, WxAny, true, 3, 480, 4.0f},
    {"bug.cave_glowworm", "Cave Glowworm", "Hangs from the ceiling on silky threads, glowing blue.", A::Glowworm, Hang, 0.6f, Rgb(0x2A3A4A), Rgb(0x70D8FF),
     Rgb(0xC8F4FF), H_CAVE | H_CRYSTAL | H_LOSTJUNGLE, 0, AnyT, WxAny, true, 2, 250, 3.0f},
};
} // namespace

const FishDef* FishTable(int& count)
{
    count = static_cast<int>(std::size(g_fish));
    return g_fish;
}
const BugDef* BugTable(int& count)
{
    count = static_cast<int>(std::size(g_bugs));
    return g_bugs;
}
FishDef* FishTableMutable() { return g_fish; }
BugDef* BugTableMutable() { return g_bugs; }
int FishCount() { return static_cast<int>(std::size(g_fish)); }
int BugCount() { return static_cast<int>(std::size(g_bugs)); }

int FishIndexOf(ItemId item)
{
    if (item == ITEM_NONE) return -1;
    for (int i = 0; i < FishCount(); ++i)
        if (g_fish[i].item == item) return i;
    return -1;
}
int BugIndexOf(ItemId item)
{
    if (item == ITEM_NONE) return -1;
    for (int i = 0; i < BugCount(); ++i)
        if (g_bugs[i].item == item) return i;
    return -1;
}
} // namespace Catch
