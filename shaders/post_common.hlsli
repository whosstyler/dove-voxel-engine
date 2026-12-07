#ifndef POST_COMMON_HLSLI
#define POST_COMMON_HLSLI
#include "common.hlsli"

// Per-pass parameters (b1, written by PostProcess.cpp before every pass; meaning depends on the pass).
cbuffer PostCB : register(b1)
{
    float4 gP0;
    float4 gP1;
    float4 gP2;
    float4 gP3;
};

struct PostVSOut
{
    float4 pos : SV_Position;
    float2 uv : TEXCOORD0;
};

// Full-screen triangle, no vertex buffer.
PostVSOut VSFullscreen(uint id : SV_VertexID)
{
    PostVSOut o;
    float2 uv = float2((id << 1) & 2, id & 2);
    o.uv = uv;
    o.pos = float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    return o;
}

// Interleaved gradient noise (Jimenez), 0..1, cheap per-pixel dither / rotation.
float IGN(float2 p)
{
    return frac(52.9829189 * frac(dot(p, float2(0.06711056, 0.00583715))));
}

float PostLuma(float3 c) { return dot(c, float3(0.2126, 0.7152, 0.0722)); }

float3 LinearToSRGB(float3 c)
{
    c = saturate(c);
    return c <= 0.0031308 ? c * 12.92 : 1.055 * pow(c, 1.0 / 2.4) - 0.055;
}

float3 SRGBToLinear(float3 c)
{
    return c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4);
}

// View-space position (left-handed, +Z forward) from a UV and depth-buffer value.
float3 ViewPosFromDepth(float2 uv, float depth)
{
    float4 ndc = float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, depth, 1.0);
    float4 v = mul(ndc, gInvProj);
    return v.xyz / v.w;
}

#endif
