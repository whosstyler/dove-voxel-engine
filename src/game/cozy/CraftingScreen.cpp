// Crafting / cooking / smelting screen and the chest screen. Drawn directly into the UiDrawList; every colour and
// metric lives at the top of the file so the look can be changed in one place.
#include "game/cozy/CraftingScreen.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "audio/SoundCue.h"
#include "game/GameSystem.h"
#include "game/Player.h"
#include "game/cozy/CraftingSystem.h"
#include "render/RenderBox.h"
#include "ui/UiDraw.h"

namespace
{
// ---- style ----
constexpr uint32_t C_DIM = RGBA8(10, 8, 12, 150);
constexpr uint32_t C_PANEL = RGBA8(52, 38, 30, 248);
constexpr uint32_t C_PANEL_TOP = RGBA8(64, 48, 36, 248);
constexpr uint32_t C_BORDER = RGBA8(168, 126, 80);
constexpr uint32_t C_HEADER = RGBA8(122, 88, 54);
constexpr uint32_t C_HEADER_LOW = RGBA8(96, 68, 42);
constexpr uint32_t C_ROW = RGBA8(72, 54, 42, 255);
constexpr uint32_t C_ROW_HOVER = RGBA8(92, 70, 52, 255);
constexpr uint32_t C_ROW_SELECTED = RGBA8(120, 90, 54, 255);
constexpr uint32_t C_SLOT = RGBA8(40, 30, 26, 255);
constexpr uint32_t C_SLOT_BORDER = RGBA8(98, 74, 52, 255);
constexpr uint32_t C_TEXT = RGBA8(246, 234, 208);
constexpr uint32_t C_TEXT_DIM = RGBA8(186, 166, 136);
constexpr uint32_t C_GOOD = RGBA8(156, 228, 128);
constexpr uint32_t C_BAD = RGBA8(246, 132, 108);
constexpr uint32_t C_ACCENT = RGBA8(255, 216, 120);
constexpr uint32_t C_BUTTON = RGBA8(98, 160, 96);
constexpr uint32_t C_BUTTON_HOVER = RGBA8(122, 190, 116);
constexpr uint32_t C_BUTTON_OFF = RGBA8(86, 74, 66);
constexpr int VK_UP_ = 0x26, VK_DOWN_ = 0x28, VK_RETURN_ = 0x0D, VK_SPACE_ = 0x20, VK_SHIFT_ = 0x10;

struct Rc
{
    float x = 0, y = 0, w = 0, h = 0;
    bool Hit(float px, float py) const { return px >= x && py >= y && px < x + w && py < y + h; }
};

std::string Wrap(const std::string& s, size_t maxChars)
{
    std::string out, line;
    size_t i = 0;
    while (i < s.size())
    {
        size_t j = s.find(' ', i);
        if (j == std::string::npos) j = s.size();
        const std::string word = s.substr(i, j - i);
        if (!line.empty() && line.size() + 1 + word.size() > maxChars)
        {
            out += line + "\n";
            line.clear();
        }
        line += (line.empty() ? "" : " ") + word;
        i = j + 1;
    }
    return out + line;
}

void DrawPanel(UiDrawList& ui, const Rc& r, float k)
{
    ui.Rect(r.x - 3.0f * k, r.y - 3.0f * k, r.w + 6.0f * k, r.h + 6.0f * k, 0x60000000u, 18.0f * k);
    ui.Rect(r.x, r.y, r.w, r.h, C_PANEL_TOP, 14.0f * k, C_BORDER, 3.0f * k, C_PANEL);
}

// ============================================================================================ crafting screen
class CraftingScreen final : public Screen
{
public:
    explicit CraftingScreen(std::string station) : m_station(std::move(station)) {}
    const char* Name() const override { return "crafting"; }
    void OnOpen(GameContext& ctx) override
    {
        Rebuild(ctx);
        if (!m_list.empty()) m_selected = m_list[0]->key;
    }

