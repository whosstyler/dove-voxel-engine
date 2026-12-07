#pragma once
#include <cstdint>

// ---------------------------------------------------------------------------------------------
// Procedural pixel-art icons for the farming / foraging items (seeds, crops, forage, relics).
// ItemDef::paintIcon is a plain function pointer without user data, so MakeFarmIcon hands out one of a fixed
// pool of thunks (FARM_ICON_SLOTS) bound to a (shape, colours) spec. Call it once per item in RegisterContent.
// Every shape paints a 16x16 logical sprite (nearest-scaled to `size`) in the cosy style of cozy/ItemIcons.cpp:
// chunky pixels, a lit top-left bevel, a darkened outline, transparent background.
// ---------------------------------------------------------------------------------------------
namespace Farm
{
enum class IconShape : uint8_t
{
    // ---- produce (c1 / c2 / c3 meaning in brackets) ----
    Round,     // apple / tomato / eggplant-ish round fruit with a stem and a leaf   [body, highlight, stem+leaf]
    Berry,     // cluster of three berries on a leaf                                  [berry, highlight, leaf]
    Leafy,     // lettuce / kale head of layered leaves                               [outer leaf, inner leaf, vein]
    Root,      // carrot / radish / turnip: tapered or round root + leafy top         [root, leaf, root highlight]
    Bulb,      // round radish / turnip with a leafy top                             [root, leaf, highlight]
    Tuber,     // lumpy potato                                                        [skin, spots, highlight]
    Ear,       // wheat ear with awns and a stalk                                     [grain, light grain, stalk]
    Corn,      // corn cob half-husked                                                [kernel, husk, husk dark]
    Gourd,     // pumpkin / melon with ribs and a stem                                [body, rib/stripe dark, stem]
    Grapes,    // hanging grape cluster                                               [grape, highlight, stem+leaf]
    Pepper,    // chili / hanging elongated fruit                                     [body, highlight, stem]
    Sunflower, // sunflower head with petals                                          [petals, centre, leaf]
    Bloom,     // generic flower: petal ring around a centre on a stem                [petals, centre, stem+leaf]
    Tulip,     // cup-shaped bloom                                                    [petals, petal dark, stem]
    Seeds,     // seed packet: paper envelope with a coloured band and a few seeds   [band colour, paper, seed dots]
    // ---- forage ----
    Mushroom,  // cap + stalk, spots                                                  [cap, stalk, spots]
    Herb,      // sprig of leaves                                                     [leaf, leaf light, stem]
    Shell,     // fan / scallop shell                                                 [shell, light, dark rib]
    Starfish,  // five-armed star                                                     [body, highlight, dots]
    Crystal,   // crystal cluster / snow crystal (facets, glints)                     [body, light, dark]
    Cone,      // pinecone (scaled overlapping scales)                                [scale, light, dark]
    Acorn,     // acorn / nut with a cap                                              [nut, cap, highlight]
    Leaf,      // single autumn / maple leaf with veins                               [leaf, vein, light]
    Pad,       // cactus pad with a fruit/flower on top                               [pad, fruit/flower, spines]
    Shoot,     // bamboo shoot / pointed sprout                                       [body, light, dark ring]
    Reed,      // cattail / reed with a brown spike                                   [stem, spike, light]
    // ---- relics ----
    Coin,      // ancient coin with a stamped design                                  [metal, light, dark]
    Fossil,    // spiral ammonite / fossil fern slab                                  [stone, light, dark]
    Amber,     // amber nugget with a trapped bug                                     [amber, light, dark]
    Compass,   // old compass                                                         [case, face, needle]
    Shard,     // glowing dream/star shard                                            [body, light, dark]
    Tablet,    // clay tablet with carved glyphs                                      [clay, light, dark]
    Arrowhead, // chipped stone arrowhead                                             [stone, light, dark]
    Mirror,    // hand mirror in a bronze frame                                       [frame, glass, dark]
    Comb,      // ornate comb                                                         [body, light, dark]
    Idol,      // small golden idol statuette                                         [metal, light, dark]
    Pearls,    // string of pearls / beads                                            [pearl, string, light]
    Rune,      // runestone with a glowing rune                                       [stone, rune, dark]
    MusicBox,  // little music box                                                    [wood, trim, dark]
    Vase,      // painted clay vase                                                   [clay, paint, dark]
    Tooth,     // large fossil tooth / claw                                           [bone, light, dark]
    StarChart, // rolled star chart / scroll with dots                                [paper, ink, dark]
    Count
};

using IconFn = void (*)(uint32_t* rgba, int size);
constexpr int FARM_ICON_SLOTS = 192;

// Colours are 0xRRGGBB (sRGB). `glow` adds a few bright emissive-looking pixels (crystals, dream shards, glow caps).
// Returns nullptr once the pool is exhausted (the item then falls back to its iconColor blob).
IconFn MakeFarmIcon(IconShape shape, uint32_t c1, uint32_t c2, uint32_t c3, bool glow = false);
} // namespace Farm
