// Cozy immediate-mode UI toolkit: painter (logical coordinates + themed composites), widgets, drag & drop,
// dialogue and confirm screens, toast pills.
#include "ui/Widgets.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "audio/SoundCue.h"
#include "game/GameSystem.h"
#include "game/Player.h"

using UiColor::Rgb;

// ---------------------------------------------------------------------------------------------
// Colours / theme
// ---------------------------------------------------------------------------------------------
namespace UiColor
{
uint32_t Alpha(uint32_t c, float a)
{
    float v = static_cast<float>(c >> 24) * a;
    v = std::max(0.0f, std::min(255.0f, v));
    return (c & 0x00FFFFFFu) | (static_cast<uint32_t>(v + 0.5f) << 24);
}

uint32_t Mix(uint32_t a, uint32_t b, float t)
{
    t = std::max(0.0f, std::min(1.0f, t));
    uint32_t out = 0;
    for (int i = 0; i < 4; ++i)
    {
        const float ca = static_cast<float>((a >> (i * 8)) & 255), cb = static_cast<float>((b >> (i * 8)) & 255);
        out |= static_cast<uint32_t>(ca + (cb - ca) * t + 0.5f) << (i * 8);
    }
    return out;
}

uint32_t Shade(uint32_t c, float f)
{
    uint32_t out = c & 0xFF000000u;
    for (int i = 0; i < 3; ++i)
    {
        const float v = static_cast<float>((c >> (i * 8)) & 255) * f;
        out |= static_cast<uint32_t>(std::max(0.0f, std::min(255.0f, v)) + 0.5f) << (i * 8);
    }
    return out;
}
} // namespace UiColor

namespace UiTheme
{
uint32_t RarityColor(int rarity)
{
    static const uint32_t c[5] = {Rgb(0xB8A586), Rgb(0x6FCB6A), Rgb(0x6FB1F0), Rgb(0xB48CF0), Rgb(0xFFB833)};
    return c[std::max(0, std::min(4, rarity))];
}
uint32_t SeasonColor(int season)
{
    static const uint32_t c[4] = {Rgb(0x9EDB7B), Rgb(0xFFD25A), Rgb(0xF28C3C), Rgb(0x9FD4F5)};
    return c[season & 3];
}
} // namespace UiTheme

namespace
{
float g_userScale = 1.0f;

uint32_t HashBytes(const void* p, size_t n, uint32_t h = 2166136261u)
{
    const unsigned char* b = static_cast<const unsigned char*>(p);
    for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 16777619u;
    return h;
}
} // namespace

float UiUserScale() { return g_userScale; }
void SetUiUserScale(float s) { g_userScale = std::max(0.5f, std::min(2.0f, s)); }

std::vector<std::string> UiWrapText(const std::string& text, float maxWidth, float scale)
{
    std::vector<std::string> lines;
    const int maxChars = std::max(1, static_cast<int>(maxWidth / (8.0f * scale)));
    std::string cur;
    auto flush = [&]()
    {
        lines.push_back(cur);
        cur.clear();
    };
    size_t i = 0;
    while (i < text.size())
    {
        if (text[i] == '\n')
        {
            flush();
            ++i;
            continue;
        }
        if (text[i] == ' ')
        {
            ++i;
            continue;
        }
        size_t j = i;
        while (j < text.size() && text[j] != ' ' && text[j] != '\n') ++j;
        std::string word = text.substr(i, j - i);
        i = j;
        while (static_cast<int>(word.size()) > maxChars) // hard split very long words
        {
            if (!cur.empty()) flush();
            cur = word.substr(0, static_cast<size_t>(maxChars));
            word.erase(0, static_cast<size_t>(maxChars));
            flush();
        }
        if (cur.empty()) cur = word;
        else if (static_cast<int>(cur.size() + 1 + word.size()) <= maxChars) cur += " " + word;
        else
        {
            flush();
            cur = word;
        }
    }
    if (!cur.empty() || lines.empty()) flush();
    return lines;
}

// ---------------------------------------------------------------------------------------------
// UiPainter
// ---------------------------------------------------------------------------------------------
float UiPainter::ComputeScale(int screenH)
{
    float s = static_cast<float>(screenH) / 450.0f * g_userScale;
    s = std::floor(s * 2.0f + 0.5f) / 2.0f; // half steps keep pixel art crisp
    return std::max(1.0f, s);
}

void UiPainter::Begin(UiDrawList* list, int screenW, int screenH)
{
    m_list = list;
    m_scale = ComputeScale(screenH);
    m_w = static_cast<float>(screenW) / m_scale;
    m_h = static_cast<float>(screenH) / m_scale;
}

void UiPainter::Rect(const UiRect& r, uint32_t color, float radius, uint32_t border, float borderW, uint32_t bottom)
{
    // Snap to whole device pixels so edges stay crisp at fractional scales.
    const float x0 = std::round(r.x * m_scale), y0 = std::round(r.y * m_scale);
    const float x1 = std::round((r.x + r.w) * m_scale), y1 = std::round((r.y + r.h) * m_scale);
    m_list->Rect(x0, y0, x1 - x0, y1 - y0, color, radius * m_scale, border, borderW * m_scale, bottom);
}

