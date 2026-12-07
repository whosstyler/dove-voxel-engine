// The standard menu screens: inventory, map, quest log, collections, pause (+ settings).
#include "ui/GameScreens.h"

#include <cstdio>

#include "audio/SoundCue.h"
#include "game/Game.h"
#include "game/GameState.h"
#include "game/Player.h"
#include "ui/HudSystem.h"
#include "ui/QuestView.h"
#include "ui/UiSprites.h"
#include "ui/Widgets.h"
#include "world/World.h"

using UiColor::Rgb;

namespace
{
// =============================================================================================
// Inventory
// =============================================================================================
void QuickMove(Inventory& inv, int from)
{
    ItemStack& s = inv.Slot(from);
    if (s.Empty()) return;
    const int lo = from < Inventory::HOTBAR ? Inventory::HOTBAR : 0;
    const int hi = from < Inventory::HOTBAR ? Inventory::SLOTS : Inventory::HOTBAR;
    const int maxStack = std::max(1, Items::Get(s.id).maxStack);
    for (int i = lo; i < hi && !s.Empty(); ++i)
    {
        ItemStack& t = inv.Slot(i);
        if (t.Empty() || t.id != s.id || t.data != s.data) continue;
        const int n = std::min(maxStack - t.count, s.count);
        if (n <= 0) continue;
        t.count += n;
        s.count -= n;
        if (s.count <= 0) s = ItemStack{};
    }
    for (int i = lo; i < hi && !s.Empty(); ++i)
        if (inv.Slot(i).Empty())
        {
            inv.Slot(i) = s;
            s = ItemStack{};
        }
    PostUiSound("ui.click", 0.5f);
}

class InventoryScreen : public WidgetScreen
{
public:
    const char* Name() const override { return "inventory"; }

protected:
    bool Build(GameContext& ctx, UiGui& g, float) override
    {
        using namespace UiTheme;
        if (g.KeyPressed('E')) return false;
        Inventory& inv = *ctx.inventory;
        for (int i = 0; i < Inventory::HOTBAR; ++i)
            if (g.KeyPressed('1' + i)) inv.Select(i);

        const float slot = 22.0f, gap = 2.0f;
        const UiRect win = g.Center(364.0f, 152.0f);
        g.Panel(win, "Backpack");
        const float x0 = win.x + 14.0f, y0 = win.y + 17.0f;

        auto slotRect = [&](int col, int row) {
            return UiRect{x0 + static_cast<float>(col) * (slot + gap), y0 + static_cast<float>(row) * (slot + gap), slot, slot};
        };
        auto doSlot = [&](int idx, const UiRect& r, bool hotbar) {
            UiSlotOptions o;
            o.selected = hotbar && idx == inv.SelectedIndex();
            char key[2] = {static_cast<char>('1' + idx), 0};
            if (hotbar) o.hotkey = key;
            const UiSlotResult res = g.ItemSlot(r, inv.Slot(idx), o);
            if (res.button == 0 && res.shift) QuickMove(inv, idx);
            else if (hotbar && res.button == 0 && g.held.Empty() && !res.changed && inv.Slot(idx).Empty()) inv.Select(idx);
            if (hotbar && res.button == 1 && !res.changed && g.held.Empty()) inv.Select(idx);
        };
        for (int row = 0; row < 3; ++row)
            for (int col = 0; col < 9; ++col) doSlot(Inventory::HOTBAR + row * 9 + col, slotRect(col, row), false);
        // Divider + the hotbar row.
        const float hy = y0 + 3 * (slot + gap) + 3.0f;
        g.Rect({x0, hy - 4.0f, 9 * (slot + gap) - gap, 1.5f}, UiColor::Rgb(0xC9A774, 200), 1);
        for (int col = 0; col < 9; ++col) doSlot(col, {x0 + static_cast<float>(col) * (slot + gap), hy, slot, slot}, true);
        g.Text(x0, hy + slot + 5.0f, "Shift+click: quick move   Right click: split / place one", 0.5f, textDim);

        // ---- right column ----
        const float rx = x0 + 9 * (slot + gap) + 8.0f, rw = win.Right() - 12.0f - rx;
        const PlayerStats& st = *ctx.stats;
        UiRect stats{rx, y0, rw, 56.0f};
        g.Card(stats);
        char buf[64];
        g.Text(stats.x + 5, stats.y + 4, "Health", 0.75f, textDim);
        std::snprintf(buf, sizeof(buf), "%.0f/%.0f", st.health, st.maxHealth);
        g.ProgressBar({stats.x + 5, stats.y + 12, rw - 10, 9}, st.health / std::max(1.0f, st.maxHealth), Rgb(0xFF8095), Rgb(0xE04868), buf);
        g.Text(stats.x + 5, stats.y + 24, "Energy", 0.75f, textDim);
        std::snprintf(buf, sizeof(buf), "%.0f/%.0f", st.energy, st.maxEnergy);
        g.ProgressBar({stats.x + 5, stats.y + 32, rw - 10, 9}, st.energy / std::max(1.0f, st.maxEnergy), Rgb(0xB6EE7A), Rgb(0x6EBE4A), buf);
        g.Image({stats.x + 5, stats.y + 43, 12, 12}, UiSpriteImage(UiSprite::Coin));
        std::snprintf(buf, sizeof(buf), "%d", st.coins);
        g.Text(stats.x + 20, stats.y + 45, buf, 1.0f, Rgb(0x9A6A10));
        std::snprintf(buf, sizeof(buf), "%s %d", SeasonName(ctx.calendar->season), ctx.calendar->day);
        g.Text(stats.Right() - 5, stats.y + 46, buf, 0.75f, UiColor::Shade(SeasonColor(static_cast<int>(ctx.calendar->season)), 0.7f), 2);

        // Equipped (selected hotbar) item.
        UiRect eq{rx, y0 + 60.0f, rw, 37.0f};
        g.Card(eq);
        const ItemStack& cur = inv.Selected();
        if (cur.Empty())
            g.TextIn(eq, "Empty hand", 0.75f, textDim, 1);
        else
        {
            const ItemDef& d = Items::Get(cur.id);
            g.Item(eq.x + 4, eq.y + 4, 20, cur.id, 0);
            g.Text(eq.x + 28, eq.y + 4, d.name.substr(0, static_cast<size_t>((rw - 32) / 6)), 0.75f, d.rarity > 0 ? UiColor::Shade(RarityColor(d.rarity), 0.8f) : text);
            std::string info = ItemCategoryName(d.category);
            if (d.tool != ToolType::None)
            {
                std::snprintf(buf, sizeof(buf), "Tier %d", d.toolTier);
                info = buf;
            }
            g.Text(eq.x + 28, eq.y + 14, info, 0.75f, textDim);
            if (d.damage > 0.0f)
            {
                std::snprintf(buf, sizeof(buf), "Damage %.0f", d.damage);
                g.Text(eq.x + 28, eq.y + 23, buf, 0.75f, Rgb(0xC0505E));
            }
            else if (d.sellPrice > 0)
            {
                std::snprintf(buf, sizeof(buf), "Worth %d", d.sellPrice);
                g.Text(eq.x + 28, eq.y + 23, buf, 0.75f, Rgb(0x9A6A10));
            }
        }

        // Trash.
        const UiRect tr{rx + rw - slot, hy + slot + 3.0f, slot, slot};
        g.Text(tr.x - 4.0f, tr.y + 7.0f, "Trash", 0.75f, textDim, 2);
        UiSlotOptions to;
        to.tooltip = false;
        g.ItemSlot(tr, m_trash, to);
        g.Rect(tr.Inset(7, 9, 7, 5), 0, 2, Rgb(0xB48F5E, 160), 1); // little bin hint
        if (!m_trash.Empty())
        {
            ctx.Toast("Trashed " + Items::Get(m_trash.id).name, 0xFFB0C8FFu);
            m_trash = ItemStack{};
        }
        return true;
    }

private:
    ItemStack m_trash;
};

// =============================================================================================
// Map
// =============================================================================================
class MapScreen : public WidgetScreen
{
public:
    explicit MapScreen(HudSystem* hud) : m_hud(hud)
    {
        backdrop = 0.6f;
        m_img.width = IMG_W;
        m_img.height = IMG_H;
    }
    const char* Name() const override { return "map"; }
    void OnOpen(GameContext& ctx) override
    {
        const Vec3 p = ctx.player->Position();
        m_cx = p.x, m_cz = p.z;
        m_hud->ScanStructures(ctx, FloorToInt(p.x), FloorToInt(p.z), 640);
    }

protected:
    static constexpr int IMG_W = 480, IMG_H = 270;

