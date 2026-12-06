#ifndef SKY_HLSLI
#define SKY_HLSLI
#include "common.hlsli"

// PLACEHOLDER: replaced by the sky/post agent with full atmospheric scattering.
// Contract (used by terrain.hlsl, water.hlsl, particles):
//   float3 GetSkyColor(float3 dir)              - sky radiance along a normalized world direction,
//                                                 without the sun disc (reflections, fog colour).
//   float3 ApplyFog(float3 color, float3 worldPos) - distance/height fog + aerial perspective, or
//                                                 underwater fog when gFogParams.w > 0.5.

float3 GetSkyColor(float3 dir)
{
    float t = saturate(dir.y * 0.5 + 0.5);
    return lerp(float3(0.75, 0.85, 1.0), float3(0.25, 0.5, 0.95), t) * max(gTimeParams.y, 0.05);
}

float3 ApplyFog(float3 color, float3 worldPos)
{
    float d = distance(worldPos, gCameraPos.xyz);
    float f = saturate((d - gFogParams.x) / max(gFogParams.y - gFogParams.x, 1.0));
    return lerp(color, GetSkyColor(normalize(worldPos - gCameraPos.xyz)), f);
}

#endif