    bool Update(GameContext& ctx, const InputState& in, float dt) override
    {
        m_time += dt;
        m_msgTimer = std::max(0.0f, m_msgTimer - dt);
        Rebuild(ctx);
        const Layout L = Compute(ctx.screenW, ctx.screenH);
        const float mx = in.mouseX, my = in.mouseY;

        if (in.keyPressed['R']) return false;
        if (L.list.Hit(mx, my) && in.wheelSteps != 0) m_scroll -= static_cast<float>(in.wheelSteps) * L.rowH * 1.5f;
        const float total = static_cast<float>(m_list.size()) * L.rowH;
        m_scroll = std::max(0.0f, std::min(m_scroll, std::max(0.0f, total - L.list.h)));

        int sel = SelectedIndex();
        if (in.keyPressed[VK_DOWN_] && sel + 1 < static_cast<int>(m_list.size())) sel = Select(ctx, sel + 1, L);
        if (in.keyPressed[VK_UP_] && sel > 0) sel = Select(ctx, sel - 1, L);

        if (in.mousePressed[0])
        {
            if (L.list.Hit(mx, my))
            {
                const int idx = static_cast<int>((my - L.list.y + m_scroll) / L.rowH);
                if (idx >= 0 && idx < static_cast<int>(m_list.size()))
                {
                    m_selected = m_list[static_cast<size_t>(idx)]->key;
                    PostUiSound("ui.click", 0.5f);
                }
            }
            else if (L.btnCraft.Hit(mx, my))
                CraftSelected(ctx, 1);
            else if (L.btnMax.Hit(mx, my))
                CraftSelected(ctx, 10);
        }
        if (in.keyPressed[VK_RETURN_] || in.keyPressed[VK_SPACE_]) CraftSelected(ctx, 1);
        return true;
    }

