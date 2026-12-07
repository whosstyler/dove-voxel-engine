#ifndef WEATHER_HLSLI
#define WEATHER_HLSLI
#include "chunk_common.hlsli"
#include "lighting.hlsli"

// Camera-centred top-down height maps (Renderer.cpp, RenderHeightMaps), one texel per block column, stored as
// the depth of a top-down orthographic view: y = gHeightMapY.x - depth * gHeightMapY.y, depth 1 = nothing.
//   t6 = highest opaque / cutout surface: ground, roofs, tree tops (cross plants are edge-on and don't count).
//        Rain stops there; anything below it is sheltered (indoors, caves, under trees).
//   t7 = highest water top surface: caustics and wet shorelines at any water level, not just the sea.
Texture2D<float> gOccluderMap : register(t6);
Texture2D<float> gWaterMap : register(t7);

static const float NO_SURFACE = -1000.0;

// Texel of the block column containing xz; false outside the map (or before it was built).
bool HeightMapTexel(float2 xz, out int2 texel)
{
    float2 rel = xz - gHeightMap.xy;
    texel = (int2)floor(rel);
    return gHeightMap.w > 0.5 && all(rel >= 0.0) && all(rel < gHeightMap.w);
}

float HeightFromDepth(float d) { return d >= 0.99999 ? NO_SURFACE : gHeightMapY.x - d * gHeightMapY.y; }
float OccluderHeight(int2 texel) { return HeightFromDepth(gOccluderMap.Load(int3(texel, 0))); }
float WaterHeight(int2 texel) { return HeightFromDepth(gWaterMap.Load(int3(texel, 0))); }

// Highest water surface among the 2x2 columns nearest xz (the water next to a shore block).
float WaterHeightNear(float2 xz)
{
    float4 d = gWaterMap.GatherRed(gPointClamp, (xz - gHeightMap.xy) * gHeightMap.z);
    return HeightFromDepth(min(min(d.x, d.y), min(d.z, d.w)));
}

float RainHash(float2 p) { return frac(sin(dot(p, float2(127.1, 311.7))) * 43758.5453); }

// Expanding rings from raindrops hitting a still surface (water, puddles): slope d(height)/d(xz) of the
// ring height field. Three staggered layers of ~0.6-block cells with one drop per cell per cycle at a fresh
// random spot; `amount` (rain 0..1) thins out the drops. Callers fade it with distance before it aliases.
float2 RainRippleSlope(float2 xz, float t, float amount)
{
    float2 slope = 0.0;
    [unroll] for (int layer = 0; layer < 3; ++layer)
    {
        float2 p = xz * 1.7 + float2(0.37, 0.71) * layer;
        float2 cell = floor(p) + layer * 31.0;
        float2 f = frac(p);
        float cyc = t * (1.25 + 0.2 * layer) + RainHash(cell) * 7.0;
        float age = frac(cyc);
        float n = floor(cyc);
        float on = step(RainHash(cell + n * 0.731), amount * 0.85);
        float2 c = 0.3 + 0.4 * float2(RainHash(cell + n * 1.37 + 3.1), RainHash(cell + n * 2.11 + 7.7));
        float2 d = f - c;
        float r = length(d) + 1e-4;
        float x = (r - age * 0.32) * 40.0; // the ring travels outwards and flattens
        float env = exp(-x * x * 0.12) * (1.0 - age) * (1.0 - age) * on;
        float2 edge = min(f, 1.0 - f); // rings never cross into the neighbouring cell
        env *= saturate(min(edge.x, edge.y) * 12.0);
        slope += d / r * (cos(x) * env);
    }
    return slope * 0.45;
}

#endif
