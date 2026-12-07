#include "render/PostProcess.h"

#include <wrl/client.h>

#include <algorithm>
#include <cstring>
#include <initializer_list>

#include "core/Log.h"
#include "render/ShaderUtil.h"

using Microsoft::WRL::ComPtr;

namespace
{
constexpr int BLOOM_LEVELS = 6;

// Tunables (see shaders/post_tonemap.hlsl for how they are applied).
constexpr float BLOOM_INTENSITY = 0.16f;
constexpr float BLOOM_THRESHOLD = 1.0f; // in exposed units
constexpr float BLOOM_KNEE = 0.6f;
constexpr float BLOOM_UP_WEIGHT = 0.9f;
constexpr float SSAO_STRENGTH = 0.85f;
constexpr float GODRAY_STRENGTH = 0.7f; // screen-space shafts; the shadow-mapped volumetric light does the rest
constexpr float VOLUMETRIC_STRENGTH = 8.0f; // artistic boost over the physical haze density

// One 2D render target / shader resource.
struct Target
{
    ComPtr<ID3D11Texture2D> tex;
    ComPtr<ID3D11RenderTargetView> rtv;
    ComPtr<ID3D11ShaderResourceView> srv;
    int w = 0, h = 0;
};

// Per-pass parameters, mirrors cbuffer PostCB (b1) in post_common.hlsli.
struct PostParams
{
    float p0[4] = {};
    float p1[4] = {};
    float p2[4] = {};
    float p3[4] = {};
};

bool CreateTarget(ID3D11Device* device, int w, int h, DXGI_FORMAT fmt, Target& t)
{
    t = Target();
    t.w = std::max(w, 1);
    t.h = std::max(h, 1);
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = t.w;
    td.Height = t.h;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = fmt;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(device->CreateTexture2D(&td, nullptr, t.tex.GetAddressOf()))) return false;
    if (FAILED(device->CreateRenderTargetView(t.tex.Get(), nullptr, t.rtv.GetAddressOf()))) return false;
    if (FAILED(device->CreateShaderResourceView(t.tex.Get(), nullptr, t.srv.GetAddressOf()))) return false;
    return true;
}
} // namespace

struct PostProcess::Impl
{
    int width = 0, height = 0;
    int halfW = 0, halfH = 0;
    bool ready = false;

    // Shaders
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> psSsao, psBlur, psGod, psVol, psVolBlur, psDown, psUp, psTonemap, psFxaa;
    ComPtr<ID3D11ComputeShader> csExposure;
    unsigned frame = 0; // jitter sequence of the volumetric march

    // State
    ComPtr<ID3D11DepthStencilState> depthOff;
    ComPtr<ID3D11RasterizerState> raster;
    ComPtr<ID3D11BlendState> blendOff, blendAdd;
    ComPtr<ID3D11Buffer> cb;

    // Resources
    Target ssaoA, ssaoB;   // half res, R8_UNORM
    Target rays;           // half res
    Target volA, volB;     // half res volumetric light (march, blur ping-pong)
    Target bloom[BLOOM_LEVELS];
    Target ldr;            // full res, sRGB-encoded 8-bit (FXAA input)
    ComPtr<ID3D11Buffer> exposureBuf;
    ComPtr<ID3D11ShaderResourceView> exposureSrv;
    ComPtr<ID3D11UnorderedAccessView> exposureUav;

    bool CreateShaders(ID3D11Device* device);
    bool CreateStates(ID3D11Device* device);
    bool CreateTargets(ID3D11Device* device, int w, int h);
    bool CreateExposure(ID3D11Device* device);

    void SetParams(ID3D11DeviceContext* ctx, const PostParams& p);
    void Pass(ID3D11DeviceContext* ctx, ID3D11PixelShader* ps, ID3D11RenderTargetView* rtv, int w, int h,
              ID3D11BlendState* blend, std::initializer_list<ID3D11ShaderResourceView*> srvs, const PostParams& p);
};

