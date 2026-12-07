#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "game/Inventory.h"
#include "ui/Screen.h"
#include "ui/UiDraw.h"

struct GameContext;
struct InputState;

// ---------------------------------------------------------------------------------------------
// Cozy UI toolkit for HUD parts and screens (shops, dialogue, museum, crafting, quest board ...).
//
//  * UiPainter  - draws in LOGICAL pixels (1 logical px = Scale() device px; about 800x450 logical at 1600x900
//                 and 8x8 glyphs at text scale 1) and has the themed composites (Panel, Card, Plate, SlotBox, Bar).
//                 Use it for non-interactive overlays (HUD): UiPainter p; p.Begin(&list, ctx.screenW, ctx.screenH);
//  * UiGui      - UiPainter + mouse input + immediate-mode widgets (Button, ItemSlot, ScrollList, Tabs, Slider,
//                 ProgressBar, tooltips, drag & drop of item stacks).
//  * WidgetScreen - a Screen whose Build() runs the widgets every frame (override Build, return false to close).
//  * UiDialogueBox / DialogueScreen / ConfirmDialog - ready-made dialogue and yes/no screens.
//
// Example (a screen):
//   class ShopScreen : public WidgetScreen {
//       bool Build(GameContext& ctx, UiGui& g, float dt) override {
//           UiRect win = g.Center(300, 200);
//           g.Panel(win, "Shop");
//           if (g.Button(UiRect{win.x + 10, win.y + 20, 80, 18}, "Buy")) { ... }
//           return true;
//       }
//   };
// ---------------------------------------------------------------------------------------------

// ---- colours (sRGB, 0xAABBGGRR as everywhere; Rgb() takes the familiar 0xRRGGBB) ----
namespace UiColor
{
constexpr uint32_t Rgb(uint32_t rrggbb, uint32_t a = 255)
{
    return (a << 24) | ((rrggbb & 0xFFu) << 16) | (rrggbb & 0xFF00u) | ((rrggbb >> 16) & 0xFFu);
}
uint32_t Alpha(uint32_t c, float a);              // multiplies the alpha channel
uint32_t Mix(uint32_t a, uint32_t b, float t);    // linear mix in sRGB space (alpha too)
uint32_t Shade(uint32_t c, float f);              // multiplies rgb (f > 1 lightens, clamped)
} // namespace UiColor

namespace UiTheme
{
using UiColor::Rgb;
constexpr uint32_t woodDark = Rgb(0x5C3A1E), woodMid = Rgb(0x8A5A32), woodTop = Rgb(0xA8713F), woodBottom = Rgb(0x7A4C28);
constexpr uint32_t creamTop = Rgb(0xFFF6E0), creamBottom = Rgb(0xF6E3BF), creamLine = Rgb(0xFFFDF2, 200);
constexpr uint32_t cardTop = Rgb(0xF3E2BC), cardBottom = Rgb(0xEAD5A8), cardLine = Rgb(0xC9A774);
constexpr uint32_t slotTop = Rgb(0xE0C795), slotBottom = Rgb(0xEBD6AC), slotLine = Rgb(0xB48F5E);
constexpr uint32_t text = Rgb(0x5A3A22), textDim = Rgb(0x9A7B5C), textLight = Rgb(0xFFF6E0), textGold = Rgb(0xFFD66B);
constexpr uint32_t plate = Rgb(0x3A2818, 215), plateBottom = Rgb(0x2A1B0E, 215), plateLine = Rgb(0xE9CF9F, 150);
constexpr uint32_t shadow = Rgb(0x2A1608, 90), textShadow = Rgb(0x1E1008, 170);
constexpr uint32_t pink = Rgb(0xF4A6B5), mint = Rgb(0xA8DDB5), sky = Rgb(0xA7D3F3), butter = Rgb(0xFBE29A),
                   lavender = Rgb(0xC9B6F0), coral = Rgb(0xF08A78), leaf = Rgb(0x8FD08A), gold = Rgb(0xFFC94A);
constexpr uint32_t good = Rgb(0x7BC96F), bad = Rgb(0xE8675A), heart = Rgb(0xF2506A), energy = Rgb(0x8BD65A);
// Item rarity colours (ItemDef::rarity 0..4).
uint32_t RarityColor(int rarity);
// Season colours (Spring..Winter).
uint32_t SeasonColor(int season);
} // namespace UiTheme

