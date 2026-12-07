#ifndef LIGHTING_HLSLI
#define LIGHTING_HLSLI
#include "sky.hlsli"

// Shared lighting helpers: cascaded shadow sampling, water constants, caustics, BRDF pieces.
// Resources bound by the Renderer for every pass of the frame:
//   t1 = cascaded shadow map array (one slice per cascade), t4 = tileable water noise
//        (rg = height slopes, b = height, a = second independent noise).

#ifndef SHADOW_MAP_SIZE
#define SHADOW_MAP_SIZE 2048
#endif
#ifndef WATER_NOISE_SLOPE_RANGE
#define WATER_NOISE_SLOPE_RANGE 24.0
#endif

Texture2DArray<float> gShadowMap : register(t1);
Texture2D gWaterNoise : register(t4);

// Per-block extinction of light in water: red is absorbed first, so shallow water reads turquoise
// and deep water blue.
static const float3 WATER_ABSORPTION = float3(0.40, 0.085, 0.055);
// Colour of light scattered back out of the water body, per unit incoming light.
static const float3 WATER_SCATTER = float3(0.012, 0.060, 0.080);
static const float3 MOON_TINT = float3(0.55, 0.68, 1.0);
static const float3 TORCH_COLOR = float3(1.0, 0.62, 0.32);

// View-space z for a (standard, non-reversed) depth-buffer value.
float LinearDepth(float d)
{
    float n = gTimeParams.z, f = gTimeParams.w;
    return n * f / (f - d * (f - n));
}

float3 MoonColor() { return MOON_TINT * gMoonDir.w; }

// The shadow maps are rendered from the sun by day and from the moon by night.
float3 ShadowLightDir() { return gSunDir.y >= 0.0 ? gSunDir.xyz : gMoonDir.xyz; }
float3 ShadowLightColor() { return gSunDir.y >= 0.0 ? gSunColor.rgb : MoonColor(); }

// World size of one shadow texel in cascade c (|column 0| of an ortho view-proj = 1 / radius).
float CascadeTexelSize(uint c)
{
    float3 col0 = float3(gShadowViewProj[c][0][0], gShadowViewProj[c][1][0], gShadowViewProj[c][2][0]);
    return 2.0 / (length(col0) * SHADOW_MAP_SIZE);
}

// 3x3 bilinear comparison taps (an effective 4x4 texel tent-ish PCF kernel).
float SampleCascade(uint c, float3 worldPos)
{
    float4 sp = mul(float4(worldPos, 1.0), gShadowViewProj[c]);
    float2 uv = sp.xy * float2(0.5, -0.5) + 0.5;
    if (any(uv < 0.0) || any(uv > 1.0) || sp.z > 1.0) return 1.0;

    const float texel = 1.0 / SHADOW_MAP_SIZE;
    float sum = 0.0;
    [unroll] for (int y = -1; y <= 1; ++y)
    {
        [unroll] for (int x = -1; x <= 1; ++x)
            sum += gShadowMap.SampleCmpLevelZero(gShadowSampler, float3(uv + float2(x, y) * texel, c), sp.z);
    }
    return sum / 9.0;
}

// Sun/moon visibility 0..1 at a surface point. N = surface normal (used for normal-offset bias, may be 0),
// viewDepth = view-space z. Cascades are blended over the last 12% of each range; beyond the last
// cascade the result fades to 1 (callers add their own fallback).
float ShadowFactor(float3 worldPos, float3 N, float viewDepth)
{
    float4 splits = gCascadeSplits;
    if (viewDepth >= splits.w) return 1.0;

    uint c = (uint)(viewDepth > splits.x) + (uint)(viewDepth > splits.y) + (uint)(viewDepth > splits.z);
    float cascadeFar = c == 0 ? splits.x : (c == 1 ? splits.y : (c == 2 ? splits.z : splits.w));
    float cascadeNear = c == 0 ? 0.0 : (c == 1 ? splits.x : (c == 2 ? splits.y : splits.z));

    float s = SampleCascade(c, worldPos + N * (CascadeTexelSize(c) * 1.5));
    float band = (cascadeFar - cascadeNear) * 0.12;
    float t = saturate((viewDepth - (cascadeFar - band)) / band);
    [branch] if (t > 0.0)
    {
        float next = 1.0;
        if (c < 3) next = SampleCascade(c + 1, worldPos + N * (CascadeTexelSize(c + 1) * 1.5));
        s = lerp(s, next, t);
    }
    return s;
}

// GGX normal distribution; a = roughness^2.
float D_GGX(float NdotH, float a)
{
    float a2 = a * a;
    float d = NdotH * NdotH * (a2 - 1.0) + 1.0;
    return a2 / (PI * d * d);
}

float FresnelSchlick(float cosTheta, float F0)
{
    float m = 1.0 - saturate(cosTheta);
    float m2 = m * m;
    return F0 + (1.0 - F0) * m2 * m2 * m;
}

// Animated caustics on surfaces under a water surface at height waterLevel. Two drifting noise
// fields; light focuses where they are equal, which draws a moving web of bright lines. The pattern
// is projected along the light direction from the surface. Returns a multiplier with mean ~1.
float Caustics(float3 wp, float dist, float waterLevel)
{
    float3 L = ShadowLightDir();
    float t = gCameraPos.w;
    float lowSun = saturate(L.y * 2.5); // a low sun smears the pattern: fade it
    float2 p = wp.xz + L.xz / max(L.y, 0.2) * (waterLevel - wp.y);
    float a = gWaterNoise.SampleLevel(gLinearWrap, p * 0.085 + float2(t * 0.019, t * 0.011), 0).b;
    float b = gWaterNoise.SampleLevel(gLinearWrap, p * 0.110 + float2(-t * 0.014, t * 0.021) + 0.43, 0).b;
    float c = gWaterNoise.SampleLevel(gLinearWrap, p * 0.230 + float2(t * 0.031, -t * 0.017) + 0.71, 0).b;
    float web = pow(saturate(1.0 - abs(a - b) * 6.0), 5.0) + 0.5 * pow(saturate(1.0 - abs(b - c) * 7.0), 5.0);
    return lerp(0.45 + web * 1.9, 1.0, saturate(dist / 64.0) + (1.0 - lowSun)); // fade out before it aliases
}

#endif
