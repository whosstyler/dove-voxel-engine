// The village task board: a cork board in a wooden frame with today's three notes pinned to it. Notes drop in
// with a little bounce, lift when hovered, and get rubber-stamped when taken or done.
#include <algorithm>
#include <cmath>
#include <memory>
#include <string>

#include "audio/SoundCue.h"
#include "game/GameState.h"
#include "game/GameSystem.h"
#include "game/Weather.h"
#include "game/quest/QuestArt.h"
#include "game/quest/QuestSystem.h"
#include "ui/UiSprites.h"
#include "ui/Widgets.h"

using namespace quest;

namespace
{
float EaseOutBack(float t)
{
    const float c1 = 1.70158f, c3 = c1 + 1.0f;
    t = std::clamp(t, 0.0f, 1.0f) - 1.0f;
    return 1.0f + c3 * t * t * t + c1 * t * t;
}
float EaseOutCubic(float t)
{
    t = 1.0f - std::clamp(t, 0.0f, 1.0f);
    return 1.0f - t * t * t;
}

uint32_t PaperFor(Doodle d)
{
    using UiColor::Rgb;
    switch (d)
    {
    case Doodle::Fish:
    case Doodle::Compass: return Rgb(0xEAF3FB);
    case Doodle::Sprout:
    case Doodle::Leaf:
    case Doodle::Paw: return Rgb(0xEEF6E2);
    case Doodle::Heart:
    case Doodle::Bug: return Rgb(0xFFEDE8);
    case Doodle::Gem:
    case Doodle::Star: return Rgb(0xF2ECFB);
    default: return Rgb(0xFFF7E4);
    }
}

UiSprite WeatherSprite(int w, bool night)
{
    switch (w)
    {
    case 1: return UiSprite::Rain;
    case 2: return UiSprite::Storm;
    case 3: return UiSprite::Cloud;
    case 4: return UiSprite::Snow;
    case 5: return UiSprite::Fog;
    default: return night ? UiSprite::Moon : UiSprite::Sun;
    }
}
const char* WeatherWord(int w)
{
    static const char* n[] = {"Sunny", "Rainy", "Stormy", "Cloudy", "Snowy", "Foggy", "Dusty"};
    return w >= 0 && w < 7 ? n[w] : "Fair";
}

class TaskBoardScreen : public WidgetScreen
{
public:
    explicit TaskBoardScreen(uint32_t village) : m_village(village) { backdrop = 0.5f; }
    const char* Name() const override { return "taskboard"; }

protected:
    bool Build(GameContext& ctx, UiGui& g, float dt) override;

private:
    void DrawNote(GameContext& ctx, UiGui& g, QuestSystem& qs, BoardState& b, int slot, const UiRect& base);
    void Pin(UiGui& g, float cx, float cy, uint32_t color);

