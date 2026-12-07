#include "render/Sky.h"

#include <wrl/client.h>

#include <algorithm>
#include <cstring>

#include "core/Log.h"
#include "render/ShaderUtil.h"

using Microsoft::WRL::ComPtr;

namespace
{
// Must match SHAPE_RES / DETAIL_RES / WEATHER_RES in shaders/clouds.hlsl.
constexpr UINT SHAPE_RES = 128;
constexpr UINT DETAIL_RES = 32;
constexpr UINT WEATHER_RES = 1024;
// Cloud raymarch resolution divisor (2 = half width and height).
constexpr int CLOUD_DOWNSCALE = 2;
// Multiplier on the raymarch step count (quality / cost knob).
constexpr float CLOUD_STEP_SCALE = 1.0f;

// Mirrors cbuffer SkyCB (b2) in shaders/clouds.hlsl.
struct SkyConstants
{
    float frame[4];
    float size[4];
};

struct CloudTarget
{
    ComPtr<ID3D11Texture2D> tex;
    ComPtr<ID3D11RenderTargetView> rtv;
    ComPtr<ID3D11ShaderResourceView> srv;
};

bool CreateCloudTarget(ID3D11Device* device, int w, int h, CloudTarget& t)
{
    t = CloudTarget();
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = static_cast<UINT>(w);
    td.Height = static_cast<UINT>(h);
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(device->CreateTexture2D(&td, nullptr, t.tex.GetAddressOf()))) return false;
    if (FAILED(device->CreateRenderTargetView(t.tex.Get(), nullptr, t.rtv.GetAddressOf()))) return false;
    if (FAILED(device->CreateShaderResourceView(t.tex.Get(), nullptr, t.srv.GetAddressOf()))) return false;
    return true;
}

// A GPU-baked noise texture (UAV for the bake, SRV for sampling).
struct NoiseTexture
{
    ComPtr<ID3D11Resource> tex;
    ComPtr<ID3D11ShaderResourceView> srv;
    ComPtr<ID3D11UnorderedAccessView> uav;
};

bool CreateNoise3D(ID3D11Device* device, UINT res, NoiseTexture& n)
{
    D3D11_TEXTURE3D_DESC td = {};
    td.Width = td.Height = td.Depth = res;
    td.MipLevels = 1;
    td.Format = DXGI_FORMAT_R8_UNORM;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
    ComPtr<ID3D11Texture3D> tex;
    if (FAILED(device->CreateTexture3D(&td, nullptr, tex.GetAddressOf()))) return false;
    n.tex = tex;
    if (FAILED(device->CreateShaderResourceView(tex.Get(), nullptr, n.srv.GetAddressOf()))) return false;
    return SUCCEEDED(device->CreateUnorderedAccessView(tex.Get(), nullptr, n.uav.GetAddressOf()));
}

bool CreateNoise2D(ID3D11Device* device, UINT res, NoiseTexture& n)
{
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = td.Height = res;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R16_FLOAT;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
    ComPtr<ID3D11Texture2D> tex;
    if (FAILED(device->CreateTexture2D(&td, nullptr, tex.GetAddressOf()))) return false;
    n.tex = tex;
    if (FAILED(device->CreateShaderResourceView(tex.Get(), nullptr, n.srv.GetAddressOf()))) return false;
    return SUCCEEDED(device->CreateUnorderedAccessView(tex.Get(), nullptr, n.uav.GetAddressOf()));
}
} // namespace

struct SkyRenderer::Impl
{
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps, psMarch, psResolve;
    ComPtr<ID3D11ComputeShader> csShape, csDetail, csWeather;
    ComPtr<ID3D11DepthStencilState> depthOff;
    ComPtr<ID3D11BlendState> blendOff;
    ComPtr<ID3D11RasterizerState> raster;
    ComPtr<ID3D11Buffer> cb;

    NoiseTexture shape, detail, weatherMap;
    bool noiseReady = false; // baked with the current shaders
    bool cloudsOk = false;   // noise textures exist

    CloudTarget march;      // this frame's raymarch
    CloudTarget history[2]; // temporal accumulation ping-pong
    int cw = 0, ch = 0;     // cloud target size
    int histIndex = 0;      // history[histIndex] holds the latest resolved result
    bool histValid = false;
    unsigned frame = 0;

    void BakeNoise(ID3D11DeviceContext* ctx);
    bool EnsureTargets(ID3D11Device* device, int w, int h);
};

