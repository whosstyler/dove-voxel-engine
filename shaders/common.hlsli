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
};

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
