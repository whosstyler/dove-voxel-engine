// CombatSystem items: loot, armour outfits, charms and arrows, with procedural 16x16 pixel icons in the same
// bevel-and-outline style as the CozyCore tool sprites.
#include "game/combat/CombatItems.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <unordered_map>
#include <utility>

#include "game/cozy/Recipes.h"

namespace Combat
{
namespace
{
// ---------------------------------------------------------------------------------------------- icons
struct Rgb
{
    float r = 0, g = 0, b = 0;
};
constexpr Rgb C(float r, float g, float b) { return {r, g, b}; }
Rgb Mix(Rgb a, Rgb b, float t) { return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t}; }
Rgb Mul(Rgb a, float f) { return {a.r * f, a.g * f, a.b * f}; }
const Rgb kWhite = C(255, 252, 244);

float Hash01(int x, int y, int s)
{
    uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u + static_cast<uint32_t>(s) * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return static_cast<float>(h & 0xFFFF) / 65535.0f;
}

// 16x16 canvas: role 1 = shaded (bevel), 2 = flat; Finish() adds the bevel and a dark outline.
struct Canvas
{
    static constexpr int N = 16;
    uint8_t role[N * N] = {};
    Rgb col[N * N];

    bool In(int x, int y) const { return x >= 0 && y >= 0 && x < N && y < N; }
    bool Solid(int x, int y) const { return In(x, y) && role[y * N + x] != 0 && role[y * N + x] != 3; }
    void Put(int x, int y, Rgb c, uint8_t r = 1)
    {
        if (!In(x, y)) return;
        role[y * N + x] = r;
        col[y * N + x] = c;
    }
    void Clear(int x, int y)
    {
        if (In(x, y)) role[y * N + x] = 0;
    }
    void Ellipse(float cx, float cy, float rx, float ry, Rgb c, uint8_t r = 1, float maxY = 99.0f)
    {
        for (int y = 0; y < N; ++y)
            for (int x = 0; x < N; ++x)
            {
                const float dx = (x + 0.5f - cx) / rx, dy = (y + 0.5f - cy) / ry;
                if (dx * dx + dy * dy <= 1.0f && y + 0.5f <= maxY) Put(x, y, c, r);
            }
    }
    void Disc(float cx, float cy, float rad, Rgb c, uint8_t r = 1) { Ellipse(cx, cy, rad, rad, c, r); }
    void Rect(int x0, int y0, int w, int h, Rgb c, uint8_t r = 1)
    {
        for (int y = y0; y < y0 + h; ++y)
            for (int x = x0; x < x0 + w; ++x) Put(x, y, c, r);
    }
    void Line(float x0, float y0, float x1, float y1, Rgb c, uint8_t r = 1)
    {
        const int n = static_cast<int>(std::max(std::fabs(x1 - x0), std::fabs(y1 - y0)) * 2.0f) + 1;
        for (int i = 0; i <= n; ++i)
        {
            const float t = static_cast<float>(i) / static_cast<float>(n);
            Put(static_cast<int>(std::floor(x0 + (x1 - x0) * t)), static_cast<int>(std::floor(y0 + (y1 - y0) * t)), c, r);
        }
    }
    // Filled triangle (either winding).
    void Tri(float ax, float ay, float bx, float by, float cx, float cy, Rgb c, uint8_t r = 1)
    {
        for (int y = 0; y < N; ++y)
            for (int x = 0; x < N; ++x)
            {
                const float px = x + 0.5f, py = y + 0.5f;
                const float d1 = (bx - ax) * (py - ay) - (by - ay) * (px - ax);
                const float d2 = (cx - bx) * (py - by) - (cy - by) * (px - bx);
                const float d3 = (ax - cx) * (py - cy) - (ay - cy) * (px - cx);
                const bool neg = d1 < 0 || d2 < 0 || d3 < 0, pos = d1 > 0 || d2 > 0 || d3 > 0;
                if (!(neg && pos)) Put(x, y, c, r);
            }
    }
    void Finish()
    {
        for (int y = 0; y < N; ++y)
            for (int x = 0; x < N; ++x)
            {
                const int i = y * N + x;
                if (role[i] != 1) continue;
                float k = 1.0f;
                if (!Solid(x, y - 1)) k += 0.2f;
                if (!Solid(x - 1, y)) k += 0.1f;
                if (!Solid(x, y + 1)) k -= 0.24f;
                if (!Solid(x + 1, y)) k -= 0.14f;
                k += (Hash01(x, y, 91) - 0.5f) * 0.07f;
                col[i] = Mul(col[i], k);
            }
        uint8_t outline[N * N] = {};
        Rgb oc[N * N];
        for (int y = 0; y < N; ++y)
            for (int x = 0; x < N; ++x)
            {
                if (role[y * N + x] != 0) continue;
                const int dx[4] = {0, -1, 1, 0}, dy[4] = {-1, 0, 0, 1};
                for (int d = 0; d < 4; ++d)
                    if (Solid(x + dx[d], y + dy[d]))
                    {
                        outline[y * N + x] = 1;
                        oc[y * N + x] = Mix(Mul(col[(y + dy[d]) * N + x + dx[d]], 0.28f), C(28, 18, 30), 0.5f);
                        break;
                    }
            }
        for (int i = 0; i < N * N; ++i)
            if (outline[i])
            {
                role[i] = 3;
                col[i] = oc[i];
            }
    }
    void ToRgba(uint32_t* out, int size) const
    {
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x)
            {
                const int sx = std::min(N - 1, x * N / size), sy = std::min(N - 1, y * N / size);
                const int i = sy * N + sx;
                if (role[i] == 0)
                {
                    out[y * size + x] = 0;
                    continue;
                }
                auto ch = [](float v) { return static_cast<uint32_t>(std::min(255.0f, std::max(0.0f, v)) + 0.5f); };
                out[y * size + x] = ch(col[i].r) | (ch(col[i].g) << 8) | (ch(col[i].b) << 16) | 0xFF000000u;
            }
    }
};