void SkyRenderer::Impl::BakeNoise(ID3D11DeviceContext* ctx)
{
    if (!csShape || !csDetail || !csWeather) return;
    ID3D11UnorderedAccessView* uavs[3] = {shape.uav.Get(), detail.uav.Get(), weatherMap.uav.Get()};
    ctx->CSSetUnorderedAccessViews(0, 3, uavs, nullptr);
    ctx->CSSetShader(csShape.Get(), nullptr, 0);
    ctx->Dispatch(SHAPE_RES / 4, SHAPE_RES / 4, SHAPE_RES / 4);
    ctx->CSSetShader(csDetail.Get(), nullptr, 0);
    ctx->Dispatch(DETAIL_RES / 4, DETAIL_RES / 4, DETAIL_RES / 4);
    ctx->CSSetShader(csWeather.Get(), nullptr, 0);
    ctx->Dispatch(WEATHER_RES / 8, WEATHER_RES / 8, 1);
    ID3D11UnorderedAccessView* nulls[3] = {};
    ctx->CSSetUnorderedAccessViews(0, 3, nulls, nullptr);
    ctx->CSSetShader(nullptr, nullptr, 0);
    noiseReady = true;
}

bool SkyRenderer::Impl::EnsureTargets(ID3D11Device* device, int w, int h)
{
    w = std::max(w, 1);
    h = std::max(h, 1);
    if (w == cw && h == ch && march.rtv) return true;
    bool ok = CreateCloudTarget(device, w, h, march);
    ok = ok && CreateCloudTarget(device, w, h, history[0]);
    ok = ok && CreateCloudTarget(device, w, h, history[1]);
    if (!ok)
    {
        LogError("SkyRenderer: failed to create the cloud render targets");
        march = CloudTarget();
        history[0] = history[1] = CloudTarget();
        cw = ch = 0;
        return false;
    }
    cw = w;
    ch = h;
    histValid = false;
    return true;
}

SkyRenderer::SkyRenderer() : m(std::make_unique<Impl>()) {}
SkyRenderer::~SkyRenderer() = default;

bool SkyRenderer::ReloadShaders(ID3D11Device* device)
{
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps, psMarch, psResolve;
    ComPtr<ID3D11ComputeShader> csShape, csDetail, csWeather;
    bool ok = true;
    ok &= CreateVertexShader(device, L"sky.hlsl", "VSMain", vs.GetAddressOf());
    ok &= CreatePixelShader(device, L"sky.hlsl", "PSMain", ps.GetAddressOf());
    ok &= CreatePixelShader(device, L"clouds.hlsl", "PSMarch", psMarch.GetAddressOf());
    ok &= CreatePixelShader(device, L"clouds.hlsl", "PSResolve", psResolve.GetAddressOf());
    ok &= CreateComputeShader(device, L"clouds.hlsl", "CSShape", csShape.GetAddressOf());
    ok &= CreateComputeShader(device, L"clouds.hlsl", "CSDetail", csDetail.GetAddressOf());
    ok &= CreateComputeShader(device, L"clouds.hlsl", "CSWeather", csWeather.GetAddressOf());
    if (!ok) return false;
    m->vs = vs;
    m->ps = ps;
    m->psMarch = psMarch;
    m->psResolve = psResolve;
    m->csShape = csShape;
    m->csDetail = csDetail;
    m->csWeather = csWeather;
    // Re-bake the noise with the new shaders and drop the history (it was made with the old ones).
    m->noiseReady = false;
    m->histValid = false;
    return true;
}

bool SkyRenderer::Init(ID3D11Device* device)
{
    if (!ReloadShaders(device)) return false;

    D3D11_DEPTH_STENCIL_DESC ds = {};
    ds.DepthEnable = FALSE;
    ds.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    ds.DepthFunc = D3D11_COMPARISON_ALWAYS;
    if (FAILED(device->CreateDepthStencilState(&ds, m->depthOff.ReleaseAndGetAddressOf()))) return false;

    D3D11_BLEND_DESC bd = {};
    bd.RenderTarget[0].BlendEnable = FALSE;
    bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    if (FAILED(device->CreateBlendState(&bd, m->blendOff.ReleaseAndGetAddressOf()))) return false;

    D3D11_RASTERIZER_DESC rd = {};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    if (FAILED(device->CreateRasterizerState(&rd, m->raster.ReleaseAndGetAddressOf()))) return false;

    D3D11_BUFFER_DESC cbd = {};
    cbd.ByteWidth = sizeof(SkyConstants);
    cbd.Usage = D3D11_USAGE_DYNAMIC;
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(device->CreateBuffer(&cbd, nullptr, m->cb.ReleaseAndGetAddressOf()))) return false;

    // Without the noise textures the sky still renders, just without volumetric clouds.
    m->cloudsOk = CreateNoise3D(device, SHAPE_RES, m->shape) && CreateNoise3D(device, DETAIL_RES, m->detail) &&
                  CreateNoise2D(device, WEATHER_RES, m->weatherMap);
    if (!m->cloudsOk) LogError("SkyRenderer: failed to create the cloud noise textures; volumetric clouds disabled");
    return true;
}