// ---- geometry ----
struct UiRect
{
    float x = 0, y = 0, w = 0, h = 0;
    bool Contains(float px, float py) const { return px >= x && py >= y && px < x + w && py < y + h; }
    float Right() const { return x + w; }
    float Bottom() const { return y + h; }
    float CenterX() const { return x + w * 0.5f; }
    float CenterY() const { return y + h * 0.5f; }
    UiRect Inset(float d) const { return {x + d, y + d, w - 2 * d, h - 2 * d}; }
    UiRect Inset(float l, float t, float r, float b) const { return {x + l, y + t, w - l - r, h - t - b}; }
    // Cuts a strip off this rectangle and returns it.
    UiRect SliceTop(float s) { UiRect r{x, y, w, s}; y += s; h -= s; return r; }
    UiRect SliceBottom(float s) { UiRect r{x, y + h - s, w, s}; h -= s; return r; }
    UiRect SliceLeft(float s) { UiRect r{x, y, s, h}; x += s; w -= s; return r; }
    UiRect SliceRight(float s) { UiRect r{x + w - s, y, s, h}; w -= s; return r; }
};

// Global user scale for all UI (pause menu "HUD scale"); 1.0 = default.
float UiUserScale();
void SetUiUserScale(float s);

// Splits text into lines no wider than maxWidth logical px at the given text scale ('\n' forces a break).
std::vector<std::string> UiWrapText(const std::string& text, float maxWidth, float scale = 1.0f);

// ---- painter ----
class UiPainter
{
public:
    // scale = device px per logical px, chosen from the screen height and the user scale.
    void Begin(UiDrawList* list, int screenW, int screenH);
    static float ComputeScale(int screenH);

    float Scale() const { return m_scale; }
    float Width() const { return m_w; }   // logical screen size
    float Height() const { return m_h; }
    UiRect FullRect() const { return {0, 0, m_w, m_h}; }
    UiRect Center(float w, float h) const { return {std::floor((m_w - w) * 0.5f), std::floor((m_h - h) * 0.5f), w, h}; }
    UiDrawList& List() { return *m_list; }

    // ---- raw drawing (logical coordinates) ----
    void Rect(const UiRect& r, uint32_t color, float radius = 0, uint32_t border = 0, float borderW = 0,
              uint32_t bottom = 0);
    void Shadow(const UiRect& r, float radius, float soft, uint32_t color, float dy = 0);
    // textScale 1 = 8x8 glyphs (8 logical px); 0.75 and 1.5 are fine too. align: 0 left, 1 centre, 2 right.
    void Text(float x, float y, const std::string& s, float textScale = 1.0f, uint32_t color = UiTheme::text,
              int align = 0, uint32_t shadow = 0);
    // Text centred in a rectangle (single line).
    void TextIn(const UiRect& r, const std::string& s, float textScale = 1.0f, uint32_t color = UiTheme::text,
                int align = 1, uint32_t shadow = 0);
    float TextW(const std::string& s, float textScale = 1.0f) const { return UiDrawList::TextWidth(s.c_str(), textScale); }
    void Item(float x, float y, float size, ItemId id, int count = 0, uint32_t tint = 0xFFFFFFFFu);
    void Image(const UiRect& r, const UiImage* img, uint32_t tint = 0xFFFFFFFFu, float angle = 0.0f,
               float maskRadius = 0.0f);
    void ImageUV(const UiRect& r, const UiImage* img, float u0, float v0, float u1, float v1, uint32_t tint = 0xFFFFFFFFu);
    void Clip(const UiRect& r);
    void Unclip();

    // ---- themed composites ----
    // Big cream window with a wooden frame; title = wooden ribbon on the top edge.
    void Panel(const UiRect& r, const char* title = nullptr);
    // Smaller inset section on a panel.
    void Card(const UiRect& r, bool highlight = false);
    // Dark translucent HUD plate with a thin cream line.
    void Plate(const UiRect& r, float radius = 5.0f);
    // Item slot background (rarity < 0: none).
    void SlotBox(const UiRect& r, bool hover = false, bool selected = false, int rarity = -1);
    // Rounded bar with a fill fraction 0..1 (gradient fill + top highlight).
    void Bar(const UiRect& r, float frac, uint32_t fillTop, uint32_t fillBottom, uint32_t track = UiColor::Rgb(0x3A2818, 200));
    // Soft full-screen tint.
    void Dim(float alpha, uint32_t rgb = 0x2A1A0E);

protected:
    UiDrawList* m_list = nullptr;
    float m_scale = 2.0f, m_w = 800, m_h = 450;
};

// ---- tooltip ----
struct UiTooltip
{
    std::string title;
    uint32_t titleColor = UiTheme::textLight;
    std::vector<std::string> lines;
    std::vector<uint32_t> lineColors; // same size as lines (missing = dim cream)
    bool valid = false;
    UiTooltip& Add(const std::string& s, uint32_t color = UiColor::Rgb(0xE8D5B0))
    {
        lines.push_back(s);
        lineColors.push_back(color);
        return *this;
    }
};

enum class UiButtonStyle : uint8_t
{
    Normal, // mint green
    Primary, // butter yellow
    Danger,  // coral
    Wood     // brown (tabs, neutral)
};

