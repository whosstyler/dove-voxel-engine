// Water: the translucent showcase pass.
//   VSMain  - shared by the depth pre-pass (no pixel shader) and the colour pass, so both produce
//             bit-identical depth and the colour pass (depth test LESS_EQUAL, no depth write) shades only
//             the nearest water surface of every pixel.
//   PSMain  - surfaces seen from above: wave + flow-mapped normals, refraction with depth-based
//             absorption, screen-space reflections with sky fallback, sun glint, shore / flow / waterfall
//             impact foam. Falling water (VFLAG_FALLING side faces): fast streaming white water.
//             Surfaces seen from below: Snell's window with total internal reflection.
// Resources: t1 shadow maps, t2 scene colour copy, t3 scene depth copy (both taken before water),
//            t4 water noise, t5 waterfall impact foam map (r = intensity, g / b = lowest / highest impact
//            height / 255 of the impacts reaching the texel), t6 / t7 top-down height maps (weather.hlsli).
// Rain: raindrop rings on open water (not under roofs or in caves).
#include "weather.hlsli"

Texture2D gSceneColor : register(t2);
Texture2D<float> gSceneDepth : register(t3);
Texture2D gFoamMapTex : register(t5);

struct VSOut
{
    float4 pos : SV_Position;
    float3 worldPos : WORLDPOS;
    float2 flow : FLOW;
    float2 light : TEXCOORD0; // x sky light, y view depth
    nointerpolation uint face : FACEIDX;
    nointerpolation uint flags : FLAGS;
};

VSOut VSMain(ChunkVSIn v)
{
    VSOut o;
    o.pos = mul(float4(v.pos, 1.0), gViewProj);
    o.worldPos = v.pos;
    o.flow = v.flow;
    o.light = float2(VtxSkyLight(v.data), mul(float4(v.pos, 1.0), gView).z);
    o.face = VtxFace(v.data);
    o.flags = VtxFlags(v.data);
    return o;
}

// ---------------------------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------------------------
float3 SampleScene(float2 uv) { return gSceneColor.SampleLevel(gLinearClamp, uv, 0).rgb; }
float SceneDepthRaw(float2 uv) { return gSceneDepth.SampleLevel(gPointClamp, uv, 0); }

// Height-field slopes from the noise texture (uv units), explicit gradients so it can live in branches.
float2 NoiseSlope(float2 uv, float2 gx, float2 gy)
{
    return (gWaterNoise.SampleGrad(gLinearWrap, uv, gx, gy).rg * 2.0 - 1.0) * WATER_NOISE_SLOPE_RANGE;
}

// Screen-space shift for a normal perturbation (view-space xy, y flipped to texture space).
float2 ScreenOffset(float3 dN, float scale)
{
    return mul(float4(dN, 0.0), gView).xy * float2(1.0, -1.0) * scale;
}

// Swamp murk at a water point: the camera's swamp factor (gWaterParams.x, eased by the renderer), faded out with
// distance so open water far away keeps its clear blue.
float SwampMurk(float3 wp)
{
    return gWaterParams.x * (1.0 - smoothstep(110.0, 220.0, length(wp.xz - gCameraPos.xz)));
}
// Swamp water is tannin-stained and silty: green-brown, the bed vanishes within a couple of blocks.
float3 WaterAbsorption(float murk) { return lerp(WATER_ABSORPTION, float3(2.0, 1.6, 2.8), murk); }

// Light entering the water body and scattered back toward the eye. points = point-light diffuse at the surface.
float3 WaterBodyColor(float sunVis, float skyF, float3 points, float murk)
{
    float3 lightIn = ShadowLightColor() * saturate(ShadowLightDir().y) * sunVis * 0.6 +
                     gAmbientColor.rgb * AmbientSkyFactor(skyF) + points * 0.8;
    return lerp(WATER_SCATTER, float3(0.056, 0.046, 0.014), murk) * lightIn + 0.0015;
}

