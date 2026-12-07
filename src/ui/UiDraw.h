#pragma once
#include <cstdint>
#include <string>
#include <vector>

// ---------------------------------------------------------------------------------------------
// Retained list of 2D draw commands for one frame, built by game/UI code and drawn by HudRenderer onto
// the back buffer after post-processing (pixel coordinates, origin top-left, y down). Colours are sRGB
// RGBA8 (R in the low byte, 0xAABBGGRR) as everywhere else.
// Text uses the built-in pixel font: glyph cell = 8 * scale pixels; '\n' starts a new line.
// ---------------------------------------------------------------------------------------------
struct UiImage
{
    int width = 0, height = 0;
    std::vector<uint32_t> pixels; // sRGB RGBA8, row-major
    uint32_t version = 0;         // bump after changing pixels; the renderer re-uploads when it changes
};

enum class UiCmdType : uint8_t
{
    Rect,     // filled (rounded) rectangle with optional border and vertical gradient
    Text,
    ItemIcon, // item icon (block isometric / sprite) with optional stack count
    Image,    // UiImage (maps, portraits)
    PushClip,
    PopClip
};

struct UiCmd
{
    UiCmdType type = UiCmdType::Rect;
    float x = 0, y = 0, w = 0, h = 0;
    uint32_t color = 0xFFFFFFFFu;  // fill / text / tint
    uint32_t color2 = 0;           // Rect: bottom gradient colour (0 = same as color); Text: shadow colour
    uint32_t borderColor = 0;
    float radius = 0, border = 0;  // Rect corner radius and border width (pixels)
    float scale = 1;               // Text scale (glyph = 8*scale px)
    int align = 0;                 // Text: 0 left, 1 centre, 2 right (relative to x)
    uint16_t item = 0;             // ItemIcon: ItemId
    int count = 0;                 // ItemIcon: stack count drawn bottom-right when > 1
    const UiImage* image = nullptr; // Image (must stay alive until the frame is rendered)
    uint32_t textOffset = 0, textLength = 0; // into UiDrawList::text
};

class UiDrawList
{
public:
    void Clear()
    {
        cmds.clear();
        text.clear();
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

    std::vector<UiCmd> cmds;
    std::string text;
};
