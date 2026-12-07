// Gear / forge screen of the CombatSystem (see GearScreen.h).
#include "game/combat/GearScreen.h"

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#include "audio/SoundCue.h"
#include "game/GameState.h"
#include "game/GameSystem.h"
#include "game/combat/CombatSystem.h"
#include "game/cozy/CraftingSystem.h"
#include "game/cozy/Recipes.h"
#include "ui/Widgets.h"

using namespace Combat;

namespace
{
constexpr int FORGE_FEE = 25;
constexpr float WIN_W = 540.0f, WIN_H = 312.0f;
constexpr int VK_G = 'G';

int Pct(float f) { return static_cast<int>(f * 100.0f + 0.5f); }

// One-line summary of what a piece of gear does.
std::string GearLine(ItemId id)
{
    const GearInfo g = GetGear(id);
    char buf[96];
    if (g.slot == GearSlot::Outfit)
        std::snprintf(buf, sizeof(buf), "Outfit - blocks %d%% of damage", Pct(g.defense));
    else if (g.slot == GearSlot::Charm)
        std::snprintf(buf, sizeof(buf), "Charm - %s", CharmEffectText(g.effect));
    else
        buf[0] = 0;
    return buf;
}

bool IsGearKey(const std::string& key) { return key.rfind("armor.", 0) == 0 || key.rfind("charm.", 0) == 0; }

class GearScreen final : public WidgetScreen
{
public:
    GearScreen(CombatSystem& sys, bool forge, std::string smith) : m_sys(sys), m_forge(forge), m_smith(std::move(smith))
    {
        m_bag.reserve(16);
        m_recipes.reserve(24);
        m_title = m_forge ? (m_smith.empty() ? std::string("Forge") : m_smith + "'s Forge") : std::string("Adventure Gear");
        m_tab = m_forge ? 1 : 0;
    }
    const char* Name() const override { return "combat.gear"; }
    void OnClose(GameContext& ctx) override
    {
        m_sys.NoteGearClosed();
        WidgetScreen::OnClose(ctx);
    }

protected:
    bool Build(GameContext& ctx, UiGui& g, float dt) override
    {
        m_msgTimer = std::max(0.0f, m_msgTimer - dt);
        if (g.KeyPressed(VK_G)) return false;

        const UiRect win = g.Center(WIN_W, WIN_H);
        g.Panel(win, m_title.c_str());
        UiRect body = win.Inset(14.0f, 24.0f, 14.0f, 12.0f);
        if (m_forge)
        {
            const UiRect tabs = body.SliceTop(20.0f);
            m_tab = g.Tabs(UiRect{tabs.x, tabs.y, 180.0f, 18.0f}, m_tabLabels, m_tab);
            body.SliceTop(6.0f);
        }
        UiRect foot = body.SliceBottom(22.0f);
        body.SliceBottom(6.0f);

        if (m_tab == 0)
            BuildGear(ctx, g, body);
        else
            BuildForge(ctx, g, body);

        // ---- footer: coins, message, close ----
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%d coins", ctx.stats ? ctx.stats->coins : 0);
        g.Label(UiRect{foot.x, foot.y + 6.0f, 120.0f, 10.0f}, buf, 1.0f, UiTheme::text);
        if (m_msgTimer > 0.0f)
            g.Label(UiRect{foot.x + 110.0f, foot.y + 7.0f, foot.w - 200.0f, 10.0f}, m_msg, 0.75f,
                    UiColor::Alpha(m_msgColor, std::min(1.0f, m_msgTimer * 2.0f)), 1);
        else
            g.Label(UiRect{foot.x + 110.0f, foot.y + 7.0f, foot.w - 200.0f, 10.0f}, "G / Esc to close", 0.75f,
                    UiTheme::textDim, 1);
        if (g.Button(UiRect{foot.Right() - 76.0f, foot.y + 2.0f, 76.0f, 20.0f}, "Done", UiButtonStyle::Wood)) return false;
        return true;
    }

private:
    void Message(const std::string& s, uint32_t color)
    {
        m_msg = s;
        m_msgColor = color;
        m_msgTimer = 2.5f;
    }