    void Draw(const GameContext& ctx, UiDrawList& ui, int width, int height) override
    {
        const Layout L = Compute(width, height);
        const InputState* in = ctx.input;
        const float mx = in ? in->mouseX : -1.0f, my = in ? in->mouseY : -1.0f;
        const float k = L.k;

        ui.Rect(0, 0, static_cast<float>(width), static_cast<float>(height), C_DIM);
        DrawPanel(ui, L.panel, k);
        // Header band.
        ui.Rect(L.panel.x + 3.0f * k, L.panel.y + 3.0f * k, L.panel.w - 6.0f * k, L.header - 3.0f * k, C_HEADER, 11.0f * k, 0, 0, C_HEADER_LOW);
        ui.Text(L.panel.x + 22.0f * k, L.panel.y + (L.header - 8.0f * L.s3) * 0.5f, Recipes::StationTitle(m_station), L.s3, C_TEXT, 0);
        ui.Text(L.panel.x + L.panel.w - 20.0f * k, L.panel.y + (L.header - 8.0f * L.s1) * 0.5f, "R / Esc to close", L.s1, C_TEXT_DIM, 2);

        // ---- recipe list ----
        ui.PushClip(L.list.x, L.list.y, L.list.w, L.list.h);
        for (size_t i = 0; i < m_list.size(); ++i)
        {
            const Recipe& r = *m_list[i];
            const float y = L.list.y + static_cast<float>(i) * L.rowH - m_scroll;
            if (y + L.rowH < L.list.y || y > L.list.y + L.list.h) continue;
            const bool can = Recipes::HasInputs(r, *ctx.inventory);
            const bool selected = r.key == m_selected;
            const bool hover = L.list.Hit(mx, my) && my >= y && my < y + L.rowH;
            ui.Rect(L.list.x, y + 2.0f * k, L.list.w - 6.0f * k, L.rowH - 4.0f * k,
                    selected ? C_ROW_SELECTED : (hover ? C_ROW_HOVER : C_ROW), 8.0f * k, selected ? C_ACCENT : 0, selected ? 2.0f * k : 0.0f);
            const ItemId out = Items::Find(r.output);
            ui.ItemIcon(L.list.x + 8.0f * k, y + (L.rowH - 34.0f * k) * 0.5f, 34.0f * k, out, r.count > 1 ? r.count : 0,
                        can ? 0xFFFFFFFFu : 0x90FFFFFFu);
            const float tx = L.list.x + 52.0f * k;
            ui.Text(tx, y + 7.0f * k, Items::Get(out).name.c_str(), L.s2, can ? C_TEXT : C_TEXT_DIM, 0);
            std::string need;
            for (const RecipeInput& in2 : r.inputs)
            {
                if (!need.empty()) need += ", ";
                need += Items::Get(Items::Find(in2.itemKey)).name + " " + std::to_string(in2.count);
            }
            ui.Text(tx, y + L.rowH - 8.0f * L.s1 - 8.0f * k, need.c_str(), L.s1, can ? C_GOOD : C_TEXT_DIM, 0);
        }
        ui.PopClip();
        if (m_list.empty())
            ui.Text(L.list.x + L.list.w * 0.5f, L.list.y + 40.0f * k, "Nothing to make here yet", L.s2, C_TEXT_DIM, 1);
        // Scroll bar.
        const float total = static_cast<float>(m_list.size()) * L.rowH;
        if (total > L.list.h)
        {
            const float th = std::max(24.0f * k, L.list.h * L.list.h / total);
            const float ty = L.list.y + (L.list.h - th) * (m_scroll / (total - L.list.h));
            ui.Rect(L.list.x + L.list.w - 5.0f * k, ty, 4.0f * k, th, RGBA8(190, 150, 100, 200), 2.0f * k);
        }

        // ---- detail ----
        ui.Rect(L.detail.x, L.detail.y, L.detail.w, L.detail.h, C_PANEL, 10.0f * k, C_SLOT_BORDER, 2.0f * k);
        const Recipe* r = Selected();
        if (!r) return;
        const ItemId out = Items::Find(r->output);
        const ItemDef& od = Items::Get(out);
        const float dx = L.detail.x + 18.0f * k;
        float dy = L.detail.y + 16.0f * k;
        ui.Rect(dx, dy, 80.0f * k, 80.0f * k, C_SLOT, 10.0f * k, C_SLOT_BORDER, 2.0f * k);
        ui.ItemIcon(dx + 8.0f * k, dy + 8.0f * k, 64.0f * k, out, r->count > 1 ? r->count : 0);
        ui.Text(dx + 96.0f * k, dy + 4.0f * k, od.name.c_str(), L.s3, C_ACCENT, 0);
        char buf[96];
        std::snprintf(buf, sizeof(buf), "%s%s  |  Makes %d", ItemCategoryName(od.category), od.rarity > 0 ? " (rare)" : "", r->count);
        ui.Text(dx + 96.0f * k, dy + 8.0f * k + 8.0f * L.s3, buf, L.s1, C_TEXT_DIM, 0);
        const size_t wrapChars = static_cast<size_t>(std::max(10.0f, (L.detail.w - 120.0f * k) / (8.0f * L.s1)));
        ui.Text(dx + 96.0f * k, dy + 22.0f * k + 8.0f * L.s3 + 8.0f * L.s1, Wrap(od.description, wrapChars).c_str(), L.s1, C_TEXT, 0);
        dy += 100.0f * k;

        ui.Text(dx, dy, "Ingredients", L.s2, C_TEXT, 0);
        dy += 8.0f * L.s2 + 8.0f * k;
        for (const RecipeInput& ing : r->inputs)
        {
            const ItemId id = Items::Find(ing.itemKey);
            const int have = ctx.inventory->CountOf(id);
            const bool ok = have >= ing.count;
            ui.Rect(dx, dy, L.detail.w - 36.0f * k, 34.0f * k, C_ROW, 8.0f * k);
            ui.ItemIcon(dx + 4.0f * k, dy + 3.0f * k, 28.0f * k, id);
            ui.Text(dx + 40.0f * k, dy + (34.0f * k - 8.0f * L.s2) * 0.5f, Items::Get(id).name.c_str(), L.s2, C_TEXT, 0);
            std::snprintf(buf, sizeof(buf), "%d / %d", have, ing.count);
            ui.Text(dx + L.detail.w - 48.0f * k, dy + (34.0f * k - 8.0f * L.s2) * 0.5f, buf, L.s2, ok ? C_GOOD : C_BAD, 2);
            dy += 38.0f * k;
        }

        // ---- buttons ----
        const bool can = Recipes::HasInputs(*r, *ctx.inventory);
        const int maxN = std::min(10, Recipes::MaxCrafts(*r, *ctx.inventory));
        auto button = [&](const Rc& b, const char* label, bool enabled)
        {
            const bool hover = b.Hit(mx, my) && enabled;
            ui.Rect(b.x, b.y + 3.0f * k, b.w, b.h, RGBA8(40, 30, 24, 160), 10.0f * k);
            ui.Rect(b.x, b.y, b.w, b.h, enabled ? (hover ? C_BUTTON_HOVER : C_BUTTON) : C_BUTTON_OFF, 10.0f * k,
                    enabled ? RGBA8(206, 240, 190) : RGBA8(120, 104, 92), 2.0f * k);
            ui.Text(b.x + b.w * 0.5f, b.y + (b.h - 8.0f * L.s2) * 0.5f, label, L.s2, enabled ? RGBA8(255, 255, 240) : C_TEXT_DIM, 1);
        };
        button(L.btnCraft, m_station == "stove" ? "Cook" : (m_station == "furnace" ? "Smelt" : "Craft"), can);
        std::snprintf(buf, sizeof(buf), maxN > 1 ? "x%d" : "x1", maxN);
        button(L.btnMax, buf, maxN > 1);
        if (m_msgTimer > 0.0f)
            ui.Text(L.detail.x + L.detail.w * 0.5f, L.btnCraft.y - 8.0f * L.s2 - 10.0f * k, m_msg.c_str(), L.s2, m_msgColor, 1);
    }

private:
    struct Layout
    {
        float k = 1;
        float s1 = 1, s2 = 2, s3 = 3;
        Rc panel, list, detail, btnCraft, btnMax;
        float header = 0, rowH = 0;
    };

