// The shop screen: shelves of items with price tags (buy), the player's sellable stacks (sell) and, at the
// blacksmith, tool upgrades. Built on the immediate-mode toolkit (ui/Widgets.h).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>

#include "audio/SoundCue.h"
#include "game/Game.h"
#include "game/GameState.h"
#include "game/GameSystem.h"
#include "game/Particles.h"
#include "game/Player.h"
#include "game/shops/ShopScreens.h"
#include "game/shops/ShopSystem.h"
#include "game/shops/ShopUi.h"
#include "ui/UiSprites.h"
#include "ui/Widgets.h"

namespace
{
using UiColor::Rgb;
using namespace UiTheme;

constexpr int VK_RETURN_ = 0x0D, VK_LEFT_ = 0x25, VK_UP_ = 0x26, VK_RIGHT_ = 0x27, VK_DOWN_ = 0x28;
constexpr int COLS = 5;
constexpr float ROW_H = 54.0f;

const char* TierName(int t)
{
    static const char* n[] = {"Basic", "Copper", "Iron", "Gold", "Crystal", "Magmite", "Starlight"};
    return n[std::clamp(t, 0, 6)];
}

class ShopScreen final : public WidgetScreen
{
public:
    ShopScreen(ShopSystem* sys, Shops::Session s) : m_sys(sys), m_s(std::move(s))
    {
        m_tab = std::clamp(m_s.startTab, 0, m_s.kind == Shops::Kind::Blacksmith ? 2 : 1);
    }
    const char* Name() const override { return "shop"; }
    void OnOpen(GameContext&) override { PostUiSound("ui.open", 0.6f); }

protected:
    bool Build(GameContext& ctx, UiGui& g, float dt) override;

private:
    struct SellRow
    {
        ItemId id;
        int count;
        int price;
    };
    struct UpRow
    {
        int slot;
        Shops::Upgrade up;
    };
    struct Cell
    {
        ItemId id = ITEM_NONE;
        int label = 0;
        int price = 0;
        bool soldOut = false, special = false, ok = true;
    };

    void Refresh(GameContext& ctx);
    uint32_t Signature(const GameContext& ctx) const;
    int ListCount() const;
    void SetTab(int t);
    void Select(int i);
    void Say(int line) { m_bubble.Say(Shops::KeeperLine(m_s.kind, line, m_lineSeed++)); }
    int DrawGrid(UiGui& g, const UiRect& area, int count, const std::function<Cell(int)>& get, const char* empty);
    float DrawItemInfo(UiGui& g, const UiRect& r, ItemId id, int owned);
    void BuyBody(GameContext& ctx, UiGui& g, const UiRect& left, const UiRect& right);
    void SellBody(GameContext& ctx, UiGui& g, const UiRect& left, const UiRect& right);
    void UpgradeBody(GameContext& ctx, UiGui& g, const UiRect& left, const UiRect& right);
    void RequestBuy(GameContext& ctx, ItemId id, int qty);
    void RequestSell(GameContext& ctx, ItemId id, int qty);
    void DoBuy(GameContext& ctx, ItemId id, int qty);
    void DoSell(GameContext& ctx, ItemId id, int qty);
    void DoUpgrade(GameContext& ctx, int row);
    void Fail(const char* why, int line = 3);
    const Shops::StockEntry* Entry(ItemId id) const
    {
        for (const auto& e : m_stock)
            if (e.item == id) return &e;
        return nullptr;
    }

