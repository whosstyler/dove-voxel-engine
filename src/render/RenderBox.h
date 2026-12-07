#pragma once
#include <cstdint>

// ---------------------------------------------------------------------------------------------
// Everything that is not terrain (creatures, NPCs, mobs, bosses, furniture, dropped items, held items,
// props) is drawn as a list of lit, shadowed boxes: the voxel-art look of the blocks, at any size and
// orientation. A box is the unit cube [-0.5, 0.5]^3 transformed by `m` (row-major 3x4 affine; world =
// m * (local, 1), so the columns 0-2 hold the scaled axes and column 3 the centre).
// The Renderer draws them instanced in the opaque pass (alpha < 255 -> a sorted translucent pass), casts
// shadows, applies the same lighting/fog/wetness as the terrain, and adds a subtle per-voxel pixel noise
// (pixelDensity) so flat-coloured boxes read as pixel art.
// ---------------------------------------------------------------------------------------------
enum RenderBoxFlags : uint8_t
{
    BOX_NONE = 0,
    BOX_EMISSIVE = 1 << 0,   // colour is self-lit; `emissive` scales it (eyes, crystals, jellyfish, lanterns)
    BOX_NO_SHADOW = 1 << 1,  // does not cast shadows (tiny parts, effects)
    BOX_VIEW_SPACE = 1 << 2, // m is in view space (first-person held item / hands), drawn after the scene, own depth
    BOX_UNLIT = 1 << 3,      // flat colour (UI-like markers, effects)
    BOX_WAVING = 1 << 4,     // sways with the wind like leaves (hanging plants on props)
    BOX_OUTLINE = 1 << 5     // highlighted (interaction target): soft rim glow
};

struct RenderBox
{
    float m[3][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}};
    uint32_t color = 0xFFFFFFFFu; // sRGB RGBA8, R in the low byte (0xAABBGGRR); alpha < 255 = translucent
    uint16_t texLayer = 0xFFFF;   // block texture-array layer modulating the colour on every face; 0xFFFF = none
    uint8_t flags = BOX_NONE;     // RenderBoxFlags
    uint8_t emissive = 0;         // emission strength 0..255 (BOX_EMISSIVE): 255 = ~4x HDR boost
    float flash = 0.0f;           // 0..1 white hit flash
    float pixelDensity = 8.0f;    // pixel-noise cells per world unit (0 = smooth)
};

// Dynamic point light (lanterns, campfires, crystals, glowing creatures, spells). The renderer uses the
// nearest MAX_POINT_LIGHTS to the camera; no shadows. Block light from emissive blocks is separate (baked).
constexpr int MAX_POINT_LIGHTS = 64;
struct PointLight
{
    float pos[3] = {};
    float radius = 8.0f;       // falloff reaches zero here (world units)
    float color[3] = {1, 1, 1}; // linear HDR colour (intensity included)
    float flicker = 0.0f;       // 0..1 random flicker amount (fire)
};

inline uint32_t PackColor(float r, float g, float b, float a = 1.0f)
{
    auto c = [](float v) { return static_cast<uint32_t>((v < 0 ? 0 : v > 1 ? 1 : v) * 255.0f + 0.5f); };
    return c(r) | (c(g) << 8) | (c(b) << 16) | (c(a) << 24);
}
inline constexpr uint32_t RGBA8(uint32_t r, uint32_t g, uint32_t b, uint32_t a = 255)
{
    return r | (g << 8) | (b << 16) | (a << 24);
}