enum class Shape : uint8_t
{
    Gel, Orb, Silk, Wing, Shell, Cap, Core, Dust, Fang, Moss, Feather, Cloud, Veil, Jelly, Outfit, Charm, Arrow
};

struct IconSpec
{
    Shape shape;
    Rgb a, b, c; // main, secondary, accent
};

void Paint(const IconSpec& s, uint32_t* rgba, int size)
{
    Canvas k;
    const Rgb a = s.a, b = s.b, c = s.c;
    switch (s.shape)
    {
    case Shape::Gel:
        k.Ellipse(8, 10.5f, 6.4f, 4.6f, a);
        k.Ellipse(8, 8.6f, 4.6f, 3.2f, Mix(a, kWhite, 0.18f));
        k.Disc(10.5f, 11.0f, 1.1f, b, 2);
        k.Put(5, 8, kWhite, 2), k.Put(6, 7, kWhite, 2), k.Put(5, 9, Mix(a, kWhite, 0.6f), 2);
        k.Put(9, 13, c, 2);
        break;
    case Shape::Orb:
        k.Disc(8, 8, 5.4f, a);
        k.Disc(8, 8, 3.6f, b, 2);
        k.Disc(7.3f, 7.3f, 1.7f, c, 2);
        k.Put(2, 3, c, 2), k.Put(13, 12, c, 2), k.Put(13, 2, b, 2), k.Put(1, 11, b, 2);
        break;
    case Shape::Silk:
        k.Disc(8, 9, 5.2f, a);
        k.Line(3.5f, 7.5f, 12.5f, 10.5f, b, 2);
        k.Line(4.5f, 12.5f, 12, 5.5f, b, 2);
        k.Line(6, 4.5f, 10.5f, 13.5f, b, 2);
        k.Line(12, 5, 14.5f, 1.5f, c, 2);
        break;
    case Shape::Wing:
        k.Tri(1.5f, 4, 14.5f, 3, 12.5f, 9.5f, a);
        k.Tri(1.5f, 4, 12.5f, 9.5f, 8, 12.5f, a);
        k.Tri(1.5f, 4, 8, 12.5f, 3.5f, 10.5f, a);
        k.Line(1.5f, 4, 14.5f, 3, b, 2);
        k.Line(1.5f, 4, 12.5f, 9.5f, b, 2);
        k.Line(1.5f, 4, 8, 12.5f, b, 2);
        k.Put(1, 4, c, 2), k.Put(2, 4, c, 2);
        break;
    case Shape::Shell:
        k.Ellipse(8, 11, 6.6f, 6.0f, a, 1, 11.0f);
        k.Rect(2, 11, 12, 2, b);
        for (int x : {5, 8, 11}) k.Line(static_cast<float>(x), 6.5f, static_cast<float>(x), 10.5f, Mul(a, 0.78f), 2);
        k.Put(6, 6, c, 2), k.Put(10, 7, c, 2);
        break;
    case Shape::Cap:
        k.Rect(6, 8, 4, 6, b);
        k.Ellipse(8, 8.5f, 7.0f, 5.5f, a, 1, 8.6f);
        k.Disc(4.8f, 5.8f, 1.1f, c, 2), k.Disc(9.8f, 4.6f, 1.3f, c, 2), k.Disc(11.8f, 7.2f, 0.9f, c, 2);
        k.Put(7, 11, Mul(b, 0.6f), 2), k.Put(8, 11, Mul(b, 0.6f), 2);
        break;
    case Shape::Core:
        k.Tri(8, 0.5f, 14.5f, 8, 8, 15.5f, a);
        k.Tri(8, 0.5f, 1.5f, 8, 8, 15.5f, a);
        k.Tri(8, 3.5f, 11.5f, 8, 8, 12.5f, b, 2);
        k.Tri(8, 3.5f, 4.5f, 8, 8, 12.5f, b, 2);
        k.Put(7, 7, c, 2), k.Put(8, 7, c, 2), k.Put(7, 8, c, 2);
        break;
    case Shape::Dust:
        k.Ellipse(8, 11, 5.2f, 4.2f, a);
        k.Rect(6, 5, 4, 2, b);
        k.Put(5, 4, b), k.Put(10, 4, b);
        k.Put(2, 2, c, 2), k.Put(3, 3, c, 2), k.Put(1, 3, c, 2), k.Put(3, 1, c, 2);
        k.Put(13, 2, c, 2), k.Put(12, 6, c, 2), k.Put(8, 11, c, 2), k.Put(10, 10, kWhite, 2);
        break;
    case Shape::Fang:
        k.Tri(4.5f, 1.5f, 12.5f, 2.5f, 9, 15, a);
        k.Line(6, 3, 9, 13, b, 2);
        k.Rect(4, 1, 9, 2, c);
        break;
    case Shape::Moss:
        k.Disc(5, 10.5f, 3.4f, a);
        k.Disc(10.5f, 9.5f, 3.8f, a);
        k.Disc(8, 7, 3.2f, Mix(a, b, 0.4f));
        k.Line(4, 6, 3, 3, b, 2), k.Line(12, 6, 13, 3, b, 2);
        k.Put(8, 5, c, 2), k.Put(7, 4, c, 2), k.Put(9, 4, c, 2);
        break;
    case Shape::Feather:
        for (int i = 0; i <= 10; ++i)
        {
            const float t = static_cast<float>(i) / 10.0f;
            const float px = 3.5f + 9.5f * t, py = 12.5f - 9.5f * t, w = 2.6f * std::sin(t * 3.1416f) + 0.6f;
            k.Disc(px - 0.7f * w * 0.7f, py - 0.7f * w * 0.7f, w * 0.8f, i % 3 == 0 ? b : a);
            k.Disc(px + 0.7f * w * 0.7f, py + 0.7f * w * 0.7f, w * 0.8f, a);
        }
        k.Line(1.5f, 14.5f, 13.5f, 2.5f, c, 2);
        break;
    case Shape::Cloud:
        k.Disc(5, 10, 3.3f, a);
        k.Disc(9, 7.8f, 4.1f, a);
        k.Disc(12.2f, 10.4f, 2.8f, a);
        k.Rect(4, 10, 10, 3, a);
        k.Line(4, 12.5f, 13, 12.5f, b, 2);
        k.Put(7, 6, c, 2), k.Put(8, 5, c, 2);
        break;
    case Shape::Veil:
        for (int x = 3; x <= 12; ++x)
        {
            const float w = std::sin(static_cast<float>(x) * 0.9f);
            const int y0 = 3 + static_cast<int>(std::round(w * 0.8f)), y1 = 12 + static_cast<int>(std::round(w * 1.4f));
            for (int y = y0; y <= y1; ++y) k.Put(x, y, (x % 3 == 0) ? b : a);
        }
        k.Put(6, 7, c, 2), k.Put(9, 7, c, 2);
        break;
    case Shape::Jelly:
        k.Ellipse(8, 8, 6.2f, 5.0f, a, 1, 8.2f);
        k.Ellipse(8, 7.5f, 3.4f, 2.4f, b, 2, 8.0f);
        for (int i = 0; i < 4; ++i)
        {
            const float x = 4.0f + static_cast<float>(i) * 2.6f;
            k.Line(x, 8.5f, x + ((i & 1) ? 1.0f : -1.0f), 14.5f, c, 2);
        }
        k.Put(8, 4, kWhite, 2);
        break;
    case Shape::Outfit:
        k.Rect(2, 3, 12, 3, a);
        k.Rect(4, 5, 8, 9, a);
        k.Rect(1, 5, 3, 4, a), k.Rect(12, 5, 3, 4, a);
        k.Rect(1, 8, 3, 1, c), k.Rect(12, 8, 3, 1, c);
        k.Rect(4, 13, 8, 1, c);
        k.Rect(4, 10, 8, 1, b);
        k.Put(7, 3, b, 2), k.Put(8, 3, b, 2), k.Put(7, 4, b, 2), k.Put(8, 4, b, 2);
        k.Put(7, 7, c, 2), k.Put(8, 7, c, 2);
        break;
    case Shape::Charm:
        k.Line(4, 1, 8, 6, b, 2);
        k.Line(12, 1, 8, 6, b, 2);
        k.Disc(8, 10, 4.3f, a);
        k.Disc(8, 10, 2.3f, c);
        k.Put(7, 9, kWhite, 2);
        break;
    case Shape::Arrow:
        k.Line(2.5f, 13.5f, 11.5f, 4.5f, b);
        k.Tri(10, 3, 14.5f, 1.5f, 13, 6, c);
        k.Tri(1, 11, 4, 12, 2, 15, a);
        k.Tri(4, 11, 5, 14, 2, 15, a);
        break;
    }
    k.Finish();
    k.ToRgba(rgba, size);
}

