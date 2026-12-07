#ifndef CHUNK_COMMON_HLSLI
#define CHUNK_COMMON_HLSLI
#include "common.hlsli"

// Shared by every pass that draws chunk meshes (terrain, shadow, water). Mirrors ChunkVertex in
// src/world/Mesh.h; one input layout (created from terrain.hlsl) serves all of them.
struct ChunkVSIn
{
    float3 pos : POSITION;
    float2 uv : TEXCOORD0;
    float2 flow : TEXCOORD1;
    uint data : DATA;
};

// Per-pass constants owned by the Renderer (src/render/Renderer.cpp, PassConstants).
cbuffer PassCB : register(b1)
{
    float4 gFoamMap; // xy = world XZ of the waterfall foam map origin, z = 1 / map size in blocks
    uint4 gPassInfo; // x = shadow cascade being rendered
};

// Wind sway for leaves (whole block) and plants (top vertices only). The offset is a smooth function
// of the rest position, so vertices shared by neighbouring blocks move together and never crack.
float3 WindOffset(float3 pos, uint flags)
{
    if ((flags & (VFLAG_WAVING_LEAVES | VFLAG_WAVING_PLANT)) == 0) return 0.0;

    float t = gCameraPos.w;
    float strength = gWind.z;
    float phase = dot(pos, float3(0.71, 0.37, 0.53));
    float gust = 0.6 + 0.4 * sin(t * 0.55 + (pos.x + pos.z) * 0.045); // slow gust fronts rolling over the land
    float sway = (sin(t * 1.9 + phase) * 0.65 + sin(t * 3.3 + phase * 1.7) * 0.35) * gust * strength;
    float3 windDir = float3(gWind.x, 0.0, gWind.y);

    if (flags & VFLAG_WAVING_LEAVES)
    {
        float flutter = sin(t * 4.1 + phase * 2.3) * 0.015 * strength;
        return windDir * (sway * 0.05) + float3(flutter, sin(t * 2.6 + phase * 1.3) * 0.02 * strength, -flutter);
    }
    // plants: bend with the wind, a little bias downwind
    return windDir * ((sway + 0.35 * strength) * 0.13) +
           float3(windDir.z, 0.0, -windDir.x) * (sin(t * 2.7 + phase * 3.1) * 0.03 * strength);
}

#endif
