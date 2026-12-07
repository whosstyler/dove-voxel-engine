#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

#include "core/MathTypes.h"
#include "game/GameState.h"
#include "game/GameSystem.h"
#include "game/Player.h"
#include "world/Block.h"
#include "world/World.h"

// ---------------------------------------------------------------------------------------------
// Shared helpers of the aquatic wildlife (fish schools, dolphins, whales, turtles, jellyfish, crabs, koi):
// a tiny RNG, angle maths, water-volume probing and view culling.
// ---------------------------------------------------------------------------------------------
namespace aqua
{
struct Rng
{
    uint32_t s = 0x9E3779B9u;
    Rng() = default;
    explicit Rng(uint32_t seed) : s(seed ? seed : 0x9E3779B9u) { Next(); Next(); }
    uint32_t Next()
    {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return s;
    }
    float F() { return static_cast<float>(Next() & 0xFFFFFFu) / 16777216.0f; }
    float Range(float a, float b) { return a + (b - a) * F(); }
    int Int(int a, int b) { return a + static_cast<int>(Next() % static_cast<uint32_t>(b - a + 1)); } // inclusive
    bool Chance(float p) { return F() < p; }
};

inline float Hash01(uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return static_cast<float>(x & 0xFFFFFFu) / 16777216.0f;
}

inline float WrapAngle(float a)
{
    while (a > PI) a -= 2.0f * PI;
    while (a < -PI) a += 2.0f * PI;
    return a;
}
inline float TurnToward(float cur, float target, float maxStep)
{
    return cur + Clamp(WrapAngle(target - cur), -maxStep, maxStep);
}
inline float YawOf(const Vec3& v) { return std::atan2(v.x, v.z); }
inline float HorizLen(const Vec3& v) { return std::sqrt(v.x * v.x + v.z * v.z); }
inline float HorizDist(const Vec3& a, const Vec3& b) { return HorizLen(a - b); }

// 0 (day) .. 1 (night); always 1 underground (cave creatures glow all the time).
inline float NightAmount(const GameContext& ctx)
{
    if (ctx.dimension != Dimension::Surface && ctx.dimension != Dimension::Sky) return 1.0f;
    if (ctx.region == Region::Caves) return 1.0f;
    float t = ctx.calendar ? ctx.calendar->timeOfDay : 0.5f;
    float day = SmoothStep(0.20f, 0.30f, t) * (1.0f - SmoothStep(0.75f, 0.85f, t));
    return 1.0f - day;
}

inline bool IsUndergroundCtx(const GameContext& ctx)
{
    if (ctx.dimension == Dimension::Surface) return ctx.region == Region::Caves;
    return ctx.dimension != Dimension::Sky;
}

// ---- Water volumes ----
// A still water cell: water that is not part of a falling column.
inline bool OpenWater(const World& w, int x, int y, int z)
{
    if (w.GetBlock(x, y, z) != BlockId::Water) return false;
    return !WaterIsFalling(w.GetMeta(x, y, z));
}
inline bool OpenWater(const World& w, const Vec3& p) { return OpenWater(w, FloorToInt(p.x), FloorToInt(p.y), FloorToInt(p.z)); }

struct WaterColumn
{
    bool ok = false;
    int topCell = 0, floorCell = 0; // y of the highest / lowest water cell
    float surfaceY = 0.0f;          // world y of the water surface
    int depth = 0;                  // number of water cells
    float FloorY() const { return static_cast<float>(floorCell); }
};

// Measures the water column through the water cell (x, y, z). Not ok when (x,y,z) isn't still water or a
// waterfall pours into the column.
inline WaterColumn ProbeColumn(const World& w, int x, int y, int z)
{
    WaterColumn c;
    if (!OpenWater(w, x, y, z)) return c;
    int top = y;
    for (int i = 0; i < 64; ++i)
    {
        if (w.GetBlock(x, top + 1, z) != BlockId::Water) break;
        if (WaterIsFalling(w.GetMeta(x, top + 1, z))) return c;
        ++top;
    }
    int bot = y;
    while (bot > 0 && y - bot < 64 && OpenWater(w, x, bot - 1, z)) --bot;
    c.ok = true;
    c.topCell = top;
    c.floorCell = bot;
    c.surfaceY = static_cast<float>(top) + WaterSurfaceHeight(w.GetMeta(x, top, z));
    c.depth = top - bot + 1;
    return c;
}

// Highest block of the column that is neither foliage nor a plant (lily pads, reeds, leaves are skipped).
// -1 if the column isn't loaded.
inline int ColumnTop(const World& w, int x, int z, int fromY)
{
    if (!w.IsBlockLoaded(x, z)) return -1;
    for (int y = std::min(fromY, 255); y > 0; --y)
    {
        BlockId b = w.GetBlock(x, y, z);
        if (b == BlockId::Air) continue;
        RenderType rt = GetBlockInfo(b).render;
        if (rt == RenderType::Cutout || rt == RenderType::Cross || rt == RenderType::Flat) continue;
        return y;
    }
    return -1;
}

// Counts how many of 8 compass points at distance r (cell row y) are still water: a cheap "is this a big
// body of water" test.
inline int OpenRing(const World& w, int x, int y, int z, int r)
{
    static const int D[8][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {-1, 1}, {1, -1}, {-1, -1}};
    int n = 0;
    for (const auto& d : D)
        if (OpenWater(w, x + d[0] * r, y, z + d[1] * r)) ++n;
    return n;
}

struct WaterSpot
{
    int x = 0, y = 0, z = 0; // a water cell
    WaterColumn col;
    Region region = Region::Plains;
};

// Picks a random water cell in a ring around the player. Surface: the top of the column's water; underground
// (caves, crystal lakes...): a random cell of any column in a vertical slab around the player.
inline bool SampleWater(const GameContext& ctx, Rng& rng, float minR, float maxR, bool underground, WaterSpot& out)
{
    const World& w = *ctx.world;
    const Vec3 p = ctx.player->Position();
    float ang = rng.Range(0.0f, 2.0f * PI), r = rng.Range(minR, maxR);
    int x = FloorToInt(p.x + std::sin(ang) * r), z = FloorToInt(p.z + std::cos(ang) * r);
    if (!w.IsBlockLoaded(x, z)) return false;
    int y;
    if (!underground)
    {
        y = ColumnTop(w, x, z, FloorToInt(p.y) + 28);
        if (y < 0 || w.GetBlock(x, y, z) != BlockId::Water) return false;
    }
    else
    {
        y = FloorToInt(p.y + rng.Range(-18.0f, 10.0f));
        if (y < 1 || w.GetBlock(x, y, z) != BlockId::Water) return false;
    }
    WaterColumn col = ProbeColumn(w, x, y, z);
    if (!col.ok) return false;
    out.x = x, out.z = z;
    out.y = underground ? col.floorCell + rng.Int(0, std::max(0, col.depth - 1)) : col.topCell;
    out.col = col;
    out.region = w.GetRegion(x, out.y, z);
    return true;
}

// ---- View culling (same sphere-vs-cone test the EntityManager uses) ----
struct ViewCone
{
    Vec3 eye, fwd;
    float cosHalf = -1.0f, sinHalf = 1.0f;
    bool Sees(const Vec3& c, float r) const
    {
        Vec3 d = c - eye;
        float dist2 = Dot(d, d);
        if (dist2 <= r * r) return true;
        float dist = std::sqrt(dist2);
        float along = Dot(d, fwd);
        float perp = std::sqrt(std::max(0.0f, dist2 - along * along));
        return along * sinHalf - perp * cosHalf >= -r;
    }
};
inline ViewCone MakeViewCone(const GameContext& ctx)
{
    ViewCone v;
    v.eye = ctx.player->EyePosition();
    v.fwd = ctx.player->LookDir();
    float aspect = static_cast<float>(std::max(1, ctx.screenW)) / static_cast<float>(std::max(1, ctx.screenH));
    float halfV = ctx.player->FovY() * 0.5f;
    float halfH = std::atan(std::tan(halfV) * aspect);
    float half = std::min(std::max(halfV, halfH) * 1.1f, 1.5f);
    v.cosHalf = std::cos(half);
    v.sinHalf = std::sin(half);
    return v;
}
} // namespace aqua
