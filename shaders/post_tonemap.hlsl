// Composite + tonemap: HDR scene * SSAO + god rays + volumetric light + bloom, underwater distortion/tint, exposure,
// sun lens flare, PBR Neutral tonemap, colour grading (greyer and cooler in rain), vignette, heat shimmer
// (gEnv2.y: hot air rippling over the ground and the horizon), damage flash (gEnv2.z: soft red vignette). Output is
// sRGB-encoded (with dither) into an 8-bit UNORM target that FXAA reads.
#include "post_common.hlsli"
#include "sky.hlsli"

Texture2D<float4> gScene : register(t0);
Texture2D<float> gDepth : register(t1);
Texture2D<float> gAO : register(t2);       // half res
Texture2D<float4> gRays : register(t3);    // half res
Texture2D<float4> gBloom : register(t4);   // half res
StructuredBuffer<float4> gExposure : register(t5);
Texture2D<float4> gVol : register(t6);     // half res volumetric light (unbound = none)

// gP0: x = bloom intensity, y = SSAO strength, z = god-ray strength, w = unused
// gP1: xy = half-res size, zw = 1 / half-res size

// Khronos PBR Neutral: linear up to ~0.76 with only a tiny toe, then a smooth shoulder that desaturates
// towards white. Unlike the ACES fit (whose toe darkens everything below ~0.1 by 3x) it keeps shaded
// faces readable and block colours true, which suits the bright, saturated voxel look.
float3 PBRNeutral(float3 c)
{
    const float START = 0.8 - 0.04;
    const float DESAT = 0.15;
    float x = min(c.r, min(c.g, c.b));
    float offset = x < 0.08 ? x - 6.25 * x * x : 0.04;
    c -= offset;
    float peak = max(c.r, max(c.g, c.b));
    if (peak < START) return c;
    const float d = 1.0 - START;
    float newPeak = 1.0 - d * d / (peak + d - START);
    c *= newPeak / peak;
    float g = 1.0 - 1.0 / (DESAT * (peak - newPeak) + 1.0);
    return lerp(c, newPeak.xxx, g);
}

// Depth-aware bilinear upsample of the half-res AO (w) and volumetric light (rgb): the half-res samples across
// a depth edge are ignored, so neither AO nor the light shafts bleed halos around silhouettes.
float4 UpsampleHalf(float2 uv, float zC)
{
    float2 hs = gP1.xy;
    float2 hp = uv * hs - 0.5;
    float2 base = floor(hp);
    float2 f = hp - base;
    float4 sum = 0.0;
    float wsum = 0.0;
    [unroll]
    for (int j = 0; j < 2; ++j)
    {
        [unroll]
        for (int i = 0; i < 2; ++i)
        {
            float2 tc = clamp(base + float2(i, j), 0.0, hs - 1.0);
            float4 v = float4(gVol.Load(int3(tc, 0)).rgb, gAO.Load(int3(tc, 0)));
            float d = gDepth.SampleLevel(gPointClamp, (tc + 0.5) * gP1.zw, 0);
            float z = d >= 0.99999 ? 1e5 : LinearizeDepth(d);
            float wb = (i == 0 ? 1.0 - f.x : f.x) * (j == 0 ? 1.0 - f.y : f.y);
            float wd = 1.0 / (abs(z - zC) / (0.05 * zC + 0.05) + 0.02);
            float w = wb * wd + 1e-5;
            sum += v * w;
            wsum += w;
        }
    }
    return sum / wsum;
}

