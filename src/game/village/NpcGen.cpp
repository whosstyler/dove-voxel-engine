#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>

#include "game/Items.h"
#include "game/village/VillageTypes.h"
#include "render/RenderBox.h"

// ---------------------------------------------------------------------------------------------
// Deterministic villager generation: names, roles (one per shop anchor + curator + mayor + villagers), homes,
// personalities, themed looks and gift tastes, all from Hash32(world seed, village id, ...).
// ---------------------------------------------------------------------------------------------
namespace village
{
uint32_t Hash32(uint32_t a, uint32_t b, uint32_t c)
{
    uint32_t h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u) * 0x85EBCA77u ^ (c + 0x165667B1u) * 0xC2B2AE3Du;
    h ^= h >> 16;
    h *= 0x7FEB352Du;
    h ^= h >> 15;
    h *= 0x846CA68Bu;
    h ^= h >> 16;
    return h;
}

namespace
{
struct Rng
{
    uint32_t s;
    uint32_t Next()
    {
        s = Hash32(s, 0x51ED27u);
        return s;
    }
    int I(int n) { return n <= 0 ? 0 : static_cast<int>(Next() % static_cast<uint32_t>(n)); }
    float F() { return static_cast<float>(Next() & 0xFFFFFF) / 16777215.0f; }
    bool Chance(float p) { return F() < p; }
    template <class T, size_t N> const T& Pick(const T (&arr)[N]) { return arr[I(static_cast<int>(N))]; }
};

// ---- names ----
const char* const kGenericNames[] = {
    "Tuck",   "Pip",    "Bramble", "Clover",  "Juniper", "Maple",  "Rosie",  "Otis",   "Wren",    "Poppy",
    "Basil",  "Hazel",  "Bean",    "Biscuit", "Fig",     "Olive",  "Pippin", "Mabel",  "Barnaby", "Tilly",
    "Rufus",  "Daisy",  "Percy",   "Nell",    "Milo",    "Bea",    "Hugo",   "Peony",  "Cosmo",   "Lulu",
    "Ollie",  "Winnie", "Jasper",  "Marigold","Ned",     "Iris",   "Gus",    "Sprout", "Toffee",  "Willa"};
const char* const kCherryNames[] = {"Momo", "Hana", "Yuzu", "Kiku",  "Sakura", "Tama", "Ren",  "Mochi",
                                    "Kenji", "Aiko", "Suzu", "Haru", "Koharu", "Riku", "Nori", "Ume"};
const char* const kSnowNames[] = {"Bjorn", "Frida", "Sven", "Tove", "Holly", "Flurry", "Nisse", "Astrid",
                                  "Lars",  "Ingrid", "Birch", "Pinecone", "Sleet", "Mitten", "Klaus", "Elsie"};
const char* const kDesertNames[] = {"Zahra", "Sami", "Amir", "Layla", "Dune", "Sol",   "Nadia", "Tariq",
                                    "Saffi", "Kazi", "Mira", "Ochre", "Rami", "Dalia", "Sirocco", "Noor"};
const char* const kBeachNames[] = {"Coral", "Marlo", "Kai",  "Nalu",  "Shelly", "Reef", "Sandy",  "Pearl",
                                   "Finn",  "Mako",  "Isla", "Lani",  "Wade",   "Kelp", "Marina", "Skipper"};
const char* const kJungleNames[] = {"Kiwi",  "Mango", "Tico", "Paloma", "Juno",  "Bongo",  "Papaya", "Lima",
                                    "Rio",   "Sunny", "Tamarind", "Coco", "Pepe", "Zuri",  "Akello", "Vine"};
const char* const kSwampNames[] = {"Moss", "Fennel", "Bog", "Reed", "Cattail", "Murk", "Lily", "Gumbo",
                                   "Newt", "Sedge",  "Puddle", "Toadie", "Mire", "Willow", "Algae", "Croaky"};
const char* const kMeadowNames[] = {"Buttons", "Clementine", "Honey", "Dandy", "Primrose", "Barley", "Petunia",
                                    "Thistle", "Sunny", "Cricket", "Tansy", "Buttercup", "Mallow", "Pumpkin"};
const char* const kForestNames[] = {"Rowan", "Acorn", "Fern", "Hickory", "Bramble", "Alder", "Sorrel",
                                    "Chestnut", "Truffle", "Ash", "Birchley", "Morel", "Thornton", "Larch"};

// ---- palettes ----
constexpr uint32_t kSkin[] = {RGBA8(255, 226, 200), RGBA8(248, 208, 172), RGBA8(234, 186, 148),
                              RGBA8(208, 152, 110), RGBA8(170, 118, 82),  RGBA8(126, 86, 60)};
constexpr uint32_t kHair[] = {RGBA8(86, 58, 42),   RGBA8(40, 32, 32),   RGBA8(230, 186, 110), RGBA8(200, 100, 54),
                              RGBA8(232, 230, 224), RGBA8(150, 96, 60), RGBA8(120, 78, 50),   RGBA8(60, 44, 40)};
constexpr uint32_t kFunHair[] = {RGBA8(246, 168, 196), RGBA8(130, 160, 230), RGBA8(150, 100, 170), RGBA8(120, 200, 170)};
constexpr uint32_t kEyes[] = {RGBA8(52, 36, 30), RGBA8(36, 52, 86), RGBA8(46, 78, 50), RGBA8(76, 44, 84)};
constexpr uint32_t kBottoms[] = {RGBA8(80, 106, 162), RGBA8(112, 82, 58), RGBA8(104, 104, 118), RGBA8(172, 150, 110),
                                 RGBA8(64, 58, 74)};
constexpr uint32_t kShoes[] = {RGBA8(96, 62, 40), RGBA8(62, 50, 52), RGBA8(196, 92, 72), RGBA8(70, 80, 120)};
constexpr uint32_t kUmbrella[] = {RGBA8(240, 110, 120), RGBA8(250, 206, 90), RGBA8(110, 180, 230), RGBA8(150, 210, 140),
                                  RGBA8(196, 150, 226), RGBA8(250, 150, 80)};

constexpr uint32_t kKimono[] = {RGBA8(240, 150, 178), RGBA8(116, 140, 206), RGBA8(176, 98, 164), RGBA8(238, 228, 208),
                                RGBA8(206, 82, 86)};
constexpr uint32_t kObi[] = {RGBA8(240, 200, 100), RGBA8(250, 246, 236), RGBA8(150, 40, 60), RGBA8(70, 160, 160)};
constexpr uint32_t kParka[] = {RGBA8(206, 74, 66), RGBA8(64, 152, 164), RGBA8(224, 172, 64), RGBA8(66, 88, 146),
                               RGBA8(74, 132, 92)};
constexpr uint32_t kDesert[] = {RGBA8(230, 204, 156), RGBA8(198, 114, 78), RGBA8(84, 100, 156), RGBA8(234, 172, 72),
                                RGBA8(242, 234, 216)};
constexpr uint32_t kDesertSash[] = {RGBA8(64, 172, 172), RGBA8(200, 64, 70), RGBA8(240, 196, 80)};
constexpr uint32_t kBeach[] = {RGBA8(98, 204, 214), RGBA8(246, 130, 112), RGBA8(252, 216, 98), RGBA8(242, 242, 238),
                               RGBA8(224, 84, 116)};
constexpr uint32_t kJungle[] = {RGBA8(112, 174, 82), RGBA8(200, 180, 124), RGBA8(234, 142, 62), RGBA8(70, 160, 150)};
constexpr uint32_t kSwamp[] = {RGBA8(124, 134, 72), RGBA8(82, 124, 112), RGBA8(204, 174, 72), RGBA8(140, 110, 150)};
constexpr uint32_t kMeadow[] = {RGBA8(252, 222, 122), RGBA8(144, 194, 238), RGBA8(154, 214, 164), RGBA8(194, 164, 224),
                                RGBA8(248, 172, 182)};
constexpr uint32_t kForest[] = {RGBA8(104, 144, 82), RGBA8(180, 100, 62), RGBA8(142, 98, 66), RGBA8(214, 170, 70)};

Outfit OutfitFor(Region r)
{
    switch (r)
    {
    case Region::CherryGrove: return Outfit::Kimono;
    case Region::Snow:
    case Region::Taiga:
    case Region::SnowyPeaks: return Outfit::Parka;
    case Region::Desert:
    case Region::Savanna: return Outfit::DesertWrap;
    case Region::Beach:
    case Region::Ocean: return Outfit::Beach;
    case Region::Jungle:
    case Region::BambooJungle: return Outfit::Jungle;
    case Region::Swamp: return Outfit::Swamp;
    case Region::Forest:
    case Region::BirchForest:
    case Region::AutumnForest:
    case Region::Mountains: return Outfit::Forest;
    default: return Outfit::Meadow;
    }
}

void PickName(Rng& rng, Outfit o, std::vector<std::string>& used, std::string& out)
{
    for (int attempt = 0; attempt < 40; ++attempt)
    {
        const char* n = nullptr;
        if (rng.Chance(0.55f))
        {
            switch (o)
            {
            case Outfit::Kimono: n = rng.Pick(kCherryNames); break;
            case Outfit::Parka: n = rng.Pick(kSnowNames); break;
            case Outfit::DesertWrap: n = rng.Pick(kDesertNames); break;
            case Outfit::Beach: n = rng.Pick(kBeachNames); break;
            case Outfit::Jungle: n = rng.Pick(kJungleNames); break;
            case Outfit::Swamp: n = rng.Pick(kSwampNames); break;
            case Outfit::Forest: n = rng.Pick(kForestNames); break;
            default: n = rng.Pick(kMeadowNames); break;
            }
        }
        else
            n = rng.Pick(kGenericNames);
        if (std::find(used.begin(), used.end(), n) == used.end())
        {
            out = n;
            used.push_back(out);
            return;
        }
    }
    char buf[32];
    std::snprintf(buf, sizeof(buf), "Pip%d", static_cast<int>(used.size()));
    out = buf;
    used.push_back(out);
}

Personality PickPersonality(Rng& rng, const std::string& role, std::vector<Personality>& used)
{
    using P = Personality;
    std::vector<P> pref;
    if (role == "mayor") pref = {P::Cheerful, P::Scholarly, P::Grumpy};
    else if (role == "shop:blacksmith") pref = {P::Grumpy, P::Sporty};
    else if (role == "shop:tailor") pref = {P::Dreamy, P::Cheerful, P::Shy};
    else if (role == "shop:fishmonger") pref = {P::Sporty, P::Grumpy, P::Cheerful};
    else if (role == "shop:cafe") pref = {P::Cheerful, P::Shy, P::Dreamy};
    else if (role == "shop:general") pref = {P::Cheerful, P::Shy, P::Sporty};
    else if (role == "museum") pref = {P::Scholarly, P::Shy};
    else pref = {P::Cheerful, P::Grumpy, P::Shy, P::Dreamy, P::Sporty, P::Scholarly};
    // Prefer a personality nobody in the village has yet, among the role's favourites.
    std::vector<P> fresh;
    for (P p : pref)
        if (std::find(used.begin(), used.end(), p) == used.end()) fresh.push_back(p);
    P r;
    if (!fresh.empty() && rng.Chance(0.85f)) r = fresh[rng.I(static_cast<int>(fresh.size()))];
    else r = pref[rng.I(static_cast<int>(pref.size()))];
    used.push_back(r);
    return r;
}

std::string Slug(const std::string& villageName)
{
    std::string s;
    for (char c : villageName)
    {
        if (c == ' ' || c == '-') break;
        if (std::isalnum(static_cast<unsigned char>(c))) s += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s.empty() ? std::string("village") : s;
}

std::string Lower(const std::string& s)
{
    std::string r;
    for (char c : s)
        if (std::isalnum(static_cast<unsigned char>(c))) r += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return r;
}

void BuildLook(Rng& rng, NpcProfile& p)
{
    Look& L = p.look;
    const Outfit o = OutfitFor(p.theme);
    L.outfit = o;
    L.skin = rng.Pick(kSkin);
    L.hair = rng.Chance(0.12f) ? rng.Pick(kFunHair) : rng.Pick(kHair);
    L.eye = rng.Pick(kEyes);
    L.bottom = rng.Pick(kBottoms);
    L.shoes = rng.Pick(kShoes);
    L.umbrella = rng.Pick(kUmbrella);
    L.hairStyle = static_cast<HairStyle>(rng.I(static_cast<int>(HairStyle::Count)));
    L.scale = 0.92f + rng.F() * 0.14f;
    L.width = 0.92f + rng.F() * 0.18f;
    L.hat2 = RGBA8(250, 246, 236);
    if (rng.Chance(0.35f)) L.extras |= EX_DRESS;

    switch (o)
    {
    case Outfit::Kimono:
        L.top = rng.Pick(kKimono);
        L.top2 = rng.Pick(kObi);
        L.bottom = L.top;
        L.shoes = RGBA8(120, 80, 56);
        if (rng.Chance(0.6f))
        {
            L.hairStyle = HairStyle::Buns;
            L.hatKind = Hat::Kanzashi;
            L.hat = RGBA8(236, 196, 96);
            L.hat2 = RGBA8(250, 170, 196);
        }
        else if (rng.Chance(0.4f))
        {
            L.hatKind = Hat::Straw;
            L.hat = RGBA8(222, 190, 118);
            L.hat2 = L.top2;
        }
        if (rng.Chance(0.3f)) L.hair = RGBA8(40, 32, 32);
        break;
    case Outfit::Parka:
        L.top = rng.Pick(kParka);
        L.top2 = RGBA8(244, 240, 232);
        L.shoes = RGBA8(90, 64, 48);
        {
            const int h = rng.I(3);
            L.hatKind = h == 0 ? Hat::Hood : h == 1 ? Hat::Beanie : Hat::Earmuffs;
            L.hat = h == 0 ? L.top : rng.Pick(kUmbrella);
            L.hat2 = RGBA8(246, 244, 238);
        }
        L.extras |= EX_SCARF;
        L.width = std::max(L.width, 1.04f);
        break;
    case Outfit::DesertWrap:
        L.top = rng.Pick(kDesert);
        L.top2 = rng.Pick(kDesertSash);
        L.bottom = rng.Chance(0.5f) ? L.top : RGBA8(232, 220, 196);
        L.shoes = RGBA8(176, 120, 72);
        L.hatKind = rng.Chance(0.7f) ? Hat::Headwrap : Hat::None;
        L.hat = rng.Chance(0.5f) ? L.top2 : RGBA8(244, 236, 220);
        L.hat2 = L.top2;
        L.extras |= EX_SASH;
        break;
    case Outfit::Beach:
        L.top = rng.Pick(kBeach);
        L.top2 = RGBA8(250, 250, 246);
        L.bottom = rng.Chance(0.5f) ? RGBA8(70, 100, 170) : RGBA8(214, 190, 140);
        L.shoes = RGBA8(220, 170, 110);
        {
            const int h = rng.I(4);
            L.hatKind = h == 0 ? Hat::SunHat : h == 1 ? Hat::Straw : h == 2 ? Hat::Cap : Hat::None;
            L.hat = h == 2 ? rng.Pick(kBeach) : RGBA8(238, 214, 150);
            L.hat2 = rng.Pick(kUmbrella);
        }
        if (rng.Chance(0.6f)) L.extras |= EX_LEI;
        if (rng.Chance(0.4f)) L.extras |= EX_FRECKLES;
        break;
    case Outfit::Jungle:
        L.top = rng.Pick(kJungle);
        L.top2 = RGBA8(120, 84, 56);
        L.bottom = RGBA8(186, 164, 112);
        {
            const int h = rng.I(4);
            L.hatKind = h == 0 ? Hat::Explorer : h == 1 ? Hat::LeafCrown : h == 2 ? Hat::Bandana : Hat::None;
            L.hat = h == 0 ? RGBA8(216, 198, 150) : h == 1 ? RGBA8(96, 168, 74) : rng.Pick(kUmbrella);
            L.hat2 = h == 1 ? RGBA8(246, 120, 140) : RGBA8(120, 84, 56);
        }
        if (rng.Chance(0.5f)) L.extras |= EX_SATCHEL;
        break;
    case Outfit::Swamp:
        L.top = rng.Pick(kSwamp);
        L.top2 = RGBA8(96, 84, 60);
        L.bottom = RGBA8(96, 92, 70);
        L.shoes = RGBA8(70, 96, 60); // rubber boots
        L.hatKind = rng.Chance(0.6f) ? Hat::RainHat : Hat::None;
        L.hat = RGBA8(246, 204, 66);
        break;
    case Outfit::Forest:
        L.top = rng.Pick(kForest);
        L.top2 = RGBA8(120, 70, 50);
        {
            const int h = rng.I(3);
            L.hatKind = h == 0 ? Hat::Beret : h == 1 ? Hat::Mushroom : Hat::None;
            L.hat = h == 0 ? RGBA8(176, 60, 56) : RGBA8(214, 66, 58);
            L.hat2 = RGBA8(250, 244, 230);
        }
        if (rng.Chance(0.6f)) L.extras |= EX_CAPE;
        break;
    default: // Meadow / Plains
        L.top = rng.Pick(kMeadow);
        L.top2 = RGBA8(250, 248, 240);
        {
            const int h = rng.I(4);
            L.hatKind = h == 0 ? Hat::Straw : h == 1 ? Hat::FlowerCrown : h == 2 ? Hat::Cap : Hat::None;
            L.hat = h == 0 ? RGBA8(234, 200, 124) : h == 1 ? RGBA8(250, 160, 186) : rng.Pick(kUmbrella);
            L.hat2 = h == 1 ? RGBA8(252, 226, 110) : RGBA8(206, 82, 86);
        }
        if (rng.Chance(0.3f)) L.extras |= EX_FRECKLES;
        break;
    }

    // Personality touches.
    switch (p.personality)
    {
    case Personality::Grumpy: L.brows = true; break;
    case Personality::Dreamy: L.sleepyEyes = true; break;
    case Personality::Scholarly:
        if (rng.Chance(0.75f)) L.extras |= EX_GLASSES;
        break;
    case Personality::Shy:
    case Personality::Cheerful: L.extras |= EX_BLUSH; break;
    default: break;
    }

    // Role outfits (on top of the theme).
    const std::string& role = p.role;
    if (role == "mayor")
    {
        L.hatKind = Hat::TopHat;
        L.hat = RGBA8(56, 46, 60);
        L.hat2 = RGBA8(206, 70, 76);
        L.extras |= EX_SASH;
        L.top2 = RGBA8(206, 70, 76);
        if (rng.Chance(0.6f)) L.extras |= EX_MUSTACHE;
        L.extras &= static_cast<uint16_t>(~EX_DRESS);
        L.width = std::max(L.width, 1.06f);
    }
    else if (role == "museum")
    {
        L.extras |= EX_GLASSES | EX_BOWTIE;
        if (o != Outfit::Parka && o != Outfit::Kimono) L.hatKind = Hat::None;
    }
    else if (role == "shop:blacksmith")
    {
        L.extras |= EX_LEATHER;
        L.hatKind = o == Outfit::Parka ? Hat::Beanie : Hat::Bandana;
        L.hat = RGBA8(176, 64, 56);
        L.width = std::max(L.width, 1.1f);
        L.extras &= static_cast<uint16_t>(~EX_DRESS);
    }
    else if (role == "shop:cafe")
    {
        L.hatKind = Hat::ChefHat;
        L.hat = RGBA8(250, 250, 246);
        L.extras |= EX_APRON;
    }
    else if (role == "shop:fishmonger")
    {
        L.hatKind = o == Outfit::Parka ? Hat::Beanie : Hat::Cap;
        L.hat = RGBA8(70, 110, 170);
        L.hat2 = RGBA8(250, 250, 246);
        L.extras |= EX_APRON;
    }
    else if (role == "shop:tailor")
    {
        if (o != Outfit::Kimono)
        {
            L.hatKind = Hat::Beret;
            L.hat = RGBA8(150, 96, 190);
        }
        L.extras |= EX_SCARF;
    }
    else if (role == "shop:general")
    {
        L.extras |= EX_APRON;
    }
    if (L.hatKind == Hat::Kanzashi) L.hairStyle = HairStyle::Buns;
    if (L.hatKind == Hat::Hood || L.hatKind == Hat::Headwrap)
        if (L.hairStyle == HairStyle::Buns || L.hairStyle == HairStyle::Spiky) L.hairStyle = HairStyle::Short;
}

// ---- tastes ----
struct TastePool
{
    const char* loves[6];
    const char* likes[8];
    const char* dislikes[5];
    int likeCat, dislikeCat;
};
const TastePool kPersonalityTastes[] = {
    // Cheerful
    {{"food.fruit_salad", "food.berry_pie", "block.pink_tulip", "block.daisy", nullptr, nullptr},
     {"food.apple", "food.berries", "block.yellow_flower", "block.cornflower", "food.bread", "gem.jade", nullptr, nullptr},
     {"ore.coal", "material.stone", "block.brown_mushroom", nullptr, nullptr},
     static_cast<int>(ItemCategory::Food), -1},
    // Grumpy
    {{"food.mushroom_soup", "ingot.iron", "food.bread", "food.forager_stew", nullptr, nullptr},
     {"ore.coal", "ore.iron", "block.brown_mushroom", "material.wood", "ingot.copper", nullptr, nullptr, nullptr},
     {"block.daisy", "block.pink_tulip", "food.fruit_salad", "material.feather", nullptr},
     static_cast<int>(ItemCategory::Ore), static_cast<int>(ItemCategory::Decor)},
    // Shy
    {{"food.herbal_tea", "block.cornflower", "material.feather", "food.baked_apple", nullptr, nullptr},
     {"block.lily_pad", "material.cloth", "food.berries", "block.daisy", "gem.moonstone", nullptr, nullptr, nullptr},
     {"ore.magmite", "material.clay", "block.cactus", nullptr, nullptr},
     static_cast<int>(ItemCategory::Forage), -1},
    // Dreamy
    {{"gem.moonstone", "gem.skyglass", "block.lily_pad", "ore.starlight", nullptr, nullptr},
     {"gem.crystal", "block.cornflower", "food.herbal_tea", "material.feather", "block.pink_coral", nullptr, nullptr, nullptr},
     {"material.clay", "ore.coal", "material.sap", nullptr, nullptr},
     static_cast<int>(ItemCategory::Gem), -1},
    // Sporty
    {{"food.forager_stew", "food.apple", "food.bread", "ingot.copper", nullptr, nullptr},
     {"food.berries", "food.baked_apple", "material.wood", "material.stick", "ore.copper", nullptr, nullptr, nullptr},
     {"food.berry_pie", "material.cloth", "gem.skyglass", nullptr, nullptr},
     static_cast<int>(ItemCategory::Food), static_cast<int>(ItemCategory::Furniture)},
    // Scholarly
    {{"gem.crystal", "food.baked_apple", "ore.starlight", "gem.jade", nullptr, nullptr},
     {"food.herbal_tea", "ingot.gold", "material.feather", "block.seashells", "gem.moonstone", nullptr, nullptr, nullptr},
     {"block.red_mushroom", "material.sap", "food.berries", nullptr, nullptr},
     static_cast<int>(ItemCategory::Relic), -1},
};

struct RoleTaste
{
    const char* role;
    const char* love;
    const char* like1;
    const char* like2;
    int likeCat;
};
const RoleTaste kRoleTastes[] = {
    {"mayor", "gem.jade", "ingot.gold", "food.berry_pie", -1},
    {"shop:blacksmith", "ingot.gold", "ore.iron", "ore.coal", static_cast<int>(ItemCategory::Ore)},
    {"shop:tailor", "material.cloth", "material.string", "material.fibre", -1},
    {"shop:fishmonger", "food.forager_stew", "block.seashells", "block.lily_pad", static_cast<int>(ItemCategory::Fish)},
    {"shop:cafe", "food.berry_pie", "food.herbal_tea", "food.berries", static_cast<int>(ItemCategory::Food)},
    {"shop:general", "food.bread", "material.wood", "material.sapling", -1},
    {"museum", "gem.skyglass", "gem.crystal", "ore.starlight", static_cast<int>(ItemCategory::Relic)},
};

const char* ThemeLove(Outfit o)
{
    switch (o)
    {
    case Outfit::Kimono: return "block.pink_tulip";
    case Outfit::Parka: return "food.mushroom_soup";
    case Outfit::DesertWrap: return "gem.skyglass";
    case Outfit::Beach: return "block.pink_coral";
    case Outfit::Jungle: return "block.bamboo";
    case Outfit::Swamp: return "block.lily_pad";
    case Outfit::Forest: return "block.red_mushroom";
    default: return "block.daisy";
    }
}

bool Contains(const std::vector<std::string>& v, const std::string& s)
{
    return std::find(v.begin(), v.end(), s) != v.end();
}

void AddKey(std::vector<std::string>& v, const char* key, const NpcProfile& p)
{
    if (!key || Items::Find(key) == ITEM_NONE) return;
    if (Contains(v, key) || Contains(p.tastes.loves, key) || Contains(p.tastes.likes, key) ||
        Contains(p.tastes.dislikes, key))
        return;
    v.push_back(key);
}

void BuildTastes(Rng& rng, NpcProfile& p)
{
    const TastePool& pool = kPersonalityTastes[static_cast<int>(p.personality)];
    Tastes& t = p.tastes;
    for (const RoleTaste& rt : kRoleTastes)
    {
        if (p.role != rt.role) continue;
        AddKey(t.loves, rt.love, p);
        AddKey(t.likes, rt.like1, p);
        AddKey(t.likes, rt.like2, p);
        if (rt.likeCat >= 0) t.likeCat = rt.likeCat;
    }
    if (rng.Chance(0.6f)) AddKey(t.loves, ThemeLove(p.look.outfit), p);
    // Two or three personal loves, a few likes, two dislikes (random subsets of the pools).
    for (int tries = 0; tries < 8 && t.loves.size() < 3; ++tries) AddKey(t.loves, pool.loves[rng.I(4)], p);
    for (int tries = 0; tries < 10 && t.likes.size() < 5; ++tries) AddKey(t.likes, pool.likes[rng.I(5)], p);
    for (int tries = 0; tries < 6 && t.dislikes.size() < 2; ++tries) AddKey(t.dislikes, pool.dislikes[rng.I(3)], p);
    if (t.likeCat < 0) t.likeCat = pool.likeCat;
    t.dislikeCat = pool.dislikeCat;
    // Rare treats from other systems: fish for fishmongers, relics for curators, if they exist.
    if (p.role == "shop:fishmonger") AddKey(t.loves, "fish.koi", p);
    if (p.role == "museum") AddKey(t.loves, "relic.ancient_coin", p);
}
} // namespace

const char* PersonalityName(Personality p)
{
    switch (p)
    {
    case Personality::Cheerful: return "cheerful";
    case Personality::Grumpy: return "grumpy";
    case Personality::Shy: return "shy";
    case Personality::Dreamy: return "dreamy";
    case Personality::Sporty: return "sporty";
    case Personality::Scholarly: return "scholarly";
    default: return "cheerful";
    }
}

Personality PersonalityFromName(const std::string& s)
{
    for (int i = 0; i < static_cast<int>(Personality::Count); ++i)
        if (s == PersonalityName(static_cast<Personality>(i))) return static_cast<Personality>(i);
    return Personality::Cheerful;
}

const char* RoleTitle(const std::string& role)
{
    if (role == "shop:general") return "General Store";
    if (role == "shop:blacksmith") return "Blacksmith";
    if (role == "shop:tailor") return "Tailor";
    if (role == "shop:fishmonger") return "Fishmonger";
    if (role == "shop:cafe") return "Cafe Owner";
    if (role == "museum") return "Museum Curator";
    if (role == "mayor") return "Mayor";
    return "Villager";
}

void GenerateVillageNpcs(const StructureInfo& v, uint32_t worldSeed, std::vector<NpcProfile>& out)
{
    Rng rng{Hash32(worldSeed, v.id, 0xA11A6Eu)};
    const std::string slug = Slug(v.name);

    // Homes that have a bed.
    std::vector<int> homes;
    for (const auto& a : v.anchors)
    {
        if (a.name.rfind("home:", 0) != 0) continue;
        const int n = std::atoi(a.name.c_str() + 5);
        const std::string bed = "bed:" + std::to_string(n);
        if (v.FindAnchor(bed.c_str())) homes.push_back(n);
    }
    // Shuffle homes deterministically.
    for (int i = static_cast<int>(homes.size()) - 1; i > 0; --i) std::swap(homes[i], homes[rng.I(i + 1)]);

    // Roles: mayor, one keeper per shop anchor, curator, then villagers (4..9 people in all).
    std::vector<std::pair<std::string, std::string>> roles; // role, work anchor
    roles.push_back({"mayor", v.FindAnchor("taskboard") ? "taskboard" : "plaza"});
    static const char* kShops[] = {"shop:general", "shop:blacksmith", "shop:tailor", "shop:fishmonger", "shop:cafe"};
    for (const char* s : kShops)
        if (v.FindAnchor(s)) roles.push_back({s, s});
    if (v.FindAnchor("museum")) roles.push_back({"museum", "museum"});
    int villagers = std::clamp(6 - static_cast<int>(roles.size()), 1, 3);
    if (static_cast<int>(roles.size()) + villagers < 4) villagers = 4 - static_cast<int>(roles.size());
    for (int i = 0; i < villagers && roles.size() < 9; ++i) roles.push_back({"villager", ""});

    std::vector<std::string> usedNames;
    std::vector<Personality> usedPers;
    const Outfit outfit = OutfitFor(v.theme);
    for (size_t i = 0; i < roles.size(); ++i)
    {
        NpcProfile p;
        p.seed = Hash32(worldSeed, v.id, static_cast<uint32_t>(i) + 17u);
        Rng prng{p.seed};
        p.role = roles[i].first;
        p.workAnchor = roles[i].second;
        p.villageId = v.id;
        p.villageName = v.name;
        p.theme = v.theme;
        PickName(rng, outfit, usedNames, p.first);
        const bool mayor = p.role == "mayor";
        p.name = mayor ? "Mayor " + p.first : p.first;
        p.key = "npc." + slug + "." + (mayor ? "mayor_" : "") + Lower(p.first);
        p.personality = PickPersonality(rng, p.role, usedPers);
        p.home = homes.empty() ? -1 : homes[i % homes.size()];
        p.birthSeason = static_cast<int>(prng.Next() % 4u);
        p.birthDay = 1 + static_cast<int>(prng.Next() % 12u);
        switch (p.personality)
        {
        case Personality::Cheerful:
        case Personality::Sporty: p.wakeHour = 6.0f, p.bedHour = 21.5f; break;
        case Personality::Grumpy: p.wakeHour = 6.5f, p.bedHour = 21.0f; break;
        case Personality::Shy: p.wakeHour = 7.0f, p.bedHour = 22.0f; break;
        case Personality::Dreamy: p.wakeHour = 8.0f, p.bedHour = 23.5f; break;
        default: p.wakeHour = 7.0f, p.bedHour = 23.0f; break;
        }
        p.wakeHour += prng.F() * 0.5f;
        if (p.role != "villager") p.wakeHour = std::min(p.wakeHour, 7.0f);
        BuildLook(prng, p);
        BuildTastes(prng, p);
        out.push_back(std::move(p));
    }
}

Reaction ReactionTo(const NpcProfile& p, ItemId item)
{
    const ItemDef& d = Items::Get(item);
    const Tastes& t = p.tastes;
    if (Contains(t.loves, d.key)) return Reaction::Love;
    if (Contains(t.dislikes, d.key)) return Reaction::Dislike;
    if (Contains(t.likes, d.key)) return Reaction::Like;
    const int cat = static_cast<int>(d.category);
    if (cat == t.loveCat) return Reaction::Love;
    if (cat == t.dislikeCat) return Reaction::Dislike;
    if (cat == t.likeCat) return Reaction::Like;
    if (d.rarity >= 2) return Reaction::Like; // everyone appreciates something rare
    return Reaction::Neutral;
}
} // namespace village