    bool Build(GameContext& ctx, UiGui& g, float) override
    {
        using namespace UiTheme;
        if (g.KeyPressed('M')) return false;
        static const int bppTable[] = {1, 2, 3, 4, 6, 8, 12, 16};
        const int nZoom = static_cast<int>(sizeof(bppTable) / sizeof(bppTable[0]));
        const Dimension dim = ctx.dimension;
        const MapCache::Mode mode = MapCache::ModeFor(dim, ctx.region);
        const Vec3 pp = ctx.player->Position();

        const UiRect win = g.Center(std::min(g.Width() - 24.0f, 620.0f), std::min(g.Height() - 20.0f, 380.0f));
        char title[96];
        std::snprintf(title, sizeof(title), "Map - %s", dim == Dimension::Surface ? RegionName(ctx.region) : DimensionName(dim));
        g.Panel(win, title);
        UiRect avail = win.Inset(9, 14, 9, 26);
        float vw = std::min(avail.w, avail.h * 16.0f / 9.0f), vh = vw * 9.0f / 16.0f;
        const UiRect vp{std::floor(avail.CenterX() - vw * 0.5f), std::floor(avail.y), vw, vh};

        // Input: drag to pan, wheel to zoom (around the centre), keys.
        const int bpp = bppTable[m_zoom];
        const bool inVp = g.Hover(vp);
        if (inVp && g.lmbPressed) m_dragging = true;
        if (!g.lmbDown) m_dragging = false;
        if (m_dragging)
        {
            m_cx -= (g.mx - m_lastMx) * static_cast<float>(IMG_W * bpp) / vp.w;
            m_cz += (g.my - m_lastMy) * static_cast<float>(IMG_H * bpp) / vp.h;
        }
        m_lastMx = g.mx, m_lastMy = g.my;
        if (inVp && g.wheel != 0) m_zoom = std::max(0, std::min(nZoom - 1, m_zoom - g.wheel));
        const float pan = 6.0f * static_cast<float>(bpp) * 60.0f * g.dt;
        if (g.KeyDown('A') || g.KeyDown(0x25)) m_cx -= pan;
        if (g.KeyDown('D') || g.KeyDown(0x27)) m_cx += pan;
        if (g.KeyDown('W') || g.KeyDown(0x26)) m_cz += pan;
        if (g.KeyDown('S') || g.KeyDown(0x28)) m_cz -= pan;

        // Compose the image when the view or the explored data changed.
        const int b = bppTable[m_zoom];
        const int snapX = FloorDiv(FloorToInt(m_cx), b) * b, snapZ = FloorDiv(FloorToInt(m_cz), b) * b;
        const int ox = snapX - IMG_W / 2 * b, oz = snapZ + IMG_H / 2 * b;
        const int dimI = static_cast<int>(dim), modeI = static_cast<int>(mode);
        if (ox != m_ox || oz != m_oz || b != m_bpp || m_hud->Map().Revision() != m_rev || dimI != m_dim || modeI != m_mode)
        {
            m_ox = ox, m_oz = oz, m_bpp = b, m_rev = m_hud->Map().Revision(), m_dim = dimI, m_mode = modeI;
            m_hud->Map().Compose(m_img, dim, mode, ox, oz, b, Rgb(0x3B2D1E));
        }
        g.Rect(vp.Inset(-2), woodDark, 3);
        g.Image(vp, &m_img);

        auto toScreenX = [&](float x) { return vp.x + (x - static_cast<float>(ox)) / static_cast<float>(IMG_W * b) * vp.w; };
        auto toScreenY = [&](float z) { return vp.y + (static_cast<float>(oz) - z) / static_cast<float>(IMG_H * b) * vp.h; };

        // Light grid every 64 blocks when zoomed in (helps judging distances).
        g.Clip(vp);
        // Landmarks.
        bool tipSet = false;
        for (const KnownLandmark& k : m_hud->Landmarks())
        {
            if (k.dim != dimI) continue;
            if (!ctx.collections->landmarks.count(k.id) && k.type != StructureType::PlayerHome) continue;
            const float sx = toScreenX(static_cast<float>(k.x) + 0.5f), sy = toScreenY(static_cast<float>(k.z) + 0.5f);
            if (sx < vp.x - 8 || sy < vp.y - 8 || sx > vp.Right() + 8 || sy > vp.Bottom() + 8) continue;
            const UiRect ir{sx - 7.0f, sy - 7.0f, 14.0f, 14.0f};
            const bool hov = g.Hover(ir) && inVp;
            g.Shadow(ir, 7, 3, UiColor::Rgb(0x000000, 90), 1);
            g.Image(hov ? ir.Inset(-1) : ir, UiSpriteImage(UiMarkerFor(k.type)));
            if (hov && !tipSet)
            {
                UiTooltip tip;
                tip.title = k.name.empty() ? StructureTypeName(k.type) : k.name;
                tip.Add(StructureTypeName(k.type), Rgb(0xB9C8E8));
                char c[48];
                std::snprintf(c, sizeof(c), "%d, %d", k.x, k.z);
                tip.Add(c, Rgb(0xE8D5B0));
                g.SetTooltip(tip);
                tipSet = true;
            }
        }
        // Player.
        const float px = toScreenX(pp.x), py = toScreenY(pp.z);
        if (px > vp.x - 8 && py > vp.y - 8 && px < vp.Right() + 8 && py < vp.Bottom() + 8)
        {
            g.Shadow({px - 5.0f, py - 5.0f, 10.0f, 10.0f}, 5, 3, UiColor::Rgb(0x000000, 120), 1);
            g.Image({px - 7.0f, py - 7.0f, 14.0f, 14.0f}, UiSpriteImage(UiSprite::Arrow), 0xFFFFFFFFu, ctx.player->Yaw());
        }
        g.Unclip();

        // Footer: coordinates under the cursor, zoom, buttons.
        const float fy = vp.Bottom() + 5.0f;
        char buf[96];
        if (inVp)
        {
            const float wx = static_cast<float>(ox) + (g.mx - vp.x) / vp.w * static_cast<float>(IMG_W * b);
            const float wz = static_cast<float>(oz) - (g.my - vp.y) / vp.h * static_cast<float>(IMG_H * b);
            std::snprintf(buf, sizeof(buf), "X %d  Z %d", FloorToInt(wx), FloorToInt(wz));
        }
        else
            std::snprintf(buf, sizeof(buf), "Drag to pan, wheel to zoom");
        g.Text(vp.x, fy + 3.0f, buf, 0.75f, textDim);
        std::snprintf(buf, sizeof(buf), "1:%d", b);
        g.Text(vp.x + 176.0f, fy + 3.0f, buf, 0.75f, textDim);
        const float bx = vp.Right();
        if (g.Button({bx - 56.0f, fy, 56.0f, 15.0f}, "Centre", UiButtonStyle::Primary)) m_cx = pp.x, m_cz = pp.z;
        if (g.Button({bx - 76.0f, fy, 16.0f, 15.0f}, "+", UiButtonStyle::Wood)) m_zoom = std::max(0, m_zoom - 1);
        if (g.Button({bx - 96.0f, fy, 16.0f, 15.0f}, "-", UiButtonStyle::Wood)) m_zoom = std::min(nZoom - 1, m_zoom + 1);
        return true;
    }

private:
    HudSystem* m_hud;
    UiImage m_img;
    float m_cx = 0, m_cz = 0, m_lastMx = 0, m_lastMy = 0;
    int m_zoom = 1;
    bool m_dragging = false;
    int m_ox = 1 << 30, m_oz = 1 << 30, m_bpp = 0, m_dim = -1, m_mode = -1;
    uint32_t m_rev = 0xFFFFFFFFu;
};

// =============================================================================================
// Quest log
// =============================================================================================
class QuestScreen : public WidgetScreen
{
public:
    const char* Name() const override { return "quests"; }

protected:
    bool Build(GameContext& ctx, UiGui& g, float) override
    {
        using namespace UiTheme;
        if (g.KeyPressed('J')) return false;
        const UiRect win = g.Center(346.0f, 212.0f);
        g.Panel(win, "Quest Log");

        m_quests.clear();
        const IQuestLog* log = dynamic_cast<const IQuestLog*>(ctx.FindSystem("QuestSystem"));
        if (log) log->GetQuests(m_quests);
        UiRect body = win.Inset(12, 18, 12, 12);
        if (m_quests.empty())
        {
            g.Card(body);
            g.TextIn(body, log ? "No quests yet - talk to the villagers!" : "No quests yet", 1.0f, textDim, 1);
            return true;
        }
        UiRect tabs = body.SliceTop(16.0f);
        body.SliceTop(4.0f);
        m_tab = g.Tabs({tabs.x, tabs.y, 160.0f, tabs.h}, {"Active", "Completed"}, m_tab);

        m_view.clear();
        for (size_t i = 0; i < m_quests.size(); ++i)
            if (m_quests[i].done == (m_tab == 1)) m_view.push_back(i);
        UiRect left = body.SliceLeft(116.0f);
        body.SliceLeft(6.0f);
        g.Card(left);
        if (m_view.empty())
            g.TextIn(left, m_tab == 0 ? "Nothing active" : "Nothing done yet", 0.75f, textDim, 1);
        const int clicked = g.ScrollList(m_scroll, left.Inset(2), static_cast<int>(m_view.size()), 20.0f,
                                         [&](int i, const UiRect& r, bool hov) {
                                             const QuestView& q = m_quests[m_view[static_cast<size_t>(i)]];
                                             const bool sel = i == m_selected;
                                             if (sel) g.Rect(r.Inset(1), Rgb(0xFFE9A8), 3, gold, 1);
                                             else if (hov) g.Rect(r.Inset(1), Rgb(0xFFFFFF, 90), 3);
                                             if (q.done) g.Image({r.x + 3, r.y + 3, 14, 14}, UiSpriteImage(UiSprite::Check));
                                             g.Text(r.x + (q.done ? 20.0f : 6.0f), r.y + 6.0f, q.title.substr(0, q.done ? 11 : 13), 0.75f, text);
                                         });
        if (clicked >= 0) m_selected = clicked, PostUiSound("ui.click", 0.6f);
        m_selected = std::min(m_selected, static_cast<int>(m_view.size()) - 1);

        g.Card(body);
        if (m_selected >= 0)
        {
            const QuestView& q = m_quests[m_view[static_cast<size_t>(m_selected)]];
            UiRect in = body.Inset(7);
            g.Text(in.x, in.y, q.title, 1.0f, text);
            float y = in.y + 13.0f;
            if (!q.giver.empty())
            {
                g.Text(in.x, y, "From: " + q.giver, 0.75f, textDim);
                y += 10.0f;
            }
            y += 3.0f;
            y += g.Paragraph({in.x, y, in.w, 100.0f}, q.description, 0.75f, text) + 5.0f;
            if (!q.progress.empty())
            {
                g.Rect({in.x, y, in.w, 1.0f}, Rgb(0xC9A774, 180));
                y += 5.0f;
                y += g.Paragraph({in.x, y, in.w, 60.0f}, q.progress, 0.75f, Rgb(0x4C8A44)) + 3.0f;
            }
            if (!q.reward.empty()) g.Text(in.x, in.Bottom() - 8.0f, "Reward: " + q.reward, 0.75f, Rgb(0x9A6A10));
        }
        return true;
    }

private:
    std::vector<QuestView> m_quests;
    std::vector<size_t> m_view;
    UiScroll m_scroll;
    int m_tab = 0, m_selected = 0;
};

// =============================================================================================
// Collections
// =============================================================================================
class CollectionsScreen : public WidgetScreen
{
public:
    explicit CollectionsScreen(HudSystem* hud) : m_hud(hud) {}
    const char* Name() const override { return "collections"; }
    void OnOpen(GameContext&) override
    {
        m_tab = std::max(0, std::min(4, m_hud->debugTab));
        const ItemCategory cats[3] = {ItemCategory::Fish, ItemCategory::Bug, ItemCategory::Relic};
        for (int t = 0; t < 3; ++t)
        {
            m_items[t].clear();
            for (int id = 1; id < Items::Count(); ++id)
                if (Items::Get(static_cast<ItemId>(id)).category == cats[t]) m_items[t].push_back(static_cast<ItemId>(id));
        }
    }

protected:
    bool Build(GameContext& ctx, UiGui& g, float) override
    {
        using namespace UiTheme;
        if (g.KeyPressed('C')) return false;
        const Collections& col = *ctx.collections;
        const UiRect win = g.Center(346.0f, 226.0f);
        g.Panel(win, "Collections");
        UiRect body = win.Inset(12, 18, 12, 12);
        const int newTab = g.Tabs(body.SliceTop(16.0f), {"Fish", "Bugs", "Relics", "Recipes", "Landmarks"}, m_tab);
        if (newTab != m_tab) m_tab = newTab, m_scroll = UiScroll{};
        body.SliceTop(4.0f);

        // Gather the entries of this tab.
        struct Row
        {
            std::string name, sub;
            ItemId item = ITEM_NONE;
            bool known = true, donated = false;
            UiSprite marker = UiSprite::Count;
        };
        std::vector<Row> rows;
        if (m_tab < 3)
        {
            for (ItemId id : m_items[m_tab])
            {
                const ItemDef& d = Items::Get(id);
                rows.push_back({d.name, "", id, col.IsDiscovered(d.key), col.donated.count(d.key) != 0, UiSprite::Count});
            }
        }
        else if (m_tab == 3)
        {
            for (const std::string& k : col.discovered)
                if (k.rfind("recipe.", 0) == 0)
                {
                    const std::string rest = k.substr(7);
                    const ItemId id = Items::Find(rest);
                    std::string name = id != ITEM_NONE ? Items::Get(id).name : rest;
                    if (id == ITEM_NONE)
                    {
                        for (char& c : name)
                            if (c == '_' || c == '.') c = ' ';
                        if (!name.empty()) name[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])));
                    }
                    rows.push_back({name, "", id, true, false, UiSprite::Count});
                }
        }
        else
        {
            for (const KnownLandmark& k : m_hud->Landmarks())
                if (col.landmarks.count(k.id))
                    rows.push_back({k.name, std::string(StructureTypeName(k.type)) + "  (" + DimensionName(static_cast<Dimension>(k.dim)) + ")",
                                    ITEM_NONE, true, false, UiMarkerFor(k.type)});
        }

        // Header: progress.
        int known = 0, donated = 0;
        for (const Row& r : rows) known += r.known ? 1 : 0, donated += r.donated ? 1 : 0;
        UiRect head = body.SliceTop(16.0f);
        char buf[96];
        if (m_tab < 3)
            std::snprintf(buf, sizeof(buf), "Discovered %d / %d    Donated %d", known, static_cast<int>(rows.size()), donated);
        else
            std::snprintf(buf, sizeof(buf), m_tab == 3 ? "%d recipes learned" : "%d places discovered", known);
        g.Text(head.x, head.y + 1.0f, buf, 0.75f, textDim);
        if (m_tab < 3 && !rows.empty())
            g.ProgressBar({head.Right() - 110.0f, head.y + 1.0f, 110.0f, 9.0f}, static_cast<float>(known) / static_cast<float>(rows.size()),
                          Rgb(0xFFD66B), Rgb(0xE8A93C));
        body.SliceTop(2.0f);
        g.Card(body);
        const UiRect list = body.Inset(3);
        if (rows.empty())
        {
            g.TextIn(list, m_tab == 0 ? "No fish registered yet" : (m_tab == 1 ? "No bugs registered yet" : (m_tab == 2 ? "No relics registered yet" : (m_tab == 3 ? "No recipes learned yet" : "No places discovered yet"))),
                     1.0f, textDim, 1);
            return true;
        }

        if (m_tab < 3)
        {
            // Icon grid, silhouettes for undiscovered entries.
            const float cell = 28.0f, step = 30.0f;
            const int cols = std::max(1, static_cast<int>((list.w - 9.0f) / step));
            const int nRows = (static_cast<int>(rows.size()) + cols - 1) / cols;
            g.ScrollList(m_scroll, list, nRows, step, [&](int row, const UiRect& r, bool hov) {
                for (int k = 0; k < cols; ++k)
                {
                    const size_t idx = static_cast<size_t>(row * cols + k);
                    if (idx >= rows.size()) break;
                    const Row& e = rows[idx];
                    const UiRect c{r.x + 2.0f + static_cast<float>(k) * step, r.y + 1.0f, cell, cell};
                    const bool h = hov && c.Contains(g.mx, g.my);
                    g.SlotBox(c, h, false, e.known ? Items::Get(e.item).rarity : -1);
                    g.Item(c.x + 3, c.y + 3, cell - 6, e.item, 0, e.known ? 0xFFFFFFFFu : Rgb(0x3A3040));
                    if (e.donated) g.Image({c.Right() - 10.0f, c.y + 0.5f, 10.0f, 10.0f}, UiSpriteImage(UiSprite::Check));
                    if (h)
                    {
                        UiTooltip tip;
                        if (e.known)
                        {
                            tip = UiGui::ItemTooltip(e.item);
                            tip.Add(e.donated ? "Donated to the museum" : "Not donated yet", e.donated ? Rgb(0x8FD08A) : Rgb(0xE8A88A));
                        }
                        else
                        {
                            tip.title = "???";
                            tip.titleColor = Rgb(0xB8A586);
                            tip.Add("Not discovered yet");
                        }
                        g.SetTooltip(tip);
                    }
                }
            });
        }
        else
        {
            g.ScrollList(m_scroll, list, static_cast<int>(rows.size()), 20.0f, [&](int i, const UiRect& r, bool hov) {
                const Row& e = rows[static_cast<size_t>(i)];
                if (hov) g.Rect(r.Inset(1), Rgb(0xFFFFFF, 80), 3);
                if (e.marker != UiSprite::Count) g.Image({r.x + 3, r.y + 3, 14, 14}, UiSpriteImage(e.marker));
                else if (e.item != ITEM_NONE) g.Item(r.x + 2, r.y + 2, 16, e.item, 0);
                g.Text(r.x + 22.0f, r.y + (e.sub.empty() ? 6.0f : 2.0f), e.name, 1.0f, text);
                if (!e.sub.empty()) g.Text(r.x + 22.0f, r.y + 11.0f, e.sub, 0.75f, textDim);
            });
        }
        return true;
    }