void SkyRenderer::Render(ID3D11DeviceContext* ctx, bool drawClouds)
{
    if (!m->vs || !m->ps) return;
    Impl& s = *m;

    // The Renderer has bound the HDR target and its viewport: remember them for the final sky draw.
    D3D11_VIEWPORT vp = {};
    UINT numVp = 1;
    ctx->RSGetViewports(&numVp, &vp);
    ComPtr<ID3D11RenderTargetView> hdrRtv;
    ctx->OMGetRenderTargets(1, hdrRtv.GetAddressOf(), nullptr);

    const float blendFactor[4] = {0, 0, 0, 0};
    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->OMSetDepthStencilState(s.depthOff.Get(), 0);
    ctx->OMSetBlendState(s.blendOff.Get(), blendFactor, 0xFFFFFFFF);
    ctx->RSSetState(s.raster.Get());
    ctx->VSSetShader(s.vs.Get(), nullptr, 0);

    // ---- volumetric clouds: march (reduced res) -> temporal resolve ----
    ID3D11ShaderResourceView* cloudSrv = nullptr;
    ComPtr<ID3D11Device> device;
    ctx->GetDevice(device.GetAddressOf());
    const int w = static_cast<int>(vp.Width + 0.5f) / CLOUD_DOWNSCALE;
    const int h = static_cast<int>(vp.Height + 0.5f) / CLOUD_DOWNSCALE;
    if (!drawClouds) s.histValid = false; // the history is stale when the clouds come back
    if (drawClouds && s.cloudsOk && s.psMarch && s.psResolve && hdrRtv && s.EnsureTargets(device.Get(), w, h))
    {
        if (!s.noiseReady) s.BakeNoise(ctx);

        SkyConstants c = {};
        c.frame[0] = static_cast<float>(s.frame % 1024u);
        c.frame[1] = s.histValid ? 1.0f : 0.0f;
        c.frame[2] = CLOUD_STEP_SCALE;
        c.size[0] = static_cast<float>(s.cw);
        c.size[1] = static_cast<float>(s.ch);
        c.size[2] = 1.0f / static_cast<float>(s.cw);
        c.size[3] = 1.0f / static_cast<float>(s.ch);
        D3D11_MAPPED_SUBRESOURCE mapped;
        if (SUCCEEDED(ctx->Map(s.cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
        {
            std::memcpy(mapped.pData, &c, sizeof(c));
            ctx->Unmap(s.cb.Get(), 0);
        }
        ID3D11Buffer* cbs[1] = {s.cb.Get()};
        ctx->PSSetConstantBuffers(2, 1, cbs);

        D3D11_VIEWPORT cvp = {0.0f, 0.0f, static_cast<float>(s.cw), static_cast<float>(s.ch), 0.0f, 1.0f};
        ctx->RSSetViewports(1, &cvp);

        // March into the scratch target.
        ctx->OMSetRenderTargets(1, s.march.rtv.GetAddressOf(), nullptr);
        ID3D11ShaderResourceView* noise[3] = {s.shape.srv.Get(), s.detail.srv.Get(), s.weatherMap.srv.Get()};
        ctx->PSSetShaderResources(0, 3, noise);
        ctx->PSSetShader(s.psMarch.Get(), nullptr, 0);
        ctx->Draw(3, 0);
        ID3D11ShaderResourceView* nulls[5] = {};
        ctx->PSSetShaderResources(0, 3, nulls);

        // Resolve against the history into the other history buffer.
        const int next = s.histIndex ^ 1;
        ctx->OMSetRenderTargets(1, s.history[next].rtv.GetAddressOf(), nullptr);
        ID3D11ShaderResourceView* res[2] = {s.march.srv.Get(), s.history[s.histIndex].srv.Get()};
        ctx->PSSetShaderResources(3, 2, res);
        ctx->PSSetShader(s.psResolve.Get(), nullptr, 0);
        ctx->Draw(3, 0);
        ctx->PSSetShaderResources(3, 2, nulls);

        s.histIndex = next;
        s.histValid = true;
        ++s.frame;
        cloudSrv = s.history[next].srv.Get();
        ID3D11Buffer* nullCb[1] = {nullptr};
        ctx->PSSetConstantBuffers(2, 1, nullCb);
    }

    // ---- sky, compositing the clouds ----
    ctx->RSSetViewports(1, &vp);
    ctx->OMSetRenderTargets(1, hdrRtv.GetAddressOf(), nullptr);
    ctx->PSSetShaderResources(0, 1, &cloudSrv);
    ctx->PSSetShader(s.ps.Get(), nullptr, 0);
    ctx->Draw(3, 0);
    ID3D11ShaderResourceView* nullSrv = nullptr;
    ctx->PSSetShaderResources(0, 1, &nullSrv);
}

void SkyRenderer::Shutdown()
{
    *m = Impl();
}
