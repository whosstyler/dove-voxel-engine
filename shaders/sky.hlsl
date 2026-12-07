// Sky pass: full-screen triangle, rebuilds the view ray from gInvViewProj and paints
// atmosphere + stars + shooting stars + milky way + moon + sun + cirrus + the volumetric clouds (raymarched at
// reduced resolution by clouds.hlsl, t0) + lightning bolts + rainbow into the HDR target.
#include "sky.hlsli"

// Resolved volumetric clouds: rgb = premultiplied radiance, a = opacity. Unbound (all zero) = no clouds.
Texture2D<float4> gClouds : register(t0);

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

// ---------------------------------------------------------------- cirrus
static const float CLOUD_ALT_HI = 520.0; // thin cirrus layer far above the cumulus slab

// Thin high cirrus streaks (2D). rgb premultiplied by alpha, alpha in .a. Hidden once the deck closes.
float4 ShadeCirrus(float3 dir, float3 skyBehind)
{
    float dy = dir.y;
    float camY = gCameraPos.y;
    if (dy <= 0.0005 || camY > CLOUD_ALT_HI - 5.0) return 0.0;
    float3 s = gSunDir.xyz;
    float cosT = dot(dir, s);
    float3 sunLight = SkySunTransmit(s.y, 0.4) * max(SkyClearSunIntensity(), SKY_REF_SUN * 0.6 * smoothstep(-0.12, 0.03, s.y));
    float3 moonLight = float3(0.55, 0.65, 1.0) * gMoonDir.w * smoothstep(-0.2, 0.1, gMoonDir.y) * 1.6;
    float3 amb = SkyClearColor(normalize(float3(0.0, 1.0, 0.0) + dir * 0.3));

    float t = (CLOUD_ALT_HI - camY) / dy;
    float2 xz = gCameraPos.xz + dir.xz * t;
    float2 p = (xz + CLOUD_WIND_DIR * gCameraPos.w * 7.0) * float2(0.0010, 0.0026);
    float c = Fbm(p + Fbm(p * 2.0, 2) * 0.6, 4);
    float a = smoothstep(0.54, 0.86, c) * 0.34 * smoothstep(0.02, 0.2, dy) * (1.0 - SkyOvercast());
    if (a <= 0.0) return 0.0;
    float3 col = (sunLight * (0.35 + 0.8 * SkyHG(cosT, 0.6) * 4.0 * PI * 0.12) * smoothstep(-0.12, 0.05, s.y) +
                  amb * 0.9 + moonLight * 0.4) * 0.8;
    col = lerp(skyBehind, col, exp(-t * 0.00015));
    return float4(col * a, a);
}

// ---------------------------------------------------------------- lightning bolt
// 1D value noise with linear interpolation: jagged, like a lightning channel.
float JagNoise(float x, float seed)
{
    float i = floor(x);
    return lerp(Hash12(float2(i, seed)), Hash12(float2(i + 1.0, seed)), x - i) * 2.0 - 1.0;
}

// Lateral displacement (blocks) of the channel u blocks below its top.
float BoltOffset(float u, float seed)
{
    return JagNoise(u / 34.0, seed) * 22.0 + JagNoise(u / 9.0, seed + 3.1) * 6.0 + JagNoise(u / 2.5, seed + 7.7) * 1.6;
}