void UiPainter::Shadow(const UiRect& r, float radius, float soft, uint32_t color, float dy)
{
    m_list->Shadow(r.x * m_scale, (r.y + dy) * m_scale, r.w * m_scale, r.h * m_scale, radius * m_scale, soft * m_scale,
                   color);
}

void UiPainter::Text(float x, float y, const std::string& s, float textScale, uint32_t color, int align, uint32_t shadow)
{
    if (s.empty()) return;
    m_list->Text(x * m_scale, y * m_scale, s.c_str(), textScale * m_scale, color, align, shadow);
}

void UiPainter::TextIn(const UiRect& r, const std::string& s, float textScale, uint32_t color, int align, uint32_t shadow)
{
    const float y = r.y + (r.h - UiDrawList::TextHeight(s.c_str(), textScale)) * 0.5f;
    const float x = align == 0 ? r.x : (align == 1 ? r.CenterX() : r.Right());
    Text(x, y, s, textScale, color, align, shadow);
}

void UiPainter::Item(float x, float y, float size, ItemId id, int count, uint32_t tint)
{
    m_list->ItemIcon(x * m_scale, y * m_scale, size * m_scale, id, count, tint);
}

void UiPainter::Image(const UiRect& r, const UiImage* img, uint32_t tint, float angle, float maskRadius)
{
    m_list->ImageEx(r.x * m_scale, r.y * m_scale, r.w * m_scale, r.h * m_scale, img, tint, angle, maskRadius * m_scale);
}

void UiPainter::ImageUV(const UiRect& r, const UiImage* img, float u0, float v0, float u1, float v1, uint32_t tint)
{
    m_list->ImageEx(r.x * m_scale, r.y * m_scale, r.w * m_scale, r.h * m_scale, img, tint, 0.0f, 0.0f, u0, v0, u1, v1);
}

void UiPainter::Clip(const UiRect& r)
{
    m_list->PushClip(std::round(r.x * m_scale), std::round(r.y * m_scale), std::round(r.w * m_scale),
                     std::round(r.h * m_scale));
}

void UiPainter::Unclip() { m_list->PopClip(); }

void UiPainter::Dim(float alpha, uint32_t rgb)
{
    if (alpha <= 0.0f) return;
    m_list->Rect(0, 0, m_w * m_scale + 1, m_h * m_scale + 1, UiColor::Alpha(Rgb(rgb), alpha));
}

void UiPainter::Panel(const UiRect& r, const char* title)
{
    using namespace UiTheme;
    Shadow(r, 6, 7, shadow, 3);
    Rect(r, woodDark, 6);
    Rect(r.Inset(1), woodMid, 5, 0, 0, woodBottom);
    Rect({r.x + 1, r.y + 1, r.w - 2, 4}, UiColor::Alpha(woodTop, 0.8f), 5); // lit top edge of the frame
    const UiRect in = r.Inset(3);
    Rect(in, creamTop, 3, woodDark, 1, creamBottom);
    Rect(in.Inset(1), 0, 2, creamLine, 1);
    if (title && *title)
    {
        const float tw = TextW(title, 1.0f) + 22.0f;
        const UiRect tab{std::floor(r.CenterX() - tw * 0.5f), r.y - 7.0f, tw, 15.0f};
        Shadow(tab, 4, 4, shadow, 2);
        Rect(tab, woodDark, 5);
        Rect(tab.Inset(1), woodTop, 4, 0, 0, woodBottom);
        TextIn(tab, title, 1.0f, textLight, 1, textShadow);
    }
}

void UiPainter::Card(const UiRect& r, bool highlight)
{
    using namespace UiTheme;
    Rect(r, cardTop, 3, highlight ? gold : cardLine, highlight ? 1.5f : 1.0f, cardBottom);
}

void UiPainter::Plate(const UiRect& r, float radius)
{
    using namespace UiTheme;
    Shadow(r, radius, 5, UiColor::Rgb(0x1A0E05, 80), 2);
    Rect(r, plate, radius, plateLine, 1, plateBottom);
}

void UiPainter::SlotBox(const UiRect& r, bool hover, bool selected, int rarity)
{
    using namespace UiTheme;
    if (selected) Shadow(r.Inset(-1), 4, 4, UiColor::Alpha(gold, 0.55f));
    Rect(r, slotTop, 3, slotLine, 1, slotBottom);
    if (rarity >= 1) Rect(r.Inset(1), 0, 2, UiColor::Alpha(RarityColor(rarity), 0.85f), 1);
    if (hover) Rect(r.Inset(1), UiColor::Rgb(0xFFFFFF, 80), 2);
    if (selected) Rect(r.Inset(-0.5f), 0, 4, gold, 1.5f);
}

