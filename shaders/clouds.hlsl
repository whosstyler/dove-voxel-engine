// Volumetric cumulus clouds (SkyRenderer, see src/render/Sky.cpp):
//   CSShape / CSDetail / CSWeather - bake the tileable noise textures once (3D shape, 3D erosion detail and the
//                                    2D coverage noise CloudWeatherNoise from sky.hlsli).
//   PSMarch   - raymarches the slab CloudBottom()..CloudTop() (below the islands in the Sky dimension) at reduced resolution with a per-frame jittered start;
//               Beer-Powder lighting, multiple-scattering octaves, dual-lobe phase (silver linings), sky ambient,
//               lightning lit from inside. Output: rgb = premultiplied radiance, a = opacity (aerial perspective
//               folded in so distant clouds dissolve into the sky behind them).
//   PSResolve - temporal accumulation: reprojects last frame's result along the view direction (clouds are far
//               away, parallax is negligible), clamps it to the current 3x3 neighbourhood and blends.
#include "sky.hlsli"

cbuffer SkyCB : register(b2)
{
    float4 gCloudFrame; // x = frame index, y = history valid (0/1), z = march step scale, w = unused
    float4 gCloudSize;  // xy = cloud target size, zw = 1 / size
};

struct VSOut
{
    float4 pos : SV_Position;
    float2 uv : TEXCOORD0;
};

// ---------------------------------------------------------------- noise baking
#define SHAPE_RES 128
#define DETAIL_RES 32
#define WEATHER_RES 1024

RWTexture3D<float> gOutShape : register(u0);
RWTexture3D<float> gOutDetail : register(u1);
RWTexture2D<float> gOutWeather : register(u2);

float3 CloudHash33(float3 p)
{
    p = frac(p * float3(0.1031, 0.1030, 0.0973));
    p += dot(p, p.yxz + 33.33);
    return frac((p.xxy + p.yxx) * p.zyx);
}

float3 WrapCell(float3 c, float period) { return c - period * floor(c / period); }

// Gradient noise on a lattice wrapping every 'period' cells; p in cell units. About -0.7..0.7.
float PerlinP(float3 p, float period)
{
    float3 i = floor(p);
    float3 f = p - i;
    float3 u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    float r = 0.0;
    [unroll] for (int k = 0; k < 8; ++k)
    {
        float3 o = float3(k & 1, (k >> 1) & 1, (k >> 2) & 1);
        float3 g = normalize(CloudHash33(WrapCell(i + o, period)) * 2.0 - 1.0 + 1e-4);
        float w = (o.x > 0.5 ? u.x : 1.0 - u.x) * (o.y > 0.5 ? u.y : 1.0 - u.y) * (o.z > 0.5 ? u.z : 1.0 - u.z);
        r += w * dot(g, f - o);
    }
    return r;
}

// Cellular noise (distance to the nearest feature point, in cell units), wrapping every 'period' cells.
float WorleyP(float3 p, float period)
{
    float3 i = floor(p);
    float3 f = p - i;
    float md = 1.0;
    [unroll] for (int z = -1; z <= 1; ++z)
    [unroll] for (int y = -1; y <= 1; ++y)
    [unroll] for (int x = -1; x <= 1; ++x)
    {
        float3 o = float3(x, y, z);
        float3 fp = o + CloudHash33(WrapCell(i + o, period) + 0.37);
        md = min(md, length(f - fp));
    }
    return md;
}

float WorleyFbm(float3 uvw, float freq)
{
    return (1.0 - WorleyP(uvw * freq, freq)) * 0.625 + (1.0 - WorleyP(uvw * freq * 2.0, freq * 2.0)) * 0.25 +
           (1.0 - WorleyP(uvw * freq * 4.0, freq * 4.0)) * 0.125;
}

float Remap(float x, float a, float b, float c, float d) { return c + (x - a) / (b - a) * (d - c); }