struct UiSlotOptions
{
    bool selected = false;
    bool readOnly = false;      // no drag & drop: only reports clicks (shop shelves, recipe outputs)
    bool tooltip = true;
    bool (*accept)(const ItemStack&) = nullptr; // may the held stack be placed here? (null = anything)
    const char* hotkey = nullptr; // small label in the corner ("1".."9")
    uint32_t tint = 0xFFFFFFFFu;  // icon tint (silhouettes)
    int rarityOverride = -2;      // -2 = use ItemDef::rarity
};

struct UiSlotResult
{
    bool hovered = false;
    bool changed = false; // stack content changed through drag & drop
    int button = -1;      // 0 / 1 when LMB / RMB went down on the slot
    bool shift = false;   // shift was held with that click (the stack was NOT moved: do a quick-move yourself)
};

struct UiScroll
{
    float offset = 0.0f;
    bool dragging = false;
    float dragGrab = 0.0f;
};

class UiGui : public UiPainter
{
public:
    // Call once per frame before any widget (WidgetScreen does it for you). list receives the commands.
    void Begin(GameContext& ctx, const InputState& input, float dt, UiDrawList& list);
    // Draws the deferred tooltip and the item stack held by the mouse.
    void End();

    // ---- input (logical coordinates) ----
    float mx = 0, my = 0;
    bool lmbDown = false, lmbPressed = false, lmbReleased = false, rmbPressed = false, rmbDown = false;
    int wheel = 0; // +1 per notch up
    bool shift = false;
    float dt = 0.0f;
    GameContext* ctx = nullptr;
    bool KeyPressed(int vk) const;
    bool KeyDown(int vk) const;
    bool Hover(const UiRect& r) const { return r.Contains(mx, my); }

    // ---- widgets ----
    void Label(const UiRect& r, const std::string& s, float textScale = 1.0f, uint32_t color = UiTheme::text,
               int align = 0);
    // Wrapped paragraph; returns the height used.
    float Paragraph(const UiRect& r, const std::string& s, float textScale = 1.0f, uint32_t color = UiTheme::text);
    // Returns true on the frame the button is released over itself. Plays ui.click.
    bool Button(const UiRect& r, const std::string& label, UiButtonStyle style = UiButtonStyle::Normal, bool enabled = true);
    // Row of tabs; returns the (possibly new) current index.
    int Tabs(const UiRect& r, const std::vector<std::string>& labels, int current);
    void ProgressBar(const UiRect& r, float frac, uint32_t colorTop, uint32_t colorBottom, const std::string& text = {});
    // Horizontal slider; returns true while the value changes.
    bool Slider(const UiRect& r, float& value, float lo, float hi);
    bool Toggle(const UiRect& r, bool& value, const std::string& label);
    // One item slot with drag & drop (see UiSlotOptions).
    UiSlotResult ItemSlot(const UiRect& r, ItemStack& stack, const UiSlotOptions& opt = {});
    // Stack held by the mouse (picked up from a slot). Give it back with ReturnHeld when a screen closes.
    ItemStack held;
    void ReturnHeld(Inventory& inv);
    // Requests a tooltip drawn at the mouse at End().
    void SetTooltip(const UiTooltip& tip) { m_tip = tip, m_tip.valid = true; }
    // Standard item tooltip (name, category, description, prices, tool info).
    static UiTooltip ItemTooltip(ItemId id, int count = 1);

    // Scrollable list: draw(i, UiRect itemRect, bool hovered) is called for visible rows; returns the clicked
    // row (-1 = none). itemH in logical px.
    template <class F> int ScrollList(UiScroll& st, const UiRect& r, int count, float itemH, F&& draw)
    {
        const float itemW = BeginScroll(st, r, static_cast<float>(count) * itemH, itemH);
        const int listId = m_listCounter++;
        const int first = std::max(0, static_cast<int>(st.offset / itemH));
        const int last = std::min(count, static_cast<int>((st.offset + r.h) / itemH) + 1);
        int clicked = -1;
        Clip(r);
        for (int i = first; i < last; ++i)
        {
            UiRect ir{r.x, r.y + static_cast<float>(i) * itemH - st.offset, itemW, itemH};
            const bool hov = r.Contains(mx, my) && ir.Contains(mx, my) && !st.dragging;
            draw(i, ir, hov);
            if (Pressable(static_cast<uint32_t>(listId * 100003 + i + 1), ir, r)) clicked = i;
        }
        Unclip();
        EndScroll(st, r, static_cast<float>(count) * itemH);
        return clicked;
    }