    uint32_t m_village;
    float m_t = 0.0f;
    float m_lift[3] = {};
    float m_stampT[3] = {-9.0f, -9.0f, -9.0f};
    int m_lastState[3] = {-1, -1, -1};
    bool m_opened = false;
};

void TaskBoardScreen::Pin(UiGui& g, float cx, float cy, uint32_t color)
{
    using namespace UiColor;
    g.Shadow(UiRect{cx - 4.0f, cy - 2.0f, 9.0f, 9.0f}, 4.5f, 3.0f, Rgb(0x2A1608, 110), 2.0f);
    g.Rect(UiRect{cx - 5.0f, cy - 5.0f, 10.0f, 10.0f}, color, 5.0f, Shade(color, 0.55f), 1.0f, Shade(color, 0.75f));
    g.Rect(UiRect{cx - 3.0f, cy - 3.5f, 3.0f, 3.0f}, Rgb(0xFFFFFF, 200), 1.5f);
}

void TaskBoardScreen::DrawNote(GameContext& ctx, UiGui& g, QuestSystem& qs, BoardState& b, int slot, const UiRect& base)
{
    using namespace UiColor;
    const Quest& q = b.tasks[static_cast<size_t>(slot)];
    const auto st = qs.StateOf(ctx, b, slot);
    const int sti = static_cast<int>(st);
    if (m_lastState[slot] >= 0 && m_lastState[slot] != sti && (st == QuestSystem::NoteState::Taken || st == QuestSystem::NoteState::Done))
        m_stampT[slot] = m_t;
    m_lastState[slot] = sti;

    // Drop-in with a bounce, staggered per note.
    const float appear = (m_t - 0.12f - 0.09f * static_cast<float>(slot)) / 0.5f;
    if (appear <= 0.0f) return;
    const float e = EaseOutBack(appear);
    const float alpha = std::clamp(appear * 3.0f, 0.0f, 1.0f);
    const bool hover = g.Hover(base) && appear >= 1.0f;
    m_lift[slot] += ((hover ? 1.0f : 0.0f) - m_lift[slot]) * std::min(1.0f, g.dt * 12.0f);
    const float lift = m_lift[slot];
    UiRect r = base;
    r.y += (1.0f - e) * -70.0f - lift * 4.0f;

    const bool done = st == QuestSystem::NoteState::Done;
    const uint32_t paper = done ? Mix(PaperFor(q.doodle), Rgb(0xD8CCB4), 0.45f) : PaperFor(q.doodle);
    g.Shadow(r, 2.0f, 6.0f + lift * 6.0f, Alpha(Rgb(0x2A1608, 120), alpha), 3.0f + lift * 4.0f);
    g.Rect(r, Alpha(paper, alpha), 2.0f, Alpha(Shade(paper, 0.82f), alpha), 1.0f, Alpha(Shade(paper, 0.94f), alpha));
    // faint ruled lines + a curled corner
    for (float ly = r.y + 104.0f; ly < r.Bottom() - 60.0f; ly += 9.0f)
        g.Rect(UiRect{r.x + 8.0f, ly, r.w - 16.0f, 1.0f}, Alpha(Rgb(0x9CC0E0, 40), alpha));
    g.Rect(UiRect{r.Right() - 14.0f, r.Bottom() - 14.0f, 14.0f, 14.0f}, Alpha(Shade(paper, 0.9f), alpha), 2.0f, 0, 0,
           Alpha(Shade(paper, 0.72f), alpha));

    static const uint32_t pins[3] = {UiTheme::coral, UiTheme::sky, UiTheme::leaf};
    Pin(g, r.CenterX(), r.y + 6.0f, Alpha(pins[slot % 3], alpha));

    // Doodle, title, words
    const float bob = std::sin(m_t * 2.0f + static_cast<float>(slot)) * 1.2f * (done ? 0.0f : 1.0f);
    g.Image(UiRect{r.CenterX() - 22.0f, r.y + 12.0f + bob, 44.0f, 44.0f}, DoodleImage(q.doodle), Alpha(0xFFFFFFFFu, done ? alpha * 0.6f : alpha));
    float y = r.y + 60.0f;
    for (const std::string& line : UiWrapText(q.title, r.w - 14.0f, 1.0f))
    {
        g.Text(r.CenterX(), y, line, 1.0f, Alpha(UiTheme::text, alpha), 1);
        y += 10.0f;
    }
    for (float dx = r.x + 14.0f; dx < r.Right() - 14.0f; dx += 6.0f)
        g.Rect(UiRect{dx, y + 1.0f, 3.0f, 1.0f}, Alpha(Rgb(0xB48F5E, 160), alpha));
    y += 6.0f;
    for (const std::string& line : UiWrapText(q.desc, r.w - 16.0f, 0.625f))
    {
        if (y > r.Bottom() - 76.0f) break;
        g.Text(r.x + 8.0f, y, line, 0.625f, Alpha(Rgb(0x6E4A30), alpha));
        y += 7.5f;
    }

    // Signature, objective with a tick box, reward
    g.Text(r.Right() - 8.0f, r.Bottom() - 66.0f, "- " + q.giver, 0.625f, Alpha(Rgb(0x9A7B5C), alpha), 2);
    const Objective* o = q.objs.empty() ? nullptr : &q.objs.front();
    const float by = r.Bottom() - 53.0f;
    if (o)
    {
        const UiRect box{r.x + 8.0f, by, 7.0f, 7.0f};
        g.Rect(box, Alpha(Rgb(0xFFFFFF, 150), alpha), 1.0f, Alpha(UiTheme::text, alpha), 1.0f);
        if (done) g.Image(box.Inset(-2.0f), UiSpriteImage(UiSprite::Check), Alpha(0xFFFFFFFFu, alpha));
        std::string label = o->label;
        const QuestSystem::NoteState s2 = st;
        if (s2 == QuestSystem::NoteState::Taken || s2 == QuestSystem::NoteState::Ready)
            if (const Quest* aq = qs.FindActive(q.id))
                if (!aq->objs.empty() && aq->objs.front().target > 1)
                    label += " " + std::to_string(std::min(aq->objs.front().progress, aq->objs.front().target)) + "/" +
                             std::to_string(aq->objs.front().target);
        const auto ol = UiWrapText(label, r.w - 22.0f, 0.625f);
        for (size_t i = 0; i < ol.size() && i < 2; ++i)
            g.Text(r.x + 18.0f, by + static_cast<float>(i) * 7.5f, ol[i], 0.625f, Alpha(UiTheme::text, alpha));
    }
    float rx = r.x + 8.0f;
    const float ry = r.Bottom() - 19.0f;
    if (q.reward.coins > 0)
    {
        g.Image(UiRect{rx, ry, 10.0f, 10.0f}, UiSpriteImage(UiSprite::Coin), Alpha(0xFFFFFFFFu, alpha));
        const std::string c = std::to_string(q.reward.coins);
        g.Text(rx + 12.0f, ry + 2.0f, c, 0.75f, Alpha(Rgb(0x8A5A32), alpha));
        rx += 16.0f + g.TextW(c, 0.75f);
    }
    for (const auto& [key, n] : q.reward.items)
    {
        const ItemId id = Items::Find(key);
        if (id == ITEM_NONE) continue;
        const UiRect ir{rx, ry - 1.0f, 12.0f, 12.0f};
        g.Item(ir.x, ir.y, ir.w, id, n, Alpha(0xFFFFFFFFu, alpha));
        if (g.Hover(ir)) g.SetTooltip(UiGui::ItemTooltip(id, n));
        rx += 15.0f;
    }
    if (q.reward.friendship > 0) g.Image(UiRect{rx, ry, 10.0f, 10.0f}, UiSpriteImage(UiSprite::HeartFull), Alpha(0xFFFFFFFFu, alpha));

    // Action / stamp
    const UiRect btn{r.Right() - 62.0f, r.Bottom() - 20.0f, 56.0f, 15.0f};
    if (appear >= 1.0f)
    {
        if (st == QuestSystem::NoteState::Open)
        {
            const bool full = qs.SideCount() >= QuestSystem::MAX_SIDE;
            if (g.Button(btn, full ? "Full" : "Accept", UiButtonStyle::Primary, !full) && qs.Accept(ctx, b, slot))
            {
                ctx.Toast("Task accepted: " + q.title, 0xFFFFE9A8u);
                PostUiSound("ui.quest");
            }
        }
        else if (st == QuestSystem::NoteState::Ready)
        {
            if (g.Button(btn, "Hand in", UiButtonStyle::Normal)) qs.HandIn(ctx, q.id);
        }
    }
    if (st == QuestSystem::NoteState::Taken || st == QuestSystem::NoteState::Done)
    {
        const float k = EaseOutCubic((m_t - m_stampT[slot]) / 0.22f);
        const float sc = 1.0f + (1.0f - k) * 1.4f;
        const float sa = std::min(alpha, 0.2f + 0.8f * k);
        const float w = 60.0f * sc, h = 24.0f * sc;
        const float cx = r.Right() - 40.0f, cy = r.Bottom() - 18.0f;
        const uint32_t ink = done ? Rgb(0x4E9A4A) : Rgb(0xD0503E);
        g.Image(UiRect{cx - w * 0.5f, cy - h * 0.5f, w, h}, StampImage(done ? Stamp::Done : Stamp::Taken), Alpha(ink, sa * 0.9f),
                slot == 1 ? 0.18f : -0.22f);
        if (k < 1.0f && m_t - m_stampT[slot] < 0.25f && m_t - m_stampT[slot] + g.dt >= 0.22f) PostUiSound("ui.stamp");
    }
}

bool TaskBoardScreen::Build(GameContext& ctx, UiGui& g, float dt)
{
    using namespace UiColor;
    m_t += dt;
    auto* qs = ctx.System<QuestSystem>("QuestSystem");
    if (!qs) return false;
    BoardState* b = qs->BoardFor(ctx, m_village);
    if (!b)
    {
        const UiRect win = g.Center(220.0f, 90.0f);
        g.Panel(win, "Task Board");
        g.TextIn(UiRect{win.x, win.y + 26.0f, win.w, 12.0f}, "There's no task board nearby.", 0.75f, UiTheme::text);
        return !g.Button(UiRect{win.CenterX() - 30.0f, win.Bottom() - 26.0f, 60.0f, 16.0f}, "OK", UiButtonStyle::Wood);
    }
    m_village = b->village;
    if (!m_opened)
    {
        m_opened = true;
        PostUiSound("ui.paper");
    }

    // ---- frame and cork ----
    const float W = 560.0f, H = 330.0f;
    const float intro = EaseOutCubic(m_t / 0.25f);
    UiRect frame = g.Center(W, H);
    frame.y += (1.0f - intro) * 24.0f;
    g.Shadow(frame, 10.0f, 16.0f, Rgb(0x1E1008, 150), 8.0f);
    g.Rect(frame, UiTheme::woodMid, 10.0f, UiTheme::woodDark, 3.0f, UiTheme::woodBottom);
    g.Rect(frame.Inset(4.0f), 0, 8.0f, Rgb(0xD8A070, 120), 1.0f);
    // wood grain streaks
    for (int i = 0; i < 9; ++i)
    {
        const float gy = frame.y + 5.0f + static_cast<float>((i * 37) % 9);
        g.Rect(UiRect{frame.x + 20.0f + static_cast<float>((i * 53) % 400), gy, 40.0f + static_cast<float>((i * 29) % 60), 1.0f}, Rgb(0x6A4424, 90));
        g.Rect(UiRect{frame.x + 30.0f + static_cast<float>((i * 71) % 420), frame.Bottom() - 9.0f + static_cast<float>(i % 4), 50.0f, 1.0f}, Rgb(0x6A4424, 90));
    }
    const UiRect cork = frame.Inset(14.0f);
    g.Rect(cork.Inset(-2.0f), Rgb(0x4A2E18), 4.0f);
    g.Clip(cork);
    for (float ty = cork.y; ty < cork.Bottom(); ty += 96.0f)
        for (float tx = cork.x; tx < cork.Right(); tx += 96.0f) g.Image(UiRect{tx, ty, 96.0f, 96.0f}, CorkImage());
    // inner shadow from the frame
    g.Rect(UiRect{cork.x, cork.y, cork.w, 10.0f}, Rgb(0x2A1608, 90), 0, 0, 0, Rgb(0x2A1608, 0));
    g.Rect(UiRect{cork.x, cork.y, 8.0f, cork.h}, Rgb(0x2A1608, 40));
    g.Unclip();
    // nails in the corners
    for (int i = 0; i < 4; ++i)
    {
        const float nx = (i & 1) ? frame.Right() - 8.0f : frame.x + 8.0f, ny = (i & 2) ? frame.Bottom() - 8.0f : frame.y + 8.0f;
        g.Rect(UiRect{nx - 2.5f, ny - 2.5f, 5.0f, 5.0f}, Rgb(0xC8C0B0), 2.5f, Rgb(0x5A4A3A), 1.0f, Rgb(0x8A8070));
    }

    // ---- header plaque ----
    const std::string title = (b->name.empty() ? std::string("Village") : b->name) + " Task Board";
    const float pw = std::max(220.0f, g.TextW(title, 1.25f) + 40.0f);
    const UiRect plaque{frame.CenterX() - pw * 0.5f, frame.y - 14.0f, pw, 30.0f};
    // ropes
    g.Rect(UiRect{plaque.x + 18.0f, plaque.y - 10.0f, 2.0f, 12.0f}, Rgb(0xC8A878));
    g.Rect(UiRect{plaque.Right() - 20.0f, plaque.y - 10.0f, 2.0f, 12.0f}, Rgb(0xC8A878));
    g.Shadow(plaque, 6.0f, 6.0f, Rgb(0x1E1008, 120), 3.0f);
    g.Rect(plaque, UiTheme::woodTop, 6.0f, UiTheme::woodDark, 2.0f, UiTheme::woodBottom);
    g.Rect(plaque.Inset(3.0f), 0, 4.0f, Rgb(0xE8B880, 90), 1.0f);
    g.TextIn(UiRect{plaque.x, plaque.y + 1.0f, plaque.w, plaque.h}, title, 1.25f, UiTheme::textLight, 1, UiTheme::textShadow);

    // ---- date tag (top right of the cork) ----
    const int weather = ctx.weather ? static_cast<int>(ctx.weather->Kind()) : 0;
    const bool night = ctx.calendar && ctx.calendar->IsNight();
    if (ctx.calendar)
    {
        const std::string date = std::string(SeasonName(ctx.calendar->season)) + " " + std::to_string(ctx.calendar->day) +
                                 ", " + ctx.calendar->WeekdayName();
        const std::string wx = WeatherWord(weather);
        const float tw = std::max(g.TextW(date, 0.75f), g.TextW(wx, 0.625f)) + 30.0f;
        const UiRect tag{cork.Right() - tw - 10.0f, cork.y + 8.0f, tw, 24.0f};
        g.Shadow(tag, 2.0f, 4.0f, Rgb(0x2A1608, 100), 2.0f);
        g.Rect(tag, Rgb(0xFFF6E0), 2.0f, Rgb(0xD8C098), 1.0f, Rgb(0xF6E3BF));
        g.Rect(UiRect{tag.x + 6.0f, tag.y - 3.0f, 16.0f, 6.0f}, Rgb(0xF4E8A0, 200), 1.0f); // washi tape
        g.Image(UiRect{tag.x + 5.0f, tag.y + 5.0f, 14.0f, 14.0f}, UiSpriteImage(WeatherSprite(weather, night)));
        g.Text(tag.x + 23.0f, tag.y + 4.0f, date, 0.75f, UiTheme::text);
        g.Text(tag.x + 23.0f, tag.y + 13.5f, wx, 0.625f, UiTheme::textDim);
    }

    // ---- the mayor's letter (story) ----
    if (qs->StoryLetterWaiting())
    {
        const float wig = std::sin(m_t * 3.2f) * 0.08f;
        const UiRect er{cork.x + 12.0f, cork.y + 6.0f, 48.0f, 34.0f};
        const bool hov = g.Hover(er);
        const UiRect dr = hov ? er.Inset(-2.0f) : er;
        g.Shadow(dr, 2.0f, 4.0f, Rgb(0x2A1608, 110), 3.0f);
        g.Image(dr, EnvelopeImage(), 0xFFFFFFFFu, wig);
        Pin(g, er.CenterX(), er.y + 2.0f, UiTheme::gold);
        g.Text(er.Right() + 6.0f, er.y + 9.0f, "A letter for you!", 0.75f, UiTheme::textLight, 0, UiTheme::textShadow);
        g.Text(er.Right() + 6.0f, er.y + 19.0f, "Click to read", 0.625f, Rgb(0xFFE9C8), 0, UiTheme::textShadow);
        if (g.Pressable(0x51E77E5u, er)) qs->ReadStoryLetter(ctx);
    }

    // ---- notes ----
    const float nw = 158.0f, nh = 200.0f;
    const int n = static_cast<int>(b->tasks.size());
    const float gap = (cork.w - nw * 3.0f) / 4.0f;
    for (int i = 0; i < 3; ++i)
    {
        const UiRect base{cork.x + gap + static_cast<float>(i) * (nw + gap) + (i == 1 ? 0.0f : (i == 0 ? 3.0f : -3.0f)),
                          cork.y + 44.0f + (i == 1 ? 6.0f : 0.0f), nw, nh};
        if (i < n)
            DrawNote(ctx, g, *qs, *b, i, base);
        else if (i == n)
        {
            // An empty spot: a little "see you tomorrow" card.
            const UiRect c{base.x + 14.0f, base.y + 40.0f, base.w - 28.0f, 70.0f};
            g.Rect(c, Rgb(0xFFF6E0, 200), 2.0f, Rgb(0xD8C098), 1.0f);
            Pin(g, c.CenterX(), c.y + 4.0f, UiTheme::lavender);
            g.TextIn(UiRect{c.x, c.y + 16.0f, c.w, 10.0f}, "All done for today!", 0.75f, UiTheme::text);
            g.TextIn(UiRect{c.x, c.y + 30.0f, c.w, 10.0f}, "New notes tomorrow.", 0.625f, UiTheme::textDim);
        }
    }

    // ---- footer: active count, deliveries, close ----
    const UiRect foot{cork.x + 10.0f, cork.Bottom() - 26.0f, cork.w - 20.0f, 20.0f};
    const int active = qs->SideCount();
    const UiRect cnt{foot.x, foot.y, 132.0f, 20.0f};
    g.Rect(cnt, Rgb(0xFFF6E0), 2.0f, Rgb(0xD8C098), 1.0f, Rgb(0xF6E3BF));
    g.Text(cnt.x + 7.0f, cnt.y + 6.5f, "Active tasks", 0.75f, UiTheme::text);
    for (int i = 0; i < QuestSystem::MAX_SIDE; ++i)
    {
        const UiRect dot{cnt.x + 84.0f + static_cast<float>(i) * 9.0f, cnt.y + 6.5f, 7.0f, 7.0f};
        g.Rect(dot, i < active ? UiTheme::gold : Rgb(0xE8D8B8), 3.5f, Rgb(0xB48F5E), 1.0f);
    }
    const auto ready = qs->ReadyDeliveries(ctx);
    float bx = foot.Right();
    bx -= 64.0f;
    if (g.Button(UiRect{bx, foot.y + 1.0f, 64.0f, 18.0f}, "Close", UiButtonStyle::Wood)) return false;
    if (!ready.empty())
    {
        const std::string label = "Hand in deliveries (" + std::to_string(ready.size()) + ")";
        const float w = g.TextW(label, 1.0f) + 16.0f;
        bx -= w + 8.0f;
        if (g.Button(UiRect{bx, foot.y + 1.0f, w, 18.0f}, label, UiButtonStyle::Normal))
            for (const std::string& id : ready) qs->HandIn(ctx, id);
    }
    return true;
}
} // namespace

std::unique_ptr<Screen> MakeTaskBoardScreen(uint32_t village) { return std::make_unique<TaskBoardScreen>(village); }
