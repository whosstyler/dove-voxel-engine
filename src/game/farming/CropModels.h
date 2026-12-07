#pragma once
#include <cstdint>
#include <vector>

#include "core/MathTypes.h"
#include "render/RenderBox.h"

// ---------------------------------------------------------------------------------------------
// Box models of crops (per type, growth stage and withered flag) and of the wild forage. A model is built
// once into a vector of ModelBox (relative to the tile: x/z = tile centre, y = soil surface) and cached;
// per frame each tile only transforms the cached boxes (yaw, scale, wind sway, pop animation).
// ---------------------------------------------------------------------------------------------
namespace Farm
{
constexpr int CROP_STAGES = 5; // 0 sprout, 1 young, 2 leafy, 3 flowering / unripe, 4 ripe

struct ModelBox
{
    float c[3];  // centre
    float e0[3]; // full edge vectors (box = unit cube transformed by [e0 e1 e2 | c])
    float e1[3];
    float e2[3];
    uint32_t color;   // 0xAABBGGRR
    uint8_t flags;    // RenderBoxFlags
    uint8_t emissive;
    bool fine;  // dropped at a distance
    bool fruit; // the harvestable part: golden tint, ripe sparkle
};

struct CropModel
{
    std::vector<ModelBox> boxes; // coarse boxes first, then the fine ones
    size_t coarseCount = 0;
    float height = 0.5f; // top of the model
    float radius = 0.3f; // horizontal half extent
};

// Builds boxes with a small vocabulary of shapes (also used by the foraging models).
struct ModelBuilder
{
    std::vector<ModelBox> boxes;
    uint32_t rng = 1;
    bool withered = false; // colours go dry and brown

    explicit ModelBuilder(uint32_t seed = 1) : rng(seed * 2654435761u + 12345u) {}
    float Rand();                       // 0..1
    float Rand(float a, float b) { return a + (b - a) * Rand(); }
    // 0xRRGGBB -> packed colour with a little per-box variation (and the withered look when set).
    uint32_t Col(uint32_t rgb, float shade = 1.0f, float jitter = 0.05f);

    ModelBox& Box(const Vec3& c, const Vec3& e0, const Vec3& e1, const Vec3& e2, uint32_t col, bool fine = false,
                  bool fruit = false, uint8_t flags = 0, uint8_t emissive = 0);
    // Axis-aligned (then yawed) cuboid of the given size.
    ModelBox& Cube(const Vec3& c, const Vec3& size, float yaw, uint32_t col, bool fine = false, bool fruit = false,
                   uint8_t flags = 0, uint8_t emissive = 0);
    // Thin square stick from a to b.
    ModelBox& Stem(const Vec3& a, const Vec3& b, float thickness, uint32_t col, bool fine = false, bool fruit = false);
    // Flat leaf growing from `base`, horizontal direction `yaw`, elevation `pitch` (radians), optionally drooping.
    void Leaf(const Vec3& base, float yaw, float pitch, float len, float width, uint32_t col, bool fine = false,
              float droop = 0.0f, float thickness = 0.014f);
    // Rounded clump of foliage: two overlapping cubes (one turned 45 degrees).
    void Blob(const Vec3& c, float radius, uint32_t col, bool fine = false, bool fruit = false);

    // Orders coarse before fine and fills the extents.
    void Finish(CropModel& out);
};

// Cached model for crop `cropIdx` (index into Crops()) at `stage` (0..4).
const CropModel& GetCropModel(int cropIdx, int stage, bool withered);
} // namespace Farm