    // A worn-gear slot: shows the item, click takes it off.
    void WornSlot(GameContext& ctx, UiGui& g, const UiRect& r, ItemId id, int slot, const char* emptyLabel)
    {
        const bool hov = g.Hover(r);
        g.SlotBox(r, hov && id != ITEM_NONE, false, id != ITEM_NONE ? Items::Get(id).rarity : -1);
        if (id == ITEM_NONE)
        {
            g.TextIn(r, emptyLabel, 0.75f, UiTheme::textDim);
            return;
        }
        g.Item(r.x + 4.0f, r.y + 4.0f, r.w - 8.0f, id);
        if (!hov) return;
        UiTooltip tip = UiGui::ItemTooltip(id);
        tip.Add(GearLine(id), UiTheme::butter).Add("Click to take off", UiTheme::mint);
        g.SetTooltip(tip);
        if (g.lmbPressed) m_sys.Unequip(ctx, slot);
    }

    void WornRow(GameContext& ctx, UiGui& g, float x, float y, float size, ItemId id, int slot, const char* emptyLabel,
                 const char* what)
    {
        WornSlot(ctx, g, UiRect{x, y, size, size}, id, slot, emptyLabel);
        const float tx = x + size + 8.0f;
        g.Text(tx, y + size * 0.5f - 9.0f, id != ITEM_NONE ? Items::Get(id).name : std::string(what), 1.0f,
               id != ITEM_NONE ? UiTheme::text : UiTheme::textDim);
        if (id != ITEM_NONE)
        {
            const GearInfo gi = GetGear(id);
            char buf[64];
            if (gi.slot == GearSlot::Outfit)
                std::snprintf(buf, sizeof(buf), "-%d%% damage taken", Pct(gi.defense));
            else
                std::snprintf(buf, sizeof(buf), "%s", CharmEffectText(gi.effect));
            g.Text(tx, y + size * 0.5f + 2.0f, buf, 0.75f, UiTheme::textDim);
        }
    }