// Low-frequency shape: Perlin-Worley (billowy Perlin fbm) eroded by a Worley fbm.
[numthreads(4, 4, 4)]
void CSShape(uint3 id : SV_DispatchThreadID)
{
    float3 uvw = (float3(id) + 0.5) / SHAPE_RES;
    float perlin = 0.0, amp = 0.5, freq = 4.0;
    [unroll] for (int o = 0; o < 4; ++o)
    {
        perlin += PerlinP(uvw * freq, freq) * amp;
        freq *= 2.0;
        amp *= 0.5;
    }
    perlin = saturate(perlin * 1.1 + 0.5);
    float w = WorleyFbm(uvw, 4.0);
    float pw = saturate(Remap(perlin, w - 1.0, 1.0, 0.0, 1.0));
    float shape = saturate(Remap(pw, -(1.0 - WorleyFbm(uvw, 8.0)) * 0.5, 1.0, 0.0, 1.0));
    // The combination lands in ~0.62..0.85: stretch it to use the whole range (crisper cloud shapes).
    gOutShape[id] = saturate(Remap(shape, 0.56, 0.90, 0.0, 1.0));
}

// High-frequency erosion detail: Worley fbm.
[numthreads(4, 4, 4)]
void CSDetail(uint3 id : SV_DispatchThreadID)
{
    float3 uvw = (float3(id) + 0.5) / DETAIL_RES;
    gOutDetail[id] = WorleyFbm(uvw, 2.0);
}

[numthreads(8, 8, 1)]
void CSWeather(uint3 id : SV_DispatchThreadID)
{
    float2 uv = (float2(id.xy) + 0.5) / WEATHER_RES;
    gOutWeather[id.xy] = CloudWeatherNoise(uv);
}

// ---------------------------------------------------------------- raymarch
Texture3D<float> gShapeTex : register(t0);
Texture3D<float> gDetailTex : register(t1);
Texture2D<float> gWeatherTex : register(t2);

static const float SHAPE_TILE = 520.0; // world size of one period of the shape noise
static const float DETAIL_TILE = 52.0; // ... of the detail noise
static const float CLOUD_SIGMA = 0.16; // extinction per block at density 1
static const int VIEW_STEPS = 56;
static const float3 CLOUD_MOON_TINT = float3(0.55, 0.68, 1.0);

float CloudIGN(float2 p) { return frac(52.9829189 * frac(dot(p, float2(0.06711056, 0.00583715)))); }

// Density 0..1 at p. h returns the height fraction in the slab. 'detail' adds the erosion noise (skipped for
// the light march). drift3 = wind offset (xz) of the noise fields.
float CloudDensity(float3 p, float3 drift3, bool detail, out float h)
{
    h = saturate((p.y - CloudBottom()) / (CloudTop() - CloudBottom()));
    float n = gWeatherTex.SampleLevel(gLinearWrap, (p.xz + drift3.xz) / CLOUD_WEATHER_TILE, 0);
    float cov = CloudLocalCoverage(n);
    if (cov < 0.02) return 0.0;
    // Dense parts of the field grow into towers, thin ones stay small flat puffs; flat bases, rounded tops.
    float topH = lerp(0.28, 1.0, saturate(cov * 1.3 - 0.15));
    float grad = smoothstep(0.0, 0.06, h) * (1.0 - smoothstep(topH * 0.4, topH, h));
    float3 sp = p + drift3 + float3(0.0, gCameraPos.w * -0.25, 0.0);
    float sh = gShapeTex.SampleLevel(gLinearWrap, sp / SHAPE_TILE, 0);
    float base = saturate(Remap(sh * grad, 1.0 - cov, 1.0, 0.0, 1.0));
    // A closing deck: the gaps between the cells fill with a flat stratus layer so a storm sky has no holes.
    float fill = smoothstep(0.7, 1.0, gWeather.z) * 0.4 * smoothstep(0.0, 0.08, h) * (1.0 - smoothstep(0.35, 0.6, h));
    base = max(base, fill);
    float densK = 0.4 + 0.6 * cov; // thin coverage makes thin clouds
    if (base <= 0.0 || !detail) return base * densK;
    float3 dp = p + drift3 * 1.35 + float3(gCameraPos.w * 0.6, gCameraPos.w * -0.9, 0.0);
    float det = gDetailTex.SampleLevel(gLinearWrap, dp / DETAIL_TILE, 0);
    // Wispy, torn bases; billowy cauliflower tops.
    float dm = lerp(1.0 - det, det, saturate(h * 4.0));
    return saturate(Remap(base, dm * 0.5, 1.0, 0.0, 1.0)) * densK;
}

float CloudPhase(float cosT, float k)
{
    // Strong forward lobe (silver linings) + soft back-scatter.
    return lerp(SkyHG(cosT, 0.78 * k), SkyHG(cosT, -0.22 * k), 0.3);
}

