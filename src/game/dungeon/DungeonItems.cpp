// Dungeon items (key.*, trophy.*, relic_gear.*, dungeon.*), their procedural icons, and chest / boss loot.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

#include "audio/SoundCue.h"
#include "game/Game.h"
#include "game/GameState.h"
#include "game/Items.h"
#include "game/Particles.h"
#include "game/cozy/ItemIcons.h"
#include "game/dungeon/DungeonSystem.h"

using namespace dungeon;

namespace
{
// Per-boss data indexed by BossId (caves, crystal, jungle, magma, dream, sky).
struct BossLoot
{
    const char* trophyName;
    const char* relicName;
    const char* relicDesc;
    const char* treasureName;
    int relicTier;
    uint32_t glow;  // 0xRRGGBB
    uint32_t body;  // trophy statuette colour
};
const BossLoot kLoot[6] = {
    {"Grumblestone Trophy", "Burrower's Blade", "A stout blade dug from the Mole-King's den. Smells of warm earth.", "Grumble Medallion", 2, 0xFFB060, 0x8A6E52},
    {"Prism Warden Trophy", "Prismheart Blade", "Light bends around its edge in tiny rainbows.", "Prism Idol", 4, 0x6FE3FF, 0x8FB8E0},
    {"Overgrown Colossus Trophy", "Verdant Fang", "A living blade. A little leaf sprouts from the hilt each spring.", "Overgrown Idol", 3, 0x7CFF8A, 0x5E8A3E},
    {"Cinder Wyrm Trophy", "Cinderfang", "Warm to the touch, always. Great for toasting marshmallows.", "Cinder Idol", 5, 0xFF7A2A, 0x8A3A2A},
    {"Lullaby Moth Queen Trophy", "Lullaby Edge", "It hums a soft tune when swung. Monsters find it very relaxing.", "Dream Idol", 6, 0xC8A0FF, 0x9A7AC8},
    {"Tempest Roc Trophy", "Stormfeather Sword", "Light as a feather, quick as a gust.", "Storm Idol", 3, 0xBFE8FF, 0xC8D0E0},
};

// ---- tiny 16x16 painter (sRGB RGBA8 0xAABBGGRR), nearest-scaled to the requested size ----
struct Canvas
{
    uint32_t px[256] = {};
    void Set(int x, int y, uint32_t rgb, uint32_t a = 255)
    {
        if (x < 0 || y < 0 || x > 15 || y > 15) return;
        px[y * 16 + x] = (a << 24) | ((rgb & 255u) << 16) | (rgb & 0xFF00u) | ((rgb >> 16) & 255u);
    }
    void Rect(int x0, int y0, int x1, int y1, uint32_t rgb)
    {
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) Set(x, y, rgb);
    }
    void Blit(uint32_t* rgba, int size) const
    {
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x) rgba[y * size + x] = px[(y * 16 / size) * 16 + (x * 16 / size)];
    }
};

uint32_t Shade(uint32_t rgb, float k)
{
    auto ch = [&](int s) { return static_cast<uint32_t>(std::min(255.0f, static_cast<float>((rgb >> s) & 255u) * k)) << s; };
    return ch(16) | ch(8) | ch(0);
}

void PaintKey(uint32_t* rgba, int size)
{
    Canvas c;
    const uint32_t gold = 0xF2C85B, dark = 0xA87A2A, glow = 0x7FD9FF;
    for (int y = 2; y <= 7; ++y)
        for (int x = 2; x <= 7; ++x)
        {
            const int dx = 2 * x - 9, dy = 2 * y - 9;
            const int d = dx * dx + dy * dy;
            if (d <= 30 && d >= 6) c.Set(x, y, d > 20 ? dark : gold);
        }
    c.Set(4, 4, glow), c.Set(5, 4, glow), c.Set(4, 5, glow), c.Set(5, 5, glow);
    for (int k = 0; k < 8; ++k) c.Set(7 + k, 7 + k, gold), c.Set(8 + k, 7 + k, dark);
    c.Rect(10, 12, 11, 13, gold);
    c.Rect(12, 14, 13, 15, gold);
    c.Set(11, 13, dark), c.Set(13, 15, dark);
    c.Blit(rgba, size);
}