// Waterfall impact foam intensity at a point (0 outside the map). impactY = the impact height range
// nearest to the point (x = lowest impact, y = the range clamped to the point's height, so a cascade's
// ledges between its lowest and highest impact all count as impact zones).
float ImpactFoam(float3 wp, out float2 impactY)
{
    float2 uv = (wp.xz - gFoamMap.xy) * gFoamMap.z;
    impactY = -1000.0;
    if (any(uv <= 0.0) || any(uv >= 1.0)) return 0.0;
    float3 m = gFoamMapTex.SampleLevel(gPointClamp, uv, 0).rgb;
    float intensity = gFoamMapTex.SampleLevel(gLinearClamp, uv, 0).r;
    float lo = m.g * 255.0, hi = max(m.b * 255.0, lo);
    impactY = float2(lo, clamp(wp.y, lo, hi));
    return intensity;
}

// Surface normal of a top face: wind swell + cross chop + flow-mapped detail (two phases half a cycle
// apart, cross-faded so the reset of each phase is never visible and the texture never stretches).
float3 SurfaceNormal(float3 wp, float3 dpx, float3 dpy, float2 flow, out float flowFoam)
{
    float t = gCameraPos.w;
    float2 xz = wp.xz;
    float2 gx = dpx.xz, gy = dpy.xz;
    float2 wind = gWind.xy;
    float2 s = 0.0;

    // broad swell drifting with the wind
    const float S1 = 23.0, H1 = 0.10;
    s += NoiseSlope(xz / S1 + wind * (t * 0.011), gx / S1, gy / S1) * (H1 / S1);

    // cross chop in a rotated frame (slopes rotated back with the transpose)
    const float2x2 rot = float2x2(0.8, -0.6, 0.6, 0.8);
    const float S2 = 7.5, H2 = 0.035;
    float2 s2 = NoiseSlope(mul(rot, xz) / S2 - wind.yx * (t * 0.027) + 0.37, mul(rot, gx) / S2, mul(rot, gy) / S2);
    s += mul(s2, rot) * (H2 / S2);

    // flow-mapped detail ripples
    const float S3 = 2.6, H3 = 0.012, CYCLE = 1.6;
    float speed = length(flow);
    float2 adv = flow * 0.9 + wind * 0.12; // blocks per second
    float ph0 = frac(t / CYCLE);
    float ph1 = frac(t / CYCLE + 0.5);
    float w0 = 1.0 - abs(2.0 * ph0 - 1.0);
    float4 n0 = gWaterNoise.SampleGrad(gLinearWrap, (xz - adv * (ph0 * CYCLE)) / S3, gx / S3, gy / S3);
    float4 n1 = gWaterNoise.SampleGrad(gLinearWrap, (xz - adv * (ph1 * CYCLE)) / S3 + 0.5, gx / S3, gy / S3);
    float4 n = n0 * w0 + n1 * (1.0 - w0);
    float detailH = H3 * (1.0 + 2.5 * saturate(speed));
    s += (n.rg * 2.0 - 1.0) * WATER_NOISE_SLOPE_RANGE * (detailH / S3);

    // raindrop rings where rain reaches the water, faded out with distance before they alias
    [branch] if (gWeather.x > 0.01)
    {
        float fade = saturate(1.0 - length(gCameraPos.xyz - wp) / 48.0);
        int2 texel;
        float open = 1.0;
        if (HeightMapTexel(xz, texel)) open = saturate((wp.y - OccluderHeight(texel)) * 3.0 + 1.0);
        [branch] if (fade * open > 0.0) s += RainRippleSlope(xz, t, gWeather.x) * (fade * open);
    }

    // fast water churns white in streaks stretched along its flow (same two-phase advection, in a
    // flow-aligned frame)
    flowFoam = 0.0;
    [branch] if (speed > 0.05)
    {
        float2 along = flow / speed;
        float2 across = float2(-along.y, along.x);
        const float2 FS = float2(0.9, 0.3); // (across, along) frequency
        float2 p0 = xz - adv * (ph0 * CYCLE);
        float2 p1 = xz - adv * (ph1 * CYCLE);
        float2 fgx = float2(dot(gx, across), dot(gx, along)) * FS;
        float2 fgy = float2(dot(gy, across), dot(gy, along)) * FS;
        float f0 = gWaterNoise.SampleGrad(gLinearWrap, float2(dot(p0, across), dot(p0, along)) * FS, fgx, fgy).a;
        float f1 = gWaterNoise.SampleGrad(gLinearWrap, float2(dot(p1, across), dot(p1, along)) * FS + 0.5, fgx, fgy).a;
        float f = f0 * w0 + f1 * (1.0 - w0);
        flowFoam = saturate(speed * 0.6 - 0.1) * smoothstep(0.55, 0.85, f) * 0.85;
    }
    return normalize(float3(-s.x, 1.0, -s.y));
}