// Sun lens flare in exposed units: a chain of soft coloured ghosts along the line from the sun through the
// screen centre plus a faint horizontal streak. Fades out when terrain or clouds hide the disc.
float3 LensFlare(float2 uv)
{
    float3 s = gSunDir.xyz;
    float amt = smoothstep(-0.02, 0.06, s.y) * (1.0 - SkyOvercast()) * (gDimAmbient.w > 0.5 ? 0.0 : 1.0);
    if (amt <= 0.0) return 0.0;
    float4 clip = mul(float4(gCameraPos.xyz + s * 1000.0, 1.0), gViewProj);
    if (clip.w <= 0.0) return 0.0;
    float2 sunUV = float2(clip.x / clip.w * 0.5 + 0.5, 0.5 - clip.y / clip.w * 0.5);
    float2 edge = abs(sunUV - 0.5);
    amt *= 1.0 - smoothstep(0.42, 0.55, max(edge.x, edge.y));
    if (amt <= 0.0) return 0.0;

    // Visibility: sky (not terrain) around the disc, and the disc itself still bright (not behind a cloud).
    static const float2 TAPS[5] = {float2(0, 0), float2(0.008, 0), float2(-0.008, 0), float2(0, 0.012), float2(0, -0.012)};
    float vis = 0.0;
    [unroll] for (int k = 0; k < 5; ++k)
        vis += gDepth.SampleLevel(gPointClamp, sunUV + TAPS[k], 0) >= 0.99999 ? 0.2 : 0.0;
    vis *= smoothstep(2.0, 8.0, PostLuma(gScene.SampleLevel(gLinearClamp, sunUV, 0).rgb));
    amt *= vis;
    if (amt <= 0.0) return 0.0;

    float2 aspect = float2(gScreenSize.x * gScreenSize.w, 1.0);
    float2 axis = 0.5 - sunUV;
    // (position along the axis, radius, intensity), colour
    static const float3 GHOST[5] = {float3(0.55, 0.035, 0.9), float3(1.25, 0.09, 0.35), float3(1.55, 0.05, 0.6),
                                    float3(1.9, 0.14, 0.22), float3(2.35, 0.045, 0.5)};
    static const float3 GHOST_COL[5] = {float3(1.0, 0.65, 0.35), float3(0.45, 1.0, 0.55), float3(0.4, 0.6, 1.0),
                                        float3(0.8, 0.45, 1.0), float3(1.0, 0.8, 0.5)};
    float3 col = 0.0;
    [unroll] for (int g = 0; g < 5; ++g)
    {
        float2 c = sunUV + axis * GHOST[g].x;
        float r = length((uv - c) * aspect) / GHOST[g].y;
        // Soft disc with a slightly brighter rim (aperture ghost).
        float disc = smoothstep(1.0, 0.75, r) * (0.6 + 0.4 * smoothstep(0.4, 0.95, r));
        col += GHOST_COL[g] * disc * GHOST[g].z;
    }
    float2 dq = (uv - sunUV) * aspect;
    col += float3(0.75, 0.85, 1.0) * exp(-abs(dq.y) * 260.0) * exp(-abs(dq.x) * 5.0) * 0.6;
    float3 tint = SkySunTransmit(s.y, 0.8);
    return col * tint * amt * 0.06;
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

    // Heat haze: refraction shimmer in the hot air near the ground and along the horizon, rising slowly.
    float heat = gEnv2.y;
    [branch] if (heat > 0.001 && uw < 0.5)
    {
        float hd = gDepth.SampleLevel(gPointClamp, uv, 0);
        float3 hp = ReconstructWorldPos(uv, min(hd, 0.999999));
        float3 hdir = normalize(hp - gCameraPos.xyz);
        float hdist = hd >= 0.99999 ? 1e3 : length(hp - gCameraPos.xyz);
        float w = heat * saturate(hdist / 40.0) * exp(-abs(hdir.y) * 8.0);
        float t = gCameraPos.w;
        float2 hq = uv * float2(gScreenSize.x / gScreenSize.y, 1.0); // aspect-correct ripple cells
        float2 off = float2(sin(hq.y * 160.0 + t * 6.0 + sin(hq.x * 40.0 + t) * 2.0),
                            sin(hq.x * 90.0 - t * 1.3) * 0.5 + sin(hq.y * 210.0 + t * 7.5));
        uv += off * (0.0016 * w);
    }

    float exposure = gExposure[0].x;
    float3 scene = gScene.SampleLevel(gLinearClamp, uv, 0).rgb;
    float depth = gDepth.SampleLevel(gPointClamp, uv, 0);

    // SSAO: geometry only (depth < 1), fades with distance. Volumetric light over everything.
    float3 vol;
    if (depth < 0.99999)
    {
        float zC = LinearizeDepth(depth);
        float4 half4 = UpsampleHalf(uv, zC);
        float fade = 1.0 - smoothstep(60.0, 180.0, zC);
        scene *= lerp(1.0, half4.w, gP0.y * fade);
        vol = half4.rgb;
    }
    else
    {
        vol = gVol.SampleLevel(gLinearClamp, uv, 0).rgb;
    }
    scene += vol;

    float3 rays = gRays.SampleLevel(gLinearClamp, uv, 0).rgb;
    float3 bloom = gBloom.SampleLevel(gLinearClamp, uv, 0).rgb;

    float3 c = (scene + rays * gP0.z) * exposure + bloom * gP0.x;
    if (uw < 0.5) c += LensFlare(i.uv);

    if (uw > 0.5)
    {
        // Blue-green absorption tint + slightly foggy desaturation.
        float l = PostLuma(c);
        c = lerp(float3(l, l, l), c, 0.85) * float3(0.62, 0.96, 1.0);
    }

    c = max(c, 0.0);
    if (any(isnan(c)) || any(isinf(c))) c = 0.0;

    float3 mapped = saturate(PBRNeutral(c));

    // Colour grading: cool shadows, warm highlights, gentle S-curve contrast and a touch of saturation.
    float lum = PostLuma(mapped);
    mapped *= lerp(float3(0.985, 0.995, 1.02), float3(1.0, 1.0, 1.0), smoothstep(0.0, 0.25, lum));
    mapped *= lerp(float3(1.0, 1.0, 1.0), float3(1.045, 1.0, 0.925), smoothstep(0.45, 1.0, lum));
    mapped = lerp(mapped, mapped * mapped * (3.0 - 2.0 * mapped), 0.08);
    lum = PostLuma(mapped);
    // Rain: flatter, greyer and a little cooler - a wet, moody day rather than a dimmed sunny one.
    float rain = gWeather.x;
    mapped = saturate(lerp(float3(lum, lum, lum), mapped, uw > 0.5 ? 1.0 : lerp(1.2, 0.88, rain)));
    mapped *= lerp(float3(1.0, 1.0, 1.0), float3(0.95, 0.99, 1.05), rain);

    // Vignette (aspect corrected, stronger underwater).
    float2 q = (i.uv - 0.5) * float2(gScreenSize.x / gScreenSize.y, 1.0);
    float r2 = dot(q, q);
    float vig = 1.0 - (uw > 0.5 ? 0.55 : 0.22) * smoothstep(0.10, 0.95, r2 * 1.35);
    mapped *= vig;

    // Damage: a soft red vignette pulsing in from the edges (and a faint tint over the whole view).
    float dmg = gEnv2.z;
    [branch] if (dmg > 0.001)
    {
        float edge = smoothstep(0.05, 0.85, r2 * 1.35);
        mapped = lerp(mapped, float3(0.55, 0.02, 0.02), saturate(dmg * (0.12 + 0.68 * edge)));
    }

    // sRGB-encode with triangular dither so sky gradients don't band; FXAA works on this perceptual space.
    float3 enc = LinearToSRGB(mapped);
    float n = IGN(i.pos.xy) + IGN(i.pos.xy + 5.588238) - 1.0;
    enc += n / 255.0;
    return float4(saturate(enc), 1.0);
}
