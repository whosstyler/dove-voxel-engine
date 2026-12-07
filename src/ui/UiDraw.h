#pragma once
#include <cstdint>
#include <string>
#include <vector>

// ---------------------------------------------------------------------------------------------
// Retained list of 2D draw commands for one frame, built by game/UI code and drawn by HudRenderer onto
// the back buffer after post-processing (pixel coordinates, origin top-left, y down). Colours are sRGB
// RGBA8 (R in the low byte, 0xAABBGGRR) as everywhere else.
// Text uses the built-in pixel font: glyph cell = 8 * scale pixels; '\n' starts a new line (line step =
// 10 * scale). Fractional scales are fine (the font is sampled "sharp bilinear").
// Most code should not use this directly but the scaled helpers in ui/Widgets.h (UiPainter / Gui).
// ---------------------------------------------------------------------------------------------
inline uint32_t NextUiImageUid()
{
    static uint32_t counter = 0;
    return ++counter;
}

struct UiImage
{
    int width = 0, height = 0;
    std::vector<uint32_t> pixels; // sRGB RGBA8, row-major
    uint32_t version = 0;         // bump after changing pixels; the renderer re-uploads when it changes
    uint32_t uid = NextUiImageUid(); // lets the renderer tell a new image from a dead one at the same address
};

enum class UiCmdType : uint8_t
{
    Rect,     // filled (rounded) rectangle with optional border and vertical gradient
    Text,
    ItemIcon, // item icon (block isometric / sprite) with optional stack count
    Image,    // UiImage (maps, portraits)
    PushClip,
    PopClip,
    Shadow    // soft drop shadow of a rounded box (x,y,w,h = the box; border = softness in pixels)
};

struct UiCmd
{
    UiCmdType type = UiCmdType::Rect;
    float x = 0, y = 0, w = 0, h = 0;
    uint32_t color = 0xFFFFFFFFu;  // fill / text / tint
    uint32_t color2 = 0;           // Rect: bottom gradient colour (0 = same as color); Text: shadow colour
    uint32_t borderColor = 0;
    float radius = 0, border = 0;  // Rect corner radius and border width (pixels); Image: rounded mask radius
    float scale = 1;               // Text scale (glyph = 8*scale px)
    int align = 0;                 // Text: 0 left, 1 centre, 2 right (relative to x)
    uint16_t item = 0;             // ItemIcon: ItemId
    int count = 0;                 // ItemIcon: stack count drawn bottom-right when > 1
    const UiImage* image = nullptr; // Image (must stay alive until the frame is rendered)
    uint32_t textOffset = 0, textLength = 0; // into UiDrawList::text
    float u0 = 0, v0 = 0, u1 = 1, v1 = 1;    // Image: sub-rectangle of the image
    float angle = 0;                          // Image: rotation (radians, clockwise) around its centre
};

