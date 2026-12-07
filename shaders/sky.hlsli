#ifndef SKY_HLSLI
#define SKY_HLSLI
#include "common.hlsli"

// Analytic atmosphere shared by the sky pass, the terrain/water shaders (reflections) and the fog.
// Contract (used by terrain.hlsl, water.hlsl, particles):
//   float3 GetSkyColor(float3 dir)              - sky radiance along a normalized world direction,
//                                                 without sun/moon disc, stars or clouds (reflections, fog colour).
//                                                 Weather-aware: turns into a grey overcast deck with gWeather.z.
//   float3 ApplyFog(float3 color, float3 worldPos) - distance/height fog + aerial perspective (denser and greyer
//                                                 in rain), or underwater fog when gFogParams.w > 0.5.
//   float CloudShadow(float3 worldPos)          - fraction of direct sun/moon light reaching worldPos through the
//                                                 volumetric clouds (moving cloud shadows).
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

// ---------------------------------------------------------------- volumetric cloud layer (shared)
// The cumulus slab rendered by shaders/clouds.hlsl. Individual clouds come from a periodic 2D coverage noise
// (CloudWeatherNoise, baked into a texture for the raymarcher and evaluated directly by CloudShadow so the
// shadows on the ground match the clouds overhead); 3D noise only sculpts their shape.
// The slab altitude: in the Sky dimension it hangs below the islands (a sea of clouds under the player).
float CloudBottom() { return CurrentDimension() == DIM_SKY ? 62.0 : 195.0; }
float CloudTop() { return CurrentDimension() == DIM_SKY ? 122.0 : 300.0; }
static const float CLOUD_WEATHER_TILE = 4096.0; // world size of one period of the coverage noise
static const float2 CLOUD_WIND_DIR = float2(0.825, 0.565); // mean of gWind.xy (cloud drift must not follow its wobble)
static const float CLOUD_WIND_SPEED = 3.5;     // blocks per second

float SkyLuma(float3 c) { return dot(c, float3(0.2126, 0.7152, 0.0722)); }

float SkyHG(float cosT, float g)
{
    float g2 = g * g;
    return (1.0 - g2) / (4.0 * PI * pow(max(1.0 + g2 - 2.0 * g * cosT, 1e-4), 1.5));
}

float SkyHash12(float2 p)
{
    float3 p3 = frac(float3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return frac((p3.x + p3.y) * p3.z);
}

// Horizontal drift of the whole cloud field. A constant velocity: integrating the time-varying gWind would
// need state, and wind * time with a varying wind makes distant clouds jump.
float2 CloudDrift() { return CLOUD_WIND_DIR * (gCameraPos.w * CLOUD_WIND_SPEED); }

// Value noise on an integer lattice that wraps every 'period' cells.
float CloudPeriodicNoise(float2 p, float period)
{
    float2 i = floor(p);
    float2 f = p - i;
    float2 u = f * f * (3.0 - 2.0 * f);
    float2 i0 = i - period * floor(i / period);
    float2 i1 = i0 + 1.0;
    i1 -= period * floor(i1 / period);
    float a = SkyHash12(i0);
    float b = SkyHash12(float2(i1.x, i0.y));
    float c = SkyHash12(float2(i0.x, i1.y));
    float d = SkyHash12(i1);
    return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y);
}

// Cloud coverage noise, periodic with period 1 in uv (uv = world xz / CLOUD_WEATHER_TILE). ~0.54 +- 0.12.
// Octave cells: 410, 205, 102, 51 blocks; one domain-warp octave keeps the cloud fields from looking gridded.
float CloudWeatherNoise(float2 uv)
{
    float2 warp = float2(CloudPeriodicNoise(uv * 6.0, 6.0), CloudPeriodicNoise(uv * 6.0 + 3.0, 6.0)) - 0.5;
    uv += warp * 0.035;
    float n = CloudPeriodicNoise(uv * 10.0, 10.0) * 0.45;
    n += CloudPeriodicNoise(uv * 20.0 + 7.0, 20.0) * 0.28;
    n += CloudPeriodicNoise(uv * 40.0 + 13.0, 40.0) * 0.17;
    n += CloudPeriodicNoise(uv * 80.0 + 29.0, 80.0) * 0.10;
    return n;
}