void PaintHeart(uint32_t* rgba, int size)
{
    Canvas c;
    static const char* rows[] = {"................", "................", "...XXX....XXX...", "..XOOOX..XOOOX..", ".XOWWOOXXOOOOOX.",
                                 ".XOWOOOOOOOOOOX.", ".XOOOOOOOOOOOOX.", ".XOOOOOOOOOOOOX.", "..XOOOOOOOOOOX..", "...XOOOOOOOOX...",
                                 "....XOOOOOOX....", ".....XOOOOX.....", "......XOOX......", ".......XX.......", "................", "................"};
    for (int y = 0; y < 16; ++y)
        for (int x = 0; x < 16; ++x)
        {
            const char ch = rows[y][x];
            if (ch == 'X') c.Set(x, y, 0x9A2A5A);
            else if (ch == 'O') c.Set(x, y, (x + y) % 5 == 0 ? 0xFF9AC8 : 0xF0507E);
            else if (ch == 'W') c.Set(x, y, 0xFFF0F6);
        }
    c.Blit(rgba, size);
}

void PaintTrophy(int i, uint32_t* rgba, int size)
{
    Canvas c;
    const BossLoot& L = kLoot[i];
    const uint32_t gold = 0xF2C85B, goldD = 0xB0862E;
    c.Rect(4, 13, 11, 14, goldD);
    c.Rect(5, 12, 10, 12, gold);
    c.Rect(7, 10, 8, 11, gold);
    // the statuette: a little round guardian with glowing eyes
    for (int y = 2; y <= 9; ++y)
        for (int x = 3; x <= 12; ++x)
        {
            const int dx = 2 * x - 15, dy = 2 * y - 11;
            if (dx * dx + dy * dy * 2 <= 90) c.Set(x, y, dx < 0 && dy < 0 ? Shade(L.body, 1.25f) : L.body);
        }
    c.Set(6, 5, L.glow), c.Set(9, 5, L.glow);
    c.Set(5, 2, Shade(L.body, 0.8f)), c.Set(10, 2, Shade(L.body, 0.8f));
    c.Set(7, 7, Shade(L.body, 0.6f)), c.Set(8, 7, Shade(L.body, 0.6f));
    c.Blit(rgba, size);
}

void PaintIdol(int i, uint32_t* rgba, int size)
{
    Canvas c;
    const BossLoot& L = kLoot[i];
    const uint32_t gold = 0xE8B84A, goldD = 0xA87A2A, goldL = 0xFFE08A;
    for (int y = 3; y <= 13; ++y)
    {
        const int w = y < 6 ? 2 : (y < 10 ? 3 : 4);
        c.Rect(8 - w, y, 7 + w, y, gold);
        c.Set(8 - w, y, goldD), c.Set(7 + w, y, goldL);
    }
    c.Rect(5, 2, 10, 2, goldD);
    c.Set(6, 5, L.glow), c.Set(9, 5, L.glow);
    c.Rect(6, 8, 9, 9, L.glow);
    c.Rect(4, 14, 11, 14, goldD);
    c.Blit(rgba, size);
}