bool PostProcess::Impl::CreateShaders(ID3D11Device* device)
{
    ComPtr<ID3D11VertexShader> nvs;
    ComPtr<ID3D11PixelShader> nSsao, nBlur, nGod, nVol, nVolBlur, nDown, nUp, nTone, nFxaa;
    ComPtr<ID3D11ComputeShader> nExp;
    bool ok = true;
    ok &= CreateVertexShader(device, L"post_fullscreen.hlsl", "VSFullscreen", nvs.GetAddressOf());
    ok &= CreatePixelShader(device, L"post_ssao.hlsl", "PSSsao", nSsao.GetAddressOf());
    ok &= CreatePixelShader(device, L"post_ssao.hlsl", "PSBlur", nBlur.GetAddressOf());
    ok &= CreatePixelShader(device, L"post_godrays.hlsl", "PSMain", nGod.GetAddressOf());
    ok &= CreatePixelShader(device, L"post_volumetric.hlsl", "PSMarch", nVol.GetAddressOf());
    ok &= CreatePixelShader(device, L"post_volumetric.hlsl", "PSBlur", nVolBlur.GetAddressOf());
    ok &= CreatePixelShader(device, L"post_bloom.hlsl", "PSDown", nDown.GetAddressOf());
    ok &= CreatePixelShader(device, L"post_bloom.hlsl", "PSUp", nUp.GetAddressOf());
    ok &= CreateComputeShader(device, L"post_exposure.hlsl", "CSMain", nExp.GetAddressOf());
    ok &= CreatePixelShader(device, L"post_tonemap.hlsl", "PSMain", nTone.GetAddressOf());
    ok &= CreatePixelShader(device, L"post_fxaa.hlsl", "PSMain", nFxaa.GetAddressOf());
    if (!ok) return false;
    vs = nvs;
    psSsao = nSsao;
    psBlur = nBlur;
    psGod = nGod;
    psVol = nVol;
    psVolBlur = nVolBlur;
    psDown = nDown;
    psUp = nUp;
    csExposure = nExp;
    psTonemap = nTone;
    psFxaa = nFxaa;
    return true;
}

bool PostProcess::Impl::CreateStates(ID3D11Device* device)
{
    D3D11_DEPTH_STENCIL_DESC ds = {};
    ds.DepthEnable = FALSE;
    ds.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    ds.DepthFunc = D3D11_COMPARISON_ALWAYS;
    if (FAILED(device->CreateDepthStencilState(&ds, depthOff.ReleaseAndGetAddressOf()))) return false;

    D3D11_RASTERIZER_DESC rd = {};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    if (FAILED(device->CreateRasterizerState(&rd, raster.ReleaseAndGetAddressOf()))) return false;

    D3D11_BLEND_DESC bd = {};
    bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    if (FAILED(device->CreateBlendState(&bd, blendOff.ReleaseAndGetAddressOf()))) return false;
    bd.RenderTarget[0].BlendEnable = TRUE;
    bd.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
    bd.RenderTarget[0].DestBlend = D3D11_BLEND_ONE;
    bd.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
    bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    if (FAILED(device->CreateBlendState(&bd, blendAdd.ReleaseAndGetAddressOf()))) return false;

    D3D11_BUFFER_DESC cbd = {};
    cbd.ByteWidth = sizeof(PostParams);
    cbd.Usage = D3D11_USAGE_DYNAMIC;
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(device->CreateBuffer(&cbd, nullptr, cb.ReleaseAndGetAddressOf()))) return false;
    return true;
}

bool PostProcess::Impl::CreateTargets(ID3D11Device* device, int w, int h)
{
    width = std::max(w, 1);
    height = std::max(h, 1);
    halfW = std::max(width / 2, 1);
    halfH = std::max(height / 2, 1);
    bool ok = true;
    ok &= CreateTarget(device, halfW, halfH, DXGI_FORMAT_R8_UNORM, ssaoA);
    ok &= CreateTarget(device, halfW, halfH, DXGI_FORMAT_R8_UNORM, ssaoB);
    ok &= CreateTarget(device, halfW, halfH, DXGI_FORMAT_R11G11B10_FLOAT, rays);
    ok &= CreateTarget(device, halfW, halfH, DXGI_FORMAT_R11G11B10_FLOAT, volA);
    ok &= CreateTarget(device, halfW, halfH, DXGI_FORMAT_R11G11B10_FLOAT, volB);
    for (int i = 0; i < BLOOM_LEVELS; ++i)
        ok &= CreateTarget(device, width >> (i + 1), height >> (i + 1), DXGI_FORMAT_R16G16B16A16_FLOAT, bloom[i]);
    ok &= CreateTarget(device, width, height, DXGI_FORMAT_R8G8B8A8_UNORM, ldr);
    return ok;
}