void UiPainter::Bar(const UiRect& r, float frac, uint32_t fillTop, uint32_t fillBottom, uint32_t track)
{
    const float rad = r.h * 0.5f;
    Rect(r, track, rad, UiColor::Rgb(0x1E1008, 150), 1);
    frac = std::max(0.0f, std::min(1.0f, frac));
    if (frac <= 0.0f) return;
    const UiRect in = r.Inset(1);
    const float fw = std::max(in.h, in.w * frac);
    const UiRect f{in.x, in.y, std::min(fw, in.w), in.h};
    Rect(f, fillTop, in.h * 0.5f, 0, 0, fillBottom);
    if (f.w > 6) Rect({f.x + 2, f.y + 1, f.w - 4, 1}, UiColor::Rgb(0xFFFFFF, 110), 0.5f);
}

// ---------------------------------------------------------------------------------------------
// UiGui
// ---------------------------------------------------------------------------------------------
bool UiGui::KeyPressed(int vk) const { return m_input && vk >= 0 && vk < 256 && m_input->keyPressed[vk]; }
bool UiGui::KeyDown(int vk) const { return m_input && vk >= 0 && vk < 256 && m_input->keyDown[vk]; }

void UiGui::Begin(GameContext& c, const InputState& in, float dtSeconds, UiDrawList& list)
{
    ctx = &c;
    m_input = &in;
    dt = dtSeconds;
    UiPainter::Begin(&list, c.screenW, c.screenH);

    float px = in.mouseX, py = in.mouseY;
    // Debug hook for screenshots: VOXEL_UI_MOUSE=x,y places the cursor (device pixels).
    static const bool hasOverride = [] { return std::getenv("VOXEL_UI_MOUSE") != nullptr; }();
    if (hasOverride)
    {
        float ox = 0, oy = 0;
        if (std::sscanf(std::getenv("VOXEL_UI_MOUSE"), "%f,%f", &ox, &oy) == 2) px = ox, py = oy;
    }
    mx = px / m_scale;
    my = py / m_scale;

    const bool wasDown = m_prevLmb;
    lmbPressed = in.mousePressed[0];
    lmbDown = in.mouseDown[0] || in.mousePressed[0];
    lmbReleased = wasDown && !lmbDown;
    m_prevLmb = lmbDown;
    rmbPressed = in.mousePressed[1];
    rmbDown = in.mouseDown[1] || in.mousePressed[1];
    wheel = in.wheelSteps;
    shift = in.keyDown[0x10];
    if (!lmbDown && !wasDown) m_active = 0;
    m_listCounter = 0;
    m_tip.valid = false;
}

void UiGui::End()
{
    if (held.Empty()) DrawTooltip(); // while carrying a stack the tooltip would only get in the way
    else Item(mx - 9, my - 9, 20, held.id, held.count);
    if (lmbReleased) m_active = 0;
}

uint32_t UiGui::HashRect(const UiRect& r, uint32_t salt) const
{
    const float v[4] = {r.x, r.y, r.w, r.h};
    return HashBytes(v, sizeof(v), salt * 2654435761u + 1u) | 1u;
}

bool UiGui::Pressable(uint32_t id, const UiRect& r, const UiRect& clip, bool enabled, bool* heldOut)
{
    const bool hover = enabled && r.Contains(mx, my) && clip.Contains(mx, my);
    if (hover && lmbPressed && m_active == 0) m_active = id;
    bool fire = false;
    if (m_active == id && lmbReleased)
    {
        fire = hover;
        m_active = 0;
    }
    if (heldOut) *heldOut = (m_active == id) && lmbDown && hover;
    return fire;
}

void UiGui::Label(const UiRect& r, const std::string& s, float textScale, uint32_t color, int align)
{
    TextIn(r, s, textScale, color, align, 0);
}

float UiGui::Paragraph(const UiRect& r, const std::string& s, float textScale, uint32_t color)
{
    const std::vector<std::string> lines = UiWrapText(s, r.w, textScale);
    const float step = 10.0f * textScale;
    float y = r.y;
    for (const std::string& l : lines)
    {
        Text(r.x, y, l, textScale, color);
        y += step;
    }
    return y - r.y;
}

