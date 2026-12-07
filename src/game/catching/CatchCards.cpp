#include <cstdio>
#include <deque>

#include "game/catching/CatchCommon.h"
#include "ui/Widgets.h"

namespace Catch
{
void PushSegment(std::vector<RenderBox>& out, const Vec3& a, const Vec3& b, float th, uint32_t color, uint8_t flags)
{
    const Vec3 d = b - a;
    const float len = Length(d);
    if (len < 1e-4f) return;
    const Vec3 f = d / len;
    const Vec3 upRef = std::fabs(f.y) > 0.95f ? Vec3(1, 0, 0) : Vec3(0, 1, 0);
    const Vec3 r = Normalize(Cross(upRef, f));
    const Vec3 u = Cross(f, r);
    const Vec3 c = (a + b) * 0.5f;
    RenderBox bx;
    const Vec3 ax[3] = {r * th, u * th, f * (len * 1.04f)};
    for (int col = 0; col < 3; ++col)
    {
        bx.m[0][col] = ax[col].x;
        bx.m[1][col] = ax[col].y;
        bx.m[2][col] = ax[col].z;
    }
    bx.m[0][3] = c.x, bx.m[1][3] = c.y, bx.m[2][3] = c.z;
    bx.color = color;
    bx.flags = flags;
    bx.pixelDensity = 0.0f;
    out.push_back(bx);
}

namespace
{
constexpr float CARD_LIFE = 3.6f;
constexpr float CARD_W = 168.0f, CARD_H = 62.0f;

struct Toast
{
    ItemId item;
    float t = 0.0f;
};
std::deque<CatchCard> g_cards;
float g_cardT = 0.0f;
std::deque<Toast> g_toasts;
float g_toastT = 0.0f;
bool g_hold = false;
} // namespace

void PushCatchCard(const CatchCard& c)
{
    if (g_cards.size() > 6) g_cards.pop_front();
    g_cards.push_back(c);
    if (g_cards.size() == 1) g_cardT = 0.0f;
    if (c.isNew)
    {
        g_toasts.push_back({c.item, 0.0f});
        if (g_toasts.size() == 1) g_toastT = -0.7f; // arrives just after the card
    }
}

void ClearCatchCards()
{
    g_cards.clear();
    g_toasts.clear();
}

void HoldCatchCards(bool hold) { g_hold = hold; }

void UpdateCatchCards(float dt)
{
    if (g_hold)
    {
        g_cardT = std::min(g_cardT + dt, 1.4f);
        g_toastT = std::min(g_toastT + dt, 1.4f);
        return;
    }
    if (!g_cards.empty())
    {
        // A backlog speeds the cards up a little.
        g_cardT += dt * (g_cards.size() > 1 ? 1.6f : 1.0f);
        if (g_cardT >= CARD_LIFE)
        {
            g_cards.pop_front();
            g_cardT = 0.0f;
        }
    }
    if (!g_toasts.empty())
    {
        g_toastT += dt;
        if (g_toastT >= 2.8f)
        {
            g_toasts.pop_front();
            g_toastT = g_toasts.empty() ? 0.0f : -0.2f;
        }
    }
}

void DrawCatchCards(UiPainter& p, float time)
{
    using namespace UiTheme;
    if (!g_cards.empty())
    {
        const CatchCard& c = g_cards.front();
        const ItemDef& def = Items::Get(c.item);
        const float t = g_cardT;
        float slide = 0.0f; // 0 = in place, 1 = fully out
        if (t < 0.55f) slide = 1.0f - EaseOutBack(t / 0.55f);
        else if (t > CARD_LIFE - 0.4f) slide = EaseInCubic((t - (CARD_LIFE - 0.4f)) / 0.4f);
        const float x = std::floor(p.Width() - CARD_W - 10.0f + slide * (CARD_W + 30.0f));
        const float y = std::floor(p.Height() * 0.5f - CARD_H * 0.5f - 24.0f);
        const UiRect r{x, y, CARD_W, CARD_H};
        const uint32_t rc = RarityColor(def.rarity);
        const float pulse = 0.5f + 0.5f * std::sin(time * 4.0f);

        p.Shadow(r, 8, 8, shadow, 3);
        p.Rect(r, woodDark, 7);
        p.Rect(r.Inset(1), woodMid, 6, 0, 0, woodBottom);
        const UiRect in = r.Inset(3);
        p.Rect(in, creamTop, 4, woodDark, 1, creamBottom);
        p.Rect(in.Inset(1), 0, 3, creamLine, 1);

        // item slot with a soft rarity glow behind it
        const UiRect slot{in.x + 7, in.y + 8, 38, 38};
        p.Shadow(slot.Inset(-3), 8, 10, UiColor::Alpha(rc, 0.35f + 0.25f * pulse));
        p.SlotBox(slot, false, false, def.rarity);
        const float bob = std::sin(time * 3.2f) * 1.6f;
        p.Item(slot.x + 3, slot.y + 3 + bob, 32, c.item);
        // twinkles around the slot
        for (int i = 0; i < 4; ++i)
        {
            const float ph = time * 2.2f + static_cast<float>(i) * 1.7f;
            const float a = std::fmod(ph, 3.0f) / 3.0f;
            const float k = std::sin(a * PI);
            if (k < 0.05f) continue;
            const float sx = slot.x + 4.0f + std::fmod(static_cast<float>(i) * 11.3f + ph * 3.0f, 30.0f);
            const float sy = slot.y + 2.0f + std::fmod(static_cast<float>(i) * 7.9f + 5.0f, 28.0f);
            const uint32_t sc = UiColor::Alpha(textGold, k);
            p.Rect({sx - 0.5f, sy - 2.0f, 1.0f, 4.0f}, sc);
            p.Rect({sx - 2.0f, sy - 0.5f, 4.0f, 1.0f}, sc);
        }

        const float tx = slot.Right() + 9.0f;
        std::string name = def.name;
        const float nameScale = p.TextW(name, 1.0f) > in.Right() - tx - 4 ? 0.75f : 1.0f;
        p.Text(tx, in.y + 8, name, nameScale, text);
        char buf[48];
        if (c.size > 0.0f)
        {
            std::snprintf(buf, sizeof buf, "%.1f cm", static_cast<double>(c.size));
            p.Text(tx, in.y + 20, buf, 1.0f, UiColor::Rgb(0x3F7FB8));
        }
        else
            p.Text(tx, in.y + 20, "Bug caught!", 1.0f, UiColor::Rgb(0x4F8A3A));
        static const char* rarityNames[] = {"Common", "Uncommon", "Rare", "Epic", "Legendary"};
        p.Text(tx, in.y + 31, rarityNames[std::min<int>(def.rarity, 4)], 0.75f, UiColor::Shade(rc, 0.78f));
        std::snprintf(buf, sizeof buf, "%d", def.sellPrice);
        const float cw = p.TextW(buf, 0.75f);
        p.Rect({tx, in.y + 41, 6, 6}, gold, 3, UiColor::Rgb(0xC08A1E), 1);
        p.Text(tx + 9, in.y + 41, buf, 0.75f, UiColor::Rgb(0x9A6A12));
        if (c.record)
            p.Text(tx + 9 + cw + 6, in.y + 41, "Record!", 0.75f, UiColor::Rgb(0xC0502E));
        else if (c.count > 1)
        {
            std::snprintf(buf, sizeof buf, "x%d", c.count);
            p.Text(tx + 9 + cw + 6, in.y + 41, buf, 0.75f, textDim);
        }

        if (c.isNew)
        {
            const float bt = Saturate((t - 0.35f) / 0.4f);
            const float wob = std::sin(time * 7.0f) * 1.0f;
            const UiRect badge{r.Right() - 40.0f, r.y - 8.0f + wob - (1.0f - EaseOutBack(bt)) * 10.0f, 44.0f, 15.0f};
            if (bt > 0.0f)
            {
                p.Shadow(badge, 5, 4, shadow, 2);
                p.Rect(badge, UiColor::Rgb(0xA83A3A), 6);
                p.Rect(badge.Inset(1), coral, 5, 0, 0, UiColor::Rgb(0xE86A5A));
                p.TextIn(badge, "NEW!", 1.0f, textLight, 1, textShadow);
            }
        }
    }
    if (!g_toasts.empty() && g_toastT > 0.0f)
    {
        const Toast& ts = g_toasts.front();
        const float t = g_toastT;
        float slide = 0.0f;
        if (t < 0.45f) slide = 1.0f - EaseOutBack(t / 0.45f);
        else if (t > 2.4f) slide = EaseInCubic((t - 2.4f) / 0.4f);
        std::string s = std::string("New discovery: ") + Items::Get(ts.item).name;
        const float w = p.TextW(s, 1.0f) + 44.0f;
        const UiRect r{std::floor(p.Width() * 0.5f - w * 0.5f), std::floor(-24.0f + (1.0f - slide) * 40.0f), w, 20.0f};
        p.Shadow(r, 10, 6, shadow, 2);
        p.Rect(r, woodDark, 10);
        p.Rect(r.Inset(1), plate, 9, plateLine, 1, plateBottom);
        p.Item(r.x + 4, r.y + 2, 16, ts.item);
        p.Text(r.x + 24, r.y + 6, s, 1.0f, textGold, 0, textShadow);
    }
}
} // namespace Catch
