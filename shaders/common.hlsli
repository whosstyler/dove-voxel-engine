#ifndef COMMON_HLSLI
#define COMMON_HLSLI

// Mirrors src/render/FrameConstants.h. Matrices are row_major: mul(float4(p, 1), gViewProj).
// Depth: standard Z (0 near, 1 far).
cbuffer FrameCB : register(b0)
{
    row_major float4x4 gView;
    row_major float4x4 gProj;
    row_major float4x4 gViewProj;
    row_major float4x4 gInvView;
    row_major float4x4 gInvProj;
    row_major float4x4 gInvViewProj;
    row_major float4x4 gPrevViewProj;
    row_major float4x4 gShadowViewProj[4];
    float4 gCascadeSplits; // view-space far z of each cascade
    float4 gCameraPos;     // xyz eye, w time (s)
    float4 gSunDir;        // xyz dir to sun, w sun elevation (-1..1)
    float4 gSunColor;      // rgb radiance, w intensity
    float4 gMoonDir;       // xyz dir to moon, w moon intensity
    float4 gAmbientColor;  // rgb sky ambient
    float4 gFogParams;     // x start, y end, z density, w underwater (0/1)
    float4 gScreenSize;    // xy size, zw 1/size
    float4 gTimeParams;    // x time of day, y day factor, z near, w far
    float4 gSelection;     // xyz block, w valid
    float4 gWind;          // xy dir, z strength, w water level
    float4 gWeather;       // x rain 0..1, y wetness 0..1, z cloud cover 0..1, w lightning flash 0..1
    float4 gEnv;           // x Dimension id, y season phase 0..4 (spring, summer, autumn, winter), z snow cover 0..1,
                           // w weather fog 0..1
    float4 gEnv2;          // x snowfall 0..1, y heat haze 0..1, z damage flash 0..1, w Region id at the camera
    float4 gDimAmbient;    // rgb ambient of an enclosed dimension (applies without sky light), w 1 = underground dim
    float4 gDimFog;        // rgb fog / void colour of an underground dimension, w fog extinction per block
    float4 gRegionFog;     // rgb mist tint of the region at the camera (1 = neutral), w region haze 0..1 (desert dust)
    float4 gWaterParams;   // x swamp murk 0..1 (camera in a swamp: murky green-brown water), yzw unused
};

// Dynamic point lights (src/render/RenderBox.h PointLight), the nearest MAX_POINT_LIGHTS to the camera, chosen and
// flicker-modulated on the CPU (Renderer.cpp UploadLights). Bound for VS/PS (and the post passes) at b3.
#define MAX_POINT_LIGHTS 64
// Screen tiles of the light list: the CPU projects each light's sphere (its radius) to a
// conservative screen rectangle and sets its bit in the 64-bit mask of every tile it touches, so a pixel only
// loops over the few lights that can reach it.
#define LIGHT_TILES_X 16
#define LIGHT_TILES_Y 9
cbuffer LightsCB : register(b3)
{
    uint4 gLightCount;                          // x = number of valid lights
    float4 gLightPosRadius[MAX_POINT_LIGHTS];   // xyz position, w radius (falloff reaches 0)
    float4 gLightColor[MAX_POINT_LIGHTS];       // rgb linear colour * intensity * flicker, w unused
    uint4 gLightTiles[LIGHT_TILES_X * LIGHT_TILES_Y / 2]; // tile t: [t / 2].xy (even t) or .zw (odd t)
};

// Light mask of the screen tile that world position p projects to (lights with bit i set may reach it).
uint2 LightTileMask(float3 p)
{
    float4 clip = mul(float4(p, 1.0), gViewProj);
    if (clip.w <= 1e-4) return uint2(0xFFFFFFFFu, 0xFFFFFFFFu);
    float2 uv = clip.xy / clip.w * float2(0.5, -0.5) + 0.5;
    int2 tile = clamp(int2(floor(uv * float2(LIGHT_TILES_X, LIGHT_TILES_Y))), 0, int2(LIGHT_TILES_X - 1, LIGHT_TILES_Y - 1));
    uint t = (uint)(tile.y * LIGHT_TILES_X + tile.x);
    uint4 pair = gLightTiles[t >> 1];
    return (t & 1u) ? pair.zw : pair.xy;
}