bool UiGui::Button(const UiRect& r, const std::string& label, UiButtonStyle style, bool enabled)
{
    using namespace UiTheme;
    bool held = false;
    const bool fired = Pressable(HashRect(r, HashBytes(label.data(), label.size())), r, r, enabled, &held);
    const bool hover = enabled && Hover(r);

    uint32_t top, bottom, line, textCol = text, textSh = 0;
    switch (style)
    {
    case UiButtonStyle::Primary: top = Rgb(0xFFE9A8), bottom = Rgb(0xF6CB62), line = Rgb(0xB98A2A); break;
    case UiButtonStyle::Danger: top = Rgb(0xF8B4A6), bottom = Rgb(0xEA8A78), line = Rgb(0xA85446); break;
    case UiButtonStyle::Wood:
        top = Rgb(0xB98558), bottom = Rgb(0x946238), line = woodDark;
        textCol = textLight, textSh = textShadow;
        break;
    default: top = Rgb(0xB8E6B0), bottom = Rgb(0x8FCB86), line = Rgb(0x5E9A56); break;
    }
    if (!enabled)
    {
        top = Rgb(0xDDD3BF), bottom = Rgb(0xC9BDA3), line = Rgb(0xA39880);
        textCol = textDim, textSh = 0;
    }
    float f = 1.0f, dy = 0.0f;
    if (held) f = 0.92f, dy = 1.0f;
    else if (hover) f = 1.08f;
    UiRect b = r;
    b.y += dy;
    if (!held) Shadow(b, 4, 3, UiColor::Rgb(0x2A1608, 70), 1.5f);
    Rect(b, UiColor::Shade(top, f), 4, UiColor::Shade(line, f), 1, UiColor::Shade(bottom, f));
    Rect({b.x + 2, b.y + 1, b.w - 4, 1}, UiColor::Rgb(0xFFFFFF, enabled ? 120 : 60), 0.5f); // top highlight
    UiRect tr = b;
    TextIn(tr, label, 1.0f, textCol, 1, textSh);
    if (fired) PostUiSound("ui.click", 0.8f);
    return fired;
}

int UiGui::Tabs(const UiRect& r, const std::vector<std::string>& labels, int current)
{
    using namespace UiTheme;
    const int n = static_cast<int>(labels.size());
    if (n == 0) return current;
    const float w = r.w / static_cast<float>(n);
    int result = current;
    // Unselected tabs first, selected one on top.
    for (int pass = 0; pass < 2; ++pass)
        for (int i = 0; i < n; ++i)
        {
            const bool sel = i == current;
            if (sel != (pass == 1)) continue;
            UiRect t{r.x + w * static_cast<float>(i), r.y + (sel ? 0.0f : 2.0f), w - 2.0f, r.h - (sel ? 0.0f : 2.0f)};
            const bool clicked = Pressable(HashRect(t, 77), t);
            const bool hover = Hover(t);
            const float ts = TextW(labels[static_cast<size_t>(i)], 1.0f) > w - 8.0f ? 0.75f : 1.0f; // long labels shrink
            if (clicked && !sel)
            {
                result = i;
                PostUiSound("ui.click", 0.7f);
            }
            if (sel)
            {
                Rect(t, woodDark, 4);
                Rect(t.Inset(1, 1, 1, 0), creamTop, 3, 0, 0, creamBottom);
                TextIn(t, labels[static_cast<size_t>(i)], ts, text, 1, 0);
            }
            else
            {
                Rect(t, woodDark, 4);
                Rect(t.Inset(1), hover ? woodTop : woodMid, 3, 0, 0, woodBottom);
                TextIn(t, labels[static_cast<size_t>(i)], ts, textLight, 1, textShadow);
            }
        }
    return result;
}

void UiGui::ProgressBar(const UiRect& r, float frac, uint32_t colorTop, uint32_t colorBottom, const std::string& txt)
{
    Bar(r, frac, colorTop, colorBottom);
    if (!txt.empty()) TextIn(r, txt, 0.75f, UiTheme::textLight, 1, UiTheme::textShadow);
}

bool UiGui::Slider(const UiRect& r, float& value, float lo, float hi)
{
    using namespace UiTheme;
    const uint32_t id = HashRect(r, 991);
    const UiRect hit = r.Inset(-3, -5, -3, -5);
    if (Hover(hit) && lmbPressed && m_active == 0) m_active = id;
    bool changed = false;
    const float knobW = 8.0f;
    if (m_active == id)
    {
        if (lmbDown)
        {
            const float t = std::max(0.0f, std::min(1.0f, (mx - r.x - knobW * 0.5f) / (r.w - knobW)));
            const float nv = lo + (hi - lo) * t;
            changed = nv != value;
            value = nv;
        }
        if (lmbReleased) m_active = 0;
    }
    const float t = hi > lo ? (value - lo) / (hi - lo) : 0.0f;
    const UiRect track{r.x, r.CenterY() - 2.0f, r.w, 4.0f};
    Rect(track, Rgb(0xA98A5E), 2, Rgb(0x6B4A28), 1);
    const float kx = r.x + (r.w - knobW) * std::max(0.0f, std::min(1.0f, t));
    Rect({track.x, track.y, kx - track.x + knobW * 0.5f, track.h}, Rgb(0x8FCB86), 2, 0, 0, Rgb(0x6DB064));
    const UiRect knob{kx, r.CenterY() - 6.0f, knobW, 12.0f};
    Shadow(knob, 3, 3, UiColor::Rgb(0x2A1608, 80), 1);
    Rect(knob, Hover(hit) || m_active == id ? Rgb(0xFFFFFF) : creamTop, 3, woodDark, 1, creamBottom);
    return changed;
}

