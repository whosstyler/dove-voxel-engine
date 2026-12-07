// Sky pass: full-screen triangle, rebuilds the view ray from gInvViewProj and paints
// atmosphere + stars + milky way + moon + sun + animated clouds into the HDR target.
#include "sky.hlsli"

struct VSOut
{
    float4 pos : SV_Position;
    float2 uv : TEXCOORD0;
};

VSOut VSMain(uint id : SV_VertexID)
{
    VSOut o;
    float2 uv = float2((id << 1) & 2, id & 2);
    o.uv = uv;
    o.pos = float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    return o;
}

// ---------------------------------------------------------------- hashing / noise
float Hash12(float2 p)
{
    float3 p3 = frac(float3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return frac((p3.x + p3.y) * p3.z);
}

float3 Hash33(float3 p)
{
    p = frac(p * float3(0.1031, 0.1030, 0.0973));
    p += dot(p, p.yxz + 33.33);
    return frac((p.xxy + p.yxx) * p.zyx);
}

float ValueNoise(float2 p)
{
    float2 i = floor(p);
    float2 f = frac(p);
    float2 u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    float a = Hash12(i);
    float b = Hash12(i + float2(1, 0));
    float c = Hash12(i + float2(0, 1));
    float d = Hash12(i + float2(1, 1));
    return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y);
}

static const float2x2 FBM_ROT = float2x2(0.8, 0.6, -0.6, 0.8);

float Fbm(float2 p, int octaves)
{
    float s = 0.0, a = 0.5;
    for (int i = 0; i < octaves; ++i)
    {
        s += a * ValueNoise(p);
        p = mul(FBM_ROT, p) * 2.03 + 17.1;
        a *= 0.5;
    }
    return s;
}

// ---------------------------------------------------------------- clouds
static const float CLOUD_ALT = 200.0;   // main layer altitude (world Y)
static const float CLOUD_ALT_HI = 430.0; // thin cirrus layer

// Cloud coverage/density at a world XZ position. Drifts with the wind.
float CloudDensity(float2 xz, float lod, float t)
{
    float2 wind = gWind.xy;
    float wl = length(wind);
    wind = wl > 1e-4 ? wind / wl : float2(1.0, 0.3);
    float2 drift = wind * (t * (2.2 + 4.0 * gWind.z)); // blocks per second
    float2 p = (xz + drift) * 0.0016;
    // Domain warp for billowy, non-grid-aligned shapes.
    float2 warp = float2(ValueNoise(p * 1.7 + 3.1), ValueNoise(p * 1.7 - 7.7)) - 0.5;
    p += warp * 0.45;
    float base = Fbm(p, 5);
    float coverage = 0.46;
    float d = (base - coverage) / 0.15;
    // Erode with high-frequency billows so the silhouettes and the interior are puffy, not smooth.
    float2 q = p * 9.0 + float2(t * 0.004, 0.0);
    float detail = Fbm(q, lod > 0.5 ? 2 : 3);
    d = max(d - detail * 0.7 * (1.0 - saturate(d) * 0.5), 0.0);
    return min(d, 3.0); // unclamped thickness: > 1 inside the cloud body (drives self-shadowing)
}