    static Layout Compute(int w, int h)
    {
        Layout L;
        L.k = std::max(0.7f, std::min(2.0f, std::min(static_cast<float>(w) / 1100.0f, static_cast<float>(h) / 680.0f)));
        const float k = L.k;
        L.s1 = k >= 1.45f ? 2.0f : 1.0f;
        L.s2 = k >= 1.45f ? 3.0f : 2.0f;
        L.s3 = k >= 1.45f ? 4.0f : 3.0f;
        L.panel.w = std::min(960.0f * k, static_cast<float>(w) - 24.0f);
        L.panel.h = std::min(600.0f * k, static_cast<float>(h) - 24.0f);
        L.panel.x = (static_cast<float>(w) - L.panel.w) * 0.5f;
        L.panel.y = (static_cast<float>(h) - L.panel.h) * 0.5f;
        L.header = 54.0f * k;
        L.rowH = (8.0f * L.s2 + 8.0f * L.s1 + 24.0f * k);
        L.list = {L.panel.x + 18.0f * k, L.panel.y + L.header + 14.0f * k, L.panel.w * 0.44f, L.panel.h - L.header - 32.0f * k};
        L.detail = {L.list.x + L.list.w + 14.0f * k, L.list.y, L.panel.x + L.panel.w - 18.0f * k - (L.list.x + L.list.w + 14.0f * k), L.list.h};
        const float bh = 46.0f * k;
        L.btnCraft = {L.detail.x + 18.0f * k, L.detail.y + L.detail.h - bh - 16.0f * k, (L.detail.w - 36.0f * k) * 0.68f - 6.0f * k, bh};
        L.btnMax = {L.btnCraft.x + L.btnCraft.w + 12.0f * k, L.btnCraft.y, (L.detail.w - 36.0f * k) * 0.32f - 6.0f * k, bh};
        return L;
    }

    void Rebuild(GameContext& ctx)
    {
        m_list.clear();
        for (const Recipe& r : Recipes::All())
        {
            const bool here = r.station == m_station || (m_station == "workbench" && r.station == "hand");
            if (!here || !Recipes::IsValid(r) || !Crafting::IsUnlocked(ctx, r)) continue;
            m_list.push_back(&r);
        }
        // Things you can make right now come first; the registration order is kept inside both groups.
        std::stable_sort(m_list.begin(), m_list.end(), [&](const Recipe* a, const Recipe* b) {
            return Recipes::HasInputs(*a, *ctx.inventory) > Recipes::HasInputs(*b, *ctx.inventory);
        });
        if (!Selected() && !m_list.empty()) m_selected = m_list[0]->key;
    }

