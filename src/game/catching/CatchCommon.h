#pragma once
// Helpers shared by the fishing and bug systems: easing, thin oriented boxes (fishing line), the catch-reveal
// cards and the "NEW" discovery toast drawn on the HUD.
#include <cmath>

#include "core/MathTypes.h"
#include "game/Entity.h"
#include "game/Items.h"
#include "render/RenderBox.h"

class UiPainter;

namespace Catch
{
inline float EaseOutCubic(float t) { t = Saturate(t); return 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t); }
inline float EaseInCubic(float t) { t = Saturate(t); return t * t * t; }
inline float EaseOutBack(float t)
{
    t = Saturate(t);
    const float c1 = 1.70158f, c3 = c1 + 1.0f;
    const float u = t - 1.0f;
    return 1.0f + c3 * u * u * u + c1 * u * u;
}
inline float EaseInOut(float t) { t = Saturate(t); return t * t * (3.0f - 2.0f * t); }

// Small deterministic random source.
struct Rng
{
    uint32_t s = 0x9E3779B9u;
    explicit Rng(uint32_t seed = 1) : s(seed * 2654435761u + 0x7F4A7C15u) {}
    uint32_t Next()
    {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return s;
    }
    float F() { return static_cast<float>(Next() & 0xFFFFFFu) / 16777216.0f; }
    float Range(float a, float b) { return a + (b - a) * F(); }
    int Int(int n) { return n <= 0 ? 0 : static_cast<int>(Next() % static_cast<uint32_t>(n)); }
};

// A thin box from a to b (cross-section th x th).
void PushSegment(std::vector<RenderBox>& out, const Vec3& a, const Vec3& b, float th, uint32_t color, uint8_t flags);

// ---- catch cards (HUD) ----
struct CatchCard
{
    ItemId item = ITEM_NONE;
    float size = 0.0f;      // cm (fish), 0 = none (bugs)
    bool isNew = false;     // first of its kind
    bool record = false;    // new personal best size
    int count = 0;          // lifetime catches of this kind (shown when > 1)
};
void PushCatchCard(const CatchCard& c);
void UpdateCatchCards(float dt);
void DrawCatchCards(UiPainter& p, float time);
void ClearCatchCards();
void HoldCatchCards(bool hold); // debug demos: keep the front card and toast on screen
} // namespace Catch