bool UiGui::Toggle(const UiRect& r, bool& value, const std::string& label)
{
    using namespace UiTheme;
    const bool clicked = Pressable(HashRect(r, 55), r);
    const UiRect box{r.x, r.CenterY() - 6.0f, 12.0f, 12.0f};
    Rect(box, Hover(r) ? Rgb(0xFFFFFF) : Rgb(0xFFF9E8), 3, woodMid, 1);
    if (value) Rect(box.Inset(3), Rgb(0x6DB064), 2, Rgb(0x4C8A44), 1);
    Text(r.x + 18.0f, r.y + (r.h - 8.0f) * 0.5f, label, 1.0f, text);
    if (clicked)
    {
        value = !value;
        PostUiSound("ui.click", 0.7f);
    }
    return clicked;
}

// ---- scroll lists ----
namespace
{
struct Thumb
{
    float x, y, w, h, trackY, trackH;
};
Thumb ComputeThumb(const UiScroll& st, const UiRect& r, float total)
{
    const float maxScroll = std::max(1.0f, total - r.h);
    const float h = std::max(14.0f, r.h * r.h / total);
    const float travel = r.h - h;
    return {r.Right() - 5.0f, r.y + travel * (st.offset / maxScroll), 5.0f, h, r.y, r.h};
}
} // namespace

float UiGui::BeginScroll(UiScroll& st, const UiRect& r, float total, float itemH)
{
    const float maxScroll = std::max(0.0f, total - r.h);
    if (maxScroll > 0.0f && Hover(r) && wheel != 0) st.offset -= static_cast<float>(wheel) * itemH * 1.5f;
    bool bar = maxScroll > 0.0f;
    if (bar)
    {
        const Thumb t = ComputeThumb(st, r, total);
        const UiRect hit{r.Right() - 9.0f, r.y, 9.0f, r.h};
        if (lmbPressed && hit.Contains(mx, my) && m_active == 0)
        {
            st.dragging = true;
            st.dragGrab = (my >= t.y && my <= t.y + t.h) ? my - t.y : t.h * 0.5f;
        }
        if (st.dragging)
        {
            if (lmbDown)
            {
                const float travel = std::max(1.0f, r.h - t.h);
                st.offset = (my - st.dragGrab - r.y) / travel * maxScroll;
            }
            else
                st.dragging = false;
        }
    }
    else
        st.dragging = false;
    st.offset = std::max(0.0f, std::min(maxScroll, st.offset));
    return bar ? r.w - 8.0f : r.w;
}

void UiGui::EndScroll(UiScroll& st, const UiRect& r, float total)
{
    if (total <= r.h) return;
    const Thumb t = ComputeThumb(st, r, total);
    Rect({t.x, t.trackY, t.w, t.trackH}, UiColor::Rgb(0x8A5A32, 70), 2);
    Rect({t.x, t.y, t.w, t.h}, st.dragging ? UiTheme::woodTop : UiTheme::woodMid, 2, UiTheme::woodDark, 1);
}

// ---- items ----
UiTooltip UiGui::ItemTooltip(ItemId id, int count)
{
    UiTooltip t;
    if (id == ITEM_NONE) return t;
    const ItemDef& d = Items::Get(id);
    t.title = d.name;
    if (count > 1) t.title += " x" + std::to_string(count);
    t.titleColor = d.rarity > 0 ? UiTheme::RarityColor(d.rarity) : UiTheme::textLight;
    t.Add(ItemCategoryName(d.category), Rgb(0xB9C8E8));
    if (!d.description.empty()) t.Add(d.description);
    char buf[96];
    if (d.tool != ToolType::None)
    {
        std::snprintf(buf, sizeof(buf), "Tool tier %d", d.toolTier);
        t.Add(buf, Rgb(0xA8DDB5));
    }
    if (d.damage > 0.0f)
    {
        std::snprintf(buf, sizeof(buf), "Damage %.0f", d.damage);
        t.Add(buf, Rgb(0xF4A6B5));
    }
    if ((d.flags & ITEMF_EDIBLE) && (d.energy > 0.0f || d.health > 0.0f))
    {
        std::snprintf(buf, sizeof(buf), "+%.0f energy  +%.0f health", d.energy, d.health);
        t.Add(buf, Rgb(0xA8DDB5));
    }
    if (d.flags & ITEMF_UNIQUE) t.Add("Key item", Rgb(0xFFD66B));
    else if (d.sellPrice > 0)
    {
        std::snprintf(buf, sizeof(buf), "Sells for %d coins", d.sellPrice);
        t.Add(buf, Rgb(0xFFD66B));
    }
    if (d.buyPrice > 0)
    {
        std::snprintf(buf, sizeof(buf), "Costs %d coins", d.buyPrice);
        t.Add(buf, Rgb(0xFFD66B));
    }
    t.valid = true;
    return t;
}