    // Press/release tracking: true when released over `r` (clipped by `clip`) after being pressed on it.
    bool Pressable(uint32_t id, const UiRect& r, const UiRect& clip, bool enabled = true, bool* held = nullptr);
    bool Pressable(uint32_t id, const UiRect& r, bool enabled = true, bool* held = nullptr)
    {
        return Pressable(id, r, r, enabled, held);
    }
    // True while the mouse is dragging a widget (so lower widgets ignore hover).
    uint32_t ActiveId() const { return m_active; }

private:
    float BeginScroll(UiScroll& st, const UiRect& r, float total, float itemH);
    void EndScroll(UiScroll& st, const UiRect& r, float total);
    void DrawTooltip();
    bool HandleDrag(ItemStack& st, int button, const UiSlotOptions& opt);
    uint32_t HashRect(const UiRect& r, uint32_t salt) const;

    const InputState* m_input = nullptr;
    bool m_prevLmb = false;
    uint32_t m_active = 0;
    int m_listCounter = 0;
    UiTooltip m_tip;
};

// ---- screens ----
// A Screen driven by immediate-mode widgets: Build() runs every frame in Update (input available), the result is
// drawn by Draw(). Return false from Build to close.
class WidgetScreen : public Screen
{
public:
    bool Update(GameContext& ctx, const InputState& input, float dt) final;
    void Draw(const GameContext& ctx, UiDrawList& ui, int width, int height) final;
    void OnClose(GameContext& ctx) override;

protected:
    virtual bool Build(GameContext& ctx, UiGui& gui, float dt) = 0;
    UiGui& Gui() { return m_gui; }
    float backdrop = 0.45f; // dark veil over the world behind the screen (0 = none)

private:
    UiGui m_gui;
    UiDrawList m_list;
};

// Typewriter dialogue box (portrait, speaker name, text, choice buttons) for the bottom of the screen.
//   box.Start("Mayor Tuck", "Welcome to Willowbrook!", {"Thanks!", "Who are you?"});
//   int r = box.Show(gui, dt);   // every frame: kNone while typing / waiting, kAdvance when a choice-less page was
//                                // acknowledged, or the chosen index (>= 0)
class UiDialogueBox
{
public:
    static constexpr int kNone = -1, kAdvance = -2;
    void Start(const std::string& speaker, const std::string& text, const std::vector<std::string>& choices = {},
               const UiImage* portrait = nullptr, uint32_t portraitColor = UiTheme::pink);
    bool Active() const { return m_active; }
    bool TextDone() const { return m_shown >= static_cast<float>(m_text.size()); }
    void Skip() { m_shown = static_cast<float>(m_text.size()); }
    void Close() { m_active = false; }
    int Show(UiGui& gui, float dt);
    float charsPerSecond = 45.0f;

private:
    std::string m_speaker, m_text;
    std::vector<std::string> m_choices;
    const UiImage* m_portrait = nullptr;
    uint32_t m_portraitColor = UiTheme::pink;
    float m_shown = 0.0f;
    float m_time = 0.0f;
    int m_lastBlip = 0;
    bool m_active = false;
};

// Multi-page dialogue as a screen. onDone(choice): chosen index, or -1 when there were no choices.
class DialogueScreen : public WidgetScreen
{
public:
    DialogueScreen(std::string speaker, std::vector<std::string> pages, std::vector<std::string> choices,
                   std::function<void(int)> onDone, const UiImage* portrait = nullptr,
                   uint32_t portraitColor = UiTheme::pink);
    const char* Name() const override { return "dialogue"; }

protected:
    bool Build(GameContext& ctx, UiGui& gui, float dt) override;

private:
    std::string m_speaker;
    std::vector<std::string> m_pages, m_choices;
    std::function<void(int)> m_onDone;
    const UiImage* m_portrait;
    uint32_t m_portraitColor;
    size_t m_page = 0;
    UiDialogueBox m_box;
};
void OpenDialogue(GameContext& ctx, const std::string& speaker, const std::vector<std::string>& pages,
                  const std::vector<std::string>& choices, std::function<void(int)> onDone,
                  const UiImage* portrait = nullptr, uint32_t portraitColor = UiTheme::pink);

// Yes / No dialog pushed on top of the current screen. onAnswer(true) = confirmed (Esc = false).
class ConfirmDialog : public WidgetScreen
{
public:
    ConfirmDialog(std::string title, std::string message, std::function<void(bool)> onAnswer,
                  std::string yes = "Yes", std::string no = "No");
    const char* Name() const override { return "confirm"; }
    void OnClose(GameContext& ctx) override;

protected:
    bool Build(GameContext& ctx, UiGui& gui, float dt) override;

private:
    std::string m_title, m_message, m_yes, m_no;
    std::function<void(bool)> m_onAnswer;
    bool m_answered = false;
};
void OpenConfirm(GameContext& ctx, const std::string& title, const std::string& message,
                 std::function<void(bool)> onAnswer, const std::string& yes = "Yes", const std::string& no = "No");

// Toast pills (UiManager::Draw uses this).
void UiDrawToasts(UiPainter& p, const std::vector<UiManager::ToastMsg>& toasts);