// Local cloud coverage 0..1 from the coverage noise and the global cover gWeather.z
// (0.3 scattered fair-weather cumulus, 0.8 mostly overcast, 0.97 storm deck).
float CloudLocalCoverage(float n)
{
    float cover = gWeather.z;
    return saturate(cover * 1.1 + 0.25 + (n - 0.54) * 3.2);
}

// Fraction of direct sun (moon at night) reaching worldPos through the clouds. The coverage noise is looked up
// where the light ray crosses the dense lower part of the slab.
float CloudShadow(float3 worldPos)
{
    if (worldPos.y > CloudTop() || gDimAmbient.w > 0.5) return 1.0; // above the slab / no sky at all
    float3 L = gSunDir.y >= 0.0 ? gSunDir.xyz : gMoonDir.xyz;
    float ly = max(L.y, 0.12);
    float h = CloudBottom() + 30.0;
    float2 xz = worldPos.xz + L.xz / ly * max(h - worldPos.y, 0.0);
    float cov = CloudLocalCoverage(CloudWeatherNoise((xz + CloudDrift()) / CLOUD_WEATHER_TILE));
    float shade = smoothstep(0.5, 0.9, cov);
    // Under a closed deck the CPU already dimmed gSunColor (SunCloudAttenuation): keep only some variation.
    float strength = 0.85 - 0.35 * smoothstep(0.8, 1.0, gWeather.z);
    return 1.0 - shade * strength;
}

// Amount of the sky hidden by the overcast deck (0 clear .. 1 closed).
float SkyOvercast() { return smoothstep(0.45, 0.95, gWeather.z); }

// Lightning strike of the current flash: xyz = where the bolt leaves the cloud base, w = random seed.
// The flash itself (gWeather.w) carries no position, so it is derived from 2-second time bins.
float4 LightningStrike()
{
    float bin = floor(gCameraPos.w * 0.5);
    float h1 = SkyHash12(float2(bin, 17.31));
    float h2 = SkyHash12(float2(bin, 91.7));
    float ang = h1 * 2.0 * PI;
    float dist = lerp(320.0, 950.0, h2);
    float2 xz = gCameraPos.xz + float2(cos(ang), sin(ang)) * dist;
    return float4(xz.x, CloudBottom() + 12.0, xz.y, SkyHash12(float2(bin, 4.2)));
}

// ---------------------------------------------------------------- clear atmosphere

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

// Sun intensity above the clouds (gSunColor is already dimmed by the overcast).
float SkyClearSunIntensity() { return SkySunIntensity() / max(SunCloudAttenuation(), 0.05); }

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
    // Deeper red right at the horizon, orange-gold above it, a magenta touch where it meets the blue.
    float3 glow = lerp(float3(1.0, 0.26, 0.30), float3(1.0, 0.55, 0.16), saturate(1.0 - mu * 4.0));
    glow = lerp(glow, float3(1.0, 0.22, 0.12), exp(-mu * 30.0) * 0.5);
    float3 c = glow * band * (0.25 + 0.75 * az * az) * 0.55;
    // Violet "belt of Venus" above the glow on the anti-solar side, deep blue overhead.
    c += float3(0.18, 0.12, 0.34) * 0.38 * (1.0 - az) * exp(-abs(mu - 0.12) * 5.0);
    // Deep blue-violet zenith while the sun is below/at the horizon.
    c += float3(0.05, 0.09, 0.32) * sqrt(saturate(mu)) * 0.9;
    return c * w * SKY_REF_SUN * 0.55;
}

// Moon-lit sky + night floor (shared by the clear and overcast skies).
float3 SkyNight(float3 v, float mu)
{
    float3 mdir = gMoonDir.xyz;
    float moonI = gMoonDir.w;
    float moonUp = smoothstep(-0.25, 0.1, mdir.y);
    float mc = dot(v, mdir);
    float3 moonSky = float3(0.30, 0.45, 0.95) * moonI * moonUp *
                     (0.35 + 0.65 * saturate(mc * 0.5 + 0.5) * saturate(mc * 0.5 + 0.5)) * (0.45 + 0.55 * exp(-mu * 3.0));
    float night = 1.0 - smoothstep(-0.12, 0.12, gSunDir.y);
    float3 floorCol = lerp(float3(0.0035, 0.0075, 0.020), float3(0.0016, 0.0035, 0.0125), saturate(mu * 1.5));
    return moonSky * 2.0 + floorCol * (0.4 + 0.6 * night);
}