class UiDrawList
{
public:
    void Clear()
    {
        cmds.clear();
        text.clear();
        replacesHotbar = false;
    }
    void Rect(float x, float y, float w, float h, uint32_t color, float radius = 0, uint32_t borderColor = 0,
              float border = 0, uint32_t bottomColor = 0)
    {
        UiCmd c;
        c.type = UiCmdType::Rect;
        c.x = x, c.y = y, c.w = w, c.h = h;
        c.color = color;
        c.color2 = bottomColor;
        c.radius = radius;
        c.borderColor = borderColor;
        c.border = border;
        cmds.push_back(c);
    }
    // Soft shadow under a rounded box (draw before the box, offset by the caller).
    void Shadow(float x, float y, float w, float h, float radius, float softness, uint32_t color)
    {
        UiCmd c;
        c.type = UiCmdType::Shadow;
        c.x = x, c.y = y, c.w = w, c.h = h;
        c.color = color;
        c.radius = radius;
        c.border = softness;
        cmds.push_back(c);
    }
    void Text(float x, float y, const char* str, float scale = 2.0f, uint32_t color = 0xFFFFFFFFu, int align = 0,
              uint32_t shadow = 0x80000000u)
    {
        UiCmd c;
        c.type = UiCmdType::Text;
        c.x = x, c.y = y;
        c.scale = scale;
        c.color = color;
        c.color2 = shadow;
        c.align = align;
        c.textOffset = static_cast<uint32_t>(text.size());
        text += str ? str : "";
        c.textLength = static_cast<uint32_t>(text.size()) - c.textOffset;
        cmds.push_back(c);
    }
    void ItemIcon(float x, float y, float size, uint16_t item, int count = 0, uint32_t tint = 0xFFFFFFFFu)
    {
        UiCmd c;
        c.type = UiCmdType::ItemIcon;
        c.x = x, c.y = y, c.w = c.h = size;
        c.item = item;
        c.count = count;
        c.color = tint;
        cmds.push_back(c);
    }
    void Image(float x, float y, float w, float h, const UiImage* img, uint32_t tint = 0xFFFFFFFFu)
    {
        UiCmd c;
        c.type = UiCmdType::Image;
        c.x = x, c.y = y, c.w = w, c.h = h;
        c.image = img;
        c.color = tint;
        cmds.push_back(c);
    }
    // Image with a sub-rectangle (u0,v0)-(u1,v1), a rotation around its centre and an optional rounded mask.
    void ImageEx(float x, float y, float w, float h, const UiImage* img, uint32_t tint, float angle = 0.0f,
                 float maskRadius = 0.0f, float u0 = 0.0f, float v0 = 0.0f, float u1 = 1.0f, float v1 = 1.0f)
    {
        UiCmd c;
        c.type = UiCmdType::Image;
        c.x = x, c.y = y, c.w = w, c.h = h;
        c.image = img;
        c.color = tint;
        c.angle = angle;
        c.radius = maskRadius;
        c.u0 = u0, c.v0 = v0, c.u1 = u1, c.v1 = v1;
        cmds.push_back(c);
    }
    void PushClip(float x, float y, float w, float h)
    {
        UiCmd c;
        c.type = UiCmdType::PushClip;
        c.x = x, c.y = y, c.w = w, c.h = h;
        cmds.push_back(c);
    }
    void PopClip()
    {
        UiCmd c;
        c.type = UiCmdType::PopClip;
        cmds.push_back(c);
    }
    // Appends all commands of another list (its text is re-based).
    void Append(const UiDrawList& o)
    {
        const uint32_t base = static_cast<uint32_t>(text.size());
        text += o.text;
        const size_t first = cmds.size();
        cmds.insert(cmds.end(), o.cmds.begin(), o.cmds.end());
        for (size_t i = first; i < cmds.size(); ++i)
            if (cmds[i].type == UiCmdType::Text) cmds[i].textOffset += base;
        replacesHotbar = replacesHotbar || o.replacesHotbar;
    }

    // Pixel width of the longest line of `str` at `scale` (fixed-width font: 8 * scale per glyph).
    static float TextWidth(const char* str, float scale = 2.0f)
    {
        int best = 0, cur = 0;
        for (const char* p = str; p && *p; ++p)
        {
            if (*p == '\n')
            {
                best = cur > best ? cur : best;
                cur = 0;
            }
            else
                ++cur;
        }
        best = cur > best ? cur : best;
        return static_cast<float>(best) * 8.0f * scale;
    }
    // Pixel height of all lines of `str` (line step 10 * scale, last line 8 * scale).
    static float TextHeight(const char* str, float scale = 2.0f)
    {
        int lines = 1;
        for (const char* p = str; p && *p; ++p)
            if (*p == '\n') ++lines;
        return (static_cast<float>(lines - 1) * 10.0f + 8.0f) * scale;
    }

    std::vector<UiCmd> cmds;
    std::string text;
    // Set by the HUD system every frame: the renderer's old block-only hotbar is hidden.
    bool replacesHotbar = false;
};