// Pops the lowest set light index from a tile mask (call while any(mask)).
uint NextLight(inout uint2 mask)
{
    if (mask.x != 0u)
    {
        uint i = firstbitlow(mask.x);
        mask.x &= mask.x - 1u;
        return i;
    }
    uint j = firstbitlow(mask.y);
    mask.y &= mask.y - 1u;
    return 32u + j;
}

// Self-lit block texture layers: a 256-bit mask injected by the Renderer (EMISSIVE_TEXTURES in Renderer.cpp
// BuildShaderSet is the only place to list them).
#ifndef EMISSIVE_MASK_0
#define EMISSIVE_MASK_0 0
#define EMISSIVE_MASK_1 0
#define EMISSIVE_MASK_2 0
#define EMISSIVE_MASK_3 0
#define EMISSIVE_MASK_4 0
#define EMISSIVE_MASK_5 0
#define EMISSIVE_MASK_6 0
#define EMISSIVE_MASK_7 0
#endif
static const uint EMISSIVE_MASK[8] = {EMISSIVE_MASK_0, EMISSIVE_MASK_1, EMISSIVE_MASK_2, EMISSIVE_MASK_3,
                                      EMISSIVE_MASK_4, EMISSIVE_MASK_5, EMISSIVE_MASK_6, EMISSIVE_MASK_7};
bool IsEmissiveLayer(uint layer) { return layer < 256u && ((EMISSIVE_MASK[layer >> 5] >> (layer & 31u)) & 1u) != 0u; }

// Dimension ids (src/world/Dimension.h)
#define DIM_SURFACE 0
#define DIM_CRYSTAL 1
#define DIM_LOSTJUNGLE 2
#define DIM_MAGMA 3
#define DIM_DREAM 4
#define DIM_SKY 5
uint CurrentDimension() { return (uint)(gEnv.x + 0.5); }
// True in the enclosed underground dimensions (no sun, no sky; fog/ambient come from the layer's palette).
bool IsUndergroundDimension() { uint d = CurrentDimension(); return d >= DIM_CRYSTAL && d <= DIM_DREAM; }
// How much of the sky ambient reaches a point with sky light skyF (0..1, already squared). Enclosed dimensions
// are lit by their own ambient (gAmbientColor holds it there), a little brighter in open halls.
float AmbientSkyFactor(float skyF) { return gDimAmbient.w > 0.5 ? 0.6 + 0.4 * skyF : skyF; }

// Region ids (src/world/Dimension.h Region), gEnv2.w
#define REGION_SWAMP 10
#define REGION_DESERT 11
#define REGION_SAVANNA 12
uint CurrentRegion() { return (uint)(gEnv2.w + 0.5); }

// Season weights (spring, summer, autumn, winter) from gEnv.y: each season holds, then blends into the next
// over the last part of its phase (Calendar::SeasonPhase already eases the fraction).
float4 SeasonWeights()
{
    float p = fmod(max(gEnv.y, 0.0), 4.0);
    float4 idx = float4(0.0, 1.0, 2.0, 3.0);
    // tent around each season's index (wrapping winter -> spring): 1 at the season, 0 one season away
    float4 dist = abs(p - idx);
    dist = min(dist, 4.0 - dist);
    return saturate(1.0 - dist);
}

// Diffuse light from the point lights at wp with normal N. wrap 0 = Lambert, 1 = lights the back half too.
// Smooth window (reaches 0 at the radius) times a soft inverse square: brightness ~ colour at one block.
float3 PointLightDiffuse(float3 wp, float3 N, float wrap)
{
    float3 sum = 0.0;
    uint2 mask = gLightCount.x > 0u ? LightTileMask(wp) : uint2(0u, 0u);
    [loop] while ((mask.x | mask.y) != 0u)
    {
        uint i = NextLight(mask);
        float4 pr = gLightPosRadius[i];
        float3 d = pr.xyz - wp;
        float d2 = dot(d, d);
        float r2 = pr.w * pr.w;
        [branch] if (d2 < r2)
        {
            float x = 1.0 - d2 / r2;
            float ndl = saturate((dot(N, d) * rsqrt(max(d2, 1e-4)) + wrap) / (1.0 + wrap));
            sum += gLightColor[i].rgb * (ndl * x * x / (1.0 + d2 * 0.25));
        }
    }
    return sum;
}

