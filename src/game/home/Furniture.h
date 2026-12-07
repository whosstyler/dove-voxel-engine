#pragma once
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include "core/MathTypes.h"
#include "game/Rig.h"

// ---------------------------------------------------------------------------------------------
// Furniture catalogue of the HomeSystem: every placeable piece (furniture.* / decor.* items) with its box
// model, footprint, mounting and behaviour. Models are built in model space (+Z = front):
//   Floor:   origin at the floor centre of the footprint, x in [-w/2, w/2], z in [-d/2, d/2], y up from 0.
//   Wall:    origin at the bottom centre of the cell on the wall surface, x in [-0.5, 0.5], y 0..1, z >= 0.
//   Ceiling: origin at the centre of the ceiling of the cell, hanging down (y <= 0).
// ItemDef::furnitureId = catalogue index + 1.
// ---------------------------------------------------------------------------------------------
namespace Home
{
enum class Mount : uint8_t
{
    Floor,
    Wall,
    Ceiling
};

// What RMB on a placed piece does.
enum class Act : uint8_t
{
    None,
    Sit,      // sit down (seatY)
    Sleep,    // sleep until morning (at night)
    Light,    // toggle the light
    MusicBox, // toggle the tune
    Fire,     // light / put out the fire
    Kick      // poke it: windchime rings, snow globe swirls, parrot squawks, drum booms, wheel spins
};

enum FurnitureFlags : uint32_t
{
    FF_SOLID = 1 << 0,      // blocks the player
    FF_SURFACE = 1 << 1,    // small pieces can stand on top (topY)
    FF_SMALL = 1 << 2,      // can stand on surfaces (tables, shelves, dressers)
    FF_RUG = 1 << 3,        // lies flat; furniture may stand on it
    FF_LIGHT = 1 << 4,      // emits a point light while lit
    FF_ALWAYS_LIT = 1 << 5, // lit whenever switched on (not only at night)
    FF_ANIM = 1 << 6        // has an animated part (rebuilt every frame when near)
};

struct LightSpec
{
    float y = 0.5f, z = 0.0f; // model-space offset of the light
    float r = 1.0f, g = 0.7f, b = 0.4f;
    float radius = 7.0f;
    float flicker = 0.1f;
};

// Everything a model function needs; B/Bev/Glow push boxes in model space (root = placement transform).
struct ModelCtx
{
    std::vector<RenderBox>* out = nullptr;
    Mat34 root;
    bool lit = true;      // light / fire glowing
    bool on = true;       // switched on (music box playing, fire burning ...)
    float t = 0.0f;       // seconds (animation clock)
    float wind = 0.3f;    // 0..1
    float hour = 12.0f;   // in-game hour 0..24 (clocks, sunflowers)
    float kick = 0.0f;    // 0..1 decaying poke impulse
    float spin = 0.0f;    // accumulated spin angle (ship wheel)
    int season = 0;       // 0..3
    uint32_t seed = 1;    // per piece

    RenderBox& B(const Vec3& c, const Vec3& s, uint32_t col, uint8_t fl = BOX_NONE)
    {
        return PushBox(*out, root, c, s, col, fl);
    }
    RenderBox& BM(const Mat34& m, const Vec3& c, const Vec3& s, uint32_t col, uint8_t fl = BOX_NONE)
    {
        return PushBox(*out, root * m, c, s, col, fl);
    }
    // Box with chamfered edges (three overlapping boxes).
    void Bev(const Vec3& c, const Vec3& s, uint32_t col, float b = 0.025f) { BevM(Mat34(), c, s, col, b); }
    void BevM(const Mat34& m, const Vec3& c, const Vec3& s, uint32_t col, float b = 0.025f)
    {
        const float mn = std::fmin(s.x, std::fmin(s.y, s.z));
        if (b > mn * 0.3f) b = mn * 0.3f;
        const Mat34 r = root * m;
        PushBox(*out, r, c, Vec3(s.x, s.y - 2 * b, s.z - 2 * b), col);
        PushBox(*out, r, c, Vec3(s.x - 2 * b, s.y, s.z - 2 * b), col);
        PushBox(*out, r, c, Vec3(s.x - 2 * b, s.y - 2 * b, s.z), col);
    }
    // Self-lit part while lit, a darker unlit tone otherwise.
    RenderBox& Glow(const Vec3& c, const Vec3& s, uint32_t col, uint8_t em = 180) { return GlowM(Mat34(), c, s, col, em); }
    RenderBox& GlowM(const Mat34& m, const Vec3& c, const Vec3& s, uint32_t col, uint8_t em = 180)
    {
        if (lit)
        {
            RenderBox& b = PushBox(*out, root * m, c, s, col, BOX_EMISSIVE | BOX_NO_SHADOW);
            b.emissive = em;
            b.pixelDensity = 0.0f;
            return b;
        }
        return PushBox(*out, root * m, c, s, ShadeColor(col, 0.62f), BOX_NO_SHADOW);
    }
};

using ModelFn = void (*)(ModelCtx&);

struct FurnitureDef
{
    std::string key;  // item key ("furniture.rustic_bed")
    std::string name;
    std::string desc;
    std::string set;  // "Rustic", "Cherry Blossom", "Snowy Cabin", "Seaside", "Jungle", "Crystal", "Cozy"
    int price = 100;  // shop price; sells for a quarter
    int w = 1, d = 1; // footprint in cells (model x / z)
    float h = 1.0f;   // height in blocks
    Mount mount = Mount::Floor;
    uint32_t flags = 0;
    Act act = Act::None;
    float seatY = 0.5f; // Sit / Sleep: model-space height of the seat
    float topY = 1.0f;  // FF_SURFACE: height of the top
    LightSpec light;
    const char* cue = nullptr; // Act::Kick sound
    ModelFn build = nullptr;   // static part
    ModelFn anim = nullptr;    // animated part (FF_ANIM), may be null

    bool Decor() const { return key.rfind("decor.", 0) == 0; }
    int Cells() const { return h <= 1.05f ? 1 : static_cast<int>(std::ceil(h - 0.05f)); }
};

const std::vector<FurnitureDef>& Catalog();
// furnitureId (index + 1) -> definition, null if out of range.
const FurnitureDef* Find(uint16_t furnitureId);
const FurnitureDef* FindKey(const std::string& key);
inline uint16_t IdOf(const FurnitureDef& d) { return static_cast<uint16_t>(&d - Catalog().data() + 1); }

// Builds the full model (static + animated part).
void BuildModel(const FurnitureDef& d, ModelCtx& m);
// Registers the furniture.* / decor.* items with procedural icons rendered from the models.
void RegisterItems();
} // namespace Home