// Returns rgb premultiplied by alpha in .rgb, alpha in .a (colour already includes lighting).
float4 ShadeClouds(float3 dir, float3 skyBehind)
{
    float camY = gCameraPos.y;
    float dy = dir.y;
    float4 outc = 0.0;
    if (dy <= 0.0005) return outc;

    float3 s = gSunDir.xyz;
    float sunI = SkySunIntensity();
    float cosT = dot(dir, s);
    float3 sunLight = SkySunTransmit(s.y, 0.4) * sunI;
    // Moonlit clouds at night.
    float3 moonLight = float3(0.55, 0.65, 1.0) * gMoonDir.w * smoothstep(-0.2, 0.1, gMoonDir.y) * 1.6;
    float3 amb = GetSkyColor(normalize(float3(0.0, 1.0, 0.0) + dir * 0.3)) * 0.85 + gAmbientColor.rgb * 0.15;
    float horizonFade = smoothstep(0.0, 0.14, dy);

    // ---- main cumulus layer ----
    if (camY < CLOUD_ALT - 5.0)
    {
        float t = (CLOUD_ALT - camY) / dy;
        float2 xz = gCameraPos.xz + dir.xz * t;
        float thickness = CloudDensity(xz, t > 2500.0 ? 1.0 : 0.0, gCameraPos.w);
        float dens = smoothstep(0.0, 1.0, saturate(thickness));
        if (dens > 0.002)
        {
            // Light march towards the sun in the plane (cloud thickness ~ 70 blocks) for self shadowing.
            float2 sdir = s.xz / max(s.y, 0.25);
            float2 sstep = sdir * 12.0;
            float od = 0.0;
            od += CloudDensity(xz + sstep * 1.0, 0.0, gCameraPos.w);
            od += CloudDensity(xz + sstep * 2.5, 0.0, gCameraPos.w);
            od += CloudDensity(xz + sstep * 5.0, 1.0, gCameraPos.w);
            float sunVisible = smoothstep(-0.08, 0.1, s.y);
            float trans = exp(-od * 0.45);
            float powder = 1.0 - exp(-dens * 3.0) * 0.5;
            // Forward-scattering silver lining (strong where the cloud is thin and we look towards the sun).
            float hg = SkyHG(cosT, 0.65) * 4.0 * PI * 0.12 + 0.55 * SkyHG(cosT, -0.2) * 4.0 * PI * 0.1;
            float thin = 1.0 - dens;
            float3 direct = sunLight * sunVisible * (trans * 0.85 + 0.22 * exp(-od * 0.3)) * (0.55 + hg * (0.6 + 2.5 * thin * trans));
            // Dark bases: cloud underside sees little direct light and a darker ambient.
            float base = lerp(0.62, 1.0, saturate(trans * 0.6 + 0.4 * (1.0 - dens)));
            float3 col = (direct + (amb * 0.95 + moonLight * 0.6) * base) * powder * 1.5;
            // At sunset the sun-facing clouds catch warm light from below: boost red band.
            float glowBand = (1.0 - smoothstep(0.0, 0.25, abs(s.y))) * saturate(cosT * 0.5 + 0.5);
            col += sunLight * glowBand * 0.80 * (1.0 - dens * 0.5) * float3(1.0, 0.60, 0.45);
            // Aerial perspective towards the horizon.
            float fade = exp(-t * 0.00028);
            col = lerp(skyBehind, col, fade);
            float alpha = saturate(dens * 1.05) * horizonFade * lerp(0.35, 1.0, fade);
            outc.rgb = col * alpha;
            outc.a = alpha;
        }
    }

    // ---- thin high cirrus streaks ----
    if (camY < CLOUD_ALT_HI - 5.0)
    {
        float t = (CLOUD_ALT_HI - camY) / dy;
        float2 xz = gCameraPos.xz + dir.xz * t;
        float2 wind = float2(0.8, 0.6);
        float2 p = (xz + wind * gCameraPos.w * 6.0) * float2(0.0012, 0.0030);
        float c = Fbm(p + Fbm(p * 2.0, 2) * 0.6, 4);
        float a = smoothstep(0.52, 0.85, c) * 0.38 * smoothstep(0.02, 0.2, dy);
        float3 col = (sunLight * (0.35 + 0.8 * SkyHG(cosT, 0.6) * 4.0 * PI * 0.12) * smoothstep(-0.08, 0.1, s.y) +
                      amb * 0.9 + moonLight * 0.4) * 0.8;
        col = lerp(skyBehind, col, exp(-t * 0.00018));
        // blend underneath the main layer
        float4 hi = float4(col * a, a);
        outc.rgb = outc.rgb + hi.rgb * (1.0 - outc.a);
        outc.a = outc.a + hi.a * (1.0 - outc.a);
    }
    return outc;
}

// ---------------------------------------------------------------- stars
float3 RotateAxis(float3 v, float3 axis, float angle)
{
    float c = cos(angle), s = sin(angle);
    return v * c + cross(axis, v) * s + axis * dot(axis, v) * (1.0 - c);
}

