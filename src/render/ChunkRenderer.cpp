#include "render/ChunkRenderer.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

#include "core/Log.h"
#include "world/Mesh.h"

using namespace DirectX;

namespace
{
bool CreatePart(ID3D11Device* device, const MeshBuffers& src, GpuMeshPart& out)
{
    out = GpuMeshPart{};
    if (src.Empty() || src.vertices.empty()) return true;

    D3D11_BUFFER_DESC vbd{};
    vbd.ByteWidth = static_cast<UINT>(src.vertices.size() * sizeof(ChunkVertex));
    vbd.Usage = D3D11_USAGE_IMMUTABLE;
    vbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA vinit{src.vertices.data(), 0, 0};
    if (FAILED(device->CreateBuffer(&vbd, &vinit, out.vb.GetAddressOf()))) return false;

    // 16-bit indices halve index bandwidth for the (usual) chunks with < 64k vertices.
    std::vector<uint16_t> idx16;
    const void* indexData = src.indices.data();
    UINT indexSize = sizeof(uint32_t);
    out.indexFormat = DXGI_FORMAT_R32_UINT;
    if (src.vertices.size() <= 65536)
    {
        idx16.resize(src.indices.size());
        for (size_t i = 0; i < src.indices.size(); ++i) idx16[i] = static_cast<uint16_t>(src.indices[i]);
        indexData = idx16.data();
        indexSize = sizeof(uint16_t);
        out.indexFormat = DXGI_FORMAT_R16_UINT;
    }

    D3D11_BUFFER_DESC ibd{};
    ibd.ByteWidth = static_cast<UINT>(src.indices.size() * indexSize);
    ibd.Usage = D3D11_USAGE_IMMUTABLE;
    ibd.BindFlags = D3D11_BIND_INDEX_BUFFER;
    D3D11_SUBRESOURCE_DATA iinit{indexData, 0, 0};
    if (FAILED(device->CreateBuffer(&ibd, &iinit, out.ib.GetAddressOf())))
    {
        out = GpuMeshPart{};
        return false;
    }
    out.indexCount = static_cast<UINT>(src.indices.size());
    return true;
}

// The lowest point of every falling-water column in the mesh. Falling side faces are found per
// triangle; the triangle centroid lies inside its face, which identifies the block column.
void FindWaterImpacts(const MeshBuffers& water, std::vector<WaterImpact>& out)
{
    out.clear();
    std::unordered_map<ChunkCoord, float, ChunkCoordHash> bottoms; // block column -> lowest y
    const auto& v = water.vertices;
    const auto& idx = water.indices;
    for (size_t t = 0; t + 2 < idx.size(); t += 3)
    {
        const ChunkVertex& a = v[idx[t]];
        const ChunkVertex& b = v[idx[t + 1]];
        const ChunkVertex& c = v[idx[t + 2]];
        const uint32_t flags = (a.packed >> 13) & 15u;
        const uint32_t face = a.packed & 7u;
        if (!(flags & VFLAG_FALLING) || face == FACE_POS_Y || face == FACE_NEG_Y) continue;

        float cx = (a.pos[0] + b.pos[0] + c.pos[0]) / 3.0f;
        float cz = (a.pos[2] + b.pos[2] + c.pos[2]) / 3.0f;
        // The face lies on a block boundary along its normal axis: step half a block inward.
        if (face == FACE_POS_X) cx -= 0.5f;
        if (face == FACE_NEG_X) cx += 0.5f;
        if (face == FACE_POS_Z) cz -= 0.5f;
        if (face == FACE_NEG_Z) cz += 0.5f;
        ChunkCoord column{FloorToInt(cx), FloorToInt(cz)};
        float minY = std::min(a.pos[1], std::min(b.pos[1], c.pos[1]));
        auto it = bottoms.find(column);
        if (it == bottoms.end()) bottoms.emplace(column, minY);
        else it->second = std::min(it->second, minY);
    }
    out.reserve(bottoms.size());
    for (const auto& [col, y] : bottoms)
        out.push_back({static_cast<float>(col.x) + 0.5f, y, static_cast<float>(col.z) + 0.5f});
}
} // namespace

