// Instanced RenderBox drawing: sorting into ranges, the structured instance buffer, per-draw constants.
// Shaders: shaders/boxes.hlsl (compiled with the Renderer's ShaderSet).
#include "render/BoxRenderer.h"

#include <algorithm>
#include <cstring>

#include "core/Log.h"

namespace
{
// Mirrors `struct BoxInstance` in shaders/boxes.hlsl.
struct BoxInstance
{
    float r0[4], r1[4], r2[4];
    uint32_t color;
    uint32_t packed; // texLayer | flags << 16 | emissive << 24
    float flash;
    float density;
};
static_assert(sizeof(BoxInstance) == 64, "box instance layout");

struct BoxPassConstants
{
    uint32_t base[4]; // x = first instance of the draw
};

void WriteInstance(BoxInstance& dst, const RenderBox& b)
{
    std::memcpy(dst.r0, b.m[0], sizeof(dst.r0));
    std::memcpy(dst.r1, b.m[1], sizeof(dst.r1));
    std::memcpy(dst.r2, b.m[2], sizeof(dst.r2));
    dst.color = b.color;
    dst.packed = static_cast<uint32_t>(b.texLayer) | (static_cast<uint32_t>(b.flags) << 16) |
                 (static_cast<uint32_t>(b.emissive) << 24);
    dst.flash = b.flash;
    dst.density = std::max(b.pixelDensity, 0.0f);
}
} // namespace

bool BoxRenderer::Init(ID3D11Device* device)
{
    D3D11_BUFFER_DESC cb{};
    cb.ByteWidth = sizeof(BoxPassConstants);
    cb.Usage = D3D11_USAGE_DYNAMIC;
    cb.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cb.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(device->CreateBuffer(&cb, nullptr, m_cb.ReleaseAndGetAddressOf())))
    {
        LogError("BoxRenderer: failed to create the constant buffer");
        return false;
    }
    return true;
}

void BoxRenderer::Shutdown()
{
    *this = BoxRenderer();
}

bool BoxRenderer::EnsureCapacity(ID3D11Device* device, UINT count)
{
    if (count <= m_capacity && m_buffer) return true;
    UINT cap = std::max(256u, m_capacity);
    while (cap < count) cap *= 2;
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = cap * sizeof(BoxInstance);
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    bd.StructureByteStride = sizeof(BoxInstance);
    m_buffer.Reset();
    m_srv.Reset();
    m_capacity = 0;
    if (FAILED(device->CreateBuffer(&bd, nullptr, m_buffer.GetAddressOf())) ||
        FAILED(device->CreateShaderResourceView(m_buffer.Get(), nullptr, m_srv.GetAddressOf())))
    {
        LogError("BoxRenderer: failed to create the instance buffer (%u boxes)", cap);
        m_buffer.Reset();
        m_srv.Reset();
        return false;
    }
    m_capacity = cap;
    return true;
}

void BoxRenderer::Prepare(ID3D11Device* device, ID3D11DeviceContext* ctx, const std::vector<RenderBox>* boxes,
                          const Vec3& eye)
{
    for (UINT& c : m_count) c = 0;
    if (!boxes || boxes->empty() || !m_cb) return;

    m_casters.clear();
    m_noShadow.clear();
    m_view.clear();
    m_translucent.clear();
    const std::vector<RenderBox>& list = *boxes;
    for (uint32_t i = 0; i < static_cast<uint32_t>(list.size()); ++i)
    {
        const RenderBox& b = list[i];
        if (b.flags & BOX_VIEW_SPACE) m_view.push_back(i);
        else if ((b.color >> 24) < 255u)
        {
            if ((b.color >> 24) == 0u) continue; // fully transparent: nothing to draw
            const float dx = b.m[0][3] - eye.x, dy = b.m[1][3] - eye.y, dz = b.m[2][3] - eye.z;
            m_translucent.emplace_back(dx * dx + dy * dy + dz * dz, i);
        }
        else if (b.flags & BOX_NO_SHADOW) m_noShadow.push_back(i);
        else m_casters.push_back(i);
    }
    std::sort(m_translucent.begin(), m_translucent.end(),
              [](const auto& a, const auto& b) { return a.first > b.first; }); // back to front

    const UINT total = static_cast<UINT>(m_casters.size() + m_noShadow.size() + m_translucent.size() + m_view.size());
    if (total == 0 || !EnsureCapacity(device, total)) return;
    D3D11_MAPPED_SUBRESOURCE mapped;
    if (FAILED(ctx->Map(m_buffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return;
    auto* dst = static_cast<BoxInstance*>(mapped.pData);
    UINT n = 0;
    for (uint32_t i : m_casters) WriteInstance(dst[n++], list[i]);
    for (uint32_t i : m_noShadow) WriteInstance(dst[n++], list[i]);
    for (const auto& t : m_translucent) WriteInstance(dst[n++], list[t.second]);
    for (uint32_t i : m_view) WriteInstance(dst[n++], list[i]);
    ctx->Unmap(m_buffer.Get(), 0);

    const UINT casters = static_cast<UINT>(m_casters.size()), noShadow = static_cast<UINT>(m_noShadow.size());
    const UINT translucent = static_cast<UINT>(m_translucent.size());
    m_first[RANGE_CASTERS] = 0;
    m_count[RANGE_CASTERS] = casters;
    m_first[RANGE_OPAQUE] = 0;
    m_count[RANGE_OPAQUE] = casters + noShadow;
    m_first[RANGE_TRANSLUCENT] = casters + noShadow;
    m_count[RANGE_TRANSLUCENT] = translucent;
    m_first[RANGE_VIEW] = casters + noShadow + translucent;
    m_count[RANGE_VIEW] = static_cast<UINT>(m_view.size());
}

void BoxRenderer::Draw(ID3D11DeviceContext* ctx, Range r)
{
    if (m_count[r] == 0 || !m_srv) return;
    D3D11_MAPPED_SUBRESOURCE mapped;
    if (FAILED(ctx->Map(m_cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return;
    const BoxPassConstants c = {{m_first[r], 0, 0, 0}};
    std::memcpy(mapped.pData, &c, sizeof(c));
    ctx->Unmap(m_cb.Get(), 0);

    ctx->VSSetConstantBuffers(4, 1, m_cb.GetAddressOf());
    ctx->VSSetShaderResources(8, 1, m_srv.GetAddressOf());
    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->DrawInstanced(36, m_count[r], 0, 0);
}

void BoxRenderer::Unbind(ID3D11DeviceContext* ctx)
{
    ID3D11ShaderResourceView* nullSrv = nullptr;
    ctx->VSSetShaderResources(8, 1, &nullSrv);
}
