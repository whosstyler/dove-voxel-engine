// The museum screen: donate fish / bugs / relics / gems from the bag, browse the collection by category and see
// the milestone rewards. Donated items appear in the museum building (MuseumDisplays).
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "audio/SoundCue.h"
#include "game/Game.h"
#include "game/GameState.h"
#include "game/GameSystem.h"
#include "game/LifeSimApi.h"
#include "game/shops/ShopScreens.h"
#include "game/shops/ShopSystem.h"
#include "game/shops/ShopUi.h"
#include "ui/UiSprites.h"
#include "ui/Widgets.h"

namespace
{
using UiColor::Rgb;
using namespace UiTheme;

constexpr int COLS = 5;
constexpr float ROW_H = 52.0f;
constexpr int VK_RETURN_ = 0x0D;

bool InCategory(int tab, ItemCategory c)
{
    switch (tab)
    {
    case 1: return c == ItemCategory::Fish;
    case 2: return c == ItemCategory::Bug;
    case 3: return c == ItemCategory::Relic;
    case 4: return c == ItemCategory::Gem;
    default: return false;
    }
}

class MuseumScreen final : public WidgetScreen
{
public:
    MuseumScreen(ShopSystem* sys, Shops::Session s, int tab) : m_sys(sys), m_s(std::move(s)), m_tab(std::clamp(tab, 0, 4)) {}
    const char* Name() const override { return "museum"; }
    void OnOpen(GameContext&) override { PostUiSound("ui.open", 0.6f); }

protected:
    bool Build(GameContext& ctx, UiGui& g, float dt) override;

private:
    // state: 0 in the bag (can donate), 1 donated, 2 discovered, 3 unknown
    struct Row
    {
        ItemId id;
        int count;
        int state;
    };

    void Refresh(GameContext& ctx);
    uint32_t Signature(const GameContext& ctx) const;
    void DoDonate(GameContext& ctx, ItemId id);
    int DrawGrid(UiGui& g, const UiRect& area);
    void Say(const std::string& s) { m_bubble.Say(s); }