void PaintRelic(int i, uint32_t* rgba, int size)
{
    Cozy::IconFn base = Cozy::ToolIcon(Cozy::ToolKind::Sword, kLoot[i].relicTier);
    if (base) base(rgba, size);
    // tint the blade towards the guardian's glow and add a gem sparkle
    const uint32_t g = kLoot[i].glow;
    const uint32_t gr = (g >> 16) & 255u, gg = (g >> 8) & 255u, gb = g & 255u;
    for (int k = 0; k < size * size; ++k)
    {
        const uint32_t p = rgba[k];
        if ((p >> 24) < 128) continue;
        const uint32_t r = p & 255u, gch = (p >> 8) & 255u, b = (p >> 16) & 255u;
        const uint32_t nr = (r * 2 + gr) / 3, ng = (gch * 2 + gg) / 3, nb = (b * 2 + gb) / 3;
        rgba[k] = (p & 0xFF000000u) | (nb << 16) | (ng << 8) | nr;
    }
    const int s = std::max(1, size / 16);
    for (int y = 0; y < s; ++y)
        for (int x = 0; x < s; ++x)
        {
            const int px = 3 * s + x, py = 12 * s + y;
            if (px < size && py < size) rgba[py * size + px] = 0xFF000000u | (gb << 16) | (gg << 8) | gr;
        }
}

template <int I> void TrophyIcon(uint32_t* rgba, int size) { PaintTrophy(I, rgba, size); }
template <int I> void IdolIcon(uint32_t* rgba, int size) { PaintIdol(I, rgba, size); }
template <int I> void RelicIcon(uint32_t* rgba, int size) { PaintRelic(I, rgba, size); }
using Painter = void (*)(uint32_t*, int);
const Painter kTrophyIcons[6] = {TrophyIcon<0>, TrophyIcon<1>, TrophyIcon<2>, TrophyIcon<3>, TrophyIcon<4>, TrophyIcon<5>};
const Painter kIdolIcons[6] = {IdolIcon<0>, IdolIcon<1>, IdolIcon<2>, IdolIcon<3>, IdolIcon<4>, IdolIcon<5>};
const Painter kRelicIcons[6] = {RelicIcon<0>, RelicIcon<1>, RelicIcon<2>, RelicIcon<3>, RelicIcon<4>, RelicIcon<5>};

void Give(GameContext& ctx, const char* key, int count)
{
    if (count <= 0) return;
    const ItemId id = Items::Find(key);
    if (id != ITEM_NONE) ctx.game->GiveItem(id, count, true);
}
} // namespace

void DungeonSystem::RegisterContent()
{
    auto reg = [](ItemDef& d) {
        if (Items::Find(d.key) == ITEM_NONE) Items::Register(d);
    };
    {
        ItemDef d;
        d.key = "key.dungeon";
        d.name = "Dungeon Key";
        d.description = "Opens the great locked door to a dungeon guardian's arena.";
        d.category = ItemCategory::Quest;
        d.maxStack = 9;
        d.paintIcon = PaintKey;
        d.rarity = 2;
        d.flags = ITEMF_GLOWS;
        reg(d);
    }
    {
        ItemDef d;
        d.key = "dungeon.heart_crystal";
        d.name = "Heart Crystal";
        d.description = "Right click to raise your maximum health by 10 (up to 200).";
        d.category = ItemCategory::Misc;
        d.maxStack = 9;
        d.paintIcon = PaintHeart;
        d.rarity = 3;
        d.sellPrice = 250;
        d.flags = ITEMF_GLOWS;
        reg(d);
    }
    for (int i = 0; i < 6; ++i)
    {
        const BossDef& def = GetBossDef(static_cast<BossId>(i));
        const BossLoot& L = kLoot[i];
        {
            ItemDef d;
            d.key = std::string("trophy.") + def.key;
            d.name = L.trophyName;
            d.description = std::string("Proof that you calmed ") + def.name + ". Lovely on a shelf.";
            d.category = ItemCategory::Relic;
            d.maxStack = 1;
            d.paintIcon = kTrophyIcons[i];
            d.rarity = 4;
            d.sellPrice = 0;
            d.flags = ITEMF_GIFTABLE | ITEMF_DONATABLE | ITEMF_UNIQUE;
            reg(d);
        }
        {
            ItemDef d;
            d.key = std::string("relic_gear.") + def.key + "_blade";
            d.name = L.relicName;
            d.description = L.relicDesc;
            d.category = ItemCategory::Weapon;
            d.maxStack = 1;
            d.tool = ToolType::Sword;
            d.toolTier = L.relicTier;
            d.damage = 4.0f + 2.5f * static_cast<float>(L.relicTier) + 3.0f;
            d.useCooldown = 0.36f;
            d.paintIcon = kRelicIcons[i];
            d.rarity = 3;
            d.sellPrice = 300 + 120 * L.relicTier;
            d.flags = ITEMF_GLOWS;
            reg(d);
        }
        {
            ItemDef d;
            d.key = std::string("dungeon.treasure.") + def.key;
            d.name = L.treasureName;
            d.description = "An old treasure from the depths. The museum would love it; shops pay well too.";
            d.category = ItemCategory::Relic;
            d.maxStack = 9;
            d.paintIcon = kIdolIcons[i];
            d.rarity = 2;
            d.sellPrice = 120 + 60 * L.relicTier;
            d.flags = ITEMF_GIFTABLE | ITEMF_DONATABLE;
            reg(d);
        }
    }
}