float4 PSMarch(VSOut i) : SV_Target
{
    float3 ro = gCameraPos.xyz;
    float3 dir = normalize(ReconstructWorldPos(i.uv, 0.5) - ro);
    if (gFogParams.w > 0.5 || gDimAmbient.w > 0.5) return 0.0; // under water / underground: no sky

    // ---- ray / slab intersection ----
    float cb = CloudBottom(), ct = CloudTop();
    float t0, t1;
    if (abs(dir.y) < 1e-4)
    {
        if (ro.y < cb || ro.y > ct) return 0.0;
        t0 = 0.0;
        t1 = 4000.0;
    }
    else
    {
        float tb = (cb - ro.y) / dir.y;
        float tt = (ct - ro.y) / dir.y;
        t0 = max(min(tb, tt), 0.0);
        t1 = max(tb, tt);
    }
    const float MAX_DIST = 16000.0;
    if (t1 <= 0.0 || t0 > MAX_DIST) return 0.0;
    t1 = min(t1, min(t0 + 4000.0, MAX_DIST));

    // Low rays cross the slab over a long distance: more steps there.
    int steps = (int)(VIEW_STEPS * gCloudFrame.z * lerp(1.25, 0.8, saturate(abs(dir.y) * 2.5)));
    float dt = (t1 - t0) / steps;
    float jitter = frac(CloudIGN(i.pos.xy) + gCloudFrame.x * 0.61803399);
    float t = t0 + dt * jitter;

    // ---- lighting setup ----
    float3 s = gSunDir.xyz;
    bool sunLit = s.y > -0.1;
    float3 L = sunLit ? s : normalize(gMoonDir.xyz);
    // Clouds catch the clear (above-cloud) sun, reddened by its path; after sunset their bases keep glowing.
    float refI = SKY_REF_SUN * 0.8 * smoothstep(-0.12, 0.03, s.y);
    float3 lightCol = sunLit ? SkySunTransmit(s.y, 0.75) * max(SkyClearSunIntensity(), refI)
                             : CLOUD_MOON_TINT * gMoonDir.w * 1.4;
    lightCol *= 7.0; // multiple-scattering gain: a thick sunlit cumulus reads near-white against the blue
    float cosT = dot(dir, L);
    float ph0 = CloudPhase(cosT, 1.0);
    float ph1 = CloudPhase(cosT, 0.5);
    float ph2 = CloudPhase(cosT, 0.25);
    // Ambient: sky light from above (clear sky, the deck is above us), dimmer bounce from below.
    float3 ambTop = SkyClearColor(float3(0.0, 1.0, 0.0)) * 1.6 + SkyClearColor(normalize(float3(dir.x, 0.3, dir.z))) * 0.6;
    float rain = gWeather.x;
    ambTop *= lerp(1.0, 0.55, rain);
    float3 ambBot = ambTop * 0.7 + gAmbientColor.rgb * 0.05;
    float sigmaScale = lerp(1.0, 1.6, rain);
    float sigma = CLOUD_SIGMA * sigmaScale;
    // Under a closing deck the clouds are lit diffusely through the layer above: grey, darker at the base,
    // matching the overcast sky colour they hide (the direct-sun shading would leave black self-shadowed holes).
    float oc = SkyOvercast();
    float3 deckCol = SkyOvercastColor(normalize(float3(dir.x, max(dir.y, 0.05), dir.z)));
    // Lightning inside the clouds.
    float flash = gWeather.w * smoothstep(0.3, 0.6, rain);
    float4 strike = LightningStrike();
    float3 flashCol = float3(0.70, 0.76, 1.0) * flash * 6.0;

    float2 drift2 = CloudDrift();
    float3 drift3 = float3(drift2.x, 0.0, drift2.y);

    static const float LIGHT_T[5] = {3.0, 9.0, 19.0, 36.0, 66.0};
    static const float LIGHT_DT[5] = {6.0, 6.0, 14.0, 20.0, 40.0};

    float T = 1.0;
    float3 col = 0.0;
    float dsum = 0.0, wsum = 0.0;
    [loop] for (int k = 0; k < steps; ++k)
    {
        if (T < 0.01) break;
        float3 p = ro + dir * t;
        float h;
        float d = CloudDensity(p, drift3, true, h);
        [branch] if (d > 0.002)
        {
            float od = 0.0;
            [unroll] for (int j = 0; j < 5; ++j)
            {
                float hh;
                od += CloudDensity(p + L * LIGHT_T[j], drift3, false, hh) * LIGHT_DT[j];
            }
            od *= sigma;
            float se = d * sigma;
            float Ts = exp(-se * dt);
            // Multiple scattering (Wrenninge octaves): each octave less extinct and less forward-peaked.
            float3 sun = lightCol * (exp(-od) * ph0 + 0.5 * exp(-od * 0.45) * ph1 + 0.25 * exp(-od * 0.2) * ph2);
            // Powder: the dark rims of a cloud seen from the side away from the sun.
            float powder = 1.0 - exp(-se * 24.0 - od * 1.5);
            sun *= lerp(powder, 1.0, 0.35 + 0.5 * saturate(cosT * 0.5 + 0.5));
            float3 amb = lerp(ambBot, ambTop, h * h * 0.6 + h * 0.4) * (0.55 + 0.45 * exp(-od * 0.3));
            float3 S = sun + amb;
            if (oc > 0.0)
            {
                // Thin stratus between the cells glows brighter, the dense cells hang dark below it.
                float thick = lerp(1.3, 0.5, saturate((d - 0.3) * 1.6));
                S = lerp(S, deckCol * (0.6 + 0.8 * h) * thick * (0.7 + 0.3 * exp(-od * 0.08)), oc);
            }
            if (flash > 0.0)
            {
                float3 fd = (p - strike.xyz) * float3(1.0, 1.8, 1.0);
                S += flashCol * (exp(-dot(fd, fd) / (240.0 * 240.0)) * 3.0 + 0.12);
            }
            float a = T * (1.0 - Ts);
            col += S * a;
            dsum += t * a;
            wsum += a;
            T *= Ts;
        }
        t += dt;
    }
    if (wsum <= 0.0) return 0.0;

    // Aerial perspective: distant clouds fade into the sky behind them (faster in rain haze).
    float dist = dsum / wsum;
    float fade = exp(-dist * (0.0007 + 0.0008 * rain));
    // Grazing rays: the slab is squeezed into a thin, aliased band; let it dissolve into the horizon haze.
    // (Above the slab - the Sky dimension - the same holds for rays grazing it from above.)
    fade *= smoothstep(0.0, 0.07, ro.y > ct ? -dir.y : dir.y);
    // ... and take on the colour of the air in front of them (orange towards a low sun, grey in the rain).
    float haze = 1.0 - exp(-dist * 0.0005);
    col = lerp(col, GetSkyColor(dir) * (1.0 - T), haze);
    return float4(col * fade, (1.0 - T) * fade);
}

