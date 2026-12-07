// Outline of the selected block: its 12 edges (inflated slightly) drawn as 2-pixel screen-space quads.
// Draw(72) without vertex buffers: 6 vertices per edge.
#include "common.hlsli"

static const float3 CORNERS[8] = {
    float3(0, 0, 0), float3(1, 0, 0), float3(1, 0, 1), float3(0, 0, 1),
    float3(0, 1, 0), float3(1, 1, 0), float3(1, 1, 1), float3(0, 1, 1)};
static const uint2 EDGES[12] = {
    uint2(0, 1), uint2(1, 2), uint2(2, 3), uint2(3, 0),
    uint2(4, 5), uint2(5, 6), uint2(6, 7), uint2(7, 4),
    uint2(0, 4), uint2(1, 5), uint2(2, 6), uint2(3, 7)};
// Quad corners: x = which end of the edge (0 = a, 1 = b), y = side (-1 / +1)
static const float2 QUAD[6] = {float2(0, -1), float2(1, -1), float2(0, 1), float2(0, 1), float2(1, -1), float2(1, 1)};

static const float INFLATE = 0.004;
static const float HALF_WIDTH_PX = 1.1;

struct VSOut
{
    float4 pos : SV_Position;
};

VSOut VSMain(uint vid : SV_VertexID)
{
    VSOut o;
    uint2 e = EDGES[vid / 6];
    float2 q = QUAD[vid % 6];
    float3 a = gSelection.xyz + lerp(-INFLATE, 1.0 + INFLATE, CORNERS[e.x]);
    float3 b = gSelection.xyz + lerp(-INFLATE, 1.0 + INFLATE, CORNERS[e.y]);

    // Clip the edge against the near plane in view space so endpoints behind the eye don't flip.
    float3 va = mul(float4(a, 1.0), gView).xyz;
    float3 vb = mul(float4(b, 1.0), gView).xyz;
    float nearZ = gTimeParams.z * 1.5;
    if (va.z < nearZ && vb.z < nearZ)
    {
        o.pos = float4(0.0, 0.0, -1.0, 1.0); // fully behind: degenerate, clipped
        return o;
    }
    if (va.z < nearZ) va = lerp(va, vb, (nearZ - va.z) / (vb.z - va.z));
    if (vb.z < nearZ) vb = lerp(vb, va, (nearZ - vb.z) / (va.z - vb.z));

    float4 ca = mul(float4(va, 1.0), gProj);
    float4 cb = mul(float4(vb, 1.0), gProj);
    float2 dirPx = (cb.xy / cb.w - ca.xy / ca.w) * gScreenSize.xy;
    float len = length(dirPx);
    float2 dir = len > 1e-5 ? dirPx / len : float2(1.0, 0.0);
    float2 perpNdc = float2(-dir.y, dir.x) * (HALF_WIDTH_PX * 2.0) * gScreenSize.zw;

    float4 c = q.x < 0.5 ? ca : cb;
    c.xy += perpNdc * q.y * c.w;
    o.pos = c;
    return o;
}

float4 PSMain(VSOut i) : SV_Target
{
    return float4(0.015, 0.015, 0.02, 0.7);
}