// Cloudless sky, lit by the sun above the clouds.
float3 SkyClearColor(float3 dir)
{
    // Below the horizon we continue with the horizon colour (fog colour, reflections of the far shore).
    float mu = max(dir.y, 0.0);
    float3 v = normalize(float3(dir.x, mu, dir.z) + float3(0.0, 1e-4, 0.0));
    float3 s = gSunDir.xyz;
    float sunI = SkyClearSunIntensity();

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
    col += SkyNight(v, mu);
    return max(col, 0.0);
}

// Underside of a closed cloud deck: grey, brightest overhead and towards the sun (thinner cloud there),
// darker the heavier the rain. Tinted by the reddened sun at dawn/dusk, moonlit at night.
float3 SkyOvercastColor(float3 dir)
{
    float mu = max(dir.y, 0.0);
    float3 v = normalize(float3(dir.x, mu, dir.z) + float3(0.0, 1e-4, 0.0));
    float3 s = gSunDir.xyz;
    float rain = gWeather.x;
    float3 sunT = SkySunTransmit(s.y, 0.35);
    sunT = lerp(SkyLuma(sunT).xxx, sunT, 0.6);
    float dark = lerp(1.0, 0.36, rain) * lerp(1.0, 0.7, smoothstep(0.85, 1.0, gWeather.z));
    float3 deck = sunT * SkyClearSunIntensity() * 0.115 * dark * float3(0.90, 0.95, 1.03);
    // CIE overcast-like gradient, softened by the rain haze towards the horizon.
    float grad = lerp(0.62, 1.0, sqrt(mu));
    float sunSide = pow(saturate(dot(v, s) * 0.5 + 0.5), 4.0) * (0.55 - 0.4 * rain);
    float3 col = deck * grad * (1.0 + sunSide);
    col += SkyTwilight(v, mu) * (0.3 - 0.2 * rain);
    col += SkyNight(v, mu) * 0.8;
    return max(col, 0.0);
}

// Void / fog colour of an underground dimension along dir: a soft vertical gradient (the magma depths glow
// from below, the other layers are a little lighter overhead).
float3 DimVoidColor(float3 dir)
{
    float up = saturate(dir.y * 0.5 + 0.5);
    float3 c = gDimFog.rgb;
    if (CurrentDimension() == DIM_MAGMA) return c * lerp(1.3, 0.35, up);
    return c * lerp(0.75, 1.2, up);
}

// Weather / region mist: fog and the low sky turn from sky-blue to a soft grey (tinted green-grey in the swamp,
// warm dust in the desert) as gEnv.w and the region haze rise. Keeps the sky's brightness.
float MistAmount() { return saturate(gEnv.w + gRegionFog.w * 0.7); }
float3 MistColor(float3 skyCol)
{
    float3 mist = SkyLuma(skyCol) * gRegionFog.rgb * float3(0.97, 1.0, 1.04);
    return lerp(skyCol, mist, MistAmount() * 0.75);
}

float3 GetSkyColor(float3 dir)
{
    [branch] if (gDimAmbient.w > 0.5) return DimVoidColor(dir);
    float oc = SkyOvercast();
    float3 col;
    [branch] if (oc <= 0.001)
    {
        col = SkyClearColor(dir);
    }
    else
    {
        col = SkyOvercastColor(dir);
        [branch] if (oc < 0.999) col = lerp(SkyClearColor(dir), col, oc);
    }
    // Lightning lights the whole cloud deck (and with it the fog and reflections) for a moment.
    col += float3(0.72, 0.78, 1.0) * (gWeather.w * gWeather.w * 0.9 * (0.55 + 0.45 * max(dir.y, 0.0)));
    [branch] if (CurrentDimension() == DIM_SKY)
    {
        // Thinner air up here: a brighter, cleaner sky; below the horizon the sunlit sea of clouds.
        col *= 1.12;
        float3 sd = gSunDir.xyz;
        float day = smoothstep(-0.05, 0.2, sd.y);
        // a deeper, cleaner blue overhead: little haze up here to whiten it
        float upK = smoothstep(0.02, 0.6, dir.y) * day;
        float skyL = SkyLuma(col);
        col = max(skyL + (col - skyL) * (1.0 + 0.6 * upK), 0.0);
        col *= lerp(float3(1.0, 1.0, 1.0), float3(0.76, 0.9, 1.1), upK);
        float3 sea = SkyLuma(col) * float3(1.02, 1.03, 1.08) * 1.15;
        col = lerp(col, sea, smoothstep(0.0, -0.12, dir.y));
        // golden band along the horizon and over the cloud sea, strongest under the sun
        float toward = saturate(dot(normalize(dir.xz + 1e-5), normalize(sd.xz + 1e-5)) * 0.5 + 0.5);
        float band = exp(-abs(dir.y) * 8.0);
        col += float3(1.0, 0.64, 0.32) * (band * (0.2 + 0.8 * toward * toward) * day * SkyLuma(col) * 0.5);
    }
    return col;
}