// ---------------------------------------------------------------- temporal resolve
Texture2D<float4> gCloudCur : register(t3);
Texture2D<float4> gCloudHist : register(t4);

float4 PSResolve(VSOut i) : SV_Target
{
    int2 px = int2(i.pos.xy);
    int2 maxPx = int2(gCloudSize.xy) - 1;
    float4 cur = gCloudCur.Load(int3(px, 0));
    if (gCloudFrame.y < 0.5) return cur;
    float4 mn = cur, mx = cur;
    [unroll] for (int y = -1; y <= 1; ++y)
    {
        [unroll] for (int x = -1; x <= 1; ++x)
        {
            if (x == 0 && y == 0) continue;
            float4 c = gCloudCur.Load(int3(clamp(px + int2(x, y), 0, maxPx), 0));
            mn = min(mn, c);
            mx = max(mx, c);
        }
    }
    // Reproject the view direction (clouds are hundreds of blocks away: camera translation is negligible).
    float3 dir = normalize(ReconstructWorldPos(i.uv, 0.5) - gCameraPos.xyz);
    float4 pc = mul(float4(gCameraPos.xyz + dir * 10000.0, 1.0), gPrevViewProj);
    if (pc.w <= 0.0) return cur;
    float2 puv = float2(pc.x / pc.w * 0.5 + 0.5, 0.5 - pc.y / pc.w * 0.5);
    if (any(puv < 0.0) || any(puv > 1.0)) return cur;
    float4 hist = gCloudHist.SampleLevel(gLinearClamp, puv, 0);
    hist = clamp(hist, mn, mx);
    return lerp(hist, cur, 0.12);
}
