// Minimal HDR -> back buffer path (exposure + ACES fit), used only when the PostProcess chain is
// unavailable or disabled with the VOXEL_NO_POST environment variable. Output goes to an sRGB view.
#include "common.hlsli"

Texture2D gHdr : register(t0);

struct VSOut
{
    float4 pos : SV_Position;
};

VSOut VSMain(uint id : SV_VertexID)
{
    VSOut o;
    float2 uv = float2((id << 1) & 2, id & 2);
    o.pos = float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    return o;
}

float3 ACESFilm(float3 x)
{
    return saturate((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14));
}

float4 PSMain(VSOut i) : SV_Target
{
    float3 c = gHdr.Load(int3(i.pos.xy, 0)).rgb;
    return float4(ACESFilm(c * 0.75), 1.0);
}