// Ripples on vertical faces of non-falling water.
float3 SideNormal(float3 wp, float3 dpx, float3 dpy, float3 faceN)
{
    bool alongX = abs(faceN.x) > 0.5;
    float3 tangent = alongX ? float3(0.0, 0.0, 1.0) : float3(1.0, 0.0, 0.0);
    float h = alongX ? wp.z : wp.x;
    float2 gx = float2(alongX ? dpx.z : dpx.x, dpx.y) / 4.0;
    float2 gy = float2(alongX ? dpy.z : dpy.x, dpy.y) / 4.0;
    float2 s = NoiseSlope(float2(h, wp.y + gCameraPos.w * 0.4) / 4.0, gx, gy) * (0.03 / 4.0);
    return normalize(faceN - tangent * s.x - float3(0.0, 1.0, 0.0) * s.y);
}

// Screen-space reflections: world-space ray march with growing steps against the pre-water depth,
// then a binary refinement. mask = confidence (0 = use the fallback).
float3 TraceSSR(float3 origin, float3 dir, out float mask)
{
    mask = 0.0;
    float stepLen = 0.35;
    float3 p = origin + dir * 0.05;
    float3 prev = p;
    [loop] for (int i = 0; i < 28; ++i)
    {
        prev = p;
        p += dir * stepLen;
        stepLen *= 1.2;
        float4 c = mul(float4(p, 1.0), gViewProj);
        if (c.w <= gTimeParams.z) break;
        float2 uv = c.xy / c.w * float2(0.5, -0.5) + 0.5;
        if (any(uv < 0.0) || any(uv > 1.0)) break;
        float sceneZ = LinearDepth(SceneDepthRaw(uv));
        float diff = c.w - sceneZ;
        if (diff > 0.0)
        {
            if (diff > stepLen * 2.0 + 0.75) continue; // passed behind a thin object
            float3 a = prev, b = p;
            [unroll] for (int k = 0; k < 5; ++k)
            {
                float3 m = (a + b) * 0.5;
                float4 cm = mul(float4(m, 1.0), gViewProj);
                float2 uvm = cm.xy / cm.w * float2(0.5, -0.5) + 0.5;
                if (cm.w > LinearDepth(SceneDepthRaw(uvm))) b = m;
                else a = m;
            }
            float4 cb = mul(float4(b, 1.0), gViewProj);
            float2 hitUV = cb.xy / cb.w * float2(0.5, -0.5) + 0.5;
            float2 edge = smoothstep(0.0, 0.08, hitUV) * smoothstep(0.0, 0.08, 1.0 - hitUV);
            mask = edge.x * edge.y * (1.0 - smoothstep(20.0, 28.0, (float)i));
            return SampleScene(hitUV);
        }
    }
    return 0.0;
}

// ---------------------------------------------------------------------------------------------
// Shading paths
// ---------------------------------------------------------------------------------------------
struct WaterPixel
{
    float3 wp;
    float3 V;
    float3 faceN;
    float2 suv;
    float viewZ;
    float dist;
    float2 flow;
    float3 dpx, dpy;
    float sky;
    float sunVis;
};

