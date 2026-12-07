// Auto exposure: one thread group samples the HDR scene on a low-discrepancy pattern, averages log luminance
// with centre weighting and adapts the stored exposure smoothly (state in a 1-element structured buffer).
// state: x = exposure, y = last time (s), z = measured average luminance, w = initialised flag.
#include "post_common.hlsli"

Texture2D<float4> gScene : register(t0);
RWStructuredBuffer<float4> gState : register(u0);

groupshared float2 sSum[256];

[numthreads(256, 1, 1)]
void CSMain(uint tid : SV_GroupIndex)
{
    float sumLog = 0.0, sumW = 0.0;
    [loop]
    for (uint i = 0; i < 16; ++i)
    {
        float n = (float)(tid * 16 + i);
        float2 uv = frac(0.5 + n * float2(0.7548776662, 0.5698402910));
        float3 c = gScene.SampleLevel(gLinearClamp, uv, 0).rgb;
        float lum = min(PostLuma(c), 12.0); // keep the sun disc from dominating
        float2 q = uv - 0.5;
        float w = 1.0 - 0.55 * saturate(dot(q, q) * 3.0);
        sumLog += log2(max(lum, 1e-4)) * w;
        sumW += w;
    }
    sSum[tid] = float2(sumLog, sumW);
    GroupMemoryBarrierWithGroupSync();
    [unroll]
    for (uint s = 128; s > 0; s >>= 1)
    {
        if (tid < s) sSum[tid] += sSum[tid + s];
        GroupMemoryBarrierWithGroupSync();
    }
    if (tid == 0)
    {
        float avg = exp2(sSum[0].x / max(sSum[0].y, 1e-4));
        float day = gTimeParams.y;
        // Target key: what average luminance should map to. Darker at night so night stays night.
        float key = lerp(0.07, 0.2, day);
        // Under a closing deck the eye should not fully adapt back to a sunny day: overcast reads darker and
        // moodier (still readable: about half a stop at a full storm deck).
        key *= lerp(1.0, 0.72, smoothstep(0.5, 1.0, gWeather.z));
        float target = clamp(key / max(avg, 1e-4), 0.30, 10.0);
        float4 st = gState[0];
        float now = gCameraPos.w;
        float dt = clamp(now - st.y, 0.0, 0.25);
        float curLog = log2(max(st.x, 1e-3));
        float tgtLog = log2(target);
        // Eyes adapt faster to bright light than to darkness.
        float speed = tgtLog < curLog ? 2.2 : 0.9;
        float newLog = st.w < 0.5 ? tgtLog : curLog + (tgtLog - curLog) * (1.0 - exp(-dt * speed));
        gState[0] = float4(exp2(newLog), now, avg, 1.0);
    }
}
