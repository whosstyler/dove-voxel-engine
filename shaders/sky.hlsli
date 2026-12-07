#ifndef SKY_HLSLI
#define SKY_HLSLI
#include "common.hlsli"

// Analytic atmosphere shared by the sky pass, the terrain/water shaders (reflections) and the fog.
// Contract (used by terrain.hlsl, water.hlsl, particles):
//   float3 GetSkyColor(float3 dir)              - sky radiance along a normalized world direction,
//                                                 without sun/moon disc, stars or clouds (reflections, fog colour).
//   float3 ApplyFog(float3 color, float3 worldPos) - distance/height fog + aerial perspective, or
//                                                 underwater fog when gFogParams.w > 0.5.
// Everything is linear HDR. The sun intensity is luminance(gSunColor.rgb), moon intensity is gMoonDir.w.
//
// Model: single scattering through a slab atmosphere (Preetham / Nishita-lite). Optical depth along a ray is
// the zenith optical depth times the Kasten-Young airmass; in-scattered light is
//   E_sun * T_sun * (tauR*PhaseR + tauM*PhaseM) / (tauR + tauM) * (1 - exp(-(tauR + tauM*1.1)))
// with T_sun the sun light after its own (reddening) path through the atmosphere.

static const float3 SKY_TAU_R = float3(0.056, 0.130, 0.320); // Rayleigh optical depth at zenith (rgb)
static const float SKY_TAU_M = 0.015;                        // Mie (haze) optical depth at zenith (low: clear, deep-blue sky)
static const float SKY_GAIN = 10.0;                          // in-scattering gain (units: sun intensity -> radiance)
static const float SKY_REF_SUN = 3.0;                        // nominal noon sun intensity, for terms that must not vanish
                                                             // together with gSunColor (twilight glow)
static const float SKY_MIE_G = 0.76;

float SkyLuma(float3 c) { return dot(c, float3(0.2126, 0.7152, 0.0722)); }

float SkyHG(float cosT, float g)
{
    float g2 = g * g;
    return (1.0 - g2) / (4.0 * PI * pow(max(1.0 + g2 - 2.0 * g * cosT, 1e-4), 1.5));
}

// Relative optical air mass for cos(zenith angle) = mu (Kasten & Young). 1 at zenith, ~38 at the horizon.
float SkyAirmass(float mu)
{
    mu = saturate(mu);
    float zenithDeg = degrees(acos(mu));
    return 1.0 / (mu + 0.15 * pow(max(93.885 - zenithDeg, 1e-3), -1.253));
}

// Colour of direct sun light after crossing the atmosphere, normalised to 1 at the zenith.
// k scales the path (1 = full path as seen by the sun disc; ~0.35 = what in-scattering points see on average).
float3 SkySunTransmit(float sunY, float k)
{
    float m = SkyAirmass(max(sunY, 0.0));
    float3 tau = (SKY_TAU_R + SKY_TAU_M * 1.1) * max(m - 1.0, 0.0) * k;
    return exp(-tau) * exp(min(sunY, 0.0) * 18.0);
}

float SkySunIntensity() { return SkyLuma(gSunColor.rgb); }

// Fraction of direct sunlight that reaches the ground through the cloud layer at worldPos (1 = clear).
// Terrain/water multiply their direct sun term by it (moving cloud shadows). Contract stub: the sky owner
// replaces it with a cheap 2D lookup matching the rendered clouds.
float CloudShadow(float3 worldPos)
{
    return 1.0;
}

// Procedural twilight: pink/orange band on the horizon around the sun azimuth, deep blue-violet above it.
float3 SkyTwilight(float3 v, float mu)
{
    float3 s = gSunDir.xyz;
    // Strongest while the sun is within a few degrees of the horizon, fading out on both sides.
    float w = smoothstep(-0.32, -0.03, s.y) * (1.0 - smoothstep(-0.03, 0.22, s.y));
    if (w <= 0.0) return 0.0;
    float2 hs = normalize(s.xz + 1e-5);
    float2 hv = normalize(v.xz + 1e-5);
    float az = saturate(dot(hs, hv) * 0.5 + 0.5);
    float band = exp(-mu * 5.5);
    float3 glow = lerp(float3(1.0, 0.30, 0.38), float3(1.0, 0.52, 0.16), saturate(1.0 - mu * 4.0));
    float3 c = glow * band * (0.25 + 0.75 * az * az) * 0.55;
    // Violet "belt of Venus" above the glow on the anti-solar side, deep blue overhead.
    c += float3(0.16, 0.12, 0.34) * 0.35 * (1.0 - az) * exp(-abs(mu - 0.12) * 5.0);
    // Deep blue-violet zenith while the sun is below/at the horizon.
    c += float3(0.05, 0.09, 0.32) * sqrt(saturate(mu)) * 0.9;
    return c * w * SKY_REF_SUN * 0.55;
}