bool PostProcess::Impl::CreateExposure(ID3D11Device* device)
{
    // One float4: x = exposure, y = last update time, z = measured luminance, w = initialised flag.
    const float init[4] = {1.0f, 0.0f, 0.2f, 0.0f};
    D3D11_BUFFER_DESC bd = {};
    bd.ByteWidth = 16;
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
    bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    bd.StructureByteStride = 16;
    D3D11_SUBRESOURCE_DATA sd = {init, 0, 0};
    if (FAILED(device->CreateBuffer(&bd, &sd, exposureBuf.ReleaseAndGetAddressOf()))) return false;

    D3D11_SHADER_RESOURCE_VIEW_DESC sv = {};
    sv.Format = DXGI_FORMAT_UNKNOWN;
    sv.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
    sv.Buffer.FirstElement = 0;
    sv.Buffer.NumElements = 1;
    if (FAILED(device->CreateShaderResourceView(exposureBuf.Get(), &sv, exposureSrv.ReleaseAndGetAddressOf())))
        return false;
    D3D11_UNORDERED_ACCESS_VIEW_DESC uv = {};
    uv.Format = DXGI_FORMAT_UNKNOWN;
    uv.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
    uv.Buffer.FirstElement = 0;
    uv.Buffer.NumElements = 1;
    if (FAILED(device->CreateUnorderedAccessView(exposureBuf.Get(), &uv, exposureUav.ReleaseAndGetAddressOf())))
        return false;
    return true;
}

