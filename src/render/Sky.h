#pragma once
#include <d3d11.h>

#include <memory>

// Sky pass: physically-inspired atmospheric scattering, sun and moon discs, stars at night, cirrus and
// raymarched volumetric cumulus clouds, lightning bolts and rainbows, drawn into the HDR target.
// Before Render() the Renderer has bound: the HDR render target + viewport, FrameCB at b0 (VS/PS),
// samplers s0-s4 (see common.hlsli). Render() sets every other state it needs (shaders, input
// layout = none, topology, depth-stencil off, blend off, rasterizer) and need not restore anything except
// the HDR target + viewport, which it re-binds itself after its own off-screen passes.
// Clouds: raymarched at half resolution into an internal target (sized from the bound viewport), accumulated
// temporally, then upsampled by the sky shader. Noise textures are baked on the GPU at Init / shader reload.
// Uses constant buffer slot b2 and PS SRV slots t0-t4 during Render() (unbound again before returning).
// Shaders: shaders/sky.hlsl, shaders/clouds.hlsl (+ shared functions in shaders/sky.hlsli).
class SkyRenderer
{
public:
    SkyRenderer();
    ~SkyRenderer();
    bool Init(ID3D11Device* device);
    bool ReloadShaders(ID3D11Device* device);
    // drawClouds = false skips the volumetric cloud march (enclosed dimensions have no sky).
    void Render(ID3D11DeviceContext* ctx, bool drawClouds = true);
    void Shutdown();

private:
    struct Impl;
    std::unique_ptr<Impl> m;
};