float3 ShadeSurface(WaterPixel px)
{
    float t = gCameraPos.w;
    float skyF = px.sky * px.sky;
    bool top = px.faceN.y > 0.5;
    float3 Ls = ShadowLightDir();
    float3 lightCol = ShadowLightColor();
    float3 points = gLightCount.x > 0u ? PointLightDiffuse(px.wp, px.faceN, 0.3) : 0.0;

    float flowFoam = 0.0;
    float3 N = top ? SurfaceNormal(px.wp, px.dpx, px.dpy, px.flow, flowFoam) : SideNormal(px.wp, px.dpx, px.dpy, px.faceN);
    N = normalize(lerp(N, px.faceN, saturate(px.dist / 160.0) * 0.7)); // calm the far field

    // ---- Refraction with absorption along the path through the water ----
    float rawD = SceneDepthRaw(px.suv);
    float rayScale = px.dist / max(px.viewZ, 1e-3); // view-z difference -> distance along the ray
    float thick = max(LinearDepth(rawD) - px.viewZ, 0.0) * rayScale;
    float vertDepth = thick * saturate(dot(px.V, px.faceN)); // approximate depth below the surface

    // fast shallow flow has strong ripple normals over a nearby bed: keep its refraction shift small or
    // the bed smears into long streaks
    float flowSpeed = length(px.flow);
    float2 ruv = px.suv + ScreenOffset(N - px.faceN, 0.5 * saturate(thick * 0.35) / max(1.0, px.viewZ * 0.08) /
                                                     (1.0 + 3.0 * saturate(flowSpeed)));
    float rD = SceneDepthRaw(ruv);
    if (LinearDepth(rD) < px.viewZ) // the shifted sample is in front of the water: don't leak it
    {
        ruv = px.suv;
        rD = rawD;
    }
    float rThick = max(LinearDepth(rD) - px.viewZ, 0.0) * rayScale;
    float murk = SwampMurk(px.wp);
    float3 trans = exp(-WaterAbsorption(murk) * rThick);
    float3 refr = SampleScene(ruv) * trans + WaterBodyColor(px.sunVis, skyF, points, murk) * (1.0 - trans);

    // lit white water (foam, and the bubbles that make fast water milky)
    float3 foamLit = 0.9 * (lightCol * saturate(dot(px.faceN, Ls) * 0.7 + 0.3) * px.sunVis +
                            gAmbientColor.rgb * AmbientSkyFactor(skyF) + points + 0.01);
    // fast flow is full of bubbles: a milky turquoise body instead of a clear view of the bed
    float aerated = top ? saturate(flowSpeed * 0.8 - 0.1) * 0.5 : 0.0;
    refr = lerp(refr, foamLit * float3(0.55, 0.8, 0.82) * 0.7, aerated);

    // ---- Reflection: SSR, falling back to the sky (dimmed where the sky is occluded) ----
    float3 Nr = normalize(lerp(px.faceN, N, 0.6));
    float3 R = reflect(-px.V, Nr);
    if (top) R = normalize(float3(R.x, max(R.y, 0.015), R.z));
    float3 refl = GetSkyColor(R) * lerp(0.04, 1.0, skyF);
    [branch] if (top && px.dist < 240.0)
    {
        float mask;
        float3 ssr = TraceSSR(px.wp, R, mask);
        refl = lerp(refl, ssr, mask);
    }

    float F = FresnelSchlick(saturate(dot(N, px.V)), 0.02);
    float3 color = lerp(refr, refl, F);

    // ---- Sun glint ----
    float3 H = normalize(px.V + Ls);
    float ldh = saturate(dot(Ls, H));
    float spec = D_GGX(saturate(dot(N, H)), 0.03) * FresnelSchlick(ldh, 0.02) * saturate(dot(N, Ls)) /
                 max(4.0 * ldh * ldh, 0.05);
    color += lightCol * min(spec, 60.0) * px.sunVis;
    // lantern / firefly reflections dancing on the ripples
    [branch] if (gLightCount.x > 0u) color += PointLightSpecular(px.wp, N, px.V, 0.03);

    // ---- Foam: shoreline, waterfall impact zones, fast flow ----
    float2 fgx = px.dpx.xz, fgy = px.dpy.xz;
    float foamA = gWaterNoise.SampleGrad(gLinearWrap, px.wp.xz * 0.31 + float2(t * 0.013, -t * 0.009), fgx * 0.31, fgy * 0.31).a;
    float foamB = gWaterNoise.SampleGrad(gLinearWrap, px.wp.xz * 0.57 + float2(-t * 0.05, t * 0.037), fgx * 0.57, fgy * 0.57).a;

    float shore = top ? 1.0 - smoothstep(0.0, 0.8, vertDepth) : 0.0;
    float waves = 0.5 + 0.5 * sin(vertDepth * 11.0 - t * 2.2 + foamA * 6.0); // bands lapping at the shore
    float shoreFoam = saturate((shore * 1.25 - (1.0 - foamA)) * 3.0) * lerp(0.55, 1.0, waves);

    float2 impactY;
    float impact = ImpactFoam(px.wp, impactY) * saturate(1.0 - abs(px.wp.y - impactY.y) / 2.5);
    float churn = 0.5 + 0.5 * sin(t * 7.0 + foamB * 9.0);
    float impactFoam = saturate((impact * 1.5 - (1.0 - foamB)) * 2.5) * lerp(0.7, 1.0, churn) + impact * 0.3;

    float foam = saturate(shoreFoam + impactFoam + flowFoam);
    return lerp(color, foamLit, foam);
}