private:
    HudSystem* m_hud;
    std::vector<ItemId> m_items[3];
    UiScroll m_scroll;
    int m_tab = 0;
};

// =============================================================================================
// Pause menu
// =============================================================================================
class PauseScreen : public WidgetScreen
{
public:
    explicit PauseScreen(HudSystem* hud) : m_hud(hud) {}
    const char* Name() const override { return "pause"; }
    bool PausesGame() const override { return true; }
    void OnOpen(GameContext& ctx) override
    {
        m_settings = m_hud->debugTab == 1;
        m_renderDistance = static_cast<float>(ctx.world->RenderDistance());
    }
    void OnClose(GameContext& ctx) override
    {
        WidgetScreen::OnClose(ctx);
        m_hud->SaveSettings();
    }

protected:
    bool Build(GameContext& ctx, UiGui& g, float) override
    {
        using namespace UiTheme;
        const float w = m_settings ? 230.0f : 150.0f;
        const float h = m_settings ? 224.0f : 160.0f;
        const UiRect win = g.Center(w, h);
        g.Panel(win, m_settings ? "Settings" : "Paused");
        char buf[64];
        if (!m_settings)
        {
            const float bw = 110.0f, bx = win.CenterX() - bw * 0.5f;
            float y = win.y + 20.0f;
            auto next = [&]() { UiRect r{bx, y, bw, 19.0f}; y += 23.0f; return r; };
            if (g.Button(next(), "Resume", UiButtonStyle::Primary)) return false;
            if (g.Button(next(), "Save game")) ctx.game->Save("quicksave");
            if (g.Button(next(), "Load game"))
            {
                ctx.ui->Close();
                ctx.game->Load("quicksave");
                return false;
            }
            if (g.Button(next(), "Settings", UiButtonStyle::Wood)) m_settings = true;
            if (g.Button(next(), "Quit", UiButtonStyle::Danger))
                OpenConfirm(ctx, "Quit game?", "Quit to the desktop? Unsaved progress will be lost.",
                            [&ctx](bool yes) {
                                if (yes && ctx.game) ctx.game->RequestQuit();
                            },
                            "Quit", "Stay");
            g.Text(win.CenterX(), win.Bottom() - 14.0f, "F9 quick save  F10 quick load", 0.5f, textDim, 1);
            return true;
        }

        // ---- settings: label + value on one line, the slider under it ----
        HudSettings& s = m_hud->settings;
        const float lx = win.x + 14.0f, sw = win.w - 28.0f;
        float y = win.y + 22.0f;
        g.Text(lx, y, "Volume", 1.0f, text);
        if (g.Slider({lx, y + 11.0f, sw, 12.0f}, s.volume, 0.0f, 1.0f)) m_hud->ApplySettings(ctx);
        std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(s.volume * 100.0f + 0.5f));
        g.Text(win.Right() - 14.0f, y + 1.0f, buf, 0.75f, textDim, 2);
        y += 32.0f;
        g.Text(lx, y, "Music", 1.0f, text);
        if (g.Slider({lx, y + 11.0f, sw, 12.0f}, s.music, 0.0f, 1.0f)) m_hud->ApplySettings(ctx);
        std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(s.music * 100.0f + 0.5f));
        g.Text(win.Right() - 14.0f, y + 1.0f, buf, 0.75f, textDim, 2);
        y += 32.0f;
        g.Text(lx, y, "Effects", 1.0f, text);
        if (g.Slider({lx, y + 11.0f, sw, 12.0f}, s.sfx, 0.0f, 1.0f)) m_hud->ApplySettings(ctx);
        std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(s.sfx * 100.0f + 0.5f));
        g.Text(win.Right() - 14.0f, y + 1.0f, buf, 0.75f, textDim, 2);
        y += 32.0f;
        g.Text(lx, y, "View distance", 1.0f, text);
        g.Slider({lx, y + 11.0f, sw, 12.0f}, m_renderDistance, 4.0f, 24.0f);
        std::snprintf(buf, sizeof(buf), "%d chunks", static_cast<int>(m_renderDistance + 0.5f));
        g.Text(win.Right() - 14.0f, y + 1.0f, buf, 0.75f, textDim, 2);
        if (g.lmbReleased && static_cast<int>(m_renderDistance + 0.5f) != ctx.world->RenderDistance())
            ctx.world->SetRenderDistance(static_cast<int>(m_renderDistance + 0.5f));
        y += 32.0f;
        g.Text(lx, y, "HUD scale", 1.0f, text);
        float shown = m_scaleDrag ? m_scaleValue : s.hudScale;
        if (g.Slider({lx, y + 11.0f, sw, 12.0f}, shown, 0.75f, 1.5f))
        {
            m_scaleDrag = true;
            m_scaleValue = shown;
        }
        std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(shown * 100.0f + 0.5f));
        g.Text(win.Right() - 14.0f, y + 1.0f, buf, 0.75f, textDim, 2);
        if (m_scaleDrag && g.lmbReleased) // apply on release: the layout changes under the cursor otherwise
        {
            s.hudScale = std::floor(m_scaleValue * 8.0f + 0.5f) / 8.0f;
            m_hud->ApplySettings(ctx);
            m_scaleDrag = false;
        }
        if (g.Button({win.CenterX() - 40.0f, win.Bottom() - 28.0f, 80.0f, 18.0f}, "Back", UiButtonStyle::Primary))
        {
            m_settings = false;
            m_hud->SaveSettings();
        }
        return true;
    }

private:
    HudSystem* m_hud;
    bool m_settings = false;
    float m_renderDistance = 12.0f;
    bool m_scaleDrag = false;
    float m_scaleValue = 1.0f;
};
} // namespace

void RegisterGameScreens(GameContext& ctx, HudSystem* hud)
{
    UiManager& ui = *ctx.ui;
    ui.RegisterScreen("inventory", [] { return std::make_unique<InventoryScreen>(); });
    ui.RegisterScreen("map", [hud] { return std::make_unique<MapScreen>(hud); });
    ui.RegisterScreen("quests", [] { return std::make_unique<QuestScreen>(); });
    ui.RegisterScreen("collections", [hud] { return std::make_unique<CollectionsScreen>(hud); });
    ui.RegisterScreen("pause", [hud] { return std::make_unique<PauseScreen>(hud); });
}
