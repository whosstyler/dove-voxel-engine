#include "game/home/HomeScreens.h"

#include <cmath>
#include <string>

#include "audio/SoundCue.h"
#include "game/GameState.h"
#include "game/GameSystem.h"
#include "game/Inventory.h"
#include "game/home/HomeHouse.h"
#include "game/home/HomeSystem.h"
#include "ui/Widgets.h"

namespace
{
std::string Thousands(int v)
{
    std::string s = std::to_string(v < 0 ? -v : v);
    for (int i = static_cast<int>(s.size()) - 3; i > 0; i -= 3) s.insert(static_cast<size_t>(i), ",");
    return v < 0 ? "-" + s : s;
}

// A little voxel-style elevation of the cottage at a given level (front view). layout = the largest level drawn
// in the same rectangle, so the current house and the ghosted next level line up.
void DrawHouse(UiPainter& p, const UiRect& r, int level, int layout, float alpha, float t)
{
    using namespace UiTheme;
    auto C = [&](uint32_t c) { return UiColor::Alpha(c, alpha); };
    const float u = std::floor(r.w / 22.0f);
    const float ground = r.Bottom() - 8.0f;
    const float mc = std::floor(r.CenterX() + (layout >= 1 ? 2.5f * u : 0.0f));
    const float mx0 = mc - 3.5f * u, mx1 = mc + 3.5f * u;
    const float wallH = (level >= 3 ? 8.0f : 4.0f) * u;
    const uint32_t plaster = UiColor::Rgb(0xF4E6C8), timber = UiColor::Rgb(0x6E4526), roof = UiColor::Rgb(0xC9554A),
                   roofD = UiColor::Rgb(0xA8433B), glass = UiColor::Rgb(0x9FD4F0), glassNight = UiColor::Rgb(0xFFD98A);
    const bool glowWin = std::fmod(t * 0.25f, 2.0f) > 1.0f;
    auto window = [&](float x, float y) {
        p.Rect({x, y, u, u}, C(glowWin ? glassNight : glass), 1.0f, C(timber), 1.0f);
        p.Rect({x + u * 0.5f - 0.5f, y, 1.0f, u}, C(timber));
        p.Rect({x, y + u * 0.5f - 0.5f, u, 1.0f}, C(timber));
    };
    // Rear room peeking out on the right.
    if (level >= 2)
    {
        p.Rect({mx1 - u, ground - 3.6f * u, 2.6f * u, 3.6f * u}, C(UiColor::Shade(plaster, 0.86f)));
        for (int k = 0; k < 3; ++k) p.Rect({mx1 - u, ground - (4.6f + k) * u, (2.6f - k * 0.8f) * u, u}, C(k & 1 ? roof : roofD));
    }
    // West wing.
    if (level >= 1)
    {
        const float wx0 = mx0 - 6.0f * u;
        p.Rect({wx0, ground - 4.0f * u, 6.0f * u, 4.0f * u}, C(plaster));
        p.Rect({wx0, ground - 4.0f * u, 0.6f * u, 4.0f * u}, C(timber));
        p.Rect({wx0, ground - 4.0f * u, 6.0f * u, 0.5f * u}, C(timber));
        window(wx0 + 1.4f * u, ground - 3.0f * u);
        window(wx0 + 3.6f * u, ground - 3.0f * u);
        for (int k = 0; k < 4; ++k) p.Rect({wx0 - u + k * u, ground - (5.0f + k) * u, (7.0f - k) * u, u}, C(k & 1 ? roofD : roof));
    }
    // Main house.
    p.Rect({mx0, ground - wallH, 7.0f * u, wallH}, C(plaster));
    p.Rect({mx0, ground - wallH, 0.6f * u, wallH}, C(timber));
    p.Rect({mx1 - 0.6f * u, ground - wallH, 0.6f * u, wallH}, C(timber));
    p.Rect({mx0, ground - wallH, 7.0f * u, 0.5f * u}, C(timber));
    if (level >= 3)
    {
        p.Rect({mx0, ground - 4.25f * u, 7.0f * u, 0.5f * u}, C(timber));
        window(mx0 + 1.5f * u, ground - 7.0f * u);
        window(mx1 - 2.5f * u, ground - 7.0f * u);
    }
    p.Rect({mc - 0.6f * u, ground - 2.2f * u, 1.2f * u, 2.2f * u}, C(UiColor::Rgb(0x8A5A32)), 1.0f);
    p.Rect({mc + 0.25f * u, ground - 1.2f * u, 2.0f, 2.0f}, C(gold));
    window(mx0 + 1.5f * u, ground - 3.2f * u);
    window(mx1 - 2.5f * u, ground - 3.2f * u);
    for (int k = 0; k < 5; ++k)
    {
        const float w = (9.0f - 2.0f * k) * u;
        p.Rect({mc - w * 0.5f, ground - wallH - (k + 1) * u, w, u}, C(k & 1 ? roofD : roof));
    }
    p.Rect({mc - 0.5f * u, ground - wallH - 3.6f * u, u, u}, C(glowWin ? glassNight : glass), u * 0.5f, C(timber), 1.0f);
    // Porch: striped awning on posts with lanterns.
    if (level >= 2)
    {
        for (int i = 0; i < 8; ++i) p.Rect({mx0 - 0.5f * u + i * u, ground - 4.4f * u, u, 0.8f * u}, C(i & 1 ? creamTop : coral));
        for (float x : {mx0 - 0.3f * u, mx1 - 0.1f * u})
        {
            p.Rect({x, ground - 3.6f * u, 0.4f * u, 3.6f * u}, C(timber));
            p.Rect({x - 0.1f * u, ground - 3.4f * u, 0.6f * u, 0.6f * u}, C(butter), 1.0f);
        }
        p.Rect({mx0 - 0.5f * u, ground - 0.4f * u, 8.0f * u, 0.4f * u}, C(UiColor::Rgb(0xC08A55)));
    }
    // Mailbox and a flower or two.
    p.Rect({mx1 + 0.6f * u, ground - 1.6f * u, 0.25f * u, 1.6f * u}, C(timber));
    p.Rect({mx1 + 0.3f * u, ground - 2.2f * u, 0.9f * u, 0.7f * u}, C(sky), 2.0f);
    for (int i = 0; i < 3; ++i) p.Rect({mx0 + (0.6f + i * 1.1f) * u, ground - 0.6f * u, 0.5f * u, 0.5f * u}, C(i & 1 ? pink : butter), 2.0f);
}

class HomeUpgradeScreen : public WidgetScreen
{
public:
    const char* Name() const override { return "home_upgrade"; }

protected:
    bool Build(GameContext& ctx, UiGui& g, float dt) override
    {
        using namespace UiTheme;
        m_t += dt;
        HomeSystem* hs = ctx.System<HomeSystem>("HomeSystem");
        if (!hs) return false;
        const int level = hs->HomeLevel();
        const bool maxed = level >= Home::MAX_HOME_LEVEL;

        const UiRect win = g.Center(460, 300);
        g.Panel(win, "Home Upgrades");
        UiRect in = win.Inset(14, 30, 14, 12);

        // Sketch card with level pips.
        UiRect sketch = in.SliceLeft(180);
        in.SliceLeft(12);
        g.Card(sketch);
        UiRect art = sketch.Inset(6, 6, 6, 26);
        g.Rect(art, UiColor::Rgb(0xDDEFF7), 4.0f);
        g.Rect({art.x, art.Bottom() - 8.0f, art.w, 8.0f}, UiColor::Rgb(0x8FC07A), 0.0f);
        // A sunny sky over the sketch: sun and two drifting clouds.
        g.Rect({art.Right() - 40.0f, art.y + 14.0f, 22.0f, 22.0f}, UiColor::Rgb(0xFFE08A), 11.0f, UiColor::Rgb(0xF5C35A), 2.0f);
        for (int c = 0; c < 2; ++c)
        {
            const float span = art.w + 60.0f;
            const float cx = art.x - 30.0f + std::fmod(m_t * (5.0f + 3.0f * c) + c * span * 0.55f, span);
            const float cy = art.y + 30.0f + c * 34.0f;
            if (cx < art.x + 4.0f || cx + 34.0f > art.Right() - 4.0f) continue;
            g.Rect({cx, cy, 34.0f, 9.0f}, UiColor::Rgb(0xFFFFFF), 4.5f);
            g.Rect({cx + 8.0f, cy - 6.0f, 16.0f, 10.0f}, UiColor::Rgb(0xFFFFFF), 5.0f);
        }
        const int next = maxed ? level : level + 1;
        const float pulse = 0.28f + 0.14f * std::sin(m_t * 3.0f);
        if (!maxed) DrawHouse(g, art, next, next, pulse, m_t);
        DrawHouse(g, art, level, next, 1.0f, m_t);
        for (int i = 0; i <= Home::MAX_HOME_LEVEL; ++i)
        {
            const float px = sketch.CenterX() - 2.0f * 16.0f + i * 16.0f + 2.0f;
            const bool done = i <= level;
            g.Rect({px, sketch.Bottom() - 17.0f, 12.0f, 12.0f}, done ? gold : UiColor::Rgb(0xD8C49C), 6.0f, woodDark, 1.0f);
        }
        g.Text(sketch.x + 8, sketch.Bottom() - 15.0f, "Lv " + std::to_string(level), 1.0f, text);

        if (maxed)
        {
            g.Text(in.x, in.y + 4, "Your home is complete!", 1.5f, text);
            g.Paragraph({in.x, in.y + 26, in.w, 80}, "Mayor Tuck says it's the coziest house in the valley. Fill every room with "
                                                     "furniture and make it yours!", 1.0f, textDim);
            if (g.Button({in.Right() - 90, in.Bottom() - 22, 90, 22}, "Close", UiButtonStyle::Wood)) return false;
            return true;
        }

        const Home::UpgradeInfo& info = Home::Upgrade(next);
        g.Text(in.x, in.y + 2, "Level " + std::to_string(next) + " of " + std::to_string(Home::MAX_HOME_LEVEL), 1.0f, textDim);
        g.Text(in.x, in.y + 14, info.name, 1.5f, text);
        const float ph = g.Paragraph({in.x, in.y + 32, in.w, 60}, info.desc, 1.0f, textDim);
        float y = in.y + 38 + ph;

        // Cost rows.
        UiRect costs{in.x, y, in.w, 4 * 21.0f + 8.0f};
        g.Card(costs);
        float ry = costs.y + 4;
        auto row = [&](ItemId icon, const std::string& name, int have, int need) {
            const bool ok = have >= need;
            if (icon != ITEM_NONE) g.Item(costs.x + 6, ry + 1, 16, icon);
            else
            {
                g.Rect({costs.x + 7, ry + 3, 14, 14}, gold, 7.0f, UiColor::Rgb(0xB8862E), 1.5f);
                g.TextIn({costs.x + 7, ry + 3, 14, 14}, "c", 1.0f, UiColor::Rgb(0x8A5A12));
            }
            g.Text(costs.x + 28, ry + 6, name, 1.0f, text);
            g.TextIn({costs.Right() - 110, ry + 2, 100, 16}, Thousands(have) + " / " + Thousands(need), 1.0f, ok ? good : bad, 2);
            if (ok) g.Rect({costs.Right() - 8, ry + 8, 4, 4}, good, 2.0f);
            ry += 21.0f;
        };
        row(ITEM_NONE, "Coins", ctx.stats ? ctx.stats->coins : 0, info.coins);
        for (const Home::UpgradeCost& c : info.mats)
        {
            if (!c.key) continue;
            const ItemId id = Items::Find(c.key);
            if (id == ITEM_NONE) continue;
            row(id, Items::Get(id).name, ctx.inventory ? ctx.inventory->CountOf(id) : 0, c.count);
        }

        const bool afford = hs->CanAffordUpgrade(ctx);
        if (!afford)
            g.Paragraph({in.x, costs.Bottom() + 6.0f, in.w, 30.0f}, "Gather the materials and come back!", 1.0f, textDim);
        if (g.Button({in.Right() - 196, in.Bottom() - 22, 100, 22}, "Build!", UiButtonStyle::Primary, afford))
        {
            if (hs->BuyUpgrade(ctx)) return false;
        }
        if (g.Button({in.Right() - 90, in.Bottom() - 22, 90, 22}, "Close", UiButtonStyle::Wood)) return false;
        return true;
    }

private:
    float m_t = 0.0f;
};
} // namespace

std::unique_ptr<Screen> MakeHomeUpgradeScreen() { return std::make_unique<HomeUpgradeScreen>(); }