    const Recipe* Selected() const
    {
        for (const Recipe* r : m_list)
            if (r->key == m_selected) return r;
        return nullptr;
    }
    int SelectedIndex() const
    {
        for (size_t i = 0; i < m_list.size(); ++i)
            if (m_list[i]->key == m_selected) return static_cast<int>(i);
        return -1;
    }
    int Select(GameContext&, int idx, const Layout& L)
    {
        m_selected = m_list[static_cast<size_t>(idx)]->key;
        const float top = static_cast<float>(idx) * L.rowH;
        if (top < m_scroll) m_scroll = top;
        if (top + L.rowH > m_scroll + L.list.h) m_scroll = top + L.rowH - L.list.h;
        PostUiSound("ui.click", 0.4f);
        return idx;
    }

    void CraftSelected(GameContext& ctx, int times)
    {
        const Recipe* r = Selected();
        if (!r) return;
        const ItemId out = Items::Find(r->output);
        const int n = Crafting::Craft(ctx, *r, times);
        if (n > 0)
        {
            m_msg = (r->station == "stove" ? "Cooked " : "Made ") + std::to_string(n * r->count) + " " + Items::Get(out).name + "!";
            m_msgColor = C_GOOD;
            m_msgTimer = 2.0f;
        }
        else
        {
            m_msg = "Missing ingredients";
            m_msgColor = C_BAD;
            m_msgTimer = 1.5f;
        }
    }

    std::string m_station;
    std::vector<const Recipe*> m_list;
    std::string m_selected;
    float m_scroll = 0.0f, m_time = 0.0f, m_msgTimer = 0.0f;
    std::string m_msg;
    uint32_t m_msgColor = C_GOOD;
};

// ============================================================================================ chest screen
class ChestScreen final : public Screen
{
public:
    explicit ChestScreen(ChestData* chest) : m_chest(chest) {}
    const char* Name() const override { return "chest"; }

    void OnClose(GameContext& ctx) override
    {
        // Whatever the cursor still carries goes back into the bag (or the chest when the bag is full).
        if (!m_cursor.Empty())
        {
            const int left = ctx.inventory->Add(m_cursor.id, m_cursor.count, m_cursor.data);
            if (left > 0)
                for (ItemStack& s : m_chest->slots)
                    if (s.Empty())
                    {
                        s = {m_cursor.id, left, m_cursor.data};
                        break;
                    }
            m_cursor = {};
        }
        PostUiSound("ui.close", 0.5f);
    }

    bool Update(GameContext& ctx, const InputState& in, float) override
    {
        if (in.keyPressed['E']) return false;
        if (!in.mousePressed[0] && !in.mousePressed[1]) return true;
        const Layout L = Compute(ctx.screenW, ctx.screenH);
        ItemStack* slot = nullptr;
        bool isChest = false;
        for (int i = 0; i < ChestData::SLOTS && !slot; ++i)
            if (L.ChestSlot(i).Hit(in.mouseX, in.mouseY)) slot = &m_chest->slots[i], isChest = true;
        for (int i = 0; i < Inventory::SLOTS && !slot; ++i)
            if (L.InvSlot(i).Hit(in.mouseX, in.mouseY)) slot = &ctx.inventory->Slot(i);
        if (!slot) return true;
        PostUiSound("ui.click", 0.4f);

        if (in.keyDown[VK_SHIFT_] && in.mousePressed[0] && !slot->Empty())
        {
            // Quick transfer to the other container.
            ItemStack moving = *slot;
            if (isChest)
            {
                const int left = ctx.inventory->Add(moving.id, moving.count, moving.data);
                slot->count = left;
                if (left <= 0) *slot = {};
            }
            else
            {
                int left = moving.count;
                for (ItemStack& s : m_chest->slots)
                    if (left > 0 && !s.Empty() && s.id == moving.id && s.data == moving.data) left -= Fill(s, left);
                for (ItemStack& s : m_chest->slots)
                    if (left > 0 && s.Empty())
                    {
                        s = {moving.id, 0, moving.data};
                        left -= Fill(s, left);
                    }
                slot->count = left;
                if (left <= 0) *slot = {};
            }
            return true;
        }

        if (in.mousePressed[0])
        {
            if (m_cursor.Empty()) std::swap(m_cursor, *slot);
            else if (!slot->Empty() && slot->id == m_cursor.id && slot->data == m_cursor.data)
                m_cursor.count -= Fill(*slot, m_cursor.count);
            else
                std::swap(m_cursor, *slot);
            if (m_cursor.count <= 0) m_cursor = {};
        }
        else
        {
            if (m_cursor.Empty())
            {
                if (!slot->Empty())
                {
                    const int half = (slot->count + 1) / 2;
                    m_cursor = {slot->id, half, slot->data};
                    slot->count -= half;
                    if (slot->count <= 0) *slot = {};
                }
            }
            else if (slot->Empty() || (slot->id == m_cursor.id && slot->data == m_cursor.data))
            {
                if (slot->Empty()) *slot = {m_cursor.id, 0, m_cursor.data};
                if (Fill(*slot, 1) > 0) --m_cursor.count;
                if (slot->count <= 0) *slot = {};
                if (m_cursor.count <= 0) m_cursor = {};
            }
        }
        return true;
    }

