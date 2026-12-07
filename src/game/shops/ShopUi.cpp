#include "game/shops/ShopUi.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "ui/UiSprites.h"

namespace ShopUi
{
using UiColor::Rgb;
using namespace UiTheme;

namespace
{
float Ease(float t) { return t * t * (3.0f - 2.0f * t); }
} // namespace

uint32_t ThemeTint(Region r)
{
    switch (r)
    {
    case Region::CherryGrove: return Rgb(0xF4A6B5);
    case Region::Desert:
    case Region::Savanna:
    case Region::Beach: return Rgb(0xE8C77A);
    case Region::Snow:
    case Region::SnowyPeaks:
    case Region::Taiga: return Rgb(0xBFDFF2);
    case Region::Jungle:
    case Region::BambooJungle:
    case Region::Swamp: return Rgb(0x6FC58C);
    case Region::AutumnForest: return Rgb(0xE8935A);
    case Region::Forest:
    case Region::BirchForest: return Rgb(0x8FC47A);
    case Region::Mountains: return Rgb(0xB5B0C8);
    default: return Rgb(0xA8DDB5);
    }
}

uint32_t NameColor(int rarity)
{
    switch (rarity)
    {
    case 0: return text;
    case 1: return Rgb(0x2E8A4A);
    case 2: return Rgb(0x2F6FC8);
    case 3: return Rgb(0x8A3FC8);
    default: return Rgb(0xC87A10);
    }
}

void DrawHearts(UiGui& g, float x, float y, int hearts)
{
    for (int i = 0; i < 10; ++i)
        g.Image({x + static_cast<float>(i) * 8.0f, y, 7, 7}, UiSpriteImage(i < hearts ? UiSprite::HeartFull : UiSprite::HeartEmpty));
}

void DrawPortrait(UiGui& g, const UiRect& r, uint32_t seed, Shops::Kind kind, float time)
{
    static const uint32_t skins[] = {Rgb(0xF6D2B0), Rgb(0xE9B98F), Rgb(0xC98F63), Rgb(0x8E5B3C), Rgb(0xFBDDC4), Rgb(0xD9A47A)};
    static const uint32_t hairs[] = {Rgb(0x3A2418), Rgb(0x7A4A2A), Rgb(0xD8A24A), Rgb(0xC85A3A),
                                     Rgb(0x2A2A3A), Rgb(0xB8B8C8), Rgb(0x6A4A8A), Rgb(0x4A8A6A)};
    static const uint32_t shirts[] = {Rgb(0x5A8AD0), Rgb(0xD0705A), Rgb(0x6AB070), Rgb(0xC8A040), Rgb(0x9A6AC0), Rgb(0xE0E0D0)};
    const uint32_t skin = skins[seed % 6u], hair = hairs[(seed >> 4) % 8u], shirt = shirts[(seed >> 8) % 6u];
    const uint32_t accent = Shops::KindColor(kind);
    const float w = r.w, h = r.h;
    g.Shadow(r, 5, 3, shadow, 1);
    g.Rect(r, UiColor::Mix(accent, Rgb(0xFFF6E0), 0.6f), 5, woodDark, 1.5f, UiColor::Mix(accent, Rgb(0xFFF6E0), 0.3f));
    g.Clip(r.Inset(1));
    const float cx = r.CenterX();
    // Shoulders and face.
    g.Rect({r.x + w * 0.10f, r.y + h * 0.76f, w * 0.80f, h * 0.45f}, shirt, 5, UiColor::Shade(shirt, 0.7f), 1);
    g.Rect({cx - w * 0.07f, r.y + h * 0.66f, w * 0.14f, h * 0.14f}, UiColor::Shade(skin, 0.9f), 1);
    const UiRect face{cx - w * 0.25f, r.y + h * 0.26f, w * 0.50f, h * 0.48f};
    // Hair behind the face (long or short).
    const bool longHair = (seed >> 12) & 1u;
    g.Rect({face.x - 2, face.y - 2, face.w + 4, face.h * (longHair ? 1.05f : 0.6f)}, hair, 5);
    g.Rect(face, skin, 5, UiColor::Shade(skin, 0.82f), 1);
    g.Rect({face.x - 1, face.y - 2, face.w + 2, face.h * 0.28f}, hair, 4); // fringe
    // Eyes (with a blink), cheeks, mouth.
    const bool blink = std::fmod(time + static_cast<float>(seed % 7u), 3.6f) < 0.12f;
    const float ey = face.y + face.h * 0.48f;
    const float eh = blink ? 1.0f : 3.0f;
    g.Rect({cx - w * 0.14f, ey + (3.0f - eh), 2.5f, eh}, Rgb(0x3A2418), 1);
    g.Rect({cx + w * 0.14f - 2.5f, ey + (3.0f - eh), 2.5f, eh}, Rgb(0x3A2418), 1);
    g.Rect({cx - w * 0.21f, ey + 4.0f, 3.5f, 2.0f}, Rgb(0xF08A78, 140), 1);
    g.Rect({cx + w * 0.21f - 3.5f, ey + 4.0f, 3.5f, 2.0f}, Rgb(0xF08A78, 140), 1);
    g.Rect({cx - 2.0f, ey + 6.5f, 4.0f, 1.5f}, Rgb(0xB0504A), 1);
    // Trade accessories.
    switch (kind)
    {
    case Shops::Kind::Cafe:
        g.Rect({face.x - 1, r.y + h * 0.04f, face.w + 2, h * 0.26f}, Rgb(0xFFFFFF), 4, Rgb(0xD8D8D0), 1);
        g.Rect({face.x + 2, r.y - 1, face.w - 4, h * 0.14f}, Rgb(0xFFFFFF), 4);
        break;
    case Shops::Kind::Blacksmith:
        g.Rect({face.x - 2, face.y + 1.0f, face.w + 4, 3}, Rgb(0xC83A2A), 1);
        g.Rect({face.x + 2, face.y + face.h * 0.62f, 5, 2}, Rgb(0x4A3A30, 150), 1);
        break;
    case Shops::Kind::Tailor:
        g.Rect({cx - w * 0.19f, ey - 1.5f, 7, 5.5f}, 0, 2, Rgb(0x8A4A9A), 1);
        g.Rect({cx + w * 0.19f - 7, ey - 1.5f, 7, 5.5f}, 0, 2, Rgb(0x8A4A9A), 1);
        g.Rect({cx - 2, ey, 4, 1}, Rgb(0x8A4A9A));
        break;
    case Shops::Kind::Fishmonger:
        g.Rect({face.x - 3, face.y - 1.0f, face.w + 6, 3}, Rgb(0xF2C23A), 1);
        g.Rect({face.x, r.y + h * 0.08f, face.w, face.h * 0.28f}, Rgb(0xF2C23A), 4, Rgb(0xC89A1A), 1);
        break;
    case Shops::Kind::General:
        g.Rect({face.x - 1, face.y - 2.5f, face.w + 2, face.h * 0.26f}, Rgb(0x4A9A5A), 4, Rgb(0x2E6A3A), 1);
        g.Rect({face.x - 4, face.y + face.h * 0.1f, face.w + 8, 2.5f}, Rgb(0x3A8A4A), 1);
        break;
    case Shops::Kind::Museum:
        g.Rect({cx + w * 0.14f - 3.5f, ey - 2.0f, 7, 7}, 0, 3.5f, Rgb(0xC8A040), 1);
        g.Rect({cx - 5, r.y + h * 0.77f, 10, 4}, Rgb(0xC83A4A), 2);
        break;
    default: break;
    }
    g.Unclip();
}

UiRect DrawHeader(UiGui& g, const UiRect& r, const Shops::Session& s, const std::string& subtitle, float time, bool hearts)
{
    const uint32_t accent = Shops::KindColor(s.kind);
    const uint32_t base = UiColor::Mix(accent, ThemeTint(s.theme), 0.35f);
    g.Rect(r, UiColor::Shade(base, 0.92f), 5, woodDark, 1, UiColor::Shade(base, 0.62f));
    // Soft biome-coloured glow on the right.
    g.Rect({r.Right() - 150, r.y + 8, 146, r.h - 12}, UiColor::Alpha(ThemeTint(s.theme), 0.16f), 5);
    // Awning: alternating scalloped stripes along the top.
    const float sw = 11.0f;
    const int n = static_cast<int>(std::ceil((r.w - 2) / sw));
    g.Clip(r.Inset(1));
    for (int i = 0; i < n; ++i)
    {
        const uint32_t c = (i & 1) ? Rgb(0xFFF6E0) : UiColor::Shade(accent, 1.0f);
        const float sway = std::sin(time * 1.4f + static_cast<float>(i) * 0.7f) * 0.5f;
        g.Rect({r.x + 1 + static_cast<float>(i) * sw, r.y - 4, sw, 12.0f + sway}, c, 4.5f, UiColor::Shade(c, 0.78f), 1);
    }
    g.Unclip();
    // Portrait, names, hearts.
    DrawPortrait(g, {r.x + 8, r.y + 10, 30, 30}, s.keeperKey.empty() ? Shops::HashString(s.villageName + Shops::KindTitle(s.kind))
                                                                     : Shops::HashString(s.keeperKey),
                 s.kind, time);
    const std::string name = s.keeperName.empty() ? std::string(Shops::KindKeeperTitle(s.kind)) : s.keeperName;
    g.Text(r.x + 46, r.y + 13, name, 1.0f, textLight, 0, textShadow);
    g.Text(r.x + 46, r.y + 24, subtitle, 0.75f, UiColor::Mix(textLight, base, 0.15f), 0, textShadow);
    if (hearts) DrawHearts(g, r.x + 46, r.y + 33, s.hearts);
    return {r.x + 230, r.y + 8, r.w - 238, r.h - 12};
}

float DrawPriceTag(UiGui& g, float cx, float y, int price, bool affordable)
{
    char buf[24];
    std::snprintf(buf, sizeof(buf), "%d", price);
    const float tw = g.TextW(buf, 0.75f);
    const float w = 14.0f + tw;
    const UiRect r{std::floor(cx - w * 0.5f), y, w, 9.0f};
    g.Rect(r, creamTop, 3, affordable ? cardLine : UiColor::Mix(cardLine, bad, 0.6f), 1, creamBottom);
    g.Image({r.x + 2, r.y + 0.5f, 8, 8}, UiSpriteImage(UiSprite::Coin));
    g.Text(r.x + 11, r.y + 1.5f, buf, 0.75f, affordable ? Rgb(0x8A5A10) : Rgb(0xC0402E));
    return w;
}

// ---- Fx ----
void Fx::Tick(float dt, int coins)
{
    m_time += dt;
    m_target = coins;
    if (m_shown < 0.0f) m_shown = static_cast<float>(coins);
    const float diff = static_cast<float>(coins) - m_shown;
    m_shown += diff * std::min(1.0f, dt * 7.0f);
    if (std::fabs(static_cast<float>(coins) - m_shown) < 0.6f) m_shown = static_cast<float>(coins);
    m_flash = std::max(0.0f, m_flash - dt * 2.5f);
    for (auto& p : m_pops) p.age += dt;
    m_pops.erase(std::remove_if(m_pops.begin(), m_pops.end(), [](const PopT& p) { return p.age > 1.3f; }), m_pops.end());
    for (auto& c : m_coins)
    {
        if (c.delay > 0.0f)
        {
            c.delay -= dt;
            continue;
        }
        c.t += dt / 0.55f;
        if (c.t >= 1.0f && c.toCounter) m_flash = 1.0f;
    }
    m_coins.erase(std::remove_if(m_coins.begin(), m_coins.end(), [](const CoinT& c) { return c.t >= 1.0f; }), m_coins.end());
    for (auto& s : m_sparks)
    {
        s.life += dt;
        s.x += s.vx * dt;
        s.y += s.vy * dt;
        s.vy += 90.0f * dt;
    }
    m_sparks.erase(std::remove_if(m_sparks.begin(), m_sparks.end(), [](const SparkT& s) { return s.life >= s.max; }), m_sparks.end());
}

void Fx::DrawCoinCounter(UiGui& g, const UiRect& r)
{
    g.Plate(r, 6);
    if (m_flash > 0.0f) g.Rect(r, UiColor::Alpha(gold, m_flash * 0.45f), 6);
    const float bump = std::sin(m_flash * 3.14159f) * 2.0f;
    g.Image({r.x + 5 - bump * 0.5f, r.y + (r.h - 12) * 0.5f - bump * 0.5f, 12 + bump, 12 + bump}, UiSpriteImage(UiSprite::Coin));
    char buf[24];
    std::snprintf(buf, sizeof(buf), "%d", static_cast<int>(std::lround(m_shown)));
    g.TextIn({r.x, r.y, r.w - 8, r.h}, buf, 1.0f, UiColor::Mix(textGold, Rgb(0xFFFFFF), m_flash * 0.6f), 2, textShadow);
    m_cx = r.x + 11;
    m_cy = r.CenterY();
}

void Fx::Pop(float x, float y, const std::string& text, uint32_t color) { m_pops.push_back({text, x, y, 0.0f, color}); }

void Fx::FlyCoins(float x0, float y0, float x1, float y1, int n, bool toCounter)
{
    n = std::clamp(n, 1, 8);
    for (int i = 0; i < n; ++i)
    {
        const float j = static_cast<float>(i);
        m_coins.push_back({x0 + std::sin(j * 2.3f) * 5.0f, y0 + std::cos(j * 1.7f) * 4.0f, x1, y1, 0.0f, j * 0.06f, toCounter});
    }
}

void Fx::Burst(float x, float y, uint32_t color, int n)
{
    for (int i = 0; i < n; ++i)
    {
        const float a = static_cast<float>(i) * 2.399f + m_time * 3.0f;
        const float sp = 20.0f + static_cast<float>((i * 37) % 40);
        m_sparks.push_back({x, y, std::cos(a) * sp, std::sin(a) * sp - 30.0f, 0.0f, 0.5f + static_cast<float>(i % 4) * 0.12f, color});
    }
}

void Fx::Draw(UiGui& g)
{
    for (const auto& c : m_coins)
    {
        if (c.delay > 0.0f) continue;
        const float e = Ease(std::min(1.0f, c.t));
        const float x = c.x0 + (c.x1 - c.x0) * e;
        const float y = c.y0 + (c.y1 - c.y0) * e - std::sin(e * 3.14159f) * 22.0f;
        const float spin = std::fabs(std::cos(c.t * 14.0f));
        const float w = 3.0f + 7.0f * spin;
        g.Image({x - w * 0.5f, y - 5.0f, w, 10.0f}, UiSpriteImage(UiSprite::Coin), UiColor::Alpha(0xFFFFFFFFu, std::max(0.0f, 1.0f - std::max(0.0f, c.t - 0.85f) * 6.0f)));
    }
    for (const auto& s : m_sparks)
    {
        const float a = 1.0f - s.life / s.max;
        const float sz = 1.5f + a * 2.0f;
        g.Rect({s.x - sz * 0.5f, s.y - sz * 0.5f, sz, sz}, UiColor::Alpha(s.color, a), 0.5f);
    }
    for (const auto& p : m_pops)
    {
        const float t = p.age / 1.3f;
        const float a = t < 0.7f ? 1.0f : 1.0f - (t - 0.7f) / 0.3f;
        g.Text(p.x, p.y - Ease(std::min(1.0f, t * 1.4f)) * 22.0f, p.text, 1.0f, UiColor::Alpha(p.color, a), 1, UiColor::Alpha(textShadow, a));
    }
}

// ---- Bubble ----
void Bubble::Draw(UiGui& g, const UiRect& r, float dt, uint32_t accent)
{
    m_shown += dt * 55.0f;
    g.Shadow(r, 5, 4, shadow, 2);
    g.Rect(r, creamTop, 5, UiColor::Mix(cardLine, accent, 0.4f), 1.5f, creamBottom);
    // Tail towards the keeper (left).
    g.Rect({r.x - 3, r.y + 8, 4, 8}, creamTop);
    g.Rect({r.x - 5, r.y + 10, 3, 4}, creamTop);
    const auto lines = UiWrapText(m_text, r.w - 14, 0.75f);
    size_t left = static_cast<size_t>(m_shown);
    float y = r.y + 5;
    for (const auto& ln : lines)
    {
        if (left == 0) break;
        const size_t n = std::min(left, ln.size());
        g.Text(r.x + 7, y, ln.substr(0, n), 0.75f, text);
        left -= n;
        y += 8.5f;
    }
}

bool Stepper(UiGui& g, const UiRect& r, int& value, int lo, int hi, bool* maxHit)
{
    const int before = value;
    if (maxHit) *maxHit = false;
    const bool en = hi >= lo;
    if (g.Button({r.x, r.y, 15, r.h}, "-", UiButtonStyle::Wood, en && value > lo)) --value;
    g.Rect({r.x + 17, r.y, 30, r.h}, creamBottom, 3, cardLine, 1);
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%d", value);
    g.TextIn({r.x + 17, r.y, 30, r.h}, buf, 1.0f, text, 1);
    if (g.Button({r.x + 49, r.y, 15, r.h}, "+", UiButtonStyle::Wood, en && value < hi)) ++value;
    if (g.Button({r.x + 67, r.y, r.w - 67, r.h}, "Max", UiButtonStyle::Wood, en && value < hi))
    {
        value = hi;
        if (maxHit) *maxHit = true;
    }
    value = std::clamp(value, lo, std::max(lo, hi));
    return value != before;
}
} // namespace ShopUi