    ShopSystem* m_sys;
    Shops::Session m_s;
    int m_tab = 0;
    int m_sel = -1;
    int m_qty = 1;
    UiScroll m_scroll;
    std::vector<Shops::StockEntry> m_stock;
    std::vector<SellRow> m_sell;
    std::vector<UpRow> m_up;
    ShopUi::Fx m_fx;
    ShopUi::Bubble m_bubble;
    float m_time = 0.0f;
    float m_iconX = 0, m_iconY = 0;
    float m_lastClickT = -9.0f;
    int m_lastClick = -1;
    bool m_dbl = false;
    bool m_started = false;
    uint32_t m_sig = 0;
    uint32_t m_lineSeed = 1;
    // Confirm dialog result handed back to Build (the callback has no GameContext).
    int m_pendKind = 0; // 1 buy, 2 sell
    ItemId m_pendItem = ITEM_NONE;
    int m_pendQty = 0;
    bool m_wantClose = false;
};

uint32_t ShopScreen::Signature(const GameContext& ctx) const
{
    uint32_t h = 2166136261u;
    for (int i = 0; i < Inventory::SLOTS; ++i)
    {
        const ItemStack& s = ctx.inventory->Slot(i);
        h = (h ^ (static_cast<uint32_t>(s.id) * 977u + static_cast<uint32_t>(s.count))) * 16777619u;
    }
    return h;
}

void ShopScreen::Refresh(GameContext& ctx)
{
    const Calendar& cal = *ctx.calendar;
    Shops::BuildStock(m_s, cal.TotalDays(), cal.season, [this](const std::string& k) { return m_sys->SoldToday(k); }, m_stock);
    m_sell.clear();
    m_up.clear();
    for (int i = 0; i < Inventory::SLOTS; ++i)
    {
        const ItemStack& st = ctx.inventory->Slot(i);
        if (st.Empty()) continue;
        const ItemDef& d = Items::Get(st.id);
        const int p = Shops::SellPrice(m_s.kind, d, m_s.hearts);
        if (p > 0 && Shops::Sellable(d))
        {
            bool merged = false;
            for (auto& r : m_sell)
                if (r.id == st.id)
                {
                    r.count += st.count;
                    merged = true;
                    break;
                }
            if (!merged) m_sell.push_back({st.id, st.count, p});
        }
        Shops::Upgrade up;
        if (m_s.kind == Shops::Kind::Blacksmith && Shops::FindUpgrade(st.id, up)) m_up.push_back({i, up});
    }
    const int n = ListCount();
    if (n == 0) m_sel = -1;
    else m_sel = std::clamp(m_sel < 0 ? 0 : m_sel, 0, n - 1);
}

int ShopScreen::ListCount() const
{
    return m_tab == 0 ? static_cast<int>(m_stock.size()) : m_tab == 1 ? static_cast<int>(m_sell.size()) : static_cast<int>(m_up.size());
}

void ShopScreen::SetTab(int t)
{
    m_tab = t;
    m_sel = ListCount() > 0 ? 0 : -1;
    m_qty = 1;
    m_scroll = UiScroll{};
}

void ShopScreen::Select(int i)
{
    if (i != m_sel) m_qty = 1;
    m_sel = i;
}

void ShopScreen::Fail(const char* why, int line)
{
    PostUiSound("ui.error", 0.8f);
    Say(line);
    (void)why;
}

// ---- shelves ----
int ShopScreen::DrawGrid(UiGui& g, const UiRect& area, int count, const std::function<Cell(int)>& get, const char* empty)
{
    g.Rect(area, Rgb(0x4A2C18), 5, Rgb(0x2E1A0F), 1, Rgb(0x3B2212));
    const UiRect in = area.Inset(2);
    if (count <= 0)
    {
        g.TextIn(in, empty, 0.75f, Rgb(0xE8D5B0), 1);
        return -1;
    }
    const int rows = (count + COLS - 1) / COLS;
    float cw = in.w / COLS;
    int hoverCell = -1;
    const int clickedRow = g.ScrollList(m_scroll, in, rows, ROW_H, [&](int row, const UiRect& ir, bool hov) {
        cw = ir.w / COLS;
        g.Rect({ir.x, ir.y, ir.w, ir.h}, (row & 1) ? Rgb(0x4F3019) : Rgb(0x472A17));
        g.Rect({ir.x, ir.y + 37, ir.w, 6}, woodTop, 0, 0, 0, woodBottom);
        g.Rect({ir.x, ir.y + 37, ir.w, 1}, Rgb(0xE0A870, 200));
        g.Rect({ir.x, ir.y + 43, ir.w, 3}, Rgb(0x000000, 55));
        for (int c = 0; c < COLS; ++c)
        {
            const int idx = row * COLS + c;
            if (idx >= count) break;
            const Cell cell = get(idx);
            const UiRect cr{ir.x + static_cast<float>(c) * cw, ir.y, cw, ir.h};
            const bool h = hov && cr.Contains(g.mx, g.my);
            const bool sel = idx == m_sel;
            const UiRect slot{std::floor(cr.x + (cw - 30.0f) * 0.5f), ir.y + 6, 30, 30};
            const float bob = (h || sel) ? std::sin(m_time * 6.0f + static_cast<float>(idx)) * 1.2f - 1.0f : 0.0f;
            if (sel) g.Rect(slot.Inset(-2.5f), UiColor::Alpha(gold, 0.55f + 0.35f * std::sin(m_time * 5.0f)), 5, gold, 1.5f);
            g.SlotBox(slot, h, sel, Items::Get(cell.id).rarity);
            g.Item(slot.x + 3, slot.y + 3 + bob, 24, cell.id, 0);
            if (cell.soldOut)
            {
                g.Rect(slot, Rgb(0x201008, 165), 3);
                g.TextIn(slot, "SOLD", 0.75f, Rgb(0xFF8A7A), 1, textShadow);
            }
            if (cell.label > 0)
            {
                char b[12];
                std::snprintf(b, sizeof(b), "%d", cell.label);
                const float lw = g.TextW(b, 0.75f) + 4.0f;
                g.Rect({slot.Right() - lw - 1, slot.Bottom() - 8, lw, 8}, Rgb(0x2A1608, 190), 2.5f);
                g.Text(slot.Right() - 3, slot.Bottom() - 7, b, 0.75f, textLight, 2);
            }
            if (cell.special)
            {
                g.Rect({slot.x - 2, slot.y - 3, 14, 8}, Rgb(0xE8675A), 3, Rgb(0xA83A30), 1);
                g.Text(slot.x + 5, slot.y - 2, "%", 0.75f, textLight, 1, textShadow);
            }
            ShopUi::DrawPriceTag(g, cr.CenterX(), ir.y + 44, cell.price, cell.ok);
            if (h) hoverCell = idx;
        }
    });
    if (hoverCell >= 0)
    {
        const Cell c = get(hoverCell);
        g.SetTooltip(UiGui::ItemTooltip(c.id, 1));
    }
    if (clickedRow >= 0)
    {
        const int col = std::clamp(static_cast<int>((g.mx - in.x) / std::max(1.0f, cw)), 0, COLS - 1);
        const int idx = clickedRow * COLS + col;
        if (idx < count) return idx;
    }
    return -1;
}

float ShopScreen::DrawItemInfo(UiGui& g, const UiRect& r, ItemId id, int owned)
{
    const ItemDef& d = Items::Get(id);
    const UiRect box{r.x + 8, r.y + 8, 42, 42};
    if (d.rarity >= 2) g.Rect(box.Inset(-3), UiColor::Alpha(RarityColor(d.rarity), 0.22f + 0.12f * std::sin(m_time * 3.0f)), 8);
    g.SlotBox(box, false, false, d.rarity);
    const float bob = std::sin(m_time * 3.0f) * 1.5f;
    g.Item(box.x + 5, box.y + 5 + bob, 32, id, 0);
    m_iconX = box.CenterX();
    m_iconY = box.CenterY();
    for (int i = 0; i < 2; ++i) // twinkles
    {
        const float a = m_time * 2.0f + static_cast<float>(i) * 3.1f;
        const float s = 0.5f + 0.5f * std::sin(a * 2.0f);
        g.Rect({box.CenterX() + std::cos(a) * 20.0f, box.CenterY() + std::sin(a) * 18.0f, 1.0f + s * 2.0f, 1.0f + s * 2.0f},
               UiColor::Alpha(Rgb(0xFFE9A8), s), 0.5f);
    }
    const float tx = r.x + 56, tw = r.w - 62;
    const float ns = g.TextW(d.name, 1.0f) > tw ? 0.75f : 1.0f;
    g.Text(tx, r.y + 9, d.name, ns, ShopUi::NameColor(d.rarity));
    std::string cat = ItemCategoryName(d.category);
    if (d.tool != ToolType::None) cat += std::string(" - ") + TierName(d.toolTier);
    g.Text(tx, r.y + 21, cat, 0.75f, textDim);
    float cx = tx;
    for (int s = 0; s < 4; ++s)
        if (d.seasons & (1u << s))
        {
            g.Rect({cx, r.y + 31, 11, 6}, SeasonColor(s), 2, UiColor::Shade(SeasonColor(s), 0.7f), 1);
            cx += 13;
        }
    char b[48];
    std::snprintf(b, sizeof(b), "In bag: %d", owned);
    g.Text(tx, r.y + 41, b, 0.75f, owned > 0 ? Rgb(0x5A7A3A) : textDim);
    float yy = r.y + 56;
    if (!d.description.empty()) yy += g.Paragraph({r.x + 8, yy, r.w - 16, 40}, d.description, 0.75f, text) + 3.0f;
    if ((d.flags & ITEMF_EDIBLE) && (d.energy > 0 || d.health > 0))
    {
        if (d.energy > 0)
        {
            std::snprintf(b, sizeof(b), "Energy +%.0f", d.energy);
            g.Text(r.x + 8, yy, b, 0.75f, Rgb(0x4A9A2A));
            yy += 8.5f;
        }
        if (d.health > 0)
        {
            std::snprintf(b, sizeof(b), "Health +%.0f", d.health);
            g.Text(r.x + 8, yy, b, 0.75f, Rgb(0xD04060));
            yy += 8.5f;
        }
    }
    else if (d.tool != ToolType::None && d.damage > 0)
    {
        std::snprintf(b, sizeof(b), "Damage %.1f", d.damage);
        g.Text(r.x + 8, yy, b, 0.75f, Rgb(0xA05A2A));
        yy += 8.5f;
    }
    return yy;
}

// ---- buy ----
void ShopScreen::BuyBody(GameContext& ctx, UiGui& g, const UiRect& left, const UiRect& right)
{
    const int coins = ctx.stats->coins;
    const int clicked = DrawGrid(
        g, left, static_cast<int>(m_stock.size()),
        [&](int i) {
            const Shops::StockEntry& e = m_stock[static_cast<size_t>(i)];
            Cell c;
            c.id = e.item;
            c.price = e.price;
            c.label = e.limit > 0 ? e.left : 0;
            c.soldOut = e.left == 0;
            c.special = e.special;
            c.ok = coins >= e.price;
            return c;
        },
        "Nothing on the shelves today.");
    if (clicked >= 0)
    {
        PostUiSound("ui.click", 0.5f);
        m_dbl = clicked == m_lastClick && m_time - m_lastClickT < 0.4f;
        m_lastClick = clicked;
        m_lastClickT = m_time;
        Select(clicked);
    }
    g.Card(right);
    if (m_sel < 0 || m_sel >= static_cast<int>(m_stock.size()))
    {
        g.TextIn(right, "Pick something from the shelves.", 0.75f, textDim, 1);
        return;
    }
    const Shops::StockEntry e = m_stock[static_cast<size_t>(m_sel)];
    DrawItemInfo(g, right, e.item, ctx.inventory->CountOf(e.item));
    int maxQ = 99;
    if (e.left >= 0) maxQ = std::min(maxQ, e.left);
    const int room = ctx.inventory->RoomFor(e.item);
    maxQ = std::min(maxQ, room);
    const int afford = e.price > 0 ? coins / e.price : 99;
    m_qty = std::clamp(m_qty, 1, std::max(1, maxQ));
    const float by = right.Bottom();
    // Unit price (with the old price struck through for specials).
    g.Text(right.x + 8, by - 79, e.special ? "Sale price" : "Price", 0.75f, textDim);
    ShopUi::DrawPriceTag(g, right.Right() - 30, by - 80, e.price, coins >= e.price);
    if (e.special)
    {
        char b[16];
        std::snprintf(b, sizeof(b), "was %d", e.basePrice);
        g.Text(right.Right() - 64, by - 80, b, 0.75f, textDim, 2);
    }
    bool maxHit = false;
    ShopUi::Stepper(g, {right.x + 8, by - 64, right.w - 16, 15}, m_qty, 1, std::max(1, maxQ), &maxHit);
    if (maxHit) m_qty = std::clamp(afford, 1, std::max(1, maxQ));
    const int total = e.price * m_qty;
    char b[48];
    std::snprintf(b, sizeof(b), "Total: %d", total);
    g.Text(right.x + 8, by - 44, b, 1.0f, coins >= total ? Rgb(0x8A5A10) : Rgb(0xC0402E));
    g.Image({right.x + 12 + g.TextW(b, 1.0f), by - 44.5f, 9, 9}, UiSpriteImage(UiSprite::Coin));
    const char* why = e.left == 0 ? "Sold out today" : room <= 0 ? "Bag is full" : coins < total ? "Not enough coins" : nullptr;
    const bool can = why == nullptr;
    const bool pressed = g.Button({right.x + 8, by - 28, right.w - 16, 20}, can ? "Buy" : why, UiButtonStyle::Primary, can);
    if (can && (pressed || g.KeyPressed(VK_RETURN_) || m_dbl))
    {
        m_dbl = false;
        RequestBuy(ctx, e.item, m_qty);
    }
    else if (!can && (pressed || g.KeyPressed(VK_RETURN_))) Fail(why, e.left == 0 || room <= 0 ? 5 : 3);
}

void ShopScreen::RequestBuy(GameContext& ctx, ItemId id, int qty)
{
    const Shops::StockEntry* e = Entry(id);
    if (!e) return;
    const int total = e->price * qty;
    const int coins = ctx.stats->coins;
    if (total >= 500 || (total >= 200 && total * 2 > coins))
    {
        char msg[160];
        std::snprintf(msg, sizeof(msg), "Buy %d x %s for %d coins?", qty, Items::Get(id).name.c_str(), total);
        m_pendKind = 0;
        OpenConfirm(
            ctx, "Big purchase", msg,
            [this, id, qty](bool yes) {
                if (yes) m_pendKind = 1, m_pendItem = id, m_pendQty = qty;
            },
            "Buy it!", "Not now");
        return;
    }
    DoBuy(ctx, id, qty);
}

void ShopScreen::DoBuy(GameContext& ctx, ItemId id, int qty)
{
    const Shops::StockEntry* ep = Entry(id);
    if (!ep) return Fail("gone", 5);
    const Shops::StockEntry e = *ep;
    if (e.left == 0) return Fail("sold out", 5);
    if (e.left > 0) qty = std::min(qty, e.left);
    qty = std::min(qty, ctx.inventory->RoomFor(id));
    if (qty <= 0) return Fail("full", 5);
    if (ctx.stats->coins < e.price * qty) return Fail("poor", 3);
    const int leftover = ctx.game->GiveItem(id, qty, false);
    const int given = qty - leftover;
    if (given <= 0) return Fail("full", 5);
    const int total = e.price * given;
    ctx.stats->coins -= total;
    m_sys->AddSold(e.StockKey(m_s), given);
    ctx.Post(GameEventType::ItemBought, Shops::KindAnchor(m_s.kind), total, id, given);
    PostUiSound("ui.coin", 0.9f);
    m_fx.FlyCoins(m_fx.CounterX(), m_fx.CounterY(), m_iconX, m_iconY, 2 + std::min(5, total / 40), false);
    m_fx.Pop(m_fx.CounterX() + 30, m_fx.CounterY() + 10, "-" + std::to_string(total), Rgb(0xFF8A7A));
    m_fx.Burst(m_iconX, m_iconY, Rgb(0xFFE9A8), 8);
    Say(1);
    m_qty = 1;
    Refresh(ctx);
    m_sig = Signature(ctx);
}

// ---- sell ----
void ShopScreen::SellBody(GameContext& ctx, UiGui& g, const UiRect& left, const UiRect& right)
{
    const int clicked = DrawGrid(
        g, left, static_cast<int>(m_sell.size()),
        [&](int i) {
            const SellRow& r = m_sell[static_cast<size_t>(i)];
            Cell c;
            c.id = r.id;
            c.price = r.price;
            c.label = r.count;
            return c;
        },
        "Nothing here I'd buy. Bring me goods!");
    if (clicked >= 0)
    {
        PostUiSound("ui.click", 0.5f);
        Select(clicked);
        if (g.shift)
        {
            const SellRow r = m_sell[static_cast<size_t>(clicked)];
            RequestSell(ctx, r.id, r.count);
            return;
        }
    }
    g.Card(right);
    if (m_sel < 0 || m_sel >= static_cast<int>(m_sell.size()))
    {
        g.TextIn(right.Inset(8), "Click an item of yours to sell it.\nShift-click sells the whole stack.", 0.75f, textDim, 1);
        return;
    }
    const SellRow r = m_sell[static_cast<size_t>(m_sel)];
    const ItemDef& d = Items::Get(r.id);
    DrawItemInfo(g, right, r.id, r.count);
    m_qty = std::clamp(m_qty, 1, r.count);
    const float by = right.Bottom();
    g.Text(right.x + 8, by - 79, "Pays each", 0.75f, textDim);
    ShopUi::DrawPriceTag(g, right.Right() - 30, by - 80, r.price, true);
    if (m_s.kind == Shops::Kind::Fishmonger && d.category == ItemCategory::Fish)
        g.Text(right.Right() - 8, by - 91, "+20% fish rate!", 0.75f, Rgb(0x3A9A4A), 2);
    bool maxHit = false;
    ShopUi::Stepper(g, {right.x + 8, by - 64, right.w - 16, 15}, m_qty, 1, r.count, &maxHit);
    char b[48];
    std::snprintf(b, sizeof(b), "Total: %d", r.price * m_qty);
    g.Text(right.x + 8, by - 44, b, 1.0f, Rgb(0x3A8A3A));
    g.Image({right.x + 12 + g.TextW(b, 1.0f), by - 44.5f, 9, 9}, UiSpriteImage(UiSprite::Coin));
    const float bw = (right.w - 22) * 0.5f;
    if (g.Button({right.x + 8, by - 28, bw, 20}, "Sell", UiButtonStyle::Primary) || g.KeyPressed(VK_RETURN_)) RequestSell(ctx, r.id, m_qty);
    if (g.Button({right.x + 14 + bw, by - 28, bw, 20}, "Sell all", UiButtonStyle::Normal)) RequestSell(ctx, r.id, r.count);
}

void ShopScreen::RequestSell(GameContext& ctx, ItemId id, int qty)
{
    const SellRow* row = nullptr;
    for (const auto& r : m_sell)
        if (r.id == id) row = &r;
    if (!row) return;
    qty = std::min(qty, row->count);
    const ItemDef& d = Items::Get(id);
    const int total = row->price * qty;
    if (total >= 400 || (d.rarity >= 3 && qty > 0))
    {
        char msg[160];
        std::snprintf(msg, sizeof(msg), "Sell %d x %s for %d coins?", qty, d.name.c_str(), total);
        OpenConfirm(
            ctx, "Sell it?", msg,
            [this, id, qty](bool yes) {
                if (yes) m_pendKind = 2, m_pendItem = id, m_pendQty = qty;
            },
            "Sell", "Keep");
        return;
    }
    DoSell(ctx, id, qty);
}

void ShopScreen::DoSell(GameContext& ctx, ItemId id, int qty)
{
    const SellRow* row = nullptr;
    for (const auto& r : m_sell)
        if (r.id == id) row = &r;
    if (!row || qty <= 0) return;
    const int price = row->price;
    const int removed = ctx.inventory->Remove(id, qty);
    if (removed <= 0) return;
    const int total = price * removed;
    ctx.stats->coins += total;
    ctx.Post(GameEventType::ItemSold, Shops::KindAnchor(m_s.kind), total, id, removed);
    PostUiSound("ui.coin", 1.0f);
    m_fx.FlyCoins(m_iconX, m_iconY, m_fx.CounterX(), m_fx.CounterY(), 2 + std::min(6, total / 30), true);
    m_fx.Pop(m_fx.CounterX() + 30, m_fx.CounterY() + 10, "+" + std::to_string(total), Rgb(0xA8E890));
    m_fx.Burst(m_iconX, m_iconY, Rgb(0xFFE9A8), 8);
    Say(2);
    m_qty = 1;
    Refresh(ctx);
    m_sig = Signature(ctx);
}

// ---- upgrade ----
void ShopScreen::UpgradeBody(GameContext& ctx, UiGui& g, const UiRect& left, const UiRect& right)
{
    g.Rect(left, Rgb(0x4A2C18), 5, Rgb(0x2E1A0F), 1, Rgb(0x3B2212));
    const int coins = ctx.stats->coins;
    if (m_up.empty())
    {
        g.TextIn(left.Inset(10), "Bring me a tool and some ingots\nand I'll forge you a better one.", 0.75f, Rgb(0xE8D5B0), 1);
    }
    else
    {
        const int clicked = g.ScrollList(m_scroll, left.Inset(2), static_cast<int>(m_up.size()), 30.0f, [&](int i, const UiRect& r, bool hov) {
            const UpRow& u = m_up[static_cast<size_t>(i)];
            const bool sel = i == m_sel;
            g.Rect(r.Inset(1), sel ? Rgb(0x7A5030) : hov ? Rgb(0x5E3C22) : (i & 1) ? Rgb(0x4F3019) : Rgb(0x472A17), 3,
                   sel ? gold : 0, sel ? 1.5f : 0);
            g.Item(r.x + 5, r.y + 5, 20, u.up.from, 0);
            g.Text(r.x + 28, r.y + 10, ">", 1.0f, Rgb(0xE8D5B0));
            g.Item(r.x + 38, r.y + 5, 20, u.up.to, 0);
            g.Text(r.x + 63, r.y + 6, Items::Get(u.up.to).name, 0.75f, Rgb(0xFFF1D0));
            const bool ready = ctx.inventory->Has(u.up.ingot, u.up.ingotCount) && coins >= u.up.coins;
            g.Text(r.x + 63, r.y + 16, ready ? "Ready to forge" : "Missing materials", 0.75f, ready ? Rgb(0xA8E890) : Rgb(0xE89A8A));
        });
        if (clicked >= 0)
        {
            PostUiSound("ui.click", 0.5f);
            Select(clicked);
        }
    }
    g.Card(right);
    if (m_sel < 0 || m_sel >= static_cast<int>(m_up.size()))
    {
        g.TextIn(right.Inset(8), m_up.empty() ? "No tool of yours can be upgraded yet." : "Pick a tool.", 0.75f, textDim, 1);
        return;
    }
    const UpRow row = m_up[static_cast<size_t>(m_sel)];
    const Shops::Upgrade& u = row.up;
    const ItemDef& from = Items::Get(u.from);
    const ItemDef& to = Items::Get(u.to);
    // from -> to showcase.
    const float pulse = 0.5f + 0.5f * std::sin(m_time * 4.0f);
    const UiRect a{right.x + 14, right.y + 10, 42, 42}, b{right.Right() - 56, right.y + 10, 42, 42};
    g.SlotBox(a, false, false, from.rarity);
    g.Item(a.x + 5, a.y + 5, 32, u.from, 0);
    g.Rect(b.Inset(-3), UiColor::Alpha(gold, 0.25f + 0.25f * pulse), 8);
    g.SlotBox(b, false, true, to.rarity);
    g.Item(b.x + 5, b.y + 5 - pulse * 2.0f, 32, u.to, 0);
    g.TextIn({a.Right(), a.y, b.x - a.Right(), a.h}, ">>", 1.0f, Rgb(0xC87A10), 1);
    m_iconX = b.CenterX();
    m_iconY = b.CenterY();
    g.Text(right.CenterX(), right.y + 56, to.name, 1.0f, ShopUi::NameColor(to.rarity), 1);
    char buf[64];
    if (to.damage > 0 || from.damage > 0)
    {
        std::snprintf(buf, sizeof(buf), "Damage %.1f > %.1f", from.damage, to.damage);
        g.Text(right.CenterX(), right.y + 68, buf, 0.75f, Rgb(0xA05A2A), 1);
    }
    else
    {
        std::snprintf(buf, sizeof(buf), "%s tier > %s tier", TierName(from.toolTier), TierName(to.toolTier));
        g.Text(right.CenterX(), right.y + 68, buf, 0.75f, Rgb(0xA05A2A), 1);
    }
    // Requirements.
    const int have = ctx.inventory->CountOf(u.ingot);
    const bool haveIngots = have >= u.ingotCount, haveCoins = coins >= u.coins;
    const float ry = right.y + 86;
    g.Text(right.x + 10, ry, "Needs:", 0.75f, textDim);
    g.Rect({right.x + 8, ry + 10, right.w - 16, 16}, creamBottom, 3, cardLine, 1);
    g.Item(right.x + 11, ry + 11, 14, u.ingot, 0);
    std::snprintf(buf, sizeof(buf), "%s", Items::Get(u.ingot).name.c_str());
    g.Text(right.x + 28, ry + 15, buf, 0.75f, text);
    std::snprintf(buf, sizeof(buf), "%d/%d", have, u.ingotCount);
    g.Text(right.Right() - 12, ry + 15, buf, 0.75f, haveIngots ? Rgb(0x3A8A3A) : Rgb(0xC0402E), 2);
    g.Rect({right.x + 8, ry + 29, right.w - 16, 16}, creamBottom, 3, cardLine, 1);
    g.Image({right.x + 12, ry + 32, 10, 10}, UiSpriteImage(UiSprite::Coin));
    g.Text(right.x + 28, ry + 33, "Forging fee", 0.75f, text);
    std::snprintf(buf, sizeof(buf), "%d", u.coins);
    g.Text(right.Right() - 12, ry + 33, buf, 0.75f, haveCoins ? Rgb(0x3A8A3A) : Rgb(0xC0402E), 2);
    g.Text(right.CenterX(), ry + 50, "Your tool keeps its wear.", 0.75f, textDim, 1);
    const bool can = haveIngots && haveCoins;
    if (g.Button({right.x + 8, right.Bottom() - 28, right.w - 16, 20}, can ? "Forge upgrade" : "Missing materials", UiButtonStyle::Primary, can) ||
        (can && g.KeyPressed(VK_RETURN_)))
        DoUpgrade(ctx, m_sel);
}

void ShopScreen::DoUpgrade(GameContext& ctx, int rowIdx)
{
    if (rowIdx < 0 || rowIdx >= static_cast<int>(m_up.size())) return;
    const UpRow row = m_up[static_cast<size_t>(rowIdx)];
    const Shops::Upgrade& u = row.up;
    ItemStack& st = ctx.inventory->Slot(row.slot);
    if (st.id != u.from || !ctx.inventory->Has(u.ingot, u.ingotCount) || ctx.stats->coins < u.coins)
    {
        Refresh(ctx);
        return Fail("changed", 3);
    }
    ctx.inventory->Remove(u.ingot, u.ingotCount);
    st.id = u.to; // same slot, same wear
    ctx.stats->coins -= u.coins;
    ctx.Post(GameEventType::ItemCrafted, "upgrade", 0, u.to, 1);
    ctx.Post(GameEventType::ItemBought, "upgrade", u.coins, u.to, 1);
    PostUiSound("ui.coin", 0.8f);
    PostUiSound("ui.upgrade", 1.0f);
    m_fx.Burst(m_iconX, m_iconY, Rgb(0xFFE9A8), 22);
    m_fx.Burst(m_iconX, m_iconY, Rgb(0xFFB060), 12);
    m_fx.Pop(m_fx.CounterX() + 30, m_fx.CounterY() + 10, "-" + std::to_string(u.coins), Rgb(0xFF8A7A));
    ctx.Toast("Upgraded to " + Items::Get(u.to).name + "!", Rgb(0xFFE08A));
    if (ctx.particles && ctx.player)
    {
        const float col[4] = {1.0f, 0.8f, 0.35f, 1.0f};
        ctx.particles->SpawnBurst(ParticleType::Sparkle, ctx.player->Position() + Vec3(0, 1.4f, 0), 18, col, 2.5f, 0.12f, 1.0f, 1.0f, 0.4f);
    }
    m_bubble.Say("There! Good as new, and then some. Mind the glow, it'll cool off.");
    Refresh(ctx);
    m_sig = Signature(ctx);
}

// ---- main ----
bool ShopScreen::Build(GameContext& ctx, UiGui& g, float dt)
{
    m_time += dt;
    m_fx.Tick(dt, ctx.stats->coins);
    if (!m_started)
    {
        m_started = true;
        Refresh(ctx);
        m_sig = Signature(ctx);
        m_sel = ListCount() > 0 ? 0 : -1;
        Say(0);
    }
    if (m_pendKind != 0)
    {
        const int k = m_pendKind;
        m_pendKind = 0;
        if (k == 1) DoBuy(ctx, m_pendItem, m_pendQty);
        else DoSell(ctx, m_pendItem, m_pendQty);
    }
    if (const uint32_t sig = Signature(ctx); sig != m_sig)
    {
        m_sig = sig;
        Refresh(ctx);
    }
    // Keyboard navigation.
    const int n = ListCount();
    if (n > 0)
    {
        int d = 0;
        if (g.KeyPressed(VK_LEFT_)) d = -1;
        if (g.KeyPressed(VK_RIGHT_)) d = 1;
        const int step = m_tab == 2 ? 1 : COLS;
        if (g.KeyPressed(VK_UP_)) d = -step;
        if (g.KeyPressed(VK_DOWN_)) d = step;
        if (d != 0)
        {
            Select(std::clamp(m_sel + d, 0, n - 1));
            PostUiSound("ui.click", 0.4f);
            const float rowH = m_tab == 2 ? 30.0f : ROW_H;
            const float row = static_cast<float>(m_tab == 2 ? m_sel : m_sel / COLS);
            if (row * rowH < m_scroll.offset) m_scroll.offset = row * rowH;
            if ((row + 1) * rowH > m_scroll.offset + 150.0f) m_scroll.offset = (row + 1) * rowH - 150.0f;
        }
    }

    const UiRect win = g.Center(504, 312);
    g.Panel(win, Shops::KindTitle(m_s.kind));
    const float x0 = win.x + 10, W = win.w - 20;
    const UiRect head{x0, win.y + 12, W, 42};
    const std::string sub = std::string(Shops::KindKeeperTitle(m_s.kind)) + " - " + m_s.villageName;
    const UiRect free = ShopUi::DrawHeader(g, head, m_s, sub, m_time, !m_s.keeperKey.empty());
    // Daily special ticket.
    for (const auto& e : m_stock)
    {
        if (!e.special) continue;
        const UiRect t{free.x, head.y + 12, 138, 22};
        g.Rect(t, UiColor::Alpha(Rgb(0xFFF6E0), 0.92f), 4, Rgb(0xC8A060), 1, Rgb(0xF0DDB0));
        g.Item(t.x + 3, t.y + 3, 16, e.item, 0);
        g.Text(t.x + 22, t.y + 4, "Daily special", 0.75f, Rgb(0xC0402E));
        char b[40];
        std::snprintf(b, sizeof(b), "%s", Items::Get(e.item).name.substr(0, 17).c_str());
        g.Text(t.x + 22, t.y + 12, b, 0.75f, text);
        break;
    }
    m_fx.DrawCoinCounter(g, {head.Right() - 100, head.y + 14, 92, 18});

    // Tabs + bag meter.
    std::vector<std::string> labels = {"Buy", "Sell"};
    if (m_s.kind == Shops::Kind::Blacksmith) labels.push_back("Upgrade");
    const int tab = g.Tabs({x0, win.y + 58, static_cast<float>(labels.size()) * 70.0f, 16}, labels, m_tab);
    if (tab != m_tab) SetTab(tab);
    int used = 0;
    for (int i = 0; i < Inventory::SLOTS; ++i) used += ctx.inventory->Slot(i).Empty() ? 0 : 1;
    char bag[32];
    std::snprintf(bag, sizeof(bag), "Bag %d/%d", used, Inventory::SLOTS);
    g.Text(x0 + W - 2, win.y + 62, bag, 0.75f, used >= Inventory::SLOTS ? Rgb(0xC0402E) : textDim, 2);

    const UiRect body{x0, win.y + 78, W, 190};
    const UiRect left{body.x, body.y, 290, body.h}, right{body.x + 296, body.y, body.w - 296, body.h};
    if (m_tab == 0) BuyBody(ctx, g, left, right);
    else if (m_tab == 1) SellBody(ctx, g, left, right);
    else UpgradeBody(ctx, g, left, right);

    // Footer: keeper's line + leave button.
    const UiRect foot{x0 + 8, win.y + 273, W - 98, 28};
    m_bubble.Draw(g, foot, dt, Shops::KindColor(m_s.kind));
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

std::unique_ptr<Screen> MakeShopScreen(ShopSystem* sys, const Shops::Session& s) { return std::make_unique<ShopScreen>(sys, s); }