// The celestial sphere rotates once per day about a tilted axis, like the sun and moon.
float3 CelestialDir(float3 dir)
{
    float3 axis = normalize(float3(0.0, 0.35, 0.94));
    float ang = -(gTimeParams.x - 0.25) * 2.0 * PI;
    return RotateAxis(dir, axis, ang);
}

float3 Stars(float3 dir, float t)
{
    float3 cd = CelestialDir(dir);
    float3 sum = 0.0;
    // Two grid scales: many faint stars, a few big bright ones.
    [unroll]
    for (int layer = 0; layer < 2; ++layer)
    {
        float scale = layer == 0 ? 120.0 : 50.0;
        float3 p = cd * scale;
        float3 cell = floor(p);
        float3 h = Hash33(cell + layer * 71.0);
        float present = layer == 0 ? 0.5 : 0.25;
        if (h.x < present)
        {
            float3 starPos = cell + 0.3 + 0.4 * Hash33(cell + 13.7);
            float dist = length(p - starPos);
            float radius = layer == 0 ? 0.22 : 0.2;
            float core = saturate(1.0 - dist / radius);
            core *= core;
            float mag = h.y * h.y;
            float bright = layer == 0 ? (0.25 + 1.6 * mag) : (1.2 + 3.0 * mag);
            // Spectral type: blue-white to orange.
            float3 tint = lerp(float3(0.65, 0.78, 1.0), float3(1.0, 0.78, 0.55), h.z);
            tint = lerp(tint, 1.0, 0.4);
            float tw = 0.75 + 0.25 * sin(t * (2.0 + 4.0 * h.z) + h.y * 40.0) + 0.1 * sin(t * 9.0 + h.x * 90.0);
            sum += tint * core * bright * tw;
        }
    }
    return sum;
}

// Faint milky-way band along a tilted great circle, with dark dust lanes.
float3 MilkyWay(float3 dir)
{
    float3 cd = CelestialDir(dir);
    float3 n = normalize(float3(0.35, 0.80, -0.5));
    float lat = dot(cd, n);
    float band = exp(-lat * lat * 38.0);
    float2 uv = float2(atan2(cd.z, cd.x) * 2.0, cd.y * 3.0 + lat * 2.0);
    float cloud = Fbm(uv * 3.0, 5);
    float lane = smoothstep(0.35, 0.65, Fbm(uv * 6.0 + 9.0, 4));
    float dens = band * (0.35 + 0.9 * cloud) * (1.0 - 0.55 * lane * exp(-lat * lat * 300.0));
    float3 col = lerp(float3(0.28, 0.32, 0.55), float3(0.65, 0.55, 0.50), saturate(cloud * 1.3 - 0.2));
    return col * dens * 0.055;
}

// ---------------------------------------------------------------- moon
float3 MoonDisc(float3 dir, out float coverage)
{
    coverage = 0.0;
    float3 m = normalize(gMoonDir.xyz);
    float R = 0.045;
    float cosA = dot(dir, m);
    if (cosA < 0.9) return 0.0;
    float3 right = normalize(cross(float3(0, 1, 0), m));
    float3 up = cross(m, right);
    float2 q = float2(dot(dir, right), dot(dir, up)) / R;
    // Perspective-correct-ish disc coordinates (small angle).
    float r2 = dot(q, q);
    if (r2 >= 1.0) return 0.0;
    float z = sqrt(1.0 - r2);
    // Sphere normal in world space: z points back towards the viewer.
    float3 n = right * q.x + up * q.y - m * z;
    // Phase-lite: light direction is the sun direction, tilted a little so the moon is a gibbous disc even
    // when sun and moon are exactly opposite.
    float3 L = normalize(gSunDir.xyz + right * 0.45 + up * 0.12);
    float lit = saturate(dot(n, L) * 1.6 + 0.12);
    // Maria (dark seas) and craters from noise on the disc.
    float2 mp = q * 2.2 + 5.0;
    float maria = smoothstep(0.50, 0.62, Fbm(mp, 4));
    float craters = Fbm(q * 9.0, 3);
    float albedo = lerp(0.95, 0.52, maria) * (0.88 + 0.22 * craters);
    float3 tint = float3(0.96, 0.95, 0.90);
    float earthshine = 0.035;
    float edge = smoothstep(1.0, 0.94, sqrt(r2));
    coverage = edge;
    return tint * albedo * (lit + earthshine) * edge;
}