    void BuildGear(GameContext& ctx, UiGui& g, UiRect area)
    {
        // ---- worn + stats ----
        const UiRect left = area.SliceLeft(236.0f);
        area.SliceLeft(8.0f);
        g.Card(left);
        g.Label(UiRect{left.x + 10.0f, left.y + 8.0f, left.w - 20.0f, 10.0f}, "Wearing", 1.0f, UiTheme::text);
        float y = left.y + 22.0f;
        WornRow(ctx, g, left.x + 10.0f, y, 44.0f, m_sys.Outfit(), 0, "outfit", "No outfit");
        y += 50.0f;
        WornRow(ctx, g, left.x + 14.0f, y, 36.0f, m_sys.Charm(0), 1, "charm", "Empty charm slot");
        y += 40.0f;
        WornRow(ctx, g, left.x + 14.0f, y, 36.0f, m_sys.Charm(1), 2, "charm", "Empty charm slot");
        y += 44.0f;

        const UiRect stats{left.x + 8.0f, y, left.w - 16.0f, left.Bottom() - y - 8.0f};
        g.Rect(stats, UiColor::Rgb(0xFFF6E0, 150), 5.0f, UiTheme::cardLine, 1.0f);
        char buf[64];
        float sy = stats.y + 6.0f;
        auto stat = [&](const char* name, const char* value, uint32_t color) {
            g.Text(stats.x + 8.0f, sy, name, 1.0f, UiTheme::textDim);
            g.Text(stats.Right() - 8.0f, sy, value, 1.0f, color, 2);
            sy += 12.0f;
        };
        std::snprintf(buf, sizeof(buf), "%d%%", Pct(m_sys.PlayerDefense(ctx)));
        stat("Defence", buf, UiTheme::text);
        std::snprintf(buf, sizeof(buf), "%.1f", static_cast<double>(m_sys.PlayerAttackDamage(ctx)));
        stat("Attack (held)", buf, UiTheme::text);
        std::snprintf(buf, sizeof(buf), "%d%%", Pct(m_sys.CritChance()));
        stat("Critical hits", buf, UiTheme::text);

        // ---- gear in the bag ----
        g.Card(area);
        g.Label(UiRect{area.x + 10.0f, area.y + 8.0f, area.w - 20.0f, 10.0f}, "In your bag", 1.0f, UiTheme::text);
        g.Label(UiRect{area.x + 10.0f, area.y + 9.0f, area.w - 20.0f, 10.0f}, "click to wear", 0.75f, UiTheme::textDim, 2);
        m_bag.clear();
        if (ctx.inventory)
            for (int i = 0; i < Inventory::SLOTS; ++i)
            {
                const ItemStack& st = ctx.inventory->Slot(i);
                if (st.Empty() || GetGear(st.id).slot == GearSlot::None) continue;
                if (std::find(m_bag.begin(), m_bag.end(), st.id) == m_bag.end()) m_bag.push_back(st.id);
            }
        const UiRect list{area.x + 6.0f, area.y + 22.0f, area.w - 12.0f, area.h - 28.0f};
        if (m_bag.empty())
        {
            g.Paragraph(list.Inset(8.0f, 10.0f, 8.0f, 0.0f),
                        "No armour or charms yet.\n\nOutfits are forged from ingots at an anvil (or by the blacksmith); "
                        "charms are made at the workbench from what monsters drop.",
                        0.75f, UiTheme::textDim);
            return;
        }
        ItemId equip = ITEM_NONE;
        const int clicked = g.ScrollList(m_bagScroll, list, static_cast<int>(m_bag.size()), 30.0f, [&](int i, UiRect r, bool hov) {
            const ItemId id = m_bag[static_cast<size_t>(i)];
            if (hov)
            {
                g.Rect(r.Inset(1.0f), UiColor::Rgb(0xFFFDF2, 160), 5.0f);
                g.SetTooltip(UiGui::ItemTooltip(id));
            }
            g.SlotBox(UiRect{r.x + 3.0f, r.y + 3.0f, 24.0f, 24.0f}, false, false, Items::Get(id).rarity);
            const int n = ctx.inventory ? ctx.inventory->CountOf(id) : 0;
            g.Item(r.x + 5.0f, r.y + 5.0f, 20.0f, id, n > 1 ? n : 0);
            g.Text(r.x + 34.0f, r.y + 5.0f, Items::Get(id).name, 1.0f, UiTheme::text);
            g.Text(r.x + 34.0f, r.y + 17.0f, GearLine(id), 0.75f, UiTheme::textDim);
        });
        if (clicked >= 0) equip = m_bag[static_cast<size_t>(clicked)];
        if (equip != ITEM_NONE) m_sys.Equip(ctx, equip);
    }

