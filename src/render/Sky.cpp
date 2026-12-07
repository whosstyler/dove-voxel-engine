#include "render/Sky.h"

#include <wrl/client.h>

#include "core/Log.h"
#include "render/ShaderUtil.h"

using Microsoft::WRL::ComPtr;

struct SkyRenderer::Impl
{
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11DepthStencilState> depthOff;
    ComPtr<ID3D11BlendState> blendOff;
    ComPtr<ID3D11RasterizerState> raster;
};

SkyRenderer::SkyRenderer() : m(std::make_unique<Impl>()) {}
SkyRenderer::~SkyRenderer() = default;

bool SkyRenderer::ReloadShaders(ID3D11Device* device)
{
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    if (!CreateVertexShader(device, L"sky.hlsl", "VSMain", vs.GetAddressOf())) return false;
    if (!CreatePixelShader(device, L"sky.hlsl", "PSMain", ps.GetAddressOf())) return false;
    m->vs = vs;
    m->ps = ps;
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
    return true;
}

void SkyRenderer::Render(ID3D11DeviceContext* ctx)
{
    if (!m->vs || !m->ps) return;
    const float blendFactor[4] = {0, 0, 0, 0};
    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->OMSetDepthStencilState(m->depthOff.Get(), 0);
    ctx->OMSetBlendState(m->blendOff.Get(), blendFactor, 0xFFFFFFFF);
    ctx->RSSetState(m->raster.Get());
    ctx->VSSetShader(m->vs.Get(), nullptr, 0);
    ctx->PSSetShader(m->ps.Get(), nullptr, 0);
    ctx->Draw(3, 0);
}

void SkyRenderer::Shutdown()
{
    m->vs.Reset();
    m->ps.Reset();
    m->depthOff.Reset();
    m->blendOff.Reset();
    m->raster.Reset();
}