    void Draw(const GameContext& ctx, UiDrawList& ui, int width, int height) override
    {
        const Layout L = Compute(width, height);
        const float k = L.k;
        const InputState* in = ctx.input;
        const float mx = in ? in->mouseX : -1.0f, my = in ? in->mouseY : -1.0f;
        ui.Rect(0, 0, static_cast<float>(width), static_cast<float>(height), C_DIM);
        DrawPanel(ui, L.panel, k);
        ui.Rect(L.panel.x + 3.0f * k, L.panel.y + 3.0f * k, L.panel.w - 6.0f * k, L.header - 3.0f * k, C_HEADER, 11.0f * k, 0, 0, C_HEADER_LOW);
        ui.Text(L.panel.x + 22.0f * k, L.panel.y + (L.header - 8.0f * L.s3) * 0.5f, "Chest", L.s3, C_TEXT, 0);
        ui.Text(L.panel.x + L.panel.w - 20.0f * k, L.panel.y + (L.header - 8.0f * L.s1) * 0.5f,
                "Click to move  |  Shift-click to transfer  |  Esc to close", L.s1, C_TEXT_DIM, 2);
        ui.Text(L.panel.x + 22.0f * k, L.chestTop - 8.0f * L.s2 - 6.0f * k, "Storage", L.s2, C_TEXT_DIM, 0);
        ui.Text(L.panel.x + 22.0f * k, L.invTop - 8.0f * L.s2 - 6.0f * k, "Backpack", L.s2, C_TEXT_DIM, 0);

        auto drawSlot = [&](const Rc& r, const ItemStack& s)
        {
            const bool hover = r.Hit(mx, my);
            ui.Rect(r.x, r.y, r.w, r.h, hover ? RGBA8(64, 50, 40) : C_SLOT, 8.0f * k, hover ? C_ACCENT : C_SLOT_BORDER, 2.0f * k);
            if (!s.Empty()) ui.ItemIcon(r.x + 4.0f * k, r.y + 4.0f * k, r.w - 8.0f * k, s.id, s.count);
        };
        for (int i = 0; i < ChestData::SLOTS; ++i) drawSlot(L.ChestSlot(i), m_chest->slots[i]);
        for (int i = 0; i < Inventory::SLOTS; ++i) drawSlot(L.InvSlot(i), ctx.inventory->Slot(i));
        // Hotbar marker.
        const Rc hb = L.InvSlot(0);
        ui.Text(hb.x - 8.0f * k, hb.y + hb.h * 0.5f - 4.0f, ">", 1.0f, C_ACCENT, 2);

        if (!m_cursor.Empty() && in)
        {
            const float s = L.slot - 8.0f * k;
            ui.ItemIcon(mx - s * 0.5f, my - s * 0.5f, s, m_cursor.id, m_cursor.count);
        }
        else if (in)
        {
            // Name of the hovered item.
            const ItemStack* hov = nullptr;
            for (int i = 0; i < ChestData::SLOTS && !hov; ++i)
                if (L.ChestSlot(i).Hit(mx, my) && !m_chest->slots[i].Empty()) hov = &m_chest->slots[i];
            for (int i = 0; i < Inventory::SLOTS && !hov; ++i)
                if (L.InvSlot(i).Hit(mx, my) && !ctx.inventory->Slot(i).Empty()) hov = &ctx.inventory->Slot(i);
            if (hov)
            {
                const std::string& name = Items::Get(hov->id).name;
                const float w = UiDrawList::TextWidth(name.c_str(), static_cast<float>(L.s2)) + 20.0f * k;
                ui.Rect(mx + 14.0f * k, my + 10.0f * k, w, 8.0f * L.s2 + 14.0f * k, RGBA8(24, 18, 16, 235), 7.0f * k, C_BORDER, 2.0f * k);
                ui.Text(mx + 24.0f * k, my + 17.0f * k, name.c_str(), static_cast<float>(L.s2), C_TEXT, 0);
            }
        }
    }

private:
    struct Layout
    {
        float k = 1, slot = 40, gap = 4, chestTop = 0, invTop = 0, left = 0;
        float s1 = 1, s2 = 2, s3 = 3;
        Rc panel;
        float header = 0;
        Rc ChestSlot(int i) const { return {left + static_cast<float>(i % 9) * (slot + gap), chestTop + static_cast<float>(i / 9) * (slot + gap), slot, slot}; }
        // Inventory: rows 1..3 show slots 9..35, the hotbar (0..8) sits below with a gap.
        Rc InvSlot(int i) const
        {
            if (i < Inventory::HOTBAR) return {left + static_cast<float>(i) * (slot + gap), invTop + 3.0f * (slot + gap) + 10.0f * k, slot, slot};
            const int j = i - Inventory::HOTBAR;
            return {left + static_cast<float>(j % 9) * (slot + gap), invTop + static_cast<float>(j / 9) * (slot + gap), slot, slot};
        }
    };

