#pragma once
#include "core/MathTypes.h"
#include "game/Entity.h"
#include "game/Items.h"

// ---------------------------------------------------------------------------------------------
// First-person held item: the right arm with a sleeve and fist holding the selected item, drawn as
// BOX_VIEW_SPACE boxes (view space: +Z forward, +Y up, +X right, metres). Items with a pixel sprite are
// extruded into one box per pixel (tools, food, ingots...), blocks become a small textured cube, everything
// else a coloured plaque.
// ---------------------------------------------------------------------------------------------
namespace Cozy
{
enum class SwingKind : int
{
    Chop,  // overhead strike (pickaxe, axe, shovel, sword)
    Hoe,   // heavy downward swing
    Pour,  // watering can tilt
    Eat,   // lift towards the mouth
    Poke,  // short forward jab (placing, interacting)
    Count
};

struct HeldPose
{
    float swing = -1.0f; // 0..1 progress of the running swing, < 0 = none
    SwingKind kind = SwingKind::Chop;
    float equip = 1.0f;  // 0 lowered .. 1 raised (item switch animation)
    float bobPhase = 0.0f, bobAmp = 0.0f;
    float swayX = 0.0f, swayY = 0.0f; // lag behind mouse movement
    float time = 0.0f;
};

// Moment of a swing (0..1) at which it hits.
constexpr float SWING_IMPACT = 0.5f;

// Appends the boxes (and a light for glowing items) for the held item. eye/yaw/pitch place the light.
void BuildHeldItem(const HeldPose& pose, ItemId item, RenderList& out, const Vec3& eye, float yaw, float pitch);
} // namespace Cozy
