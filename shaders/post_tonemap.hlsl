// Composite + tonemap: HDR scene * SSAO + god rays + bloom, underwater distortion/tint, exposure, ACES filmic
// tonemap, colour grading, vignette. Output is sRGB-encoded (with dither) into an 8-bit UNORM target that FXAA reads.
#include "post_common.hlsli"

Texture2D<float4> gScene : register(t0);
Texture2D<float> gDepth : register(t1);
Texture2D<float> gAO : register(t2);       // half res
Texture2D<float4> gRays : register(t3);    // half res
Texture2D<float4> gBloom : register(t4);   // half res
StructuredBuffer<float4> gExposure : register(t5);

// gP0: x = bloom intensity, y = SSAO strength, z = god-ray strength, w = unused
// gP1: xy = half-res size, zw = 1 / half-res size

// Narrow ACES fit (Stephen Hill / MJP): sRGB -> AP1-ish matrices around the RRT+ODT polynomial.
static const float3x3 ACES_IN = float3x3(0.59719, 0.35458, 0.04823, 0.07600, 0.90834, 0.01566, 0.02840, 0.13383, 0.83777);
static const float3x3 ACES_OUT = float3x3(1.60475, -0.53108, -0.07367, -0.10208, 1.10813, -0.00605, -0.00327, -0.07276, 1.07602);

float3 ACESFilm(float3 c)
{
    c = mul(ACES_IN, c);
    float3 a = c * (c + 0.0245786) - 0.000090537;
    float3 b = c * (0.983729 * c + 0.4329510) + 0.238081;
    c = a / b;
    return saturate(mul(ACES_OUT, c));
}

// Depth-aware bilinear upsample of the half-res AO.
float UpsampleAO(float2 uv, float zC)
{
    float2 hs = gP1.xy;
    float2 hp = uv * hs - 0.5;
    float2 base = floor(hp);
    float2 f = hp - base;
    float sum = 0.0, wsum = 0.0;
    [unroll]
    for (int j = 0; j < 2; ++j)
    {
        [unroll]
        for (int i = 0; i < 2; ++i)
        {
            float2 tc = clamp(base + float2(i, j), 0.0, hs - 1.0);
            float ao = gAO.Load(int3(tc, 0));
            float d = gDepth.SampleLevel(gPointClamp, (tc + 0.5) * gP1.zw, 0);
            float z = d >= 0.99999 ? 1e5 : LinearizeDepth(d);
            float wb = (i == 0 ? 1.0 - f.x : f.x) * (j == 0 ? 1.0 - f.y : f.y);
            float wd = 1.0 / (abs(z - zC) / (0.05 * zC + 0.05) + 0.02);
            float w = wb * wd + 1e-5;
            sum += ao * w;
            wsum += w;
        }
    }
    return sum / wsum;
}

float4 PSMain(PostVSOut i) : SV_Target
{
    float2 uv = i.uv;
    float uw = gFogParams.w > 0.5 ? 1.0 : 0.0;

    // Underwater: wobbly refraction-like distortion, stronger towards the screen edges.
    if (uw > 0.5)
    {
        float t = gCameraPos.w;
        float2 q = uv - 0.5;
        float amp = 0.0035 * (0.6 + 0.8 * dot(q, q) * 2.0);
        float2 off = float2(sin(uv.y * 38.0 + t * 1.9) + 0.5 * sin(uv.y * 91.0 - t * 2.7),
                            cos(uv.x * 33.0 + t * 1.6) + 0.5 * cos(uv.x * 77.0 + t * 2.3));
        uv += off * amp;
    }

    float exposure = gExposure[0].x;
    float3 scene = gScene.SampleLevel(gLinearClamp, uv, 0).rgb;
    float depth = gDepth.SampleLevel(gPointClamp, uv, 0);

    // SSAO: geometry only (depth < 1), fades with distance.
    if (depth < 0.99999)
    {
        float zC = LinearizeDepth(depth);
        float ao = UpsampleAO(uv, zC);
        float fade = 1.0 - smoothstep(60.0, 180.0, zC);
        scene *= lerp(1.0, ao, gP0.y * fade);
    }

    float3 rays = gRays.SampleLevel(gLinearClamp, uv, 0).rgb;
    float3 bloom = gBloom.SampleLevel(gLinearClamp, uv, 0).rgb;

    float3 c = (scene + rays * gP0.z) * exposure + bloom * gP0.x;

    if (uw > 0.5)
    {
        // Blue-green absorption tint + slightly foggy desaturation.
        float l = PostLuma(c);
        c = lerp(float3(l, l, l), c, 0.85) * float3(0.62, 0.96, 1.0);
    }

    c = max(c, 0.0);
    if (any(isnan(c)) || any(isinf(c))) c = 0.0;

    float3 mapped = ACESFilm(c * 1.1);

    // Colour grading: cool shadows, warm highlights, gentle S-curve contrast and a touch of saturation.
    float lum = PostLuma(mapped);
    mapped *= lerp(float3(0.97, 0.99, 1.04), float3(1.0, 1.0, 1.0), smoothstep(0.0, 0.25, lum));
    mapped *= lerp(float3(1.0, 1.0, 1.0), float3(1.045, 1.0, 0.925), smoothstep(0.45, 1.0, lum));
    mapped = lerp(mapped, mapped * mapped * (3.0 - 2.0 * mapped), 0.16);
    lum = PostLuma(mapped);
    mapped = lerp(float3(lum, lum, lum), mapped, uw > 0.5 ? 1.0 : 1.10);

    // Vignette (aspect corrected, stronger underwater).
    float2 q = (i.uv - 0.5) * float2(gScreenSize.x / gScreenSize.y, 1.0);
    float r2 = dot(q, q);
    float vig = 1.0 - (uw > 0.5 ? 0.55 : 0.30) * smoothstep(0.10, 0.95, r2 * 1.35);
    mapped *= vig;

    // sRGB-encode with triangular dither so sky gradients don't band; FXAA works on this perceptual space.
    float3 enc = LinearToSRGB(mapped);
    float n = IGN(i.pos.xy) + IGN(i.pos.xy + 5.588238) - 1.0;
    enc += n / 255.0;
    return float4(saturate(enc), 1.0);
}