void Frustum::Build(FXMMATRIX viewProj)
{
    XMFLOAT4X4 m;
    XMStoreFloat4x4(&m, viewProj);
    // Row-vector convention (clip = v * M): plane coefficients are combinations of M's columns.
    auto col = [&](int j) { return XMVectorSet(m.m[0][j], m.m[1][j], m.m[2][j], m.m[3][j]); };
    XMVECTOR c0 = col(0), c1 = col(1), c2 = col(2), c3 = col(3);
    XMVECTOR p[6] = {c3 + c0, c3 - c0, c3 + c1, c3 - c1, c2, c3 - c2};
    for (int i = 0; i < 6; ++i) XMStoreFloat4(&planes[i], XMPlaneNormalize(p[i]));
}

bool Frustum::IntersectsAABB(const Vec3& mn, const Vec3& mx) const
{
    for (const XMFLOAT4& p : planes)
    {
        // Corner furthest along the plane normal; if it is outside, the whole box is.
        float x = p.x >= 0.0f ? mx.x : mn.x;
        float y = p.y >= 0.0f ? mx.y : mn.y;
        float z = p.z >= 0.0f ? mx.z : mn.z;
        if (p.x * x + p.y * y + p.z * z + p.w < 0.0f) return false;
    }
    return true;
}

bool ChunkRenderer::Upload(ID3D11Device* device, const ChunkMesh& mesh)
{
    if (mesh.Empty()) return Remove(mesh.coord);

    GpuChunk chunk;
    chunk.coord = mesh.coord;
    const MeshBuffers* src[BUCKET_COUNT] = {&mesh.opaque, &mesh.cutout, &mesh.water};
    float minY = 1e9f, maxY = -1e9f;
    for (int b = 0; b < BUCKET_COUNT; ++b)
    {
        if (!CreatePart(device, *src[b], chunk.parts[b]))
            LogError("Failed to create GPU buffers for chunk (%d, %d)", mesh.coord.x, mesh.coord.z);
        for (const ChunkVertex& v : src[b]->vertices)
        {
            minY = std::min(minY, v.pos[1]);
            maxY = std::max(maxY, v.pos[1]);
        }
    }
    if (minY > maxY) minY = maxY = 0.0f;
    // Pad for wind sway of leaves and plants.
    const float pad = 0.5f;
    const float x0 = static_cast<float>(mesh.coord.x * CHUNK_SIZE_X);
    const float z0 = static_cast<float>(mesh.coord.z * CHUNK_SIZE_Z);
    chunk.boundsMin = Vec3(x0 - pad, minY - pad, z0 - pad);
    chunk.boundsMax = Vec3(x0 + CHUNK_SIZE_X + pad, maxY + pad, z0 + CHUNK_SIZE_Z + pad);
    FindWaterImpacts(mesh.water, chunk.impacts);

    bool impactsChanged = !chunk.impacts.empty();
    auto it = m_chunks.find(mesh.coord);
    if (it != m_chunks.end())
    {
        impactsChanged = impactsChanged || !it->second.impacts.empty();
        it->second = std::move(chunk);
    }
    else
    {
        m_chunks.emplace(mesh.coord, std::move(chunk));
    }
    return impactsChanged;
}

bool ChunkRenderer::Remove(const ChunkCoord& coord)
{
    auto it = m_chunks.find(coord);
    if (it == m_chunks.end()) return false;
    bool hadImpacts = !it->second.impacts.empty();
    m_chunks.erase(it);
    return hadImpacts;
}

void ChunkRenderer::Clear()
{
    m_chunks.clear();
}

void ChunkRenderer::GatherVisible(const Frustum& frustum, const Vec3& eye, std::vector<const GpuChunk*>& out) const
{
    out.clear();
    m_sortScratch.clear();
    for (const auto& [coord, chunk] : m_chunks)
    {
        if (!frustum.IntersectsAABB(chunk.boundsMin, chunk.boundsMax)) continue;
        Vec3 c = (chunk.boundsMin + chunk.boundsMax) * 0.5f;
        // Distance to the box (0 inside), so the chunk the camera stands in always comes first.
        float dx = std::max(std::fabs(eye.x - c.x) - (chunk.boundsMax.x - chunk.boundsMin.x) * 0.5f, 0.0f);
        float dy = std::max(std::fabs(eye.y - c.y) - (chunk.boundsMax.y - chunk.boundsMin.y) * 0.5f, 0.0f);
        float dz = std::max(std::fabs(eye.z - c.z) - (chunk.boundsMax.z - chunk.boundsMin.z) * 0.5f, 0.0f);
        float centerBias = Dot(eye - c, eye - c) * 1e-4f; // stable tie-break
        m_sortScratch.emplace_back(dx * dx + dy * dy + dz * dz + centerBias, &chunk);
    }
    std::sort(m_sortScratch.begin(), m_sortScratch.end(),
              [](const auto& a, const auto& b) { return a.first < b.first; });
    out.reserve(m_sortScratch.size());
    for (const auto& e : m_sortScratch) out.push_back(e.second);
}

