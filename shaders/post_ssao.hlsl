// Screen-space ambient occlusion at half resolution + depth-aware separable blur.
// Normals are reconstructed from depth; output is a 0..1 visibility (1 = unoccluded).
#include "post_common.hlsli"

Texture2D<float> gDepth : register(t0);
Texture2D<float> gAO : register(t1); // blur input (half res)

#define SSAO_SAMPLES 14

// Hemisphere kernel (z up), lengths biased towards the centre; fixed so the result is deterministic.
static const float3 KERNEL[SSAO_SAMPLES] = {
    float3(0.2024, 0.0726, 0.1136),  float3(-0.1352, 0.2118, 0.1760), float3(0.0911, -0.3052, 0.2294),
    float3(-0.3347, -0.1129, 0.2481), float3(0.4421, 0.1850, 0.2655),  float3(-0.2086, 0.4533, 0.3351),
    float3(0.1450, -0.5410, 0.3012), float3(0.5802, -0.2791, 0.3480),  float3(-0.5603, 0.3318, 0.4021),
    float3(-0.3015, -0.6215, 0.4310), float3(0.2380, 0.4120, 0.7010),  float3(-0.6804, -0.0951, 0.5120),
    float3(0.1100, 0.1930, 0.9020),  float3(0.5310, 0.5290, 0.5330)};

float PSSsao(PostVSOut i) : SV_Target
{
    float2 uv = i.uv;
    float depth = gDepth.SampleLevel(gPointClamp, uv, 0);
    if (depth >= 0.99999) return 1.0;

    float2 px = gScreenSize.zw;
    float3 P = ViewPosFromDepth(uv, depth);
    float dR = gDepth.SampleLevel(gPointClamp, uv + float2(px.x, 0), 0);
    float dL = gDepth.SampleLevel(gPointClamp, uv - float2(px.x, 0), 0);
    float dD = gDepth.SampleLevel(gPointClamp, uv + float2(0, px.y), 0);
    float dU = gDepth.SampleLevel(gPointClamp, uv - float2(0, px.y), 0);
    float3 PR = ViewPosFromDepth(uv + float2(px.x, 0), dR);
    float3 PL = ViewPosFromDepth(uv - float2(px.x, 0), dL);
    float3 PD = ViewPosFromDepth(uv + float2(0, px.y), dD);
    float3 PU = ViewPosFromDepth(uv - float2(0, px.y), dU);
    // Use the neighbour with the smaller depth step on each axis (avoids normals smeared over silhouettes).
    float3 dx = abs(PR.z - P.z) < abs(P.z - PL.z) ? PR - P : P - PL;
    float3 dy = abs(PD.z - P.z) < abs(P.z - PU.z) ? PD - P : P - PU;
    float3 N = normalize(cross(dx, dy)); // faces the camera (LH view space)

    float2 pix = i.pos.xy;
    float ang = IGN(pix) * 6.2831853;
    float3 rnd = float3(cos(ang), sin(ang), 0.0);
    float3 T = normalize(rnd - N * dot(rnd, N));
    float3 B = cross(N, T);

    float radius = 1.1 + P.z * 0.004; // blocks; grows slightly with distance to keep the effect visible
    float bias = 0.03 + P.z * 0.0015;
    float occ = 0.0;
    [unroll]
    for (int k = 0; k < SSAO_SAMPLES; ++k)
    {
        float3 kv = KERNEL[k];
        float3 sp = P + (T * kv.x + B * kv.y + N * kv.z) * radius;
        float4 clip = mul(float4(sp, 1.0), gProj);
        float2 suv = float2(clip.x / clip.w * 0.5 + 0.5, 0.5 - clip.y / clip.w * 0.5);
        float sd = gDepth.SampleLevel(gPointClamp, suv, 0);
        float sz = ViewPosFromDepth(suv, sd).z;
        if (sd >= 0.99999) sz = 1e5;
        float diff = sp.z - sz; // > 0: the surface is in front of the sample point
        float range = saturate(radius / max(abs(P.z - sz), 1e-3));
        occ += (diff > bias ? 1.0 : 0.0) * range * range * (3.0 - 2.0 * range);
    }
    float ao = 1.0 - occ / SSAO_SAMPLES;
    return saturate(pow(ao, 1.6));
}

// gP0.xy = blur step in uv units (one half-res texel along the blur axis).
float PSBlur(PostVSOut i) : SV_Target
{
    float2 uv = i.uv;
    float2 stepUV = gP0.xy;
    float dC = gDepth.SampleLevel(gPointClamp, uv, 0);
    float ao0 = gAO.SampleLevel(gPointClamp, uv, 0);
    if (dC >= 0.99999) return ao0;
    float zC = LinearizeDepth(dC);
    float sum = ao0 * 0.2;
    float wsum = 0.2;
    const float W[4] = {0.17, 0.12, 0.07, 0.03};
    [unroll]
    for (int s = 1; s <= 4; ++s)
    {
        [unroll]
        for (int sgn = -1; sgn <= 1; sgn += 2)
        {
            float2 suv = uv + stepUV * (float)(s * sgn);
            float d = gDepth.SampleLevel(gPointClamp, suv, 0);
            float z = LinearizeDepth(d);
            float w = W[s - 1] * saturate(1.0 - abs(z - zC) / (0.08 * zC + 0.15));
            sum += gAO.SampleLevel(gPointClamp, suv, 0) * w;
            wsum += w;
        }
    }
    return sum / wsum;
}