// Colour (and sunlight scattered towards the viewer) used by fog.
float3 SkyFogColor(float3 viewDir)
{
    return MistColor(GetSkyColor(viewDir));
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
        light *= lerp(1.0, 0.55, SkyOvercast());
        // Swamp water (gWaterParams.x): murky green-brown and much thicker.
        float murk = gWaterParams.x;
        float3 deep = lerp(float3(0.020, 0.200, 0.270), float3(0.030, 0.050, 0.018), murk) * 1.6;
        float3 shallow = lerp(float3(0.060, 0.330, 0.360), float3(0.110, 0.130, 0.050), murk) * 1.6;
        float3 fogCol = lerp(deep, shallow, exp(-depth * 0.08)) * light;
        float f = 1.0 - exp(-d * lerp(0.05, 0.22, murk));
        f = max(f, smoothstep(fogStart, fogEnd, d));
        // Light is absorbed with distance: red first, then green (blue first in the tannin-brown swamp).
        float3 absorb = exp(-d * lerp(float3(0.10, 0.035, 0.025), float3(0.20, 0.15, 0.32), murk));
        return lerp(color * absorb, fogCol, f);
    }

    if (gDimAmbient.w > 0.5)
    {
        // Enclosed dimensions: dense exponential haze in the layer's own colour, closed at the render edge.
        float fu = 1.0 - exp(-d * gDimFog.w);
        float edgeU = smoothstep(fogStart * 0.8, fogEnd, d);
        return lerp(color, DimVoidColor(v), saturate(max(fu, edgeU)));
    }

    float rain = gWeather.x;
    float oc = SkyOvercast();
    float mistW = gEnv.w;      // weather fog (swamp, misty mornings, rain)
    float dust = gRegionFog.w; // region haze (desert)
    // Rain fills the air with droplets: thicker haze, the visibility edge comes closer. So does fog.
    fogStart *= lerp(1.0, 0.4, rain) * lerp(1.0, 0.5, mistW);

    // Per-block haze coefficient: gFogParams.z (nominal 0.012) scales the default 0.0009.
    float hazeCoef = 0.0009 * (gFogParams.z > 0.0 ? clamp(gFogParams.z / 0.012, 0.25, 4.0) : 1.0);
    hazeCoef *= 1.0 + 3.2 * rain + 0.6 * oc + 3.5 * mistW + 2.5 * dust;

    // Aerial perspective: exponential haze with distance.
    float tau = hazeCoef * d;
    // Height fog: density 'a * exp(-b*h)' integrated along the ray (closed form), thicker in valleys.
    float b = 0.045;
    float h0 = clamp(gCameraPos.y - gWind.w, -60.0, 200.0);
    float vy = v.y;
    float x = clamp(b * vy * d, -20.0, 20.0);
    float seg = abs(vy) < 1e-3 ? d : (1.0 - exp(-x)) / (b * vy);
    tau += hazeCoef * (2.5 + 3.0 * rain) * exp(-b * h0) * seg;
    // Ground fog: a dense, low layer hugging the terrain (swamps, river valleys at dawn), the same closed form
    // with a steeper falloff measured from a little above the water level.
    [branch] if (mistW > 0.01)
    {
        float b2 = 0.11;
        float h2 = clamp(gCameraPos.y - gWind.w - 6.0, -60.0, 200.0);
        float x2 = clamp(b2 * vy * d, -20.0, 20.0);
        float seg2 = abs(vy) < 1e-3 ? d : (1.0 - exp(-x2)) / (b2 * vy);
        tau += 0.03 * mistW * mistW * exp(-b2 * h2) * seg2;
    }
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
    fogCol += glow * smoothstep(-0.05, 0.1, s.y) * (1.0 - edge) * (1.0 - 0.7 * oc);

    return lerp(color, fogCol, f);
}

#endif