    ShopSystem* m_sys;
    Shops::Session m_s;
    int m_tab;
    int m_sel = -1;
    UiScroll m_scroll;
    std::vector<Row> m_rows;
    int m_have[5] = {}, m_total[5] = {};
    ShopUi::Fx m_fx;
    ShopUi::Bubble m_bubble;
    float m_time = 0.0f;
    float m_iconX = 0, m_iconY = 0;
    bool m_started = false;
    uint32_t m_sig = 0, m_lineSeed = 7;
    bool m_wantClose = false;
};

uint32_t MuseumScreen::Signature(const GameContext& ctx) const
{
    uint32_t h = 2166136261u ^ static_cast<uint32_t>(ctx.collections->donated.size()) ^
                 (static_cast<uint32_t>(ctx.collections->discovered.size()) << 12);
    for (int i = 0; i < Inventory::SLOTS; ++i)
    {
        const ItemStack& s = ctx.inventory->Slot(i);
        h = (h ^ (static_cast<uint32_t>(s.id) * 977u + static_cast<uint32_t>(s.count))) * 16777619u;
    }
    return h;
}

void MuseumScreen::Refresh(GameContext& ctx)
{
    const Collections& col = *ctx.collections;
    m_rows.clear();
    for (int i = 0; i < 5; ++i) m_have[i] = m_total[i] = 0;
    // Category totals.
    const int count = Items::Count();
    for (int id = 1; id < count; ++id)
    {
        const ItemDef& d = Items::Get(static_cast<ItemId>(id));
        if (!(d.flags & ITEMF_DONATABLE)) continue;
        for (int t = 1; t <= 4; ++t)
            if (InCategory(t, d.category))
            {
                ++m_total[t];
                if (col.donated.count(d.key)) ++m_have[t];
            }
    }
    if (m_tab == 0)
    {
        for (int i = 0; i < Inventory::SLOTS; ++i)
        {
            const ItemStack& st = ctx.inventory->Slot(i);
            if (st.Empty()) continue;
            const ItemDef& d = Items::Get(st.id);
            if (!(d.flags & ITEMF_DONATABLE) || col.donated.count(d.key)) continue;
            bool merged = false;
            for (auto& r : m_rows)
                if (r.id == st.id)
                {
                    r.count += st.count;
                    merged = true;
                    break;
                }
            if (!merged) m_rows.push_back({st.id, st.count, 0});
        }
    }
    else
    {
        for (int id = 1; id < count; ++id)
        {
            const ItemDef& d = Items::Get(static_cast<ItemId>(id));
            if (!(d.flags & ITEMF_DONATABLE) || !InCategory(m_tab, d.category)) continue;
            Row r{static_cast<ItemId>(id), ctx.inventory->CountOf(static_cast<ItemId>(id)), 3};
            if (col.donated.count(d.key)) r.state = 1;
            else if (r.count > 0) r.state = 0;
            else if (col.discovered.count(d.key)) r.state = 2;
            m_rows.push_back(r);
        }
    }
    if (m_rows.empty()) m_sel = -1;
    else m_sel = std::clamp(m_sel < 0 ? 0 : m_sel, 0, static_cast<int>(m_rows.size()) - 1);
}

int MuseumScreen::DrawGrid(UiGui& g, const UiRect& area)
{
    g.Rect(area, Rgb(0x3A3550), 5, Rgb(0x1E1A2C), 1, Rgb(0x2A2640));
    const UiRect in = area.Inset(2);
    const int count = static_cast<int>(m_rows.size());
    if (count == 0)
    {
        std::string msg = "Nothing to donate right now.\nCatch fish and bugs, dig up relics\nand gems, then bring them here!";
        if (m_tab != 0) msg = "Nothing to collect here yet.";
        g.TextIn(in, msg, 0.75f, Rgb(0xD8D0F0), 1);
        return -1;
    }
    const int rows = (count + COLS - 1) / COLS;
    float cw = in.w / COLS;
    int hover = -1;
    const int clickedRow = g.ScrollList(m_scroll, in, rows, ROW_H, [&](int row, const UiRect& ir, bool hov) {
        cw = ir.w / COLS;
        g.Rect(ir, (row & 1) ? Rgb(0x3E3856) : Rgb(0x383250));
        g.Rect({ir.x, ir.y + ir.h - 1, ir.w, 1}, Rgb(0x201C30));
        for (int c = 0; c < COLS; ++c)
        {
            const int idx = row * COLS + c;
            if (idx >= count) break;
            const Row& r = m_rows[static_cast<size_t>(idx)];
            const ItemDef& d = Items::Get(r.id);
            const UiRect cr{ir.x + static_cast<float>(c) * cw, ir.y, cw, ir.h};
            const bool h = hov && cr.Contains(g.mx, g.my);
            const bool sel = idx == m_sel;
            const UiRect box = cr.Inset(2.5f);
            const bool unknown = r.state == 3;
            uint32_t top = unknown ? Rgb(0x4A4462) : r.state == 1 ? Rgb(0xFFF6E0) : Rgb(0xE6DCC4);
            if (h) top = UiColor::Shade(top, 1.08f);
            if (sel) g.Rect(box.Inset(-2), UiColor::Alpha(gold, 0.5f + 0.35f * std::sin(m_time * 5.0f)), 6, gold, 1.5f);
            g.Rect(box, top, 4, r.state == 1 ? gold : Rgb(0x8A7A98), 1, UiColor::Shade(top, 0.86f));
            g.Rect({box.x + 2, box.y + 2, box.w - 4, 3}, Rgb(0xFFFFFF, 90), 1.5f); // glass sheen
            const float bob = (h || sel) ? std::sin(m_time * 6.0f) * 1.2f - 1.0f : 0.0f;
            g.Item(cr.CenterX() - 12, box.y + 5 + bob, 24, r.id, 0, unknown ? Rgb(0x3A3040) : 0xFFFFFFFFu);
            std::string nm = unknown ? "???" : d.name;
            if (nm.size() > 9) nm = nm.substr(0, 8) + ".";
            g.Text(cr.CenterX(), box.Bottom() - 11, nm, g.TextW(nm, 0.75f) > box.w - 4 ? 0.6f : 0.75f, unknown ? Rgb(0x8A80A0) : text, 1);
            if (r.state == 1) g.Image({box.Right() - 10, box.y + 0.5f, 10, 10}, UiSpriteImage(UiSprite::Check));
            if (r.state == 0)
            {
                const float b = std::sin(m_time * 5.0f + static_cast<float>(idx)) * 1.2f;
                g.Rect({box.Right() - 9, box.y + 1 + b, 8, 8}, gold, 4, Rgb(0xC87A10), 1);
                g.TextIn({box.Right() - 9, box.y + 1 + b, 8, 8}, "!", 0.75f, Rgb(0x5A3A10), 1);
                if (r.count > 1)
                {
                    char bb[12];
                    std::snprintf(bb, sizeof(bb), "x%d", r.count);
                    g.Text(box.x + 2, box.y + 2, bb, 0.75f, text, 0);
                }
            }
            if (h) hover = idx;
        }
    });
    if (hover >= 0)
    {
        const Row& r = m_rows[static_cast<size_t>(hover)];
        if (r.state == 3)
        {
            UiTooltip tip;
            tip.title = "???";
            tip.Add("Not discovered yet", Rgb(0xB9C8E8));
            g.SetTooltip(tip);
        }
        else g.SetTooltip(UiGui::ItemTooltip(r.id, std::max(1, r.count)));
    }
    if (clickedRow >= 0)
    {
        const int col = std::clamp(static_cast<int>((g.mx - in.x) / std::max(1.0f, cw)), 0, COLS - 1);
        const int idx = clickedRow * COLS + col;
        if (idx < count) return idx;
    }
    return -1;
}

void MuseumScreen::DoDonate(GameContext& ctx, ItemId id)
{
    const ItemDef& d = Items::Get(id);
    if (!(d.flags & ITEMF_DONATABLE) || ctx.collections->donated.count(d.key)) return;
    if (ctx.inventory->Remove(id, 1) < 1) return;
    ctx.collections->donated.insert(d.key);
    ctx.collections->discovered.insert(d.key);
    m_sys->RecordDonation(d.key);
    ctx.Post(GameEventType::ItemDonated, d.key, 0, id, 1);
    PostUiSound("ui.donate", 1.0f);
    PostUiSound("ui.coin", 0.6f);
    m_fx.Burst(m_iconX, m_iconY, Rgb(0xFFE9A8), 20);
    m_fx.Burst(m_iconX, m_iconY, Rgb(0xA8D3F3), 10);
    m_fx.Pop(m_iconX, m_iconY - 14, "Donated!", Rgb(0xFFE08A));
    Say(Shops::CuratorThanks(d.category, d.name, m_lineSeed++));
    if (!m_s.keeperKey.empty())
        if (auto* dir = ctx.System<INpcDirectory>("VillageSystem")) dir->AddFriendship(ctx, m_s.keeperKey, 20);
    Refresh(ctx);
    m_sig = Signature(ctx);
}

bool MuseumScreen::Build(GameContext& ctx, UiGui& g, float dt)
{
    m_time += dt;
    m_fx.Tick(dt, ctx.stats->coins);
    if (!m_started)
    {
        m_started = true;
        Refresh(ctx);
        m_sig = Signature(ctx);
        m_sel = m_rows.empty() ? -1 : 0;
        Say("Welcome to the museum! Every fish, bug, relic and gem you donate goes on display for everyone to enjoy.");
    }
    if (const uint32_t sig = Signature(ctx); sig != m_sig)
    {
        m_sig = sig;
        Refresh(ctx);
    }

    const UiRect win = g.Center(504, 312);
    g.Panel(win, "Museum");
    const float x0 = win.x + 10, W = win.w - 20;
    const UiRect head{x0, win.y + 12, W, 42};
    const std::string sub = std::string("Curator - ") + m_s.villageName;
    const UiRect free = ShopUi::DrawHeader(g, head, m_s, sub, m_time, !m_s.keeperKey.empty());

    // Donation meter with milestone markers.
    const int donated = static_cast<int>(ctx.collections->donated.size());
    {
        const auto& ms = Shops::Milestones();
        const int top = ms.empty() ? 50 : ms.back().donations;
        char b[48];
        std::snprintf(b, sizeof(b), "Donated: %d", donated);
        g.Text(free.x, head.y + 11, b, 1.0f, textLight, 0, textShadow);
        const UiRect bar{free.x, head.y + 22, free.w - 12, 9};
        g.Bar(bar, std::min(1.0f, static_cast<float>(donated) / static_cast<float>(top)), Rgb(0xFFE08A), Rgb(0xE8A030));
        for (const auto& m : ms)
        {
            const float px = bar.x + bar.w * static_cast<float>(m.donations) / static_cast<float>(top);
            const bool done = donated >= m.donations;
            const bool claimed = m_sys->MilestoneClaimed(m.donations);
            const UiRect mk{px - 6, bar.y - 2, 12, 13};
            g.Rect(mk, done ? gold : Rgb(0xE6DCC4), 3, done ? Rgb(0xC87A10) : Rgb(0x8A7A98), 1);
            if (claimed) g.Image({mk.x + 1, mk.y + 1.5f, 10, 10}, UiSpriteImage(UiSprite::Check));
            else g.TextIn(mk, std::to_string(m.donations), 0.5f, Rgb(0x5A3A10), 1);
            if (g.Hover(mk))
            {
                UiTooltip tip;
                tip.title = m.title;
                tip.Add(std::to_string(m.donations) + " donations", Rgb(0xB9C8E8));
                std::string reward = std::to_string(m.coins) + " coins";
                if (m.itemKey && Items::Find(m.itemKey) != ITEM_NONE)
                    reward += " + " + std::to_string(m.itemCount) + " " + Items::Get(Items::Find(m.itemKey)).name;
                tip.Add(reward, Rgb(0xFFE08A));
                tip.Add(claimed ? "Claimed!" : done ? "Arriving..." : "Keep donating!", claimed ? Rgb(0xA8E890) : Rgb(0xE8D5B0));
                g.SetTooltip(tip);
            }
        }
    }

    // Tabs and category progress.
    const int tab = g.Tabs({x0, win.y + 58, 300, 16}, {"Donate", "Fish", "Bugs", "Relics", "Gems"}, m_tab);
    if (tab != m_tab)
    {
        m_tab = tab;
        m_sel = -1;
        m_scroll = UiScroll{};
        Refresh(ctx);
        m_sel = m_rows.empty() ? -1 : 0;
    }
    if (m_tab > 0)
    {
        char b[48];
        std::snprintf(b, sizeof(b), "%d / %d donated", m_have[m_tab], m_total[m_tab]);
        g.Text(x0 + W - 2, win.y + 62, b, 0.75f, m_have[m_tab] >= m_total[m_tab] && m_total[m_tab] > 0 ? Rgb(0x3A8A3A) : textDim, 2);
    }
    else
    {
        char b[48];
        std::snprintf(b, sizeof(b), "%d ready to donate", static_cast<int>(m_rows.size()));
        g.Text(x0 + W - 2, win.y + 62, b, 0.75f, m_rows.empty() ? textDim : Rgb(0xC87A10), 2);
    }

    const UiRect body{x0, win.y + 78, W, 190};
    const UiRect left{body.x, body.y, 290, body.h}, right{body.x + 296, body.y, body.w - 296, body.h};
    const int clicked = DrawGrid(g, left);
    if (clicked >= 0)
    {
        m_sel = clicked;
        PostUiSound("ui.click", 0.5f);
    }

    g.Card(right);
    if (m_sel < 0 || m_sel >= static_cast<int>(m_rows.size()))
    {
        const std::string t = "Pick an exhibit.\n\nDonations unlock rewards\nat 10, 25 and 50 items.";
        g.TextIn(right.Inset(8), t, 0.75f, textDim, 1);
    }
    else
    {
        const Row r = m_rows[static_cast<size_t>(m_sel)];
        const ItemDef& d = Items::Get(r.id);
        const bool unknown = r.state == 3;
        const UiRect box{right.x + 8, right.y + 8, 42, 42};
        if (!unknown && d.rarity >= 2) g.Rect(box.Inset(-3), UiColor::Alpha(RarityColor(d.rarity), 0.22f + 0.12f * std::sin(m_time * 3.0f)), 8);
        g.SlotBox(box, false, false, unknown ? -1 : d.rarity);
        g.Item(box.x + 5, box.y + 5 + std::sin(m_time * 3.0f) * 1.5f, 32, r.id, 0, unknown ? Rgb(0x3A3040) : 0xFFFFFFFFu);
        m_iconX = box.CenterX();
        m_iconY = box.CenterY();
        const float tx = right.x + 56, tw = right.w - 62;
        const std::string nm = unknown ? "???" : d.name;
        g.Text(tx, right.y + 9, nm, g.TextW(nm, 1.0f) > tw ? 0.75f : 1.0f, unknown ? textDim : ShopUi::NameColor(d.rarity));
        g.Text(tx, right.y + 21, ItemCategoryName(d.category), 0.75f, textDim);
        const char* st = r.state == 1 ? "On display" : r.state == 0 ? "In your bag" : r.state == 2 ? "Seen before" : "Undiscovered";
        g.Text(tx, right.y + 31, st, 0.75f, r.state == 1 ? Rgb(0x3A8A3A) : r.state == 0 ? Rgb(0xC87A10) : textDim);
        float yy = right.y + 56;
        if (!unknown && !d.description.empty()) yy += g.Paragraph({right.x + 8, yy, right.w - 16, 50}, d.description, 0.75f, text) + 3.0f;
        else if (unknown) g.Paragraph({right.x + 8, yy, right.w - 16, 40}, "Find it out in the world, then bring it here.", 0.75f, textDim);
        if (!unknown && d.seasons)
        {
            float cx = right.x + 8;
            g.Text(cx, yy, "Seen in:", 0.75f, textDim);
            cx += 50;
            for (int s = 0; s < 4; ++s)
                if (d.seasons & (1u << s))
                {
                    g.Rect({cx, yy + 1, 11, 6}, SeasonColor(s), 2, UiColor::Shade(SeasonColor(s), 0.7f), 1);
                    cx += 13;
                }
        }
        const float by = right.Bottom();
        if (r.state == 0)
        {
            const bool all = m_tab == 0 && m_rows.size() > 1;
            const float bw = all ? (right.w - 22) * 0.5f : right.w - 16;
            if (g.Button({right.x + 8, by - 28, bw, 20}, "Donate", UiButtonStyle::Primary) || g.KeyPressed(VK_RETURN_)) DoDonate(ctx, r.id);
            if (all && g.Button({right.x + 14 + bw, by - 28, bw, 20}, "Donate all", UiButtonStyle::Normal))
            {
                std::vector<ItemId> ids;
                for (const auto& rr : m_rows)
                    if (rr.state == 0) ids.push_back(rr.id);
                for (ItemId id : ids) DoDonate(ctx, id);
            }
        }
        else if (r.state == 1)
        {
            g.Image({right.CenterX() - 8, by - 30, 16, 16}, UiSpriteImage(UiSprite::Check));
            g.Text(right.CenterX(), by - 12, "Thank you for sharing!", 0.75f, Rgb(0x3A8A3A), 1);
        }
        else g.Text(right.CenterX(), by - 18, "Not in your bag", 0.75f, textDim, 1);
    }

    const UiRect foot{x0 + 8, win.y + 273, W - 98, 28};
    m_bubble.Draw(g, foot, dt, Shops::KindColor(Shops::Kind::Museum));
    if (g.Button({x0 + W - 80, win.y + 277, 80, 20}, "Leave", UiButtonStyle::Wood)) m_wantClose = true;
    m_fx.Draw(g);
    if (m_wantClose)
    {
        PostUiSound("ui.close", 0.6f);
        return false;
    }
    return true;
}
} // namespace

std::unique_ptr<Screen> MakeMuseumScreen(ShopSystem* sys, const Shops::Session& s, int tab)
{
    return std::make_unique<MuseumScreen>(sys, s, tab);
}