void DungeonSystem::GiveLoot(GameContext& ctx, const Site& s, const Chest& c)
{
    (void)s;
    const LayerTheme& th = ThemeFor(ctx.dimension);
    const int tier = th.tier;
    const int coins = (40 + 30 * tier) * (c.arena ? 3 : 1) + static_cast<int>(Rand01() * 20.0f);
    if (ctx.stats) ctx.stats->coins += coins;
    PostUiSound("ui.coin", 0.8f);
    char buf[96];
    std::snprintf(buf, sizeof(buf), "+%d coins", coins);
    ctx.Toast(buf, 0xFF6BD6FFu);
    if (c.key)
    {
        Give(ctx, "key.dungeon", 1);
        ctx.Toast("You found the Dungeon Key! It opens the guardian's door.", 0xFFFFD97Fu);
    }
    if (c.arena || Rand01() < 0.5f) Give(ctx, (std::string("dungeon.treasure.") + th.key).c_str(), 1);

    // layer materials
    struct Mat
    {
        const char* a;
        int na;
        const char* b;
        int nb;
    };
    static const Mat mats[6] = {
        {"ingot.copper", 3, "ore.iron", 3},     {"gem.crystal", 2, "ingot.iron", 3}, {"gem.jade", 2, "ingot.gold", 2},
        {"ingot.magmite", 3, "ore.magmite", 3}, {"gem.moonstone", 2, "ingot.starlight", 2}, {"gem.skyglass", 2, "material.feather", 4},
    };
    int li = 0;
    for (int i = 0; i < 6; ++i)
        if (&ThemeFor(static_cast<Dimension>(i)) == &th) li = i;
    const Mat& m = mats[li];
    const int extra = c.arena ? 2 : 0;
    Give(ctx, m.a, m.na + extra + (Rand01() < 0.5f ? 1 : 0));
    Give(ctx, m.b, m.nb + extra);
    Give(ctx, Rand01() < 0.5f ? "food.bread" : "food.berry_pie", Rand01() < 0.5f ? 2 : 1);
    if (c.arena) Give(ctx, "dungeon.heart_crystal", 1);
}

void DungeonSystem::GiveBossDrops(GameContext& ctx, const BossDef& def)
{
    const int i = static_cast<int>(def.id);
    const LayerTheme& th = ThemeFor(static_cast<Dimension>(i)); // the boss's home layer
    Give(ctx, (std::string("trophy.") + def.key).c_str(), 1);
    Give(ctx, (std::string("relic_gear.") + def.key + "_blade").c_str(), 1);
    Give(ctx, "dungeon.heart_crystal", 1);
    const int coins = 250 + 150 * th.tier;
    if (ctx.stats) ctx.stats->coins += coins;
    char buf[96];
    std::snprintf(buf, sizeof(buf), "+%d coins", coins);
    ctx.Toast(buf, 0xFF6BD6FFu);
    PostUiSound("ui.coin", 1.0f);
}