// Side faces of a falling column: a curtain of fast streaming white water with darker translucent streaks.
float3 ShadeFalling(WaterPixel px, float3 N)
{
    float t = gCameraPos.w;
    float skyF = px.sky * px.sky;
    float3 Ls = ShadowLightDir();
    float3 lightCol = ShadowLightColor();
    float3 points = gLightCount.x > 0u ? PointLightDiffuse(px.wp, N, 0.5) : 0.0;

    bool alongX = abs(N.x) > 0.5;
    float3 tangent = alongX ? float3(0.0, 0.0, 1.0) : float3(1.0, 0.0, 0.0);
    float h = alongX ? px.wp.z : px.wp.x;
    float hx = alongX ? px.dpx.z : px.dpx.x;
    float hy = alongX ? px.dpy.z : px.dpy.x;
    float fallSpeed = 6.0 + 3.0 * min(abs(px.flow.y), 2.0);
    // the dream realm's falls stream upward off the island rims
    if (CurrentDimension() == DIM_DREAM) fallSpeed = -fallSpeed;

    // long vertical streaks: noise stretched ~10x vertically, two layers falling at different speeds
    const float2 SA = float2(0.45, 0.035), SB = float2(0.95, 0.08), SC = float2(2.1, 0.22);
    float4 a = gWaterNoise.SampleGrad(gLinearWrap, float2(h, px.wp.y + t * fallSpeed) * SA,
                                      float2(hx, px.dpx.y) * SA, float2(hy, px.dpy.y) * SA);
    float4 b = gWaterNoise.SampleGrad(gLinearWrap, float2(h, px.wp.y + t * fallSpeed * 1.35) * SB + 0.31,
                                      float2(hx, px.dpx.y) * SB, float2(hy, px.dpy.y) * SB);
    float4 c = gWaterNoise.SampleGrad(gLinearWrap, float2(h, px.wp.y + t * fallSpeed * 1.7) * SC + 0.67,
                                      float2(hx, px.dpx.y) * SC, float2(hy, px.dpy.y) * SC);
    float streak = a.b * 0.6 + b.a * 0.45 + c.a * 0.25;
    float foam = 0.18 + 0.82 * smoothstep(0.45, 0.95, streak);

    // the curtain breaks up into solid white water just above the impact
    float2 impactY;
    float impact = ImpactFoam(px.wp, impactY);
    foam = saturate(foam + impact * saturate(1.0 - (px.wp.y - impactY.x) / 3.0) * 0.8);

    float3 sN = normalize(N + tangent * ((a.r - 0.5) * 0.6 + (c.r - 0.5) * 0.4) + float3(0.0, 1.0, 0.0) * (b.g - 0.5) * 0.3);

    // translucent water body: distorted view of whatever is behind the curtain
    float2 ruv = px.suv + ScreenOffset(sN - N, 0.04);
    if (LinearDepth(SceneDepthRaw(ruv)) < px.viewZ) ruv = px.suv;
    float murk = SwampMurk(px.wp);
    float3 trans = exp(-WaterAbsorption(murk) * 1.5);
    float3 water = SampleScene(ruv) * trans + WaterBodyColor(px.sunVis, skyF, points, murk) * (1.0 - trans);
    float F = FresnelSchlick(saturate(dot(sN, px.V)), 0.02);
    water = lerp(water, GetSkyColor(reflect(-px.V, sN)) * lerp(0.04, 1.0, skyF), F);

    // aerated white water scatters light through itself: wrapped diffuse
    float wrap = saturate(dot(sN, Ls) * 0.5 + 0.5);
    float3 foamLit = 0.92 * (lightCol * wrap * px.sunVis + gAmbientColor.rgb * AmbientSkyFactor(skyF) * 1.15 + points + 0.01);
    float3 color = lerp(water, foamLit, foam);

    float3 H = normalize(px.V + Ls);
    color += lightCol * px.sunVis * min(D_GGX(saturate(dot(sN, H)), 0.06) * 0.02, 4.0) * saturate(dot(sN, Ls)) * (1.0 - 0.5 * foam);
    return color;
}