bool UiGui::HandleDrag(ItemStack& st, int button, const UiSlotOptions& opt)
{
    bool changed = false;
    if (held.Empty())
    {
        if (st.Empty()) return false;
        if (button == 0)
        {
            held = st;
            st = ItemStack{};
        }
        else
        {
            const int take = (st.count + 1) / 2;
            held = st;
            held.count = take;
            st.count -= take;
            if (st.count <= 0) st = ItemStack{};
        }
        changed = true;
    }
    else
    {
        if (opt.accept && !opt.accept(held)) return false;
        if (st.Empty())
        {
            const int n = button == 0 ? held.count : 1;
            st = held;
            st.count = n;
            held.count -= n;
            if (held.count <= 0) held = ItemStack{};
            changed = true;
        }
        else if (st.id == held.id && st.data == held.data)
        {
            const int room = std::max(1, Items::Get(st.id).maxStack) - st.count;
            const int n = std::min(room, button == 0 ? held.count : 1);
            if (n > 0)
            {
                st.count += n;
                held.count -= n;
                if (held.count <= 0) held = ItemStack{};
                changed = true;
            }
        }
        else if (button == 0)
        {
            std::swap(st, held);
            changed = true;
        }
    }
    if (changed) PostUiSound("ui.click", 0.5f);
    return changed;
}

UiSlotResult UiGui::ItemSlot(const UiRect& r, ItemStack& stack, const UiSlotOptions& opt)
{
    UiSlotResult res;
    res.hovered = Hover(r) && m_active == 0;
    const bool filled = !stack.Empty();
    const int rarity = opt.rarityOverride != -2 ? opt.rarityOverride : (filled ? Items::Get(stack.id).rarity : -1);
    SlotBox(r, res.hovered, opt.selected, rarity);
    if (filled)
    {
        const float pad = 2.0f;
        Item(r.x + pad, r.y + pad, r.w - 2 * pad, stack.id, stack.count, opt.tint);
    }
    if (opt.hotkey) Text(r.x + 2.0f, r.y + 1.5f, opt.hotkey, 0.75f, UiTheme::textDim);

    if (res.hovered && (lmbPressed || rmbPressed))
    {
        res.button = lmbPressed ? 0 : 1;
        res.shift = shift;
        if (!opt.readOnly && !(shift && res.button == 0)) res.changed = HandleDrag(stack, res.button, opt);
    }
    if (res.hovered && opt.tooltip && held.Empty() && !stack.Empty()) SetTooltip(ItemTooltip(stack.id, stack.count));
    return res;
}

void UiGui::ReturnHeld(Inventory& inv)
{
    if (held.Empty()) return;
    const int left = inv.Add(held.id, held.count, held.data);
    if (left > 0 && ctx) ctx->Toast("Your bag is full!", 0xFF8080FFu);
    held = ItemStack{};
}

void UiGui::DrawTooltip()
{
    if (!m_tip.valid) return;
    using namespace UiTheme;
    const float maxW = 150.0f;
    std::vector<std::string> lines;
    std::vector<uint32_t> cols;
    for (size_t i = 0; i < m_tip.lines.size(); ++i)
        for (const std::string& l : UiWrapText(m_tip.lines[i], maxW, 0.75f))
        {
            lines.push_back(l);
            cols.push_back(i < m_tip.lineColors.size() ? m_tip.lineColors[i] : Rgb(0xE8D5B0));
        }
    float w = TextW(m_tip.title, 1.0f);
    for (const std::string& l : lines) w = std::max(w, TextW(l, 0.75f));
    const float h = 10.0f + (lines.empty() ? 0.0f : 3.0f) + 8.0f * static_cast<float>(lines.size()) + 6.0f;
    UiRect r{mx + 9.0f, my + 11.0f, w + 14.0f, h + 4.0f};
    if (r.Right() > m_w - 2.0f) r.x = std::max(2.0f, mx - 9.0f - r.w);
    if (r.Bottom() > m_h - 2.0f) r.y = std::max(2.0f, m_h - 2.0f - r.h);
    Plate(r, 4.0f);
    Text(r.x + 7.0f, r.y + 5.0f, m_tip.title, 1.0f, m_tip.titleColor, 0, textShadow);
    float y = r.y + 5.0f + 11.0f;
    for (size_t i = 0; i < lines.size(); ++i, y += 8.0f) Text(r.x + 7.0f, y, lines[i], 0.75f, cols[i], 0, textShadow);
}

// ---------------------------------------------------------------------------------------------
// WidgetScreen
// ---------------------------------------------------------------------------------------------
bool WidgetScreen::Update(GameContext& ctx, const InputState& input, float dt)
{
    m_list.Clear();
    m_gui.Begin(ctx, input, dt, m_list);
    m_gui.Dim(backdrop);
    const bool keep = Build(ctx, m_gui, dt);
    m_gui.End();
    return keep;
}

void WidgetScreen::Draw(const GameContext&, UiDrawList& ui, int, int) { ui.Append(m_list); }

void WidgetScreen::OnClose(GameContext& ctx)
{
    if (ctx.inventory) m_gui.ReturnHeld(*ctx.inventory);
}