    void BuildForge(GameContext& ctx, UiGui& g, UiRect area)
    {
        m_recipes.clear();
        for (const Recipe& r : Recipes::All())
            if (IsGearKey(r.output) && Recipes::IsValid(r) && Crafting::IsUnlocked(ctx, r)) m_recipes.push_back(&r);

        const UiRect left = area.SliceLeft(236.0f);
        area.SliceLeft(8.0f);
        g.Card(left);
        const UiRect list = left.Inset(4.0f);
        if (m_recipes.empty())
        {
            g.Label(list, "Nothing to forge", 1.0f, UiTheme::textDim, 1);
            return;
        }
        m_sel = std::clamp(m_sel, 0, static_cast<int>(m_recipes.size()) - 1);
        const int clicked = g.ScrollList(m_forgeScroll, list, static_cast<int>(m_recipes.size()), 28.0f, [&](int i, UiRect r, bool hov) {
            const Recipe& rc = *m_recipes[static_cast<size_t>(i)];
            const ItemId out = Items::Find(rc.output);
            const bool can = ctx.inventory && Recipes::MaxCrafts(rc, *ctx.inventory) > 0;
            if (i == m_sel)
                g.Rect(r.Inset(1.0f), UiColor::Rgb(0xFFE7A8, 220), 5.0f, UiTheme::cardLine, 1.0f);
            else if (hov)
                g.Rect(r.Inset(1.0f), UiColor::Rgb(0xFFFDF2, 160), 5.0f);
            g.Item(r.x + 4.0f, r.y + 4.0f, 20.0f, out, 0, can ? 0xFFFFFFFFu : 0x90FFFFFFu);
            g.Text(r.x + 30.0f, r.y + 6.0f, Items::Get(out).name, 1.0f, can ? UiTheme::text : UiTheme::textDim);
            g.Text(r.x + 30.0f, r.y + 17.0f, can ? "ready to forge" : "needs materials", 0.75f,
                   can ? UiColor::Rgb(0x4E9A46) : UiTheme::textDim);
        });
        if (clicked >= 0) m_sel = clicked;

        // ---- detail ----
        g.Card(area);
        const Recipe& rc = *m_recipes[static_cast<size_t>(m_sel)];
        const ItemId out = Items::Find(rc.output);
        const ItemDef& od = Items::Get(out);
        const UiRect icon{area.x + 10.0f, area.y + 10.0f, 44.0f, 44.0f};
        g.SlotBox(icon, false, false, od.rarity);
        g.Item(icon.x + 4.0f, icon.y + 4.0f, 36.0f, out);
        if (g.Hover(icon)) g.SetTooltip(UiGui::ItemTooltip(out));
        g.Text(icon.Right() + 8.0f, icon.y + 6.0f, od.name, 1.0f, UiTheme::text);
        g.Text(icon.Right() + 8.0f, icon.y + 20.0f, GearLine(out), 0.75f, UiTheme::textDim);
        float y = icon.Bottom() + 6.0f;
        y += g.Paragraph(UiRect{area.x + 10.0f, y, area.w - 20.0f, 30.0f}, od.description, 0.75f, UiTheme::textDim) + 6.0f;

        g.Text(area.x + 10.0f, y, "Materials", 1.0f, UiTheme::text);
        y += 12.0f;
        for (const RecipeInput& in : rc.inputs)
        {
            const ItemId id = Items::Find(in.itemKey);
            const int have = ctx.inventory ? ctx.inventory->CountOf(id) : 0;
            g.Item(area.x + 12.0f, y, 16.0f, id);
            g.Text(area.x + 32.0f, y + 4.0f, Items::Get(id).name, 0.75f, UiTheme::text);
            char buf[32];
            std::snprintf(buf, sizeof(buf), "%d / %d", have, in.count);
            g.Text(area.Right() - 12.0f, y + 4.0f, buf, 0.75f, have >= in.count ? UiColor::Rgb(0x4E9A46) : UiTheme::bad, 2);
            y += 18.0f;
        }
        const int coins = ctx.stats ? ctx.stats->coins : 0;
        char fee[48];
        std::snprintf(fee, sizeof(fee), "Smithing fee: %d coins", FORGE_FEE);
        g.Text(area.x + 10.0f, y + 4.0f, fee, 0.75f, coins >= FORGE_FEE ? UiTheme::textDim : UiTheme::bad);

        const bool hasMats = ctx.inventory && Recipes::MaxCrafts(rc, *ctx.inventory) > 0;
        const bool can = hasMats && coins >= FORGE_FEE && ctx.stats;
        const UiRect btn{area.Right() - 96.0f, area.Bottom() - 28.0f, 86.0f, 20.0f};
        if (g.Button(btn, "Forge", UiButtonStyle::Primary, can) && can)
        {
            if (Crafting::Craft(ctx, rc, 1) > 0)
            {
                ctx.stats->coins -= FORGE_FEE;
                PostUiSound("item.equip", 0.8f);
                Message("Forged " + od.name + "!", UiColor::Rgb(0x4E9A46));
            }
        }
        else if (!hasMats && g.Hover(btn))
        {
            UiTooltip tip;
            tip.title = "Missing materials";
            g.SetTooltip(tip);
        }
    }

    CombatSystem& m_sys;
    bool m_forge = false;
    std::string m_smith, m_title;
    int m_tab = 0, m_sel = 0;
    const std::vector<std::string> m_tabLabels{"Gear", "Forge"};
    std::vector<ItemId> m_bag;
    std::vector<const Recipe*> m_recipes;
    UiScroll m_bagScroll, m_forgeScroll;
    std::string m_msg;
    uint32_t m_msgColor = UiTheme::text;
    float m_msgTimer = 0.0f;
};
} // namespace

std::unique_ptr<Screen> MakeGearScreen(CombatSystem& sys, bool forge, const std::string& smith)
{
    return std::make_unique<GearScreen>(sys, forge, smith);
}
