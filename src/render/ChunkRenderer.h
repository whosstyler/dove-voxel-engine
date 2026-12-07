#pragma once
#include <d3d11.h>
#include <DirectXMath.h>

#include <unordered_map>
#include <utility>
#include <vector>

#include "core/MathTypes.h"
#include "render/ShaderUtil.h"
#include "world/Chunk.h"

struct ChunkMesh;

enum ChunkBucket : int
{
    BUCKET_OPAQUE = 0,
    BUCKET_CUTOUT = 1,
    BUCKET_WATER = 2,
    BUCKET_COUNT = 3
};

// Six planes (inward-facing, normalized) extracted from a view-projection matrix.
struct Frustum
{
    DirectX::XMFLOAT4 planes[6];
    void Build(DirectX::FXMMATRIX viewProj);
    bool IntersectsAABB(const Vec3& mn, const Vec3& mx) const;
};

// Bottom of a waterfall column (where falling water lands), found from the water mesh at upload.
struct WaterImpact
{
    float x, y, z;
};

struct GpuMeshPart
{
    ComPtr<ID3D11Buffer> vb;
    ComPtr<ID3D11Buffer> ib;
    UINT indexCount = 0;
    DXGI_FORMAT indexFormat = DXGI_FORMAT_R32_UINT;
};

struct GpuChunk
{
    ChunkCoord coord;
    GpuMeshPart parts[BUCKET_COUNT];
    Vec3 boundsMin, boundsMax; // world AABB (vertical range from the actual vertices)
    std::vector<WaterImpact> impacts;
};

// GPU storage of chunk meshes: immutable vertex/index buffers per bucket per chunk (16-bit indices when
// possible), culling and drawing. Positions are world space, so drawing needs no per-chunk constants.
class ChunkRenderer
{
public:
    // Replaces the chunk's buffers (an empty mesh removes it). Returns true if waterfall impacts changed.
    bool Upload(ID3D11Device* device, const ChunkMesh& mesh);
    // Returns true if waterfall impacts changed.
    bool Remove(const ChunkCoord& coord);
    void Clear();
    size_t Count() const { return m_chunks.size(); }

    // Chunks intersecting the frustum, sorted front-to-back by distance to `eye`.
    void GatherVisible(const Frustum& frustum, const Vec3& eye, std::vector<const GpuChunk*>& out) const;
    // Chunks overlapping an orthographic shadow volume (xy inside [-1,1], not entirely beyond the far
    // plane; anything in front of the near plane is kept because it is pancaked onto it).
    void GatherShadowCasters(DirectX::FXMMATRIX shadowViewProj, std::vector<const GpuChunk*>& out) const;
    // Chunks whose columns overlap x in [minX, maxX), z in [minZ, maxZ) (top-down height maps).
    void GatherArea(int minX, int minZ, int maxX, int maxZ, std::vector<const GpuChunk*>& out) const;
    // Waterfall impact points with x in [minX, maxX) and z in [minZ, maxZ).
    void GatherImpacts(int minX, int minZ, int maxX, int maxZ, std::vector<WaterImpact>& out) const;

    // Issues one DrawIndexed per chunk that has geometry in `bucket`. Returns the number of draws.
    static UINT Draw(ID3D11DeviceContext* ctx, const std::vector<const GpuChunk*>& chunks, int bucket);

private:
    std::unordered_map<ChunkCoord, GpuChunk, ChunkCoordHash> m_chunks;
    mutable std::vector<std::pair<float, const GpuChunk*>> m_sortScratch;
};
