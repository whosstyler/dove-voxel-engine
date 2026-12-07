#include "game/village/VillageUi.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "audio/SoundCue.h"
#include "game/GameSystem.h"
#include "game/Inventory.h"
#include "game/Items.h"
#include "ui/Widgets.h"

namespace village
{
namespace
{
using UiColor::Rgb;

class GiftScreen : public WidgetScreen
{
public:
    GiftScreen(std::string name, const UiImage* portrait, uint32_t pc, std::function<void(int)> onPick)
        : m_name(std::move(name)), m_portrait(portrait), m_pc(pc), m_onPick(std::move(onPick))
    {
        backdrop = 0.35f;
    }
    const char* Name() const override { return "village_gift"; }

protected:
    bool Build(GameContext& ctx, UiGui& g, float dt) override
    {
        m_t += dt;
        if (!ctx.inventory) return false;
        std::vector<int> slots;
        for (int i = 0; i < Inventory::SLOTS; ++i)
        {
            const ItemStack& s = ctx.inventory->Slot(i);
            if (!s.Empty() && (Items::Get(s.id).flags & ITEMF_GIFTABLE)) slots.push_back(i);
        }
        const int cols = 9;
        const int rows = std::max(1, (static_cast<int>(slots.size()) + cols - 1) / cols);
        const float slot = 26.0f, gap = 3.0f;
        const float gridW = cols * slot + (cols - 1) * gap;
        const float ease = 1.0f - std::pow(1.0f - std::min(1.0f, m_t * 4.0f), 3.0f);
        UiRect win = g.Center(std::max(gridW + 28.0f, 344.0f), 92.0f + rows * (slot + gap));
        win.y += (1.0f - ease) * 18.0f;
        const std::string title = "A gift for " + m_name;
        g.Panel(win, title.c_str());

        UiRect inner = win.Inset(14.0f, 22.0f, 14.0f, 10.0f);
        UiRect head = inner.SliceTop(34.0f);
        UiRect por = head.SliceLeft(32.0f);
        g.Rect(por, m_pc, 5.0f, UiTheme::woodDark, 1.5f);
        if (m_portrait) g.Image(por.Inset(2.0f), m_portrait, 0xFFFFFFFFu, 0.0f, 4.0f);
        head.SliceLeft(8.0f);
        g.Label(UiRect{head.x, head.y + 4.0f, head.w, 10.0f}, "What would you like to give?", 1.0f, UiTheme::text);
        g.Label(UiRect{head.x, head.y + 18.0f, head.w, 10.0f}, "One gift a day. Find out what they love!", 0.75f,
                UiTheme::textDim);
        inner.SliceTop(6.0f);

        int picked = -1;
        if (slots.empty())
        {
            UiRect r = inner.SliceTop(slot);
            g.Card(r);
            g.TextIn(r, "Nothing giftable in your bag...", 1.0f, UiTheme::textDim);
        }
        for (size_t k = 0; k < slots.size(); ++k)
        {
            const int c = static_cast<int>(k) % cols, r = static_cast<int>(k) / cols;
            UiRect sr{inner.x + (inner.w - gridW) * 0.5f + c * (slot + gap), inner.y + r * (slot + gap), slot, slot};
            ItemStack copy = ctx.inventory->Slot(slots[k]);
            UiSlotOptions opt;
            opt.readOnly = true;
            const UiSlotResult res = g.ItemSlot(sr, copy, opt);
            if (res.button == 0) picked = slots[k];
        }
        UiRect btn{win.Right() - 104.0f, win.Bottom() - 26.0f, 90.0f, 18.0f};
        if (g.Button(btn, "Never mind", UiButtonStyle::Wood)) return false;
        if (picked >= 0)
        {
            if (m_onPick) m_onPick(picked);
            return false;
        }
        return true;
    }

private:
    std::string m_name;
    const UiImage* m_portrait;
    uint32_t m_pc;
    std::function<void(int)> m_onPick;
    float m_t = 0.0f;
};

class LetterScreen : public WidgetScreen
{
public:
    LetterScreen(std::string from, std::string text, bool heart) : m_from(std::move(from)), m_text(std::move(text)), m_heart(heart)
    {
        backdrop = 0.5f;
    }
    const char* Name() const override { return "village_letter"; }

protected:
    bool Build(GameContext& ctx, UiGui& g, float dt) override
    {
        (void)ctx;
        m_t += dt;
        const float ease = 1.0f - std::pow(1.0f - std::min(1.0f, m_t * 3.5f), 3.0f);
        const float W = 300.0f;
        const std::vector<std::string> lines = UiWrapText(m_text, W - 44.0f, 1.0f);
        const float H = 74.0f + static_cast<float>(lines.size()) * 11.0f;
        UiRect r = g.Center(W, H);
        r.y += (1.0f - ease) * 30.0f;
        const uint32_t paperTop = m_heart ? Rgb(0xFFF0F3) : Rgb(0xFFF8E8), paperBot = m_heart ? Rgb(0xF9DCE3) : Rgb(0xF3E4C4);
        g.Shadow(r, 6.0f, 10.0f, UiTheme::shadow, 4.0f);
        g.Rect(r, paperTop, 4.0f, Rgb(0xC9A774), 1.5f, paperBot);
        // Faint ruled lines.
        for (float y = r.y + 34.0f; y < r.Bottom() - 24.0f; y += 11.0f)
            g.Rect(UiRect{r.x + 16.0f, y + 9.5f, r.w - 32.0f, 0.75f}, Rgb(m_heart ? 0xE8B4C0 : 0xD9C49A, 140));
        g.Text(r.x + 18.0f, r.y + 14.0f, m_heart ? "A heartfelt letter" : "A letter", 1.0f, m_heart ? Rgb(0xC0506A) : UiTheme::text);
        float y = r.y + 34.0f;
        for (const std::string& l : lines)
        {
            g.Text(r.x + 22.0f, y, l, 1.0f, UiTheme::text);
            y += 11.0f;
        }
        // Wax seal.
        const float bob = std::sin(m_t * 2.0f) * 1.0f;
        UiRect seal{r.Right() - 34.0f, r.y + 8.0f + bob, 20.0f, 20.0f};
        g.Rect(seal, m_heart ? Rgb(0xE0506A) : Rgb(0xC0503A), 10.0f, Rgb(0x80301E), 1.0f);
        g.TextIn(seal, m_heart ? "<3" : "*", 1.0f, UiTheme::textLight);
        if (g.Button(UiRect{r.CenterX() - 35.0f, r.Bottom() - 24.0f, 70.0f, 17.0f}, "Fold away", UiButtonStyle::Primary))
            return false;
        (void)m_from;
        return true;
    }

private:
    std::string m_from, m_text;
    bool m_heart;
    float m_t = 0.0f;
};

// 16x16 pixel icon painter scaled to any size.
struct Icon
{
    uint32_t* px;
    int size;
    void Set(int x, int y, uint32_t c)
    {
        if (x < 0 || y < 0 || x >= 16 || y >= 16) return;
        const int cell = std::max(1, size / 16);
        for (int dy = 0; dy < cell; ++dy)
            for (int dx = 0; dx < cell; ++dx)
            {
                const int X = x * cell + dx, Y = y * cell + dy;
                if (X < size && Y < size) px[Y * size + X] = c;
            }
    }
    void Rect(int x0, int y0, int x1, int y1, uint32_t c)
    {
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) Set(x, y, c);
    }
};

void PaintEnvelope(uint32_t* rgba, int size, uint32_t paper, uint32_t paperDark, uint32_t seal, uint32_t sealDark)
{
    std::fill(rgba, rgba + size * size, 0u);
    Icon ic{rgba, size};
    const uint32_t outline = Rgb(0x6B4A2E);
    ic.Rect(1, 3, 14, 12, outline);
    ic.Rect(2, 4, 13, 11, paper);
    ic.Rect(2, 11, 13, 11, paperDark);
    // Flap V.
    for (int i = 0; i < 6; ++i)
    {
        ic.Set(2 + i, 4 + i, paperDark);
        ic.Set(13 - i, 4 + i, paperDark);
    }
    // Lower folds.
    for (int i = 0; i < 4; ++i)
    {
        ic.Set(2 + i, 11 - i, Rgb(0xE6D2AE));
        ic.Set(13 - i, 11 - i, Rgb(0xE6D2AE));
    }
    // Heart seal.
    ic.Rect(6, 8, 9, 9, seal);
    ic.Set(6, 7, seal), ic.Set(7, 7, seal), ic.Set(8, 7, seal), ic.Set(9, 7, seal);
    ic.Set(7, 10, seal), ic.Set(8, 10, seal);
    ic.Set(6, 7, sealDark), ic.Set(9, 9, sealDark), ic.Set(8, 10, sealDark);
    ic.Set(7, 8, Rgb(0xFFD0D8));
    // Highlight on the top edge.
    ic.Rect(2, 4, 4, 4, Rgb(0xFFFFFF));
}
} // namespace

std::unique_ptr<Screen> MakeGiftScreen(const std::string& npcName, const UiImage* portrait, uint32_t portraitColor,
                                       std::function<void(int)> onPick)
{
    return std::make_unique<GiftScreen>(npcName, portrait, portraitColor, std::move(onPick));
}

std::unique_ptr<Screen> MakeLetterScreen(const std::string& from, const std::string& text, bool heartfelt)
{
    return std::make_unique<LetterScreen>(from, text, heartfelt);
}

void PaintLetterIcon(uint32_t* rgba, int size)
{
    PaintEnvelope(rgba, size, Rgb(0xFFF6E0), Rgb(0xE9D3A8), Rgb(0xD0503C), Rgb(0x902E22));
}

void PaintHeartLetterIcon(uint32_t* rgba, int size)
{
    PaintEnvelope(rgba, size, Rgb(0xFFE6EC), Rgb(0xF2BCC8), Rgb(0xF04A6E), Rgb(0xA82848));
}
} // namespace village