void PostProcess::Impl::SetParams(ID3D11DeviceContext* ctx, const PostParams& p)
{
    D3D11_MAPPED_SUBRESOURCE mapped;
    if (SUCCEEDED(ctx->Map(cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
    {
        std::memcpy(mapped.pData, &p, sizeof(PostParams));
        ctx->Unmap(cb.Get(), 0);
    }
}

// Runs one full-screen pass into rtv, then unbinds the render target and every SRV it bound.
void PostProcess::Impl::Pass(ID3D11DeviceContext* ctx, ID3D11PixelShader* ps, ID3D11RenderTargetView* rtv, int w, int h,
                             ID3D11BlendState* blend, std::initializer_list<ID3D11ShaderResourceView*> srvs,
                             const PostParams& p)
{
    SetParams(ctx, p);
    D3D11_VIEWPORT vp = {0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h), 0.0f, 1.0f};
    ctx->RSSetViewports(1, &vp);
    ctx->OMSetRenderTargets(1, &rtv, nullptr);
    const float bf[4] = {0, 0, 0, 0};
    ctx->OMSetBlendState(blend, bf, 0xFFFFFFFF);
    ctx->PSSetShader(ps, nullptr, 0);

    ID3D11ShaderResourceView* arr[8] = {};
    UINT n = 0;
    for (ID3D11ShaderResourceView* s : srvs)
    {
        if (n < 8) arr[n++] = s;
    }
    ctx->PSSetShaderResources(0, n, arr);
    ctx->Draw(3, 0);

    ID3D11ShaderResourceView* nulls[8] = {};
    ctx->PSSetShaderResources(0, n, nulls);
    ID3D11RenderTargetView* nullRtv = nullptr;
    ctx->OMSetRenderTargets(1, &nullRtv, nullptr);
}

PostProcess::PostProcess() : m(std::make_unique<Impl>()) {}
PostProcess::~PostProcess() = default;

bool PostProcess::Init(ID3D11Device* device, int width, int height)
{
    if (!m->CreateShaders(device)) return false;
    if (!m->CreateStates(device)) return false;
    if (!m->CreateTargets(device, width, height)) return false;
    if (!m->CreateExposure(device)) return false;
    m->ready = true;
    return true;
}

void PostProcess::Resize(ID3D11Device* device, int width, int height)
{
    if (!m->CreateTargets(device, width, height))
    {
        LogError("PostProcess::Resize: failed to create render targets");
        m->ready = false;
        return;
    }
    m->ready = true;
}

bool PostProcess::ReloadShaders(ID3D11Device* device)
{
    return m->CreateShaders(device);
}

void PostProcess::Apply(ID3D11DeviceContext* ctx, ID3D11ShaderResourceView* hdrScene, ID3D11ShaderResourceView* depth,
                        ID3D11RenderTargetView* backBuffer, ID3D11ShaderResourceView* shadowMaps, bool pointLights)
{
    Impl& s = *m;
    if (!s.ready || !s.vs || !hdrScene || !depth || !backBuffer) return;

    // Common pipeline state for every pass.
    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->OMSetDepthStencilState(s.depthOff.Get(), 0);
    ctx->RSSetState(s.raster.Get());
    ctx->VSSetShader(s.vs.Get(), nullptr, 0);
    ID3D11Buffer* cbs[1] = {s.cb.Get()};
    ctx->VSSetConstantBuffers(1, 1, cbs);
    ctx->PSSetConstantBuffers(1, 1, cbs);
    ctx->CSSetConstantBuffers(1, 1, cbs);

    PostParams p;

    // ---- 1. auto exposure (compute): measures the HDR scene, adapts the exposure in the state buffer ----
    {
        s.SetParams(ctx, p);
        ctx->CSSetShader(s.csExposure.Get(), nullptr, 0);
        ID3D11ShaderResourceView* srvs[1] = {hdrScene};
        ctx->CSSetShaderResources(0, 1, srvs);
        ID3D11UnorderedAccessView* uavs[1] = {s.exposureUav.Get()};
        ctx->CSSetUnorderedAccessViews(0, 1, uavs, nullptr);
        ctx->Dispatch(1, 1, 1);
        ID3D11UnorderedAccessView* nullUav[1] = {nullptr};
        ctx->CSSetUnorderedAccessViews(0, 1, nullUav, nullptr);
        ID3D11ShaderResourceView* nullSrv[1] = {nullptr};
        ctx->CSSetShaderResources(0, 1, nullSrv);
        ctx->CSSetShader(nullptr, nullptr, 0);
    }

    // ---- 2. SSAO (half res) + bilateral blur H, V ----
    {
        PostParams a;
        s.Pass(ctx, s.psSsao.Get(), s.ssaoA.rtv.Get(), s.halfW, s.halfH, s.blendOff.Get(), {depth}, a);

        // The blur shader reads depth at t0 and AO at t1.
        PostParams bh;
        bh.p0[0] = 1.0f / static_cast<float>(s.halfW);
        s.Pass(ctx, s.psBlur.Get(), s.ssaoB.rtv.Get(), s.halfW, s.halfH, s.blendOff.Get(), {depth, s.ssaoA.srv.Get()},
               bh);
        PostParams bv;
        bv.p0[1] = 1.0f / static_cast<float>(s.halfH);
        s.Pass(ctx, s.psBlur.Get(), s.ssaoA.rtv.Get(), s.halfW, s.halfH, s.blendOff.Get(), {depth, s.ssaoB.srv.Get()},
               bv);
    }

    // ---- 3. god rays (half res) ----
    {
        PostParams g;
        g.p0[0] = 1.0f;
        s.Pass(ctx, s.psGod.Get(), s.rays.rtv.Get(), s.halfW, s.halfH, s.blendOff.Get(), {hdrScene, depth}, g);
    }

    // ---- 3b. volumetric light (half res): shadow-mapped march, then depth-aware blur H, V ----
    // Without shadow maps (sun and moon below the horizon) only the point lights' glow is left to scatter;
    // without either the pass is skipped.
    ID3D11ShaderResourceView* vol = nullptr;
    if ((shadowMaps || pointLights) && s.psVol && s.psVolBlur)
    {
        PostParams v;
        v.p0[0] = static_cast<float>(s.frame++ % 64u);
        v.p0[1] = VOLUMETRIC_STRENGTH;
        v.p0[2] = shadowMaps ? 1.0f : 0.0f;
        s.Pass(ctx, s.psVol.Get(), s.volA.rtv.Get(), s.halfW, s.halfH, s.blendOff.Get(), {depth, shadowMaps}, v);
        PostParams bh;
        bh.p0[0] = 1.0f / static_cast<float>(s.halfW);
        s.Pass(ctx, s.psVolBlur.Get(), s.volB.rtv.Get(), s.halfW, s.halfH, s.blendOff.Get(),
               {depth, nullptr, s.volA.srv.Get()}, bh);
        PostParams bv;
        bv.p0[1] = 1.0f / static_cast<float>(s.halfH);
        s.Pass(ctx, s.psVolBlur.Get(), s.volA.rtv.Get(), s.halfW, s.halfH, s.blendOff.Get(),
               {depth, nullptr, s.volB.srv.Get()}, bv);
        vol = s.volA.srv.Get();
    }

    // ---- 4. bloom: bright-pass downsample chain, then additive tent upsample chain ----
    {
        PostParams d;
        d.p0[0] = 1.0f / static_cast<float>(s.width);
        d.p0[1] = 1.0f / static_cast<float>(s.height);
        d.p0[2] = 1.0f; // bright pass + Karis average
        d.p1[0] = BLOOM_THRESHOLD;
        d.p1[1] = BLOOM_KNEE;
        s.Pass(ctx, s.psDown.Get(), s.bloom[0].rtv.Get(), s.bloom[0].w, s.bloom[0].h, s.blendOff.Get(),
               {hdrScene, s.exposureSrv.Get()}, d);
        for (int i = 1; i < BLOOM_LEVELS; ++i)
        {
            PostParams dd;
            dd.p0[0] = 1.0f / static_cast<float>(s.bloom[i - 1].w);
            dd.p0[1] = 1.0f / static_cast<float>(s.bloom[i - 1].h);
            s.Pass(ctx, s.psDown.Get(), s.bloom[i].rtv.Get(), s.bloom[i].w, s.bloom[i].h, s.blendOff.Get(),
                   {s.bloom[i - 1].srv.Get()}, dd);
        }
        for (int i = BLOOM_LEVELS - 2; i >= 0; --i)
        {
            PostParams u;
            u.p0[0] = 1.0f / static_cast<float>(s.bloom[i + 1].w);
            u.p0[1] = 1.0f / static_cast<float>(s.bloom[i + 1].h);
            u.p1[2] = BLOOM_UP_WEIGHT;
            s.Pass(ctx, s.psUp.Get(), s.bloom[i].rtv.Get(), s.bloom[i].w, s.bloom[i].h, s.blendAdd.Get(),
                   {s.bloom[i + 1].srv.Get()}, u);
        }
    }

    // ---- 5. composite + tonemap into the 8-bit LDR target ----
    {
        PostParams t;
        t.p0[0] = BLOOM_INTENSITY;
        t.p0[1] = SSAO_STRENGTH;
        t.p0[2] = GODRAY_STRENGTH;
        t.p1[0] = static_cast<float>(s.halfW);
        t.p1[1] = static_cast<float>(s.halfH);
        t.p1[2] = 1.0f / static_cast<float>(s.halfW);
        t.p1[3] = 1.0f / static_cast<float>(s.halfH);
        s.Pass(ctx, s.psTonemap.Get(), s.ldr.rtv.Get(), s.width, s.height, s.blendOff.Get(),
               {hdrScene, depth, s.ssaoA.srv.Get(), s.rays.srv.Get(), s.bloom[0].srv.Get(), s.exposureSrv.Get(), vol},
               t);
    }

    // ---- 6. FXAA + crosshair into the back buffer ----
    {
        PostParams f;
        s.Pass(ctx, s.psFxaa.Get(), backBuffer, s.width, s.height, s.blendOff.Get(), {s.ldr.srv.Get()}, f);
    }
}

void PostProcess::Shutdown()
{
    Impl& s = *m;
    s.ready = false;
    s.vs.Reset();
    s.psSsao.Reset();
    s.psBlur.Reset();
    s.psGod.Reset();
    s.psVol.Reset();
    s.psVolBlur.Reset();
    s.psDown.Reset();
    s.psUp.Reset();
    s.psTonemap.Reset();
    s.psFxaa.Reset();
    s.csExposure.Reset();
    s.depthOff.Reset();
    s.raster.Reset();
    s.blendOff.Reset();
    s.blendAdd.Reset();
    s.cb.Reset();
    s.ssaoA = Target();
    s.ssaoB = Target();
    s.rays = Target();
    s.volA = Target();
    s.volB = Target();
    for (Target& t : s.bloom) t = Target();
    s.ldr = Target();
    s.exposureBuf.Reset();
    s.exposureSrv.Reset();
    s.exposureUav.Reset();
}