// ---------------------------------------------------------------------------------------------
// Dialogue
// ---------------------------------------------------------------------------------------------
void UiDialogueBox::Start(const std::string& speaker, const std::string& text, const std::vector<std::string>& choices,
                          const UiImage* portrait, uint32_t portraitColor)
{
    m_speaker = speaker;
    m_text = text;
    m_choices = choices;
    m_portrait = portrait;
    m_portraitColor = portraitColor;
    m_shown = 0.0f;
    m_time = 0.0f;
    m_lastBlip = 0;
    m_active = true;
}

int UiDialogueBox::Show(UiGui& g, float dt)
{
    using namespace UiTheme;
    if (!m_active) return kNone;
    m_time += dt;
    if (!TextDone()) m_shown = std::min(static_cast<float>(m_text.size()), m_shown + dt * charsPerSecond);
    if (static_cast<int>(m_shown) / 3 > m_lastBlip)
    {
        m_lastBlip = static_cast<int>(m_shown) / 3;
        PostUiSound("ui.click", 0.1f);
    }

    const float w = std::min(g.Width() - 40.0f, 440.0f), h = 74.0f;
    // Sits above the hotbar and the health / energy bars (bottom ~56 logical px).
    const UiRect r{std::floor((g.Width() - w) * 0.5f), g.Height() - h - 60.0f, w, h};
    g.Panel(r);

    // Portrait.
    const UiRect pr{r.x + 9.0f, r.y + 9.0f, 52.0f, 52.0f};
    g.Card(pr);
    if (m_portrait && m_portrait->width > 0) g.Image(pr.Inset(2), m_portrait, 0xFFFFFFFFu);
    else
    {
        g.Rect(pr.Inset(3), UiColor::Mix(m_portraitColor, Rgb(0xFFFFFF), 0.25f), 3, 0, 0, m_portraitColor);
        g.TextIn(pr, m_speaker.empty() ? "?" : m_speaker.substr(0, 1), 3.0f, UiColor::Shade(m_portraitColor, 0.55f), 1, 0);
    }
    // Name ribbon.
    if (!m_speaker.empty())
    {
        const float nw = g.TextW(m_speaker, 1.0f) + 18.0f;
        const UiRect nr{r.x + 14.0f, r.y - 8.0f, nw, 15.0f};
        g.Shadow(nr, 4, 4, shadow, 2);
        g.Rect(nr, woodDark, 5);
        g.Rect(nr.Inset(1), woodTop, 4, 0, 0, woodBottom);
        g.TextIn(nr, m_speaker, 1.0f, textLight, 1, textShadow);
    }

    // Typewriter text: wrap the full text first so words don't jump around while typing.
    const UiRect tr{r.x + 68.0f, r.y + 11.0f, r.w - 80.0f, h - 20.0f};
    const std::vector<std::string> lines = UiWrapText(m_text, tr.w, 1.0f);
    int budget = static_cast<int>(m_shown);
    float y = tr.y;
    for (const std::string& l : lines)
    {
        if (budget <= 0) break;
        const int n = std::min(static_cast<int>(l.size()), budget);
        g.Text(tr.x, y, l.substr(0, static_cast<size_t>(n)), 1.0f, text);
        budget -= static_cast<int>(l.size()) + 1;
        y += 12.0f;
    }

    int result = kNone;
    const bool advance = (g.lmbPressed && g.Hover(r)) || g.KeyPressed('E') || g.KeyPressed(' ') || g.KeyPressed(0x0D);
    if (!TextDone())
    {
        if (advance) Skip();
    }
    else if (m_choices.empty())
    {
        const float bob = std::sin(m_time * 6.0f) * 1.5f;
        g.Text(r.Right() - 18.0f, r.Bottom() - 16.0f + bob, "v", 1.0f, woodMid);
        if (advance)
        {
            m_active = false;
            result = kAdvance;
        }
    }
    else
    {
        float by = r.y - 6.0f;
        for (int i = static_cast<int>(m_choices.size()) - 1; i >= 0; --i)
        {
            const std::string& c = m_choices[static_cast<size_t>(i)];
            const float bw = std::max(60.0f, g.TextW(c, 1.0f) + 28.0f);
            by -= 19.0f;
            const UiRect b{r.Right() - bw - 6.0f, by, bw, 17.0f};
            if (g.Button(b, c, i == 0 ? UiButtonStyle::Primary : UiButtonStyle::Normal) || g.KeyPressed('1' + i))
            {
                result = i;
                m_active = false;
            }
        }
    }
    return result;
}

DialogueScreen::DialogueScreen(std::string speaker, std::vector<std::string> pages, std::vector<std::string> choices,
                               std::function<void(int)> onDone, const UiImage* portrait, uint32_t portraitColor)
    : m_speaker(std::move(speaker)), m_pages(std::move(pages)), m_choices(std::move(choices)),
      m_onDone(std::move(onDone)), m_portrait(portrait), m_portraitColor(portraitColor)
{
    backdrop = 0.0f;
    if (m_pages.empty()) m_pages.push_back("...");
}