// ---------------------------------------------------------------------------------------------- item table
enum class Kind : uint8_t
{
    Loot,
    Ammo,
    Outfit,
    Charm
};

struct Entry
{
    const char* key;
    const char* name;
    const char* desc;
    Kind kind;
    int sell;
    int rarity;
    bool glows;
    IconSpec icon;
    float defense;      // outfits
    int tier;           // outfits
    CharmEffect effect; // charms
};

// Outfit palettes per tier (main, shade, trim).
#define OUTFIT(main, shade, trim) {Shape::Outfit, main, shade, trim}
#define CHARM(gem, cord) {Shape::Charm, C(214, 170, 90), cord, gem}

const Entry kEntries[] = {
    {"loot.slime_gel", "Slime Gel", "Wobbly, sticky and oddly cheerful.", Kind::Loot, 6, 0, false,
     {Shape::Gel, C(118, 214, 112), C(196, 250, 170), C(60, 140, 70)}, 0, 0, CharmEffect::None},
    {"loot.wisp_light", "Wisp Glow", "A captured flicker of night light.", Kind::Loot, 14, 1, true,
     {Shape::Orb, C(96, 196, 230), C(170, 240, 255), C(250, 255, 255)}, 0, 0, CharmEffect::None},
    {"loot.spider_silk", "Spider Silk", "Fine and strong. Weavers love it.", Kind::Loot, 10, 0, false,
     {Shape::Silk, C(226, 220, 240), C(170, 156, 196), C(200, 190, 220)}, 0, 0, CharmEffect::None},
    {"loot.bat_wing", "Bat Wing", "Leathery and surprisingly soft.", Kind::Loot, 9, 0, false,
     {Shape::Wing, C(136, 104, 112), C(82, 60, 70), C(60, 44, 50)}, 0, 0, CharmEffect::None},
    {"loot.crab_shell", "Rock Crab Shell", "A tough little shield of stone.", Kind::Loot, 16, 0, false,
     {Shape::Shell, C(150, 146, 140), C(108, 104, 100), C(120, 168, 92)}, 0, 0, CharmEffect::None},
    {"loot.glow_cap", "Glow Cap", "A walking mushroom's cap. Still faintly glowing.", Kind::Loot, 14, 0, false,
     {Shape::Cap, C(178, 92, 196), C(240, 226, 200), C(170, 255, 236)}, 0, 0, CharmEffect::None},
    {"loot.golem_core", "Golem Core", "Hums with sleepy crystal energy.", Kind::Loot, 42, 2, true,
     {Shape::Core, C(84, 176, 236), C(170, 236, 255), C(255, 255, 255)}, 0, 0, CharmEffect::None},
    {"loot.prism_dust", "Prism Dust", "Every grain is a tiny rainbow.", Kind::Loot, 34, 1, true,
     {Shape::Dust, C(196, 170, 232), C(150, 110, 70), C(255, 240, 160)}, 0, 0, CharmEffect::None},
    {"loot.snapper_fang", "Snapper Fang", "From a very hungry plant.", Kind::Loot, 30, 1, false,
     {Shape::Fang, C(246, 238, 214), C(210, 196, 160), C(112, 172, 80)}, 0, 0, CharmEffect::None},
    {"loot.ancient_moss", "Ancient Moss", "It grew on a guardian for a thousand years.", Kind::Loot, 48, 2, false,
     {Shape::Moss, C(92, 168, 96), C(150, 214, 120), C(250, 226, 120)}, 0, 0, CharmEffect::None},
    {"loot.magma_gel", "Magma Gel", "Warm jelly with a molten heart.", Kind::Loot, 50, 2, true,
     {Shape::Gel, C(232, 104, 44), C(255, 214, 96), C(120, 40, 24)}, 0, 0, CharmEffect::None},
    {"loot.ember_core", "Ember Core", "A little coal that never goes out.", Kind::Loot, 60, 2, true,
     {Shape::Core, C(214, 70, 34), C(255, 170, 60), C(255, 244, 180)}, 0, 0, CharmEffect::None},
    {"loot.shade_veil", "Shade Veil", "A scrap of living shadow. Cool to the touch.", Kind::Loot, 80, 3, false,
     {Shape::Veil, C(92, 70, 140), C(62, 46, 100), C(226, 180, 255)}, 0, 0, CharmEffect::None},
    {"loot.star_jelly", "Stardrop Jelly", "Tastes faintly of moonlight.", Kind::Loot, 76, 3, true,
     {Shape::Jelly, C(250, 180, 214), C(255, 236, 160), C(206, 150, 230)}, 0, 0, CharmEffect::None},
    {"loot.storm_feather", "Storm Feather", "It crackles when you stroke it.", Kind::Loot, 44, 2, false,
     {Shape::Feather, C(120, 150, 196), C(220, 232, 250), C(255, 236, 110)}, 0, 0, CharmEffect::None},
    {"loot.cloud_fluff", "Cloud Fluff", "A pinch of cloud, soft as sleep.", Kind::Loot, 30, 1, false,
     {Shape::Cloud, C(246, 248, 255), C(196, 210, 236), C(255, 210, 220)}, 0, 0, CharmEffect::None},

    {"ammo.arrow", "Arrow", "Ammunition for bows. Craft a bundle by hand.", Kind::Ammo, 1, 0, false,
     {Shape::Arrow, C(236, 236, 240), C(150, 104, 58), C(176, 180, 190)}, 0, 0, CharmEffect::None},

    {"armor.padded", "Padded Vest", "Quilted cloth. Better than nothing! (6% defence)", Kind::Outfit, 30, 0, false,
     OUTFIT(C(176, 150, 112), C(124, 98, 70), C(220, 204, 170)), 0.06f, 0, CharmEffect::None},
    {"armor.copper", "Copper Mail", "Warm orange rings. (12% defence)", Kind::Outfit, 90, 0, false,
     OUTFIT(C(196, 112, 62), C(130, 70, 40), C(250, 190, 120)), 0.12f, 1, CharmEffect::None},
    {"armor.iron", "Iron Plate", "Sturdy and dependable. (20% defence)", Kind::Outfit, 160, 1, false,
     OUTFIT(C(168, 176, 188), C(98, 106, 120), C(236, 240, 246)), 0.20f, 2, CharmEffect::None},
    {"armor.gold", "Gilded Guard", "Shiny, silk-lined and very fancy. (27% defence)", Kind::Outfit, 260, 1, false,
     OUTFIT(C(232, 182, 52), C(160, 112, 24), C(255, 244, 170)), 0.27f, 3, CharmEffect::None},
    {"armor.crystal", "Crystal Aegis", "Hums when danger is near. (36% defence)", Kind::Outfit, 420, 2, true,
     OUTFIT(C(96, 190, 236), C(44, 112, 190), C(232, 255, 255)), 0.36f, 4, CharmEffect::None},
    {"armor.magmite", "Magmite Plate", "Forged hot, stays warm. (46% defence)", Kind::Outfit, 640, 3, true,
     OUTFIT(C(140, 50, 32), C(80, 26, 20), C(255, 150, 60)), 0.46f, 5, CharmEffect::None},
    {"armor.starlight", "Starlight Raiment", "Woven from the night sky itself. (56% defence)", Kind::Outfit, 980, 4, true,
     OUTFIT(C(146, 104, 226), C(84, 52, 150), C(255, 246, 200)), 0.56f, 6, CharmEffect::None},

    {"charm.slime", "Bouncy Charm", "Dodge rolls go further and recover faster.", Kind::Charm, 60, 1, false,
     CHARM(C(130, 226, 120), C(110, 80, 52)), 0, 0, CharmEffect::Bounce},
    {"charm.batwing", "Bat-Wing Charm", "Light on your feet: +12% move speed.", Kind::Charm, 70, 1, false,
     CHARM(C(150, 112, 124), C(110, 80, 52)), 0, 0, CharmEffect::Wing},
    {"charm.ember", "Ember Charm", "A fierce little spark: +15% damage.", Kind::Charm, 140, 2, true,
     CHARM(C(255, 120, 50), C(110, 80, 52)), 0, 0, CharmEffect::Ember},
    {"charm.prism", "Prism Charm", "Sees the weak spot: +10% critical chance.", Kind::Charm, 130, 2, true,
     CHARM(C(200, 170, 255), C(110, 80, 52)), 0, 0, CharmEffect::Prism},
    {"charm.guardian", "Guardian Charm", "Ancient protection: +8% defence.", Kind::Charm, 150, 2, false,
     CHARM(C(100, 190, 110), C(110, 80, 52)), 0, 0, CharmEffect::Guard},
    {"charm.star", "Star Charm", "Slowly mends you while things are calm.", Kind::Charm, 220, 3, true,
     CHARM(C(255, 220, 120), C(200, 170, 230)), 0, 0, CharmEffect::Star},
    {"charm.gale", "Gale Charm", "Arrows fly faster and hit harder (+25%).", Kind::Charm, 160, 2, false,
     CHARM(C(170, 214, 255), C(200, 210, 230)), 0, 0, CharmEffect::Gale},
};
#undef OUTFIT
#undef CHARM
constexpr size_t kEntryCount = sizeof(kEntries) / sizeof(kEntries[0]);

