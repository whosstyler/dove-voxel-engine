// Shadow map pass: depth only, rendered once per cascade (gPassInfo.x) from the sun (or moon) direction.
// VSMain for opaque and cutout geometry (with the same wind sway as the main pass), PSCutout for the
// alpha test of leaves / plants / glass. Opaque geometry runs without a pixel shader.
// VSHeight renders the camera-centred top-down height maps the same way (depth only).
#include "chunk_common.hlsli"

Texture2DArray gBlockTextures : register(t0);

struct VSOut
{
    float4 pos : SV_Position;
    float3 uvLayer : TEXCOORD0;
};

VSOut VSMain(ChunkVSIn v)
{
    VSOut o;
    uint flags = VtxFlags(v.data);
    float3 p = v.pos + WindOffset(v.pos, flags);
    o.pos = mul(float4(p, 1.0), gShadowViewProj[gPassInfo.x]);
    o.uvLayer = float3(v.uv, (float)VtxTexLayer(v.data));
    return o;
}

// Top-down height maps (rain occluders / water surfaces, see weather.hlsli): depth only, no wind sway.
float4 VSHeight(ChunkVSIn v) : SV_Position
{
    return mul(float4(v.pos, 1.0), gHeightViewProj);
}

void PSCutout(VSOut i)
{
    float a = gBlockTextures.Sample(gPointWrap, i.uvLayer).a;
    clip(a - 0.5);
}
