// Bloom: bright-pass + 13-tap downsample chain, tent upsample chain (additively blended into the larger level).
#include "post_common.hlsli"

Texture2D<float4> gSrc : register(t0);
StructuredBuffer<float4> gExposure : register(t1); // x = exposure (first pass only)

// gP0.xy = 1 / source size, gP0.z = 1 if this is the first (bright-pass) downsample, gP1.x = threshold,
// gP1.y = knee, gP1.z = upsample weight.

float3 BrightPass(float3 c, float exposure)
{
    c = min(c * exposure, 64.0);
    float l = max(c.r, max(c.g, c.b));
    float knee = gP1.y;
    float rq = clamp(l - gP1.x + knee, 0.0, 2.0 * knee);
    rq = rq * rq / (4.0 * knee + 1e-4);
    float mult = max(rq, l - gP1.x) / max(l, 1e-4);
    return c * mult;
}

float3 LoadTap(float2 uv, float exposure)
{
    float3 c = gSrc.SampleLevel(gLinearClamp, uv, 0).rgb;
    return gP0.z > 0.5 ? BrightPass(c, exposure) : c;
}

float Karis(float3 c) { return 1.0 / (1.0 + PostLuma(c)); }

float4 PSDown(PostVSOut i) : SV_Target
{
    float2 uv = i.uv;
    float2 t = gP0.xy;
    float exposure = gP0.z > 0.5 ? gExposure[0].x : 1.0;

    float3 a = LoadTap(uv + t * float2(-2, -2), exposure);
    float3 b = LoadTap(uv + t * float2(0, -2), exposure);
    float3 c = LoadTap(uv + t * float2(2, -2), exposure);
    float3 d = LoadTap(uv + t * float2(-2, 0), exposure);
    float3 e = LoadTap(uv, exposure);
    float3 f = LoadTap(uv + t * float2(2, 0), exposure);
    float3 g = LoadTap(uv + t * float2(-2, 2), exposure);
    float3 h = LoadTap(uv + t * float2(0, 2), exposure);
    float3 j = LoadTap(uv + t * float2(2, 2), exposure);
    float3 k = LoadTap(uv + t * float2(-1, -1), exposure);
    float3 l = LoadTap(uv + t * float2(1, -1), exposure);
    float3 m = LoadTap(uv + t * float2(-1, 1), exposure);
    float3 n = LoadTap(uv + t * float2(1, 1), exposure);

    float3 res;
    if (gP0.z > 0.5)
    {
        // Karis average over the 5 boxes to suppress fireflies from tiny very bright pixels.
        float3 g0 = (a + b + d + e) * 0.25;
        float3 g1 = (b + c + e + f) * 0.25;
        float3 g2 = (d + e + g + h) * 0.25;
        float3 g3 = (e + f + h + j) * 0.25;
        float3 g4 = (k + l + m + n) * 0.25;
        float w0 = 0.125 * Karis(g0), w1 = 0.125 * Karis(g1), w2 = 0.125 * Karis(g2), w3 = 0.125 * Karis(g3);
        float w4 = 0.5 * Karis(g4);
        res = (g0 * w0 + g1 * w1 + g2 * w2 + g3 * w3 + g4 * w4) / (w0 + w1 + w2 + w3 + w4);
    }
    else
    {
        res = (a + c + g + j) * 0.03125 + (b + d + f + h) * 0.0625 + e * 0.125 + (k + l + m + n) * 0.125;
    }
    return float4(res, 1.0);
}

// 3x3 tent filter of the smaller level; blended additively onto the larger level.
float4 PSUp(PostVSOut i) : SV_Target
{
    float2 uv = i.uv;
    float2 t = gP0.xy * 1.0; // source (smaller level) texel size
    float3 s = 0.0;
    s += gSrc.SampleLevel(gLinearClamp, uv + t * float2(-1, -1), 0).rgb * 1.0;
    s += gSrc.SampleLevel(gLinearClamp, uv + t * float2(0, -1), 0).rgb * 2.0;
    s += gSrc.SampleLevel(gLinearClamp, uv + t * float2(1, -1), 0).rgb * 1.0;
    s += gSrc.SampleLevel(gLinearClamp, uv + t * float2(-1, 0), 0).rgb * 2.0;
    s += gSrc.SampleLevel(gLinearClamp, uv, 0).rgb * 4.0;
    s += gSrc.SampleLevel(gLinearClamp, uv + t * float2(1, 0), 0).rgb * 2.0;
    s += gSrc.SampleLevel(gLinearClamp, uv + t * float2(-1, 1), 0).rgb * 1.0;
    s += gSrc.SampleLevel(gLinearClamp, uv + t * float2(0, 1), 0).rgb * 2.0;
    s += gSrc.SampleLevel(gLinearClamp, uv + t * float2(1, 1), 0).rgb * 1.0;
    return float4(s * (1.0 / 16.0) * gP1.z, 0.0);
}