bool DialogueScreen::Build(GameContext&, UiGui& gui, float dt)
{
    if (!m_box.Active() && m_onDone)
    {
        const bool last = m_page + 1 >= m_pages.size();
        m_box.Start(m_speaker, m_pages[m_page], last ? m_choices : std::vector<std::string>{}, m_portrait, m_portraitColor);
    }
    const int r = m_box.Show(gui, dt);
    if (r == UiDialogueBox::kAdvance)
    {
        if (++m_page >= m_pages.size())
        {
            auto cb = std::move(m_onDone);
            m_onDone = nullptr;
            if (cb) cb(-1);
            return false;
        }
    }
    else if (r >= 0)
    {
        auto cb = std::move(m_onDone);
        m_onDone = nullptr;
        if (cb) cb(r);
        return false;
    }
    return m_onDone != nullptr;
}

void OpenDialogue(GameContext& ctx, const std::string& speaker, const std::vector<std::string>& pages,
                  const std::vector<std::string>& choices, std::function<void(int)> onDone, const UiImage* portrait,
                  uint32_t portraitColor)
{
    if (ctx.ui)
        ctx.ui->Open(std::make_unique<DialogueScreen>(speaker, pages, choices, std::move(onDone), portrait, portraitColor),
                     ctx);
}

// ---------------------------------------------------------------------------------------------
// Confirm dialog
// ---------------------------------------------------------------------------------------------
ConfirmDialog::ConfirmDialog(std::string title, std::string message, std::function<void(bool)> onAnswer, std::string yes,
                             std::string no)
    : m_title(std::move(title)), m_message(std::move(message)), m_yes(std::move(yes)), m_no(std::move(no)),
      m_onAnswer(std::move(onAnswer))
{
    backdrop = 0.5f;
}

void ConfirmDialog::OnClose(GameContext& ctx)
{
    WidgetScreen::OnClose(ctx);
    if (!m_answered)
    {
        m_answered = true;
        if (m_onAnswer) m_onAnswer(false);
    }
}

bool ConfirmDialog::Build(GameContext&, UiGui& g, float)
{
    const std::vector<std::string> lines = UiWrapText(m_message, 190.0f, 1.0f);
    const float h = 62.0f + 12.0f * static_cast<float>(lines.size());
    const UiRect r = g.Center(220.0f, h);
    g.Panel(r, m_title.c_str());
    float y = r.y + 16.0f;
    for (const std::string& l : lines)
    {
        g.Text(r.CenterX(), y, l, 1.0f, UiTheme::text, 1);
        y += 12.0f;
    }
    const float by = r.Bottom() - 26.0f;
    const bool yes = g.Button({r.CenterX() - 78.0f, by, 70.0f, 18.0f}, m_yes, UiButtonStyle::Primary);
    const bool no = g.Button({r.CenterX() + 8.0f, by, 70.0f, 18.0f}, m_no, UiButtonStyle::Wood);
    if (yes || no)
    {
        m_answered = true;
        if (m_onAnswer) m_onAnswer(yes);
        return false;
    }
    return true;
}

void OpenConfirm(GameContext& ctx, const std::string& title, const std::string& message,
                 std::function<void(bool)> onAnswer, const std::string& yes, const std::string& no)
{
    if (ctx.ui) ctx.ui->Open(std::make_unique<ConfirmDialog>(title, message, std::move(onAnswer), yes, no), ctx);
}

// ---------------------------------------------------------------------------------------------
// Toasts
// ---------------------------------------------------------------------------------------------
void UiDrawToasts(UiPainter& p, const std::vector<UiManager::ToastMsg>& toasts)
{
    using namespace UiTheme;
    float y = p.Height() - 76.0f;
    for (auto it = toasts.rbegin(); it != toasts.rend(); ++it)
    {
        const float a = std::min(1.0f, std::min(it->time * 6.0f, (it->duration - it->time) * 2.0f));
        if (a <= 0.0f) continue;
        const float slide = (1.0f - std::min(1.0f, it->time * 5.0f));
        const float w = p.TextW(it->text, 1.0f) + 22.0f;
        const UiRect r{std::floor((p.Width() - w) * 0.5f), y + slide * 8.0f, w, 16.0f};
        p.Shadow(r, 5, 5, UiColor::Alpha(Rgb(0x1A0E05, 90), a), 2);
        p.Rect(r, UiColor::Alpha(Rgb(0x3A2818, 235), a), 5, UiColor::Alpha(Rgb(0xE9CF9F, 170), a), 1,
               UiColor::Alpha(Rgb(0x2A1B0E, 235), a));
        p.TextIn(r, it->text, 1.0f, UiColor::Alpha(it->color | 0xFF000000u, a), 1, UiColor::Alpha(textShadow, a));
        y -= 19.0f;
    }
}
