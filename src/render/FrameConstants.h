#pragma once
#include <DirectXMath.h>

#include <cstdint>

// Mirrors `cbuffer FrameCB : register(b0)` in shaders/common.hlsli. Keep both in sync.
// Matrices are stored as DirectXMath produces them (row-vector convention, v' = v * M) and declared
// row_major in HLSL, so NO transpose on upload: mul(float4(p, 1), gViewProj).
// Depth convention: standard (not reversed) Z, depth 0 = near, 1 = far; sky is at depth 1.
struct alignas(16) FrameConstants
{
    DirectX::XMFLOAT4X4 view;
    DirectX::XMFLOAT4X4 proj;
    DirectX::XMFLOAT4X4 viewProj;
    DirectX::XMFLOAT4X4 invView;
    DirectX::XMFLOAT4X4 invProj;
    DirectX::XMFLOAT4X4 invViewProj;
    DirectX::XMFLOAT4X4 prevViewProj;      // last frame's viewProj (optional effects)
    DirectX::XMFLOAT4X4 shadowViewProj[4]; // cascades, world -> shadow clip space
    DirectX::XMFLOAT4 cascadeSplits;       // far distance (view-space z) of each cascade
    DirectX::XMFLOAT4 cameraPos;           // xyz = eye, w = time in seconds
    DirectX::XMFLOAT4 sunDir;              // xyz = normalized direction TO the sun, w = sun elevation sin (-1..1)
    DirectX::XMFLOAT4 sunColor;            // rgb = sun radiance (already scaled by intensity), w = intensity
    DirectX::XMFLOAT4 moonDir;             // xyz = direction to the moon, w = moon light intensity
    DirectX::XMFLOAT4 ambientColor;        // rgb = sky ambient, w = unused
    DirectX::XMFLOAT4 fogParams;           // x = fog start, y = fog end (blocks), z = density, w = underwater (0/1)
    DirectX::XMFLOAT4 screenSize;          // xy = render size in pixels, zw = 1/size
    DirectX::XMFLOAT4 timeParams;          // x = time of day 0..1, y = day factor 0..1, z = near plane, w = far plane
    DirectX::XMFLOAT4 selection;           // xyz = selected block, w = 1 if valid
    DirectX::XMFLOAT4 wind;                // xy = wind direction (XZ), z = strength, w = water level (SEA_LEVEL + 0.889)
    DirectX::XMFLOAT4 weather;             // x = rain 0..1, y = surface wetness 0..1 (lags rain), z = cloud cover 0..1,
                                           // w = lightning flash 0..1 (spikes to 1, decays over ~0.3 s)
    DirectX::XMFLOAT4 env;                 // x = Dimension id (world/Dimension.h), y = season phase 0..4 (0 spring,
                                           // 1 summer, 2 autumn, 3 winter; fractional = blending into the next),
                                           // z = ground snow cover 0..1, w = weather fog density 0..1
    DirectX::XMFLOAT4 env2;                // x = snowfall 0..1 (precipitation falling as snow), y = heat haze 0..1,
                                           // z = damage flash 0..1 (red vignette), w = Region id at the camera
    DirectX::XMFLOAT4 dimAmbient;          // rgb = ambient of an enclosed dimension (lit without sky light),
                                           // w = 1 in the underground dimensions (no sun, sky or clouds)
    DirectX::XMFLOAT4 dimFog;              // rgb = underground fog / void colour, w = its extinction per block
    DirectX::XMFLOAT4 regionFog;           // rgb = mist tint of the camera's region (1 = neutral), w = region haze 0..1
    DirectX::XMFLOAT4 waterParams;         // x = swamp murk 0..1 (camera in a swamp, eased), yzw = unused
};

// Mirrors `cbuffer LightsCB : register(b3)` in shaders/common.hlsli.
struct alignas(16) LightConstants
{
    uint32_t count[4];             // x = number of lights
    DirectX::XMFLOAT4 posRadius[64]; // MAX_POINT_LIGHTS
    DirectX::XMFLOAT4 color[64];
    uint32_t tiles[16 * 9 / 2][4]; // LIGHT_TILES_X x LIGHT_TILES_Y 64-bit light masks, two tiles per row
};
static_assert(sizeof(LightConstants) % 16 == 0, "cbuffer size must be a multiple of 16");
static_assert(sizeof(FrameConstants) % 16 == 0, "cbuffer size must be a multiple of 16");
