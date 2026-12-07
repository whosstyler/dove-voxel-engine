// Rain, drawn into the HDR scene after water and before particles: premultiplied alpha, depth test against
// the water-inclusive depth, no depth write. No vertex buffers: every drop is a hash of SV_InstanceID animated
// in closed form, so the CPU only chooses how many to draw (proportional to gWeather.x).
//   VSRain / PSRain     - motion-stretched streaks in three nested camera-centred boxes (near / mid / far).
//                         Positions wrap inside the boxes as they fall, so the field is fixed in world space
//                         and the camera moves through it. Drops below the occluder / water height maps are
//                         culled: no rain indoors, in caves or under trees. Slanted by the wind.
//   VSSplash / PSSplash - short-lived crowns on the topmost surface of random columns around the camera.
//   VSSnow / PSSnow     - snowfall (gEnv2.x): soft round flakes drifting down slowly in the same kind of nested
//                         boxes, carried sideways by the wind and fluttering on their own little loops.
// Lit by the (overcast-dimmed, lightning-flashed) sky ambient, the sun glinting through drops, the moon.
#include "weather.hlsli"

static const float3 RAIN_BOX[3] = {float3(16.0, 14.0, 16.0), float3(36.0, 26.0, 36.0), float3(84.0, 46.0, 84.0)};
static const float SPLASH_RADIUS = 15.0;

struct RainOut
{
    float4 pos : SV_Position;
    float2 uv : TEXCOORD0;   // -1..1 across / along the streak; splashes: x -1..1, y 0..1 up from the ground
    float4 color : COLOR0;   // rgb = fogged light, a = opacity
    float life : TEXCOORD1;  // splashes: 0..1 over the splash
};

uint PcgHash(uint v)
{
    uint s = v * 747796405u + 2891336453u;
    uint w = ((s >> ((s >> 28u) + 4u)) ^ s) * 277803737u;
    return (w >> 22u) ^ w;
}

float3 Hash3(uint n)
{
    uint a = PcgHash(n), b = PcgHash(a ^ 0x9e3779b9u), c = PcgHash(b ^ 0x85ebca6bu);
    return float3(a, b, c) * (1.0 / 4294967296.0);
}

RainOut Culled()
{
    RainOut o = (RainOut)0;
    o.pos = float4(2.0, 2.0, 2.0, 1.0); // outside the clip volume
    return o;
}

float3 RainVelocity(float h)
{
    float storm = smoothstep(0.85, 1.0, gWeather.z);
    float drift = gWind.z * (2.0 + 3.5 * storm) * (0.85 + 0.15 * sin(gCameraPos.w * 0.7));
    return float3(gWind.x * drift, -(11.0 + 4.0 * h), gWind.y * drift);
}

float3 RainLight(float3 p, float3 viewDir)
{
    float fwd = 0.25 + 2.5 * pow(saturate(dot(viewDir, gSunDir.xyz)), 8.0); // drops glint toward the sun
    return gAmbientColor.rgb * 0.75 + gSunColor.rgb * (0.1 * fwd * CloudShadow(p)) + MoonColor() * 0.25 + 0.004;
}