template <size_t I> void PaintEntry(uint32_t* rgba, int size) { Paint(kEntries[I].icon, rgba, size); }
template <size_t... I> std::array<void (*)(uint32_t*, int), sizeof...(I)> MakePainters(std::index_sequence<I...>)
{
    return {&PaintEntry<I>...};
}

std::unordered_map<ItemId, GearInfo>& GearTable()
{
    static std::unordered_map<ItemId, GearInfo> t;
    return t;
}

void R(const char* key, const char* out, int n, std::vector<RecipeInput> in, const char* station)
{
    Recipe r;
    r.key = key;
    r.output = out;
    r.count = n;
    r.inputs = std::move(in);
    r.station = station;
    r.unlockedByDefault = true;
    Recipes::Register(r);
}
} // namespace

void RegisterItems()
{
    static const auto painters = MakePainters(std::make_index_sequence<kEntryCount>{});
    for (size_t i = 0; i < kEntryCount; ++i)
    {
        const Entry& e = kEntries[i];
        ItemId id = Items::Find(e.key);
        if (id == ITEM_NONE)
        {
            ItemDef d;
            d.key = e.key;
            d.name = e.name;
            d.description = e.desc;
            d.paintIcon = painters[i];
            d.sellPrice = e.sell;
            d.rarity = static_cast<uint8_t>(e.rarity);
            d.flags = e.glows ? ITEMF_GLOWS : ITEMF_NONE;
            switch (e.kind)
            {
            case Kind::Loot:
                d.category = ItemCategory::Material;
                d.flags |= ITEMF_GIFTABLE;
                break;
            case Kind::Ammo:
                d.category = ItemCategory::Weapon;
                d.buyPrice = 3;
                break;
            case Kind::Outfit:
            case Kind::Charm:
                d.category = ItemCategory::Misc;
                d.maxStack = 1;
                d.useCooldown = 0.3f;
                break;
            }
            id = Items::Register(d);
        }
        if (e.kind == Kind::Outfit) GearTable()[id] = {GearSlot::Outfit, e.defense, CharmEffect::None, e.tier};
        else if (e.kind == Kind::Charm) GearTable()[id] = {GearSlot::Charm, 0.0f, e.effect, 0};
    }
}