// Seen from below (camera underwater or the back of a water face): Snell's window. Inside the critical
// angle the world above shows through (refracted, Fresnel-weighted); outside it is totally reflected.
float3 ShadeFromBelow(WaterPixel px)
{
    float skyF = px.sky * px.sky;
    float dummy;
    float3 Nup = px.faceN.y > 0.5 ? SurfaceNormal(px.wp, px.dpx, px.dpy, px.flow, dummy) : px.faceN;
    float3 N = -Nup; // faces the viewer
    float cosI = saturate(dot(px.V, N));
    const float ETA = 1.33;
    float sinT2 = ETA * ETA * (1.0 - cosI * cosI);
    float3 body = WaterBodyColor(px.sunVis, skyF, gLightCount.x > 0u ? PointLightDiffuse(px.wp, -px.faceN, 0.5) : 0.0,
                                 SwampMurk(px.wp));
    if (sinT2 >= 1.0) return body; // total internal reflection

    float cosT = sqrt(1.0 - sinT2);
    float F = FresnelSchlick(cosT, 0.02); // -> 1 at the critical angle, so the window edge is seamless
    float2 ruv = px.suv + ScreenOffset(Nup - px.faceN, 0.08);
    float3 above = SampleScene(ruv);
    return lerp(above, body, F);
}

float4 PSMain(VSOut i, bool frontFace : SV_IsFrontFace) : SV_Target
{
    WaterPixel px;
    px.wp = i.worldPos;
    float3 toEye = gCameraPos.xyz - px.wp;
    px.dist = length(toEye);
    px.V = toEye / max(px.dist, 1e-4);
    px.faceN = FACE_NORMALS[min(i.face, 5u)];
    px.suv = i.pos.xy * gScreenSize.zw;
    px.viewZ = i.light.y;
    px.flow = i.flow;
    px.dpx = ddx(i.worldPos);
    px.dpy = ddy(i.worldPos);
    px.sky = i.light.x;

    float3 facing = frontFace ? px.faceN : -px.faceN;
    px.sunVis = ShadowFactor(px.wp, facing, px.viewZ) * smoothstep(0.0, 0.2, px.sky) * CloudShadow(px.wp);

    bool falling = (i.flags & VFLAG_FALLING) != 0 && abs(px.faceN.y) < 0.5;
    // side faces of still water on a cascade's ledges (inside the impact zone) spill over like the
    // falling columns around them instead of showing flat foam
    [branch] if (!falling && abs(px.faceN.y) < 0.5)
    {
        float2 impactY;
        float impact = ImpactFoam(px.wp, impactY);
        falling = impact > 0.25 && px.wp.y > impactY.x - 0.5 && px.wp.y < impactY.y + 1.5;
    }
    float3 color;
    [branch] if (falling) color = ShadeFalling(px, facing);
    else if (frontFace) color = ShadeSurface(px);
    else color = ShadeFromBelow(px);

    return float4(ApplyFog(color, px.wp), 1.0);
}