// Branching bolt from the cloud base to the ground at the current strike, drawn while the flash is bright.
// Modelled on a vertical sheet facing the camera at the strike distance.
float3 LightningBolt(float3 dir)
{
    float w = gWeather.w * smoothstep(0.3, 0.6, gWeather.x);
    if (w < 0.2) return 0.0;
    float4 st = LightningStrike();
    float2 rel = st.xz - gCameraPos.xz;
    float D = length(rel);
    float hl = length(dir.xz);
    if (hl < 1e-3 || dot(dir.xz, rel) <= 0.0) return 0.0;
    float y = gCameraPos.y + dir.y / hl * D; // height of the view ray at the strike distance
    float u = st.y - y;                       // depth below the cloud base
    if (u < 0.0 || y < 40.0) return 0.0;
    // Signed lateral offset (blocks) of the ray from the strike, measured in the plane facing the camera.
    float2 side = float2(-rel.y, rel.x) / D;
    float lat = dot(dir.xz / hl, side) * D;
    float seed = st.w * 100.0;
    // Angular size of a pixel (vertical fov / height) -> widths in pixels.
    float pixA = 2.0 / (gProj[1][1] * gScreenSize.y);
    float toPx = 1.0 / (D * pixA);

    float off = BoltOffset(u, seed);
    float dpx = abs(lat - off) * toPx;
    float core = exp(-dpx * dpx * 0.35);
    float glow = exp(-dpx * 0.08) * 0.10;
    // Two branches that split off and fade out.
    [unroll] for (int b = 0; b < 2; ++b)
    {
        float hb = Hash12(float2(seed, 5.0 + b));
        float ub = lerp(20.0, 70.0, hb);
        float len = lerp(30.0, 75.0, Hash12(float2(seed, 9.0 + b)));
        if (u > ub && u < ub + len)
        {
            float sgn = b == 0 ? 1.0 : -1.0;
            float bo = BoltOffset(ub, seed) + sgn * (u - ub) * lerp(0.5, 1.1, hb) + JagNoise((u - ub) / 5.0, seed + 11.0 + b) * 3.5;
            float fb = 1.0 - (u - ub) / len;
            float db = abs(lat - bo) * toPx;
            core = max(core, exp(-db * db * 0.6) * fb * 0.6);
            glow += exp(-db * 0.12) * 0.05 * fb;
        }
    }
    // The channel dims slightly towards the ground behind the rain.
    float fall = 1.0 - 0.35 * saturate(u / 160.0);
    return float3(0.80, 0.86, 1.0) * (core * 60.0 + glow * 6.0) * fall * smoothstep(0.2, 0.7, w);
}

// ---------------------------------------------------------------- rainbow
// After the rain (wet, little rain left, sun out) a faint bow opposite the sun: primary at 42 deg (red outside)
// and a fainter, reversed secondary at 51 deg, with the brighter sky inside the primary.
float3 Rainbow(float3 dir)
{
    float3 s = gSunDir.xyz;
    float amt = smoothstep(0.25, 0.6, gWeather.y) * (1.0 - smoothstep(0.08, 0.35, gWeather.x)) *
                smoothstep(0.0, 0.08, s.y) * (1.0 - smoothstep(0.85, 0.97, gWeather.z));
    if (amt <= 0.0) return 0.0;
    float ang = degrees(acos(clamp(dot(dir, -s), -1.0, 1.0)));
    float3 c = 0.0;
    // Spectral band: x = 0 violet (inner edge) .. 1 red (outer edge).
    float x1 = (ang - 40.4) / 2.2;
    if (x1 > -0.3 && x1 < 1.3)
    {
        float3 spec = saturate(float3(1.0 - abs(x1 - 0.85) * 2.6, 1.0 - abs(x1 - 0.5) * 2.8, 1.0 - abs(x1 - 0.15) * 2.6));
        spec += float3(0.35, 0.0, 0.3) * saturate(1.0 - abs(x1 - 0.0) * 5.0); // violet = blue + a bit of red
        c += spec;
    }
    float x2 = (53.6 - ang) / 3.4;
    if (x2 > -0.3 && x2 < 1.3)
    {
        float3 spec = saturate(float3(1.0 - abs(x2 - 0.85) * 2.4, 1.0 - abs(x2 - 0.5) * 2.6, 1.0 - abs(x2 - 0.15) * 2.4));
        c += spec * 0.38;
    }
    c += 0.06 * smoothstep(41.0, 30.0, ang) * smoothstep(10.0, 30.0, ang);
    float3 sunT = SkySunTransmit(s.y, 0.5);
    return c * sunT * SkySunIntensity() * 0.05 * amt * smoothstep(-0.01, 0.06, dir.y);
}