void RegisterRecipes()
{
    R("combat_arrows", "ammo.arrow", 6, {{"material.stick", 1}, {"material.stone", 1}, {"material.fibre", 1}}, "hand");
    R("combat_arrows_feather", "ammo.arrow", 12, {{"material.stick", 2}, {"material.stone", 1}, {"material.feather", 1}}, "hand");

    R("combat_armor_padded", "armor.padded", 1, {{"material.cloth", 4}, {"material.string", 2}}, "loom");
    R("combat_armor_copper", "armor.copper", 1, {{"ingot.copper", 6}, {"material.cloth", 2}}, "anvil");
    R("combat_armor_iron", "armor.iron", 1, {{"ingot.iron", 6}, {"loot.crab_shell", 2}, {"material.cloth", 2}}, "anvil");
    R("combat_armor_gold", "armor.gold", 1, {{"ingot.gold", 5}, {"loot.spider_silk", 3}}, "anvil");
    R("combat_armor_crystal", "armor.crystal", 1, {{"gem.crystal", 5}, {"loot.golem_core", 2}, {"ingot.iron", 2}}, "anvil");
    R("combat_armor_magmite", "armor.magmite", 1, {{"ingot.magmite", 6}, {"loot.ember_core", 2}, {"loot.magma_gel", 2}}, "anvil");
    R("combat_armor_starlight", "armor.starlight", 1, {{"ingot.starlight", 6}, {"loot.star_jelly", 2}, {"loot.shade_veil", 2}}, "anvil");

    R("combat_charm_slime", "charm.slime", 1, {{"loot.slime_gel", 6}, {"material.string", 1}}, "workbench");
    R("combat_charm_batwing", "charm.batwing", 1, {{"loot.bat_wing", 4}, {"loot.spider_silk", 2}}, "workbench");
    R("combat_charm_ember", "charm.ember", 1, {{"loot.ember_core", 2}, {"ingot.gold", 1}}, "workbench");
    R("combat_charm_prism", "charm.prism", 1, {{"loot.prism_dust", 3}, {"gem.crystal", 1}}, "workbench");
    R("combat_charm_guardian", "charm.guardian", 1, {{"loot.ancient_moss", 2}, {"loot.crab_shell", 2}}, "workbench");
    R("combat_charm_star", "charm.star", 1, {{"loot.star_jelly", 2}, {"loot.wisp_light", 2}}, "workbench");
    R("combat_charm_gale", "charm.gale", 1, {{"loot.storm_feather", 3}, {"loot.cloud_fluff", 3}}, "workbench");
}

GearInfo GetGear(ItemId id)
{
    auto it = GearTable().find(id);
    return it == GearTable().end() ? GearInfo{} : it->second;
}

const char* CharmEffectText(CharmEffect e)
{
    switch (e)
    {
    case CharmEffect::Bounce: return "Longer, quicker dodge rolls";
    case CharmEffect::Wing: return "+12% move speed";
    case CharmEffect::Ember: return "+15% damage";
    case CharmEffect::Prism: return "+10% critical chance";
    case CharmEffect::Guard: return "+8% defence";
    case CharmEffect::Star: return "Mends you while calm";
    case CharmEffect::Gale: return "+25% bow damage, faster arrows";
    default: return "";
    }
}

uint32_t OutfitColor(int tier)
{
    static const uint32_t c[] = {0xFF70A0B0u, 0xFF3E70C4u, 0xFFBCB0A8u, 0xFF34B6E8u, 0xFFECBE60u, 0xFF2032A0u, 0xFFE268A0u};
    return c[std::clamp(tier, 0, 6)];
}
} // namespace Combat