// ---------------------------------------------------------------- sun
float3 SunDisc(float3 dir, out float coverage)
{
    float3 s = normalize(gSunDir.xyz);
    float cosA = dot(dir, s);
    float R = 0.030; // angular radius (artistic: larger than the real 0.0047 rad)
    float ang = acos(clamp(cosA, -1.0, 1.0));
    coverage = 0.0;
    float3 sunT = SkySunTransmit(s.y, 0.9);
    float sunI = SkySunIntensity();
    float3 col = 0.0;
    if (ang < R * 1.15)
    {
        float r = ang / R;
        float mu = sqrt(saturate(1.0 - r * r));
        float limb = 1.0 - 0.65 * (1.0 - mu); // limb darkening
        float edge = smoothstep(1.0, 0.92, r);
        coverage = edge;
        // Low sun: the disc is reddened like the sky around it, so lift it (x4 at the horizon) to stay the
        // brightest thing in the frame instead of a dull orange ball inside the horizon glow.
        float lowSun = 1.0 + 3.0 * (1.0 - smoothstep(0.0, 0.25, s.y));
        col += sunT * limb * edge * (SkyLuma(sunT) * 0.6 + 0.4) * 12.0 * max(sunI, 0.5) * lowSun;
    }
    // Bloom-friendly halo: tight bright core plus broad glow.
    float a2 = ang * ang;
    float halo = 0.35 / (1.0 + a2 / (0.035 * 0.035)) + 0.05 / (1.0 + a2 / (0.10 * 0.10));
    col += SkySunTransmit(s.y, 0.8) * halo * sunI * 0.9;
    return col * smoothstep(-0.03, 0.03, dir.y);
}

float4 PSMain(VSOut i) : SV_Target
{
    float3 wp = ReconstructWorldPos(i.uv, 0.5);
    float3 dir = normalize(wp - gCameraPos.xyz);

    // Camera under water: the sky is not visible, only the water volume.
    if (gFogParams.w > 0.5)
        return float4(ApplyFog(0.0, gCameraPos.xyz + dir * gFogParams.y * 2.0), 1.0);

    float3 sky = GetSkyColor(dir);
    float3 col = sky;
    float t = gCameraPos.w;

    float3 s = gSunDir.xyz;
    float nightAmt = 1.0 - smoothstep(-0.16, 0.04, s.y);

    // Stars + milky way, only at night, fade out near the horizon.
    float horizon = smoothstep(0.0, 0.18, dir.y);
    if (nightAmt > 0.001 && dir.y > 0.0)
    {
        float3 st = (Stars(dir, t) + MilkyWay(dir)) * nightAmt * horizon;
        // moonlight washes out dim stars
        st *= 1.0 - 0.6 * saturate(gMoonDir.w * 3.0) * smoothstep(0.7, 1.0, dot(dir, gMoonDir.xyz));
        col += st * 2.0;
    }

    // Moon and sun are drawn over the sky but under the clouds.
    float cov;
    float3 moon = MoonDisc(dir, cov);
    float moonVis = smoothstep(-0.02, 0.06, dir.y) * (0.2 + 0.8 * nightAmt);
    col = lerp(col, moon * (3.0 + 0.5 * gMoonDir.w * 20.0), cov * moonVis);
    // soft moon glow
    float mcos = dot(dir, normalize(gMoonDir.xyz));
    col += float3(0.45, 0.55, 0.8) * pow(saturate(mcos), 180.0) * 0.5 * nightAmt * moonVis;

    float3 sun = SunDisc(dir, cov);
    col = lerp(col, 0.0, cov * smoothstep(-0.03, 0.03, dir.y)) + sun;

    // Clouds over everything.
    float4 cl = ShadeClouds(dir, sky);
    col = col * (1.0 - cl.a) + cl.rgb;

    return float4(max(col, 0.0), 1.0);
}