// ---------------------------------------------------------------- shooting stars
// About every other 7-second window at night a meteor streaks across part of the sky for 0.8 s.
float3 ShootingStar(float3 dir, float t)
{
    float bin = floor(t / 7.0);
    float h = Hash12(float2(bin, 3.7));
    if (h > 0.5) return 0.0;
    float start = Hash12(float2(bin, 8.1)) * 5.5;
    float lt = (t - bin * 7.0 - start) / 0.8;
    if (lt < 0.0 || lt > 1.0) return 0.0;
    float az = Hash12(float2(bin, 1.3)) * 2.0 * PI;
    float el = lerp(0.35, 1.1, Hash12(float2(bin, 2.9)));
    float3 a = float3(cos(az) * cos(el), sin(el), sin(az) * cos(el));
    float3 travel = normalize(cross(a, float3(Hash12(float2(bin, 6.6)) - 0.5, 0.2, Hash12(float2(bin, 7.4)) - 0.5)));
    travel = normalize(travel - float3(0.0, 0.5, 0.0) * max(travel.y, 0.0)); // fall rather than climb
    float arc = 0.35;
    float3 head = normalize(a + travel * arc * lt);
    float3 tail = normalize(a + travel * arc * max(lt - 0.3, 0.0));
    // Distance from dir to the segment tail-head (small angles: chord distances).
    float3 seg = head - tail;
    float sl = max(dot(seg, seg), 1e-8);
    float k = saturate(dot(dir - tail, seg) / sl);
    float3 closest = tail + seg * k;
    float d = length(dir - closest);
    float pixA = 2.0 / (gProj[1][1] * gScreenSize.y);
    float dpx = d / pixA;
    float bright = exp(-dpx * dpx * 0.5) * (0.25 + 0.75 * k) * sin(lt * PI);
    return float3(0.85, 0.92, 1.0) * bright * 6.0;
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

// Stars on the (already rotated) celestial direction cd.
float3 StarField(float3 cd, float t)
{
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

float3 Stars(float3 dir, float t) { return StarField(CelestialDir(dir), t); }

// ---------------------------------------------------------------- dream realm
// Drifting aurora curtains of the dream realm: two ribbons of vertical rays circling the sky above the islands,
// teal at their sharp lower hem, fading into violet as they rise. The noise runs on a circle (cos/sin of the
// azimuth), so there is no seam behind the viewer.
float3 DreamAurora(float3 dir, float t)
{
    if (dir.y < -0.05) return 0.0;
    float2 ring = normalize(dir.xz + 1e-5);
    float3 col = 0.0;
    [unroll] for (int k = 0; k < 2; ++k)
    {
        float fk = (float)k;
        float drift = t * (k == 0 ? 0.018 : -0.013);
        float2 rp = RotateAxis(float3(ring.x, 0.0, ring.y), float3(0.0, 1.0, 0.0), drift).xz;
        float wave = Fbm(rp * (2.0 + 1.2 * fk) + float2(3.7 * fk, 1.3), 3);
        float hem = 0.16 + 0.20 * fk + 0.22 * (wave - 0.5); // elevation (sin) of the curtain's lower hem
        float h = dir.y - hem;
        float body = smoothstep(-0.015, 0.025, h) * exp(-max(h, 0.0) * (5.5 - 1.5 * fk));
        float rays = ValueNoise(rp * (22.0 + 9.0 * fk) + float2(0.0, t * 0.12 + 5.1 * fk));
        rays = 0.3 + 0.7 * smoothstep(0.25, 0.85, rays);
        float patch = smoothstep(0.38, 0.68, Fbm(rp * 1.4 + float2(11.0 + 4.0 * fk, t * 0.006), 2));
        float3 tint = lerp(float3(0.22, 1.0, 0.72), float3(0.72, 0.36, 1.0), saturate(h * 3.5));
        col += tint * body * rays * patch * (0.20 - 0.06 * fk);
    }
    return col;
}

// The Dream dimension's void: deep indigo all around, a slowly turning starfield, drifting soft pink /
// violet nebulae and aurora curtains (no sun, no horizon).
float3 DreamSky(float3 dir, float t)
{
    float3 cd = RotateAxis(dir, normalize(float3(0.25, 1.0, 0.1)), t * 0.006);
    float3 col = DimVoidColor(dir);
    // nebula: domain-warped fbm on two projections blended by the view direction (no seam at the poles)
    float2 p = cd.xz / (abs(cd.y) + 0.65) * 1.6;
    float2 q = float2(atan2(cd.z, cd.x) * 1.2, cd.y * 2.6);
    float wv = smoothstep(0.35, 0.75, abs(cd.y));
    float2 u = lerp(q, p, wv);
    float warp = Fbm(u * 1.3 + 3.1 + t * 0.004, 3);
    float n = Fbm(u * 1.7 + warp * 1.6 - t * 0.003, 5);
    float n2 = Fbm(u * 0.8 + 11.0, 3);
    float cloud = smoothstep(0.42, 0.78, n);
    float3 neb = lerp(float3(0.95, 0.38, 0.66), float3(0.48, 0.32, 1.0), saturate(n2 * 1.6 - 0.3));
    neb = lerp(neb, float3(0.35, 0.75, 1.0), smoothstep(0.62, 0.8, n) * 0.35); // a hot cyan core here and there
    col += neb * cloud * cloud * 0.16;
    // dark dust lanes through the brightest parts
    col *= 1.0 - 0.4 * smoothstep(0.55, 0.7, Fbm(u * 4.0 + 7.0, 3)) * cloud;
    // stars: the usual field plus sparse large coloured ones, twinkling
    col += StarField(cd, t) * 1.4;
    float3 cell = floor(cd * 22.0);
    float3 h = Hash33(cell + 5.3);
    if (h.x < 0.12)
    {
        float3 sp = (cell + 0.3 + 0.4 * Hash33(cell + 1.7)) / 22.0;
        float dd = length(cd - normalize(sp)) * 22.0;
        float3 tint = lerp(float3(1.0, 0.7, 0.9), float3(0.6, 0.85, 1.0), h.y);
        float tw = 0.6 + 0.4 * sin(t * (1.0 + 2.0 * h.z) + h.y * 30.0);
        col += tint * (exp(-dd * dd * 90.0) * 6.0 + exp(-dd * 9.0) * 0.08) * tw;
    }
    col += DreamAurora(dir, t);
    return col;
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
    bool skyRealm = CurrentDimension() == DIM_SKY; // thin air: a larger, softer sun in a wide warm glow
    float R = skyRealm ? 0.040 : 0.030; // angular radius (artistic: larger than the real 0.0047 rad)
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
        col += sunT * limb * edge * (SkyLuma(sunT) * 0.6 + 0.4) * 12.0 * max(sunI, 0.5) * lowSun * (skyRealm ? 0.55 : 1.0);
    }
    // Bloom-friendly halo: tight bright core plus broad glow.
    float a2 = ang * ang;
    float halo = 0.35 / (1.0 + a2 / (0.035 * 0.035)) + 0.05 / (1.0 + a2 / (0.10 * 0.10));
    if (skyRealm) halo = halo * 0.7 + 0.03 / (1.0 + a2 / (0.2 * 0.2));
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

    float t = gCameraPos.w;
    // Enclosed dimensions: no sun, moon or clouds, only the layer's void (the dream realm's starry nebulae).
    [branch] if (gDimAmbient.w > 0.5)
        return float4(CurrentDimension() == DIM_DREAM ? DreamSky(dir, t) : DimVoidColor(dir), 1.0);

    float3 sky = GetSkyColor(dir);
    // Weather / region mist veils the low sky the same way it veils the land (fog colour = SkyFogColor).
    sky = lerp(sky, MistColor(sky), 1.0 - smoothstep(0.0, 0.45, dir.y));
    float3 col = sky;

    float3 s = gSunDir.xyz;
    float nightAmt = 1.0 - smoothstep(-0.16, 0.04, s.y);
    float oc = SkyOvercast();

    // Stars + milky way, only at night, fade out near the horizon and behind the overcast.
    float horizon = smoothstep(0.0, 0.18, dir.y);
    if (nightAmt > 0.001 && dir.y > 0.0 && oc < 0.999)
    {
        float3 st = (Stars(dir, t) + MilkyWay(dir) + ShootingStar(dir, t)) * nightAmt * horizon * (1.0 - oc);
        // moonlight washes out dim stars
        st *= 1.0 - 0.6 * saturate(gMoonDir.w * 3.0) * smoothstep(0.7, 1.0, dot(dir, gMoonDir.xyz));
        col += st * (CurrentDimension() == DIM_SKY ? 3.0 : 2.0); // above the haze the stars are brighter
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

    // High cirrus, then the volumetric cumulus over everything.
    float4 ci = ShadeCirrus(dir, sky);
    col = col * (1.0 - ci.a) + ci.rgb;
    float4 cl = gClouds.SampleLevel(gLinearClamp, i.uv, 0);
    col = col * saturate(1.0 - cl.a) + cl.rgb;

    // Below the cloud base, in front of the clouds: lightning channel and the rainbow in the rain curtain.
    col += LightningBolt(dir);
    col += Rainbow(dir) * (1.0 - 0.5 * cl.a);

    return float4(max(col, 0.0), 1.0);
}
