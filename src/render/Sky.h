#pragma once
#include <d3d11.h>

#include <memory>

// Sky pass: physically-inspired atmospheric scattering, sun and moon discs, stars at night and
// animated clouds, drawn as one full-screen triangle into the HDR target.
// Before Render() the Renderer has bound: the HDR render target + viewport, FrameCB at b0 (VS/PS),
// samplers s0-s4 (see common.hlsli). Render() sets every other state it needs (shaders, input
// layout = none, topology, depth-stencil off, blend off, rasterizer) and need not restore anything.
// Shaders: shaders/sky.hlsl (+ shared functions in shaders/sky.hlsli).
class SkyRenderer
{
public:
    SkyRenderer();
    ~SkyRenderer();
    bool Init(ID3D11Device* device);
    bool ReloadShaders(ID3D11Device* device);
    void Render(ID3D11DeviceContext* ctx);
    void Shutdown();

private:
    struct Impl;
    std::unique_ptr<Impl> m;
};