void ChunkRenderer::GatherShadowCasters(FXMMATRIX shadowViewProj, std::vector<const GpuChunk*>& out) const
{
    out.clear();
    XMFLOAT4X4 m;
    XMStoreFloat4x4(&m, shadowViewProj);
    for (const auto& [coord, chunk] : m_chunks)
    {
        if (chunk.parts[BUCKET_OPAQUE].indexCount == 0 && chunk.parts[BUCKET_CUTOUT].indexCount == 0) continue;
        Vec3 c = (chunk.boundsMin + chunk.boundsMax) * 0.5f;
        Vec3 e = (chunk.boundsMax - chunk.boundsMin) * 0.5f;
        bool inside = true;
        for (int j = 0; j < 3 && inside; ++j)
        {
            // Orthographic: w = 1, so the box projects to centre +- sum(|M| * extents).
            float center = c.x * m.m[0][j] + c.y * m.m[1][j] + c.z * m.m[2][j] + m.m[3][j];
            float extent = e.x * std::fabs(m.m[0][j]) + e.y * std::fabs(m.m[1][j]) + e.z * std::fabs(m.m[2][j]);
            if (j < 2) inside = center + extent >= -1.0f && center - extent <= 1.0f;
            else inside = center - extent <= 1.0f;
        }
        if (inside) out.push_back(&chunk);
    }
}

void ChunkRenderer::GatherArea(int minX, int minZ, int maxX, int maxZ, std::vector<const GpuChunk*>& out) const
{
    out.clear();
    const int cx0 = FloorDiv(minX, CHUNK_SIZE_X), cx1 = FloorDiv(maxX - 1, CHUNK_SIZE_X);
    const int cz0 = FloorDiv(minZ, CHUNK_SIZE_Z), cz1 = FloorDiv(maxZ - 1, CHUNK_SIZE_Z);
    for (int cz = cz0; cz <= cz1; ++cz)
    {
        for (int cx = cx0; cx <= cx1; ++cx)
        {
            auto it = m_chunks.find({cx, cz});
            if (it != m_chunks.end()) out.push_back(&it->second);
        }
    }
}

void ChunkRenderer::GatherImpacts(int minX, int minZ, int maxX, int maxZ, std::vector<WaterImpact>& out) const
{
    const int cx0 = FloorDiv(minX, CHUNK_SIZE_X), cx1 = FloorDiv(maxX - 1, CHUNK_SIZE_X);
    const int cz0 = FloorDiv(minZ, CHUNK_SIZE_Z), cz1 = FloorDiv(maxZ - 1, CHUNK_SIZE_Z);
    for (int cz = cz0; cz <= cz1; ++cz)
    {
        for (int cx = cx0; cx <= cx1; ++cx)
        {
            auto it = m_chunks.find({cx, cz});
            if (it == m_chunks.end()) continue;
            for (const WaterImpact& w : it->second.impacts)
            {
                if (w.x >= minX && w.x < maxX && w.z >= minZ && w.z < maxZ) out.push_back(w);
            }
        }
    }
}

UINT ChunkRenderer::Draw(ID3D11DeviceContext* ctx, const std::vector<const GpuChunk*>& chunks, int bucket)
{
    const UINT stride = sizeof(ChunkVertex);
    const UINT offset = 0;
    UINT draws = 0;
    for (const GpuChunk* chunk : chunks)
    {
        const GpuMeshPart& part = chunk->parts[bucket];
        if (part.indexCount == 0) continue;
        ctx->IASetVertexBuffers(0, 1, part.vb.GetAddressOf(), &stride, &offset);
        ctx->IASetIndexBuffer(part.ib.Get(), part.indexFormat, 0);
        ctx->DrawIndexed(part.indexCount, 0, 0);
        ++draws;
    }
    return draws;
}