float3 GetSkyColor(float3 dir)
{
    // Below the horizon we continue with the horizon colour (fog colour, reflections of the far shore).
    float mu = max(dir.y, 0.0);
    float3 v = normalize(float3(dir.x, mu, dir.z) + float3(0.0, 1e-4, 0.0));
    float3 s = gSunDir.xyz;
    float sunI = SkySunIntensity();

    // ---- sun-lit scattering ----
    float m = min(SkyAirmass(mu), 9.0); // clamp: multiple scattering keeps the horizon from going black
    float3 tauR = SKY_TAU_R * m;
    float tauM = SKY_TAU_M * m;
    float3 Fex = exp(-(tauR + tauM * 1.1));
    float cosT = dot(v, s);
    float phaseR = 3.0 / (16.0 * PI) * (1.0 + cosT * cosT);
    float phaseM = SkyHG(cosT, SKY_MIE_G);
    float3 ratio = (tauR * phaseR + tauM * phaseM) / (tauR + tauM);
    // Scattering points near the horizon are low, where the sun's light has crossed a longer path.
    float kSun = lerp(0.24, 0.9, exp(-mu * 4.0));
    float3 sunT = SkySunTransmit(s.y, kSun);
    // Single scattering lit by a reddened sun turns the blue sky green-grey at mid sun heights; in reality
    // multiple scattering keeps it blue. Keep only part of the hue shift until the sun nears the horizon.
    sunT = lerp(SkyLuma(sunT).xxx, sunT, lerp(1.0, 0.2, smoothstep(0.04, 0.3, s.y)));
    float3 col = ratio * (1.0 - Fex) * sunT * sunI * SKY_GAIN;
    // Multiple scattering whitens the low sky; single scattering alone leaves a cyan horizon band.
    col = lerp(col, SkyLuma(col) * float3(0.88, 0.96, 1.10), exp(-mu * 7.0) * 0.38);

    col += SkyTwilight(v, mu);

    // ---- moon-lit sky + night floor ----
    float3 mdir = gMoonDir.xyz;
    float moonI = gMoonDir.w;
    float moonUp = smoothstep(-0.25, 0.1, mdir.y);
    float mc = dot(v, mdir);
    float3 moonSky = float3(0.30, 0.45, 0.95) * moonI * moonUp *
                     (0.35 + 0.65 * saturate(mc * 0.5 + 0.5) * saturate(mc * 0.5 + 0.5)) * (0.45 + 0.55 * exp(-mu * 3.0));
    float night = 1.0 - smoothstep(-0.12, 0.12, s.y);
    float3 floorCol = lerp(float3(0.0035, 0.0075, 0.020), float3(0.0016, 0.0035, 0.0125), saturate(mu * 1.5));
    col += (moonSky * 2.0 + floorCol * (0.4 + 0.6 * night));

    return max(col, 0.0);
}

// Colour (and sunlight scattered towards the viewer) used by fog.
float3 SkyFogColor(float3 viewDir)
{
    return GetSkyColor(viewDir);
}

float3 ApplyFog(float3 color, float3 worldPos)
{
    float3 toPos = worldPos - gCameraPos.xyz;
    float d = max(length(toPos), 1e-3);
    float3 v = toPos / d;
    float fogStart = gFogParams.x;
    float fogEnd = max(gFogParams.y, fogStart + 1.0);

    if (gFogParams.w > 0.5)
    {
        // Underwater: dense blue-green exponential fog whose colour darkens with depth and at night.
        float depth = max(gWind.w - gCameraPos.y, 0.0);
        float light = (0.10 + 0.90 * gTimeParams.y) * exp(-depth * 0.045) + 0.02;
        float3 deep = float3(0.020, 0.200, 0.270) * 1.6;
        float3 shallow = float3(0.060, 0.330, 0.360) * 1.6;
        float3 fogCol = lerp(deep, shallow, exp(-depth * 0.08)) * light;
        float f = 1.0 - exp(-d * 0.05);
        f = max(f, smoothstep(fogStart, fogEnd, d));
        // Light is absorbed with distance: red first, then green.
        float3 absorb = exp(-d * float3(0.10, 0.035, 0.025));
        return lerp(color * absorb, fogCol, f);
    }

    // Per-block haze coefficient: gFogParams.z (nominal 0.012) scales the default 0.0009.
    float hazeCoef = 0.0009 * (gFogParams.z > 0.0 ? clamp(gFogParams.z / 0.012, 0.25, 4.0) : 1.0);

    // Aerial perspective: exponential haze with distance.
    float tau = hazeCoef * d;
    // Height fog: density 'a * exp(-b*h)' integrated along the ray (closed form), thicker in valleys.
    float b = 0.045;
    float h0 = clamp(gCameraPos.y - gWind.w, -60.0, 200.0);
    float vy = v.y;
    float x = clamp(b * vy * d, -20.0, 20.0);
    float seg = abs(vy) < 1e-3 ? d : (1.0 - exp(-x)) / (b * vy);
    tau += hazeCoef * 2.5 * exp(-b * h0) * seg;
    float f = 1.0 - exp(-tau);
    // Fully fogged at the render distance edge so chunk pop-in is hidden.
    float edge = smoothstep(fogStart, fogEnd, d);
    f = max(f, edge * edge * (3.0 - 2.0 * edge));
    f = saturate(f);

    float3 fogCol = SkyFogColor(v);
    // Extra forward in-scattering glow towards the sun (Mie): strong over the haze near the sun.
    float3 s = gSunDir.xyz;
    float cs = saturate(dot(v, s));
    float sunI = SkySunIntensity();
    float3 glow = SkySunTransmit(s.y, 0.5) * sunI * (0.5 * pow(cs, 10.0) + 0.1 * pow(cs, 3.0)) * 0.15;
    // Faded out towards the render-distance edge, where the fogged terrain must match the sky behind it
    // exactly (no glowing band in front of the sunset sky).
    fogCol += glow * smoothstep(-0.05, 0.1, s.y) * (1.0 - edge);

    return lerp(color, fogCol, f);
}

#endif