RainOut VSRain(uint vid : SV_VertexID, uint iid : SV_InstanceID)
{
    uint layer = iid % 3u;
    float3 h = Hash3(iid);
    float3 box = RAIN_BOX[layer];
    float3 vel = RainVelocity(frac(h.x * 17.0 + h.z));
    float3 cam = gCameraPos.xyz;
    float3 rel = frac((h * box + vel * gCameraPos.w - cam) / box) - 0.5; // -0.5..0.5 of the box around the camera
    float3 p = cam + rel * box;

    // fade at the box faces (where drops wrap) and right in front of the lens
    float3 edge = abs(rel) * 2.0;
    float alpha = (1.0 - smoothstep(0.7, 1.0, max(edge.x, edge.z))) * (1.0 - smoothstep(0.6, 1.0, edge.y));
    alpha *= smoothstep(0.6, 1.6, length(p - cam));

    // stops at roofs, tree tops, the ground and water
    int2 texel;
    if (HeightMapTexel(p.xz, texel))
        alpha *= saturate((p.y - max(OccluderHeight(texel), WaterHeight(texel))) * 2.0);
    if (alpha <= 0.001) return Culled();

    // camera-facing streak along the velocity, ~1/30 s of motion blur (longer far away so it stays visible)
    float3 dir = normalize(vel);
    float len = length(vel) * (0.03 + 0.012 * layer);
    float3 viewDir = normalize(p - cam);
    float3 side = normalize(cross(dir, viewDir));
    float width = 0.012 * (1.0 + 0.6 * layer);
    float viewZ = max(mul(float4(p, 1.0), gView).z, 0.05);
    float pixel = viewZ * 2.0 / (gProj[1][1] * gScreenSize.y);
    float w = max(width, pixel * 1.3); // never thinner than a pixel: fade instead (no shimmer)
    alpha *= width / w;

    RainOut o;
    o.uv = float2((vid & 1) ? 1.0 : -1.0, (vid & 2) ? -1.0 : 1.0);
    float3 wp = p + dir * (o.uv.y * len * 0.5) + side * (o.uv.x * w * 0.5);
    o.pos = mul(float4(wp, 1.0), gViewProj);
    o.color = float4(ApplyFog(RainLight(p, viewDir), p), alpha * 0.3);
    o.life = 0.0;
    return o;
}

float4 PSRain(RainOut i) : SV_Target
{
    float a = i.color.a * (1.0 - i.uv.x * i.uv.x) * sqrt(saturate(1.0 - i.uv.y * i.uv.y));
    return float4(i.color.rgb * a, a);
}

// ---------------------------------------------------------------- snow
static const float3 SNOW_BOX[3] = {float3(14.0, 12.0, 14.0), float3(30.0, 22.0, 30.0), float3(64.0, 36.0, 64.0)};

RainOut VSSnow(uint vid : SV_VertexID, uint iid : SV_InstanceID)
{
    uint layer = iid % 3u;
    float3 h = Hash3(iid ^ 0x2c1b3c6du);
    float3 box = SNOW_BOX[layer];
    float t = gCameraPos.w;
    // slow fall (1-2 blocks/s), pushed sideways by the wind, more in a storm
    float storm = smoothstep(0.85, 1.0, gWeather.z);
    float drift = gWind.z * (1.2 + 3.0 * storm) * (0.8 + 0.2 * sin(t * 0.5 + h.x * 3.0));
    float3 vel = float3(gWind.x * drift, -(1.0 + 0.9 * frac(h.x * 13.0 + h.z)), gWind.y * drift);
    float3 cam = gCameraPos.xyz;
    float3 rel = frac((h * box + vel * t - cam) / box) - 0.5;
    float3 p = cam + rel * box;
    // flutter: every flake rocks on its own small loop
    float ph = h.y * 6.2832, f = 0.9 + 1.3 * h.z;
    p += float3(sin(t * f + ph), 0.0, cos(t * f * 0.83 + ph * 1.7)) * (0.18 + 0.12 * h.x);

    float3 edge = abs(rel) * 2.0;
    float alpha = (1.0 - smoothstep(0.7, 1.0, max(edge.x, edge.z))) * (1.0 - smoothstep(0.6, 1.0, edge.y));
    alpha *= smoothstep(0.35, 1.0, length(p - cam));
    int2 texel;
    if (HeightMapTexel(p.xz, texel))
        alpha *= saturate((p.y - max(OccluderHeight(texel), WaterHeight(texel))) * 3.0);
    if (alpha <= 0.001) return Culled();

    float size = (0.035 + 0.03 * frac(h.z * 7.0 + h.x)) * (1.0 + 0.25 * layer);
    float viewZ = max(mul(float4(p, 1.0), gView).z, 0.05);
    float pixel = viewZ * 2.0 / (gProj[1][1] * gScreenSize.y);
    float s = max(size, pixel * 1.5); // never below a pixel and a half: fade instead of sparkling
    alpha *= saturate(size / s) * saturate(size / s);

    // camera-facing square (world axes of the view: the columns of gView)
    float3 right = float3(gView[0][0], gView[1][0], gView[2][0]);
    float3 up = float3(gView[0][1], gView[1][1], gView[2][1]);
    RainOut o;
    o.uv = float2((vid & 1) ? 1.0 : -1.0, (vid & 2) ? -1.0 : 1.0);
    float3 wp = p + (right * o.uv.x + up * o.uv.y) * s;
    o.pos = mul(float4(wp, 1.0), gViewProj);
    // white flakes scatter the light all around: ambient, a share of the sun and moon
    float3 light = gAmbientColor.rgb * 1.1 + gSunColor.rgb * (0.3 * CloudShadow(p)) + MoonColor() * 0.6 + 0.006;
    o.color = float4(ApplyFog(light * 0.95, p), alpha * 0.9);
    o.life = 0.0;
    return o;
}

