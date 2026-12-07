// Volumetric light: in-scattered sun/moon light along each view ray, shadowed by the cascaded shadow maps (real
// shafts through trees, past cliffs and out of cave mouths) and by the clouds (CloudShadow). Raymarched at half
// resolution with interleaved-gradient jitter, then blurred with a depth-aware separable filter (PSBlur) and
// upsampled bilaterally in post_tonemap.hlsl. Output: rgb radiance added to the scene before exposure.
// Under water the same march draws shafts that fall from the rippling surface (caustic streaks).
// Point lights (common.hlsli LightsCB) add a soft glow of lit air around them, integrated analytically along
// the ray (no extra march steps); denser in fog, rain and the enclosed dimensions.
#include "post_common.hlsli"
#include "sky.hlsli"

Texture2D<float> gDepth : register(t0);
Texture2DArray<float> gShadowMap : register(t1); // PSMarch only
Texture2D<float4> gVolIn : register(t2);         // PSBlur only

// PSMarch: gP0.x = frame index (jitter), gP0.y = strength, gP0.z = 1 when shadow maps are bound (sun / moon up)
// PSBlur:  gP0.xy = tap step in half-res uv, gP1.xy = half-res size

#define VOL_STEPS 20

// Single bilinear comparison tap (the blur smooths the rest) in the cascade covering view depth viewZ.
float VolShadow(float3 p, float viewZ)
{
    float4 splits = gCascadeSplits;
    uint c = (uint)(viewZ > splits.x) + (uint)(viewZ > splits.y) + (uint)(viewZ > splits.z);
    float4 sp = mul(float4(p, 1.0), gShadowViewProj[c]);
    float2 suv = sp.xy * float2(0.5, -0.5) + 0.5;
    if (any(suv < 0.0) || any(suv > 1.0) || sp.z > 1.0) return 1.0;
    return gShadowMap.SampleCmpLevelZero(gShadowSampler, float3(suv, c), sp.z - 0.0005);
}

// Air density (extinction per block) at height y: a thin clear-weather haze, much more in rain, morning-like
// mist over wet ground after rain; densest near the water level, thinning upwards.
float VolDensity(float y)
{
    float rain = gWeather.x;
    float wet = gWeather.y * (1.0 - rain);
    float base = 0.0030 + 0.0060 * rain + 0.0040 * wet + 0.005 * MistAmount();
    // Morning / evening: cooler, stiller air holds more haze - the hours of the most dramatic shafts.
    base *= 1.0 + 1.5 * (1.0 - smoothstep(0.1, 0.45, abs(gSunDir.y)));
    float above = max(y - gWind.w, 0.0);
    return base * (0.45 + 0.55 * exp(-above / 60.0));
}

// Caustic-like streak pattern on the water surface (moving ripples), sampled where the light ray entered it.
float SurfaceStreaks(float2 q, float t)
{
    float s = sin(q.x * 0.37 + t * 0.7) * sin(q.y * 0.31 - t * 0.55);
    s += 0.6 * sin((q.x + q.y) * 0.71 + t * 1.1) * sin((q.x - q.y) * 0.53 - t * 0.8);
    return pow(saturate(0.45 + 0.45 * s), 3.0);
}

// In-scattered light of the point lights along the ray ro + dir * s, s in [0, sceneDist]. The light's falloff
// ~ 1 / (1 + d^2 / 4) integrates in closed form to atan differences; the segment is clipped to the radius.
float3 PointLightScatter(float3 ro, float3 dir, float sceneDist)
{
    if (gLightCount.x == 0u) return 0.0;
    uint2 mask = LightTileMask(ro + dir); // the tile this ray passes through
    float dens = 0.012 * (1.0 + 2.0 * gEnv.w + 1.5 * gWeather.x) * (gDimAmbient.w > 0.5 ? 1.8 : 1.0);
    if (gFogParams.w > 0.5) dens *= 2.5;
    // In daylight the lit air of a lantern is lost against the sky-lit haze: keep only a faint hint.
    if (gDimAmbient.w < 0.5) dens *= lerp(1.0, 0.12, smoothstep(-0.05, 0.25, gSunDir.y));
    float3 sum = 0.0;
    [loop] while ((mask.x | mask.y) != 0u)
    {
        uint k = NextLight(mask);
        float4 pr = gLightPosRadius[k];
        float3 oc = pr.xyz - ro;
        float s0 = dot(oc, dir);            // closest approach along the ray
        float h2 = max(dot(oc, oc) - s0 * s0, 0.0);
        float r2 = pr.w * pr.w;
        if (h2 >= r2) continue;
        float hw = sqrt(r2 - h2);
        float a = max(-hw, -s0), b = min(hw, sceneDist - s0); // ray segment inside the sphere, around s0
        if (b <= a) continue;
        float H = sqrt(4.0 + h2);
        float integral = 4.0 * (atan(b / H) - atan(a / H)) / H;
        // fade toward the radius so the glow has no visible edge
        float edge = 1.0 - h2 / r2;
        sum += gLightColor[k].rgb * (integral * edge * edge);
    }
    return sum * dens;
}

