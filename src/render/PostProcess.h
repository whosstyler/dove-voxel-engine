#pragma once
#include <d3d11.h>

#include <memory>

// Post-processing chain, HDR scene -> back buffer:
//   SSAO (from depth) -> god rays (screen-space sun shafts, occlusion from depth) -> volumetric light (half-res
//   march through the shadow cascades and cloud shadow, blurred) -> bloom (downsample/upsample chain)
//   -> underwater distortion/tint -> exposure + tonemap + lens flare + weather grading + vignette -> FXAA -> crosshair.
// Apply() is called with FrameCB bound at b0 and samplers s0-s4 bound (see common.hlsli). It owns all
// other state, and must unbind every SRV/RTV it bound before returning (the Renderer re-binds the HDR
// texture as a render target next frame). Shaders: shaders/post_*.hlsl.
class PostProcess
{
public:
    PostProcess();
    ~PostProcess();
    bool Init(ID3D11Device* device, int width, int height);
    void Resize(ID3D11Device* device, int width, int height);
    bool ReloadShaders(ID3D11Device* device);
    // hdrScene: R16G16B16A16_FLOAT final scene colour. depth: R32_FLOAT view of the scene depth buffer
    // (includes water). backBuffer: sRGB-encoded output target (R8G8B8A8_UNORM_SRGB view), size = width x height.
    // shadowMaps: the 4-cascade R32 Texture2DArray (compare with gShadowSampler, matrices in FrameCB), or null
    // when the sun/moon is below the horizon (no shadows this frame). pointLights: the Renderer bound point
    // lights (LightsCB, b3) this frame; their glow in the air runs in the volumetric pass even without shadows.
    void Apply(ID3D11DeviceContext* ctx, ID3D11ShaderResourceView* hdrScene, ID3D11ShaderResourceView* depth,
               ID3D11RenderTargetView* backBuffer, ID3D11ShaderResourceView* shadowMaps, bool pointLights = false);
    void Shutdown();

private:
    struct Impl;
    std::unique_ptr<Impl> m;
};
