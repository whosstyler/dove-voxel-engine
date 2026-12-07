// Volumetric sun shafts: radial blur of the bright-sky mask towards the sun's screen position.
// Output (half res, additive light before exposure): rgb.
#include "post_common.hlsli"
#include "sky.hlsli"

Texture2D<float4> gScene : register(t0);
Texture2D<float> gDepth : register(t1);

#define RAY_SAMPLES 44

float4 PSMain(PostVSOut i) : SV_Target
{
    float3 s = gSunDir.xyz;
    float4 clip = mul(float4(gCameraPos.xyz + s * 1000.0, 1.0), gViewProj);
    float facing = clip.w / 1000.0; // cos of the angle between the view axis and the sun direction (for a symmetric frustum, roughly)
    float vis = smoothstep(0.02, 0.35, facing) * smoothstep(-0.03, 0.12, s.y);
    if (vis <= 0.0 || gFogParams.w > 0.5) return 0.0;

    float2 sunNdc = clip.xy / max(clip.w, 1e-3);
    float2 sunUV = float2(sunNdc.x * 0.5 + 0.5, 0.5 - sunNdc.y * 0.5);
    // Fade out when the sun is far outside the screen.
    float2 outside = max(abs(sunUV - 0.5) - 0.5, 0.0);
    vis *= 1.0 - smoothstep(0.0, 0.9, length(outside));
    if (vis <= 0.0) return 0.0;

    float2 uv = i.uv;
    float2 aspect = float2(gScreenSize.x / gScreenSize.y, 1.0);
    float2 toSun = sunUV - uv;
    float distSun = length(toSun * aspect);
    float2 delta = toSun * (0.95 / RAY_SAMPLES);
    float jitter = IGN(i.pos.xy + frac(gCameraPos.w) * 17.0);
    float2 p = uv + delta * jitter;

    float acc = 0.0;
    float decay = 1.0;
    [loop]
    for (int k = 0; k < RAY_SAMPLES; ++k)
    {
        float d = gDepth.SampleLevel(gPointClamp, p, 0);
        if (d >= 0.99999)
        {
            float3 c = gScene.SampleLevel(gLinearClamp, p, 0).rgb;
            // Clouds darken the mask (their luminance is lower than clear sky next to the sun).
            acc += saturate(PostLuma(c) * 0.25) * decay;
        }
        decay *= 0.965;
        p += delta;
    }
    acc /= RAY_SAMPLES;

    float sunI = SkySunIntensity();
    float3 tint = SkySunTransmit(s.y, 0.8) * sunI;
    // Stronger when looking towards the sun, falling off with screen distance. Kept subtle: over open sky
    // the mask is all bright, so this mostly adds a uniform glow on top of the sky's own Mie halo.
    float falloff = 1.0 / (1.0 + distSun * distSun * 6.0);
    return float4(tint * acc * falloff * vis * gP0.x * 0.4, 1.0);
}