float4 PSMarch(PostVSOut i) : SV_Target
{
    float d = gDepth.SampleLevel(gPointClamp, i.uv, 0);
    float3 ro = gCameraPos.xyz;
    float3 far = ReconstructWorldPos(i.uv, min(d, 0.999999));
    float3 dir = normalize(far - ro);
    float sceneDist = d >= 0.99999 ? 1e6 : length(far - ro);
    float3 points = PointLightScatter(ro, dir, min(sceneDist, 400.0));

    bool sunUp = gSunDir.y >= 0.0;
    float3 L = sunUp ? gSunDir.xyz : normalize(gMoonDir.xyz);
    if (L.y <= 0.02 || gP0.z < 0.5) return float4(points, 1.0);
    float3 lightCol = sunUp ? gSunColor.rgb : float3(0.55, 0.68, 1.0) * gMoonDir.w * 1.5;
    float fwd = dot(dir, gInvView[2].xyz); // view z per unit of ray length (cascade selection)

    bool uw = gFogParams.w > 0.5;
    float len = min(sceneDist, uw ? 72.0 : gCascadeSplits.w * 0.98);
    if (len <= 0.5) return float4(points, 1.0);

    float cosT = dot(dir, L);
    float phase;
    float3 tint = 1.0;
    if (uw)
    {
        phase = lerp(SkyHG(cosT, 0.75), 1.0 / (4.0 * PI), 0.3);
        tint = float3(0.30, 0.80, 0.85);
    }
    else
    {
        // Strong forward lobe (shafts towards the sun) plus some isotropic scattering.
        phase = lerp(SkyHG(cosT, 0.6), 1.0 / (4.0 * PI), 0.35);
    }

    // Cloud shadow varies over hundreds of blocks: two lookups, interpolated along the ray.
    float cs0 = CloudShadow(ro + dir * min(len, 8.0));
    float cs1 = CloudShadow(ro + dir * len);

    float jitter = frac(IGN(i.pos.xy) + gP0.x * 0.61803399);
    float t = gCameraPos.w;
    float waterY = gWind.w;
    float3 acc = 0.0;
    float T = 1.0;
    [loop] for (int k = 0; k < VOL_STEPS; ++k)
    {
        // Quadratic spacing: dense near the camera where shafts are sharp, coarse far away.
        float x = (k + jitter) / VOL_STEPS;
        float s = len * x * x;
        float ds = len * (2.0 * x + 1.0 / VOL_STEPS) / VOL_STEPS;
        float3 p = ro + dir * s;
        float vis = VolShadow(p, s * fwd) * lerp(cs0, cs1, x * x);
        float dens;
        float3 light = 1.0;
        if (uw)
        {
            dens = 0.035;
            float depthBelow = max(waterY - p.y, 0.0);
            float2 q = p.xz + L.xz / L.y * depthBelow; // where this light ray crossed the surface
            light = exp(-depthBelow * float3(0.12, 0.045, 0.035)) * (0.25 + 1.6 * SurfaceStreaks(q, t));
            vis *= p.y < waterY ? 1.0 : 0.0;
        }
        else
        {
            dens = VolDensity(p.y);
        }
        acc += T * dens * ds * vis * light;
        T *= exp(-dens * ds);
    }
    return float4(acc * lightCol * tint * phase * gP0.y + points, 1.0);
}

// Depth-aware 7-tap Gaussian blur (one direction per pass).
float BlurViewZ(float2 uv)
{
    float d = gDepth.SampleLevel(gPointClamp, uv, 0);
    return d >= 0.99999 ? 1e5 : LinearizeDepth(d);
}

float4 PSBlur(PostVSOut i) : SV_Target
{
    static const float W[4] = {0.199, 0.176, 0.121, 0.065};
    float zC = BlurViewZ(i.uv);
    float3 sum = gVolIn.SampleLevel(gPointClamp, i.uv, 0).rgb * W[0];
    float wsum = W[0];
    [unroll] for (int k = 1; k < 4; ++k)
    {
        [unroll] for (int sgn = -1; sgn <= 1; sgn += 2)
        {
            float2 uv = i.uv + gP0.xy * (k * sgn);
            float z = BlurViewZ(uv);
            float w = W[k] * saturate(1.0 - abs(z - zC) / (0.1 * zC + 0.5));
            sum += gVolIn.SampleLevel(gPointClamp, uv, 0).rgb * w;
            wsum += w;
        }
    }
    return float4(sum / wsum, 1.0);
}