float4 PSSnow(RainOut i) : SV_Target
{
    float r2 = dot(i.uv, i.uv);
    float disc = saturate(1.0 - r2);
    float a = i.color.a * disc * disc * (0.6 + 0.4 * saturate(1.0 - r2 * 3.0)); // a soft flake, a denser core
    return float4(i.color.rgb * a, a);
}

RainOut VSSplash(uint vid : SV_VertexID, uint iid : SV_InstanceID)
{
    float3 h = Hash3(iid + 0x51ed27u);
    float period = 0.45 + 0.35 * h.x;
    float cyc = gCameraPos.w / period + h.y;
    uint n = (uint)floor(cyc);
    float life = frac(cyc) * period / 0.16; // each splash lasts 0.16 s of its cycle
    if (life >= 1.0) return Culled();

    // a fresh random column every cycle
    float3 r = Hash3(iid * 7919u + n * 104729u);
    float3 cam = gCameraPos.xyz;
    float2 xz = floor(cam.xz) + (r.xy - 0.5) * (2.0 * SPLASH_RADIUS);
    int2 texel;
    if (!HeightMapTexel(xz, texel)) return Culled();
    float occ = OccluderHeight(texel), water = WaterHeight(texel);
    float y = max(occ, water);
    if (y < NO_SURFACE + 1.0) return Culled();

    float3 base = float3(xz.x, y + 0.01, xz.y);
    float d = length(base - cam);
    float alpha = gWeather.x * (1.0 - smoothstep(SPLASH_RADIUS * 0.6, SPLASH_RADIUS, d)) * smoothstep(0.5, 1.5, d);
    if (water > occ) alpha *= 0.5; // the rings in the water carry most of it
    if (alpha <= 0.001) return Culled();

    float size = (0.07 + 0.15 * life) * (water > occ ? 0.6 : 1.0);
    float3 toCam = cam - base;
    float3 right = normalize(float3(toCam.z, 0.0, -toCam.x) + 1e-5);
    RainOut o;
    float2 corner = float2((vid & 1) ? 1.0 : -1.0, (vid & 2) ? 0.0 : 1.0);
    float3 wp = base + right * (corner.x * size) + float3(0.0, corner.y * size * 0.8, 0.0);
    o.pos = mul(float4(wp, 1.0), gViewProj);
    o.uv = corner;
    o.color = float4(ApplyFog(RainLight(base, -normalize(toCam)) * 1.4, base), alpha);
    o.life = life;
    return o;
}

float4 PSSplash(RainOut i) : SV_Target
{
    // a crown: a thin arc thrown outwards and up that thins as it spreads, over a brief flash at its foot
    float2 q = float2(i.uv.x, i.uv.y * 1.25);
    float rr = length(q);
    float k = (rr - (0.3 + 0.62 * i.life)) * 9.0;
    float crown = exp(-k * k) * (1.0 - i.life) * saturate(i.uv.y * 6.0);
    float foot = exp(-dot(q, q) * 25.0) * (1.0 - i.life) * (1.0 - i.life);
    float a = i.color.a * saturate(crown * 0.6 + foot * 0.5);
    return float4(i.color.rgb * a, a);
}