// GGX-ish highlight of the point lights (wet / glossy surfaces, water). a = roughness^2.
float3 PointLightSpecular(float3 wp, float3 N, float3 V, float a)
{
    float3 sum = 0.0;
    float a2 = a * a;
    uint2 mask = gLightCount.x > 0u ? LightTileMask(wp) : uint2(0u, 0u);
    [loop] while ((mask.x | mask.y) != 0u)
    {
        uint i = NextLight(mask);
        float4 pr = gLightPosRadius[i];
        float3 d = pr.xyz - wp;
        float d2 = dot(d, d);
        float r2 = pr.w * pr.w; // the tiles' reach
        [branch] if (d2 < r2)
        {
            float3 L = d * rsqrt(max(d2, 1e-4));
            float3 H = normalize(L + V);
            float ndh = saturate(dot(N, H));
            float dd = ndh * ndh * (a2 - 1.0) + 1.0;
            float D = a2 / (3.14159265 * dd * dd);
            float x = 1.0 - d2 / r2;
            sum += gLightColor[i].rgb * (min(D, 200.0) * 0.06 * saturate(dot(N, L)) * x * x / (1.0 + d2 * 0.05));
        }
    }
    return sum;
}

// Bound once per frame by the Renderer for VS, PS and CS.
SamplerState gPointWrap : register(s0);              // block textures: point min/mag, linear mip, wrap
SamplerState gLinearClamp : register(s1);
SamplerComparisonState gShadowSampler : register(s2); // LESS_EQUAL comparison, linear (PCF)
SamplerState gLinearWrap : register(s3);
SamplerState gPointClamp : register(s4);

#define PI 3.14159265359

static const float3 FACE_NORMALS[6] = {
    float3(1, 0, 0), float3(-1, 0, 0), float3(0, 1, 0), float3(0, -1, 0), float3(0, 0, 1), float3(0, 0, -1)};

// ChunkVertex.packed decoding (see src/world/Mesh.h)
#define VFLAG_WAVING_LEAVES 1
#define VFLAG_WAVING_PLANT 2
#define VFLAG_WATER 4
#define VFLAG_FALLING 8
// Overcast attenuation already applied to gSunColor on the CPU (Renderer.cpp uses the same formula):
// gSunColor = clearSunColor * SunCloudAttenuation(). Divide by it to recover the clear-sky sun.
float SunCloudAttenuation() { return 1.0 - 0.8 * smoothstep(0.45, 1.0, gWeather.z); }

// Extra packed bits (see src/world/Mesh.h)
#define VBIT_PLANT (1u << 25)   // cross-plant geometry: two-sided foliage lighting / translucency
#define VBIT_FOLIAGE (1u << 26) // grass tops, leaves, plants: receive natural colour variation

uint VtxFace(uint p) { return p & 7u; }
float VtxAO(uint p) { return float((p >> 3) & 3u) / 3.0; } // 0 = fully occluded corner, 1 = open
uint VtxTexLayer(uint p) { return (p >> 5) & 255u; }
uint VtxFlags(uint p) { return (p >> 13) & 15u; }
float VtxSkyLight(uint p) { return float((p >> 17) & 15u) / 15.0; }
float VtxBlockLight(uint p) { return float((p >> 21) & 15u) / 15.0; }

float3 ReconstructWorldPos(float2 uv, float depth)
{
    float4 ndc = float4(uv.x * 2.0 - 1.0, (1.0 - uv.y) * 2.0 - 1.0, depth, 1.0);
    float4 w = mul(ndc, gInvViewProj);
    return w.xyz / w.w;
}

// View-space distance along the view axis for a depth-buffer value.
float LinearizeDepth(float depth)
{
    float4 v = mul(float4(0.0, 0.0, depth, 1.0), gInvProj);
    return v.z / v.w;
}

#endif