    static Layout Compute(int w, int h)
    {
        Layout L;
        L.k = std::max(0.7f, std::min(2.0f, std::min(static_cast<float>(w) / 1100.0f, static_cast<float>(h) / 700.0f)));
        const float k = L.k;
        L.s1 = k >= 1.45f ? 2.0f : 1.0f;
        L.s2 = k >= 1.45f ? 3.0f : 2.0f;
        L.s3 = k >= 1.45f ? 4.0f : 3.0f;
        L.slot = 46.0f * k;
        L.gap = 5.0f * k;
        L.header = 54.0f * k;
        const float gridW = 9.0f * (L.slot + L.gap) - L.gap;
        L.panel.w = gridW + 56.0f * k;
        L.panel.h = L.header + 3.0f * (L.slot + L.gap) + 4.0f * (L.slot + L.gap) + 10.0f * k + 2.0f * (8.0f * L.s2 + 18.0f * k) + 28.0f * k;
        L.panel.x = (static_cast<float>(w) - L.panel.w) * 0.5f;
        L.panel.y = (static_cast<float>(h) - L.panel.h) * 0.5f;
        L.left = L.panel.x + 28.0f * k;
        L.chestTop = L.panel.y + L.header + 8.0f * L.s2 + 20.0f * k;
        L.invTop = L.chestTop + 3.0f * (L.slot + L.gap) + 8.0f * L.s2 + 20.0f * k;
        return L;
    }

    // Moves up to n items of the cursor-compatible kind into dst; returns how many moved.
    static int Fill(ItemStack& dst, int n)
    {
        const int room = Items::Get(dst.id).maxStack - dst.count;
        const int moved = std::max(0, std::min(room, n));
        dst.count += moved;
        return moved;
    }

    ChestData* m_chest;
    ItemStack m_cursor;
};
} // namespace

std::unique_ptr<Screen> MakeCraftingScreen(const std::string& station) { return std::make_unique<CraftingScreen>(station); }
std::unique_ptr<Screen> MakeChestScreen(ChestData* chest) { return std::make_unique<ChestScreen>(chest); }
