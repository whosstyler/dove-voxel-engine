// RenderBoxes (src/render/RenderBox.h): creatures, NPCs, props, dropped and held items, drawn instanced by
// src/render/BoxRenderer.cpp. No vertex buffers: the unit cube comes from SV_VertexID (36 vertices, 6 faces)
// and each instance is a 64-byte record in a structured buffer (VS t8); gBoxBase.x = the draw's first record.
// Lit like the terrain: sun / moon with cascaded shadows and cloud shadows, hemispheric sky ambient (sky
// visibility from the top-down occluder map), contact darkening near the ground, point lights, wetness,
// water absorption below a water surface, fog. Variants (macros):
//   (none)          VSMain / PSMain      opaque pass, after the terrain (so water refracts / reflects them)
//   BOX_TRANSLUCENT VSMain / PSMain      after water, back to front, premultiplied; manual depth test against
//                                        the pre-water depth (t2), tinted when behind a water surface (t3)
//   BOX_VIEW        VSMain / PSMain      view-space boxes (held items), drawn last into a tiny depth range;
//                                        lit with the shadow / sky visibility at the camera
//   VSShadow                             depth only into cascade gPassInfo.x
#include "weather.hlsli"

Texture2DArray gBlockTextures : register(t0);
#ifdef BOX_TRANSLUCENT
Texture2D<float> gDepthNoWater : register(t2); // scene depth before water (opaque boxes included)
Texture2D<float> gDepthWater : register(t3);   // scene depth with the nearest water surface
#endif

// Mirrors BoxInstance in src/render/BoxRenderer.cpp.
struct BoxInstance
{
    float4 r0, r1, r2;  // rows of the 3x4 transform (world, or view space for BOX_VIEW)
    uint color;         // sRGB RGBA8, R in the low byte
    uint packed;        // texLayer (16) | flags << 16 | emissive << 24
    float flash;        // 0..1 white hit flash
    float density;      // pixel-noise cells per world unit
};
StructuredBuffer<BoxInstance> gBoxes : register(t8);
cbuffer BoxPassCB : register(b4)
{
    uint4 gBoxBase; // x = index of the draw's first instance
};

#define BOXF_EMISSIVE 1u
#define BOXF_NO_SHADOW 2u
#define BOXF_VIEW_SPACE 4u
#define BOXF_UNLIT 8u
#define BOXF_WAVING 16u
#define BOXF_OUTLINE 32u
#define BOX_NO_TEXTURE 0xFFFFu

struct BoxOut
{
    float4 pos : SV_Position;
    float3 wp : TEXCOORD0;
    float3 N : TEXCOORD1;
    float4 color : COLOR0;         // linear rgb, alpha
    float3 uvLayer : TEXCOORD2;    // face uv, texture layer (-1 = none)
    float3 cellY : TEXCOORD3;      // xy = pixel-noise cell coords on the face, z = local height 0..1
    float2 flashDepth : TEXCOORD4; // x flash, y view-space depth
    nointerpolation uint info : TEXCOORD5; // flags | emissive << 8 | face << 16 | colour hash << 19
};

float3 SrgbToLinear(float3 c) { return c * (c * (c * 0.305306011 + 0.682171111) + 0.012522878); }

float4 UnpackColor(uint c)
{
    float4 v = float4(c & 255u, (c >> 8) & 255u, (c >> 16) & 255u, c >> 24) * (1.0 / 255.0);
    return float4(SrgbToLinear(v.rgb), v.a);
}

float3 TransformPoint(BoxInstance b, float3 l) { float4 p = float4(l, 1.0); return float3(dot(b.r0, p), dot(b.r1, p), dot(b.r2, p)); }

// Unit cube vertex vid (0..35) of instance b: local position, face, face uv (0..1).
void CubeVertex(uint vid, BoxInstance b, out float3 local, out uint face, out float2 uv, out float3 nLocal)
{
    face = vid / 6u;
    uint k = vid % 6u;
    // two triangles (0,0)(1,0)(0,1) / (0,1)(1,0)(1,1) in (T, B); cross(T, B) = -N, so these run
    // counter-clockwise from outside. Swapping to (B, T) order makes them clockwise = D3D front faces (the same
    // convention as the chunk mesher: cross(edge1, edge2) = +N).
    float2 c = float2(k == 1u || k == 4u || k == 5u ? 1.0 : 0.0, k == 2u || k == 3u || k == 5u ? 1.0 : 0.0);
    // a mirroring transform flips the winding: then keep the (T, B) order
    float3 c0 = float3(b.r0.x, b.r1.x, b.r2.x), c1 = float3(b.r0.y, b.r1.y, b.r2.y), c2 = float3(b.r0.z, b.r1.z, b.r2.z);
    if (dot(cross(c0, c1), c2) >= 0.0) c = c.yx;
    uint axis = face >> 1;
    float s = (face & 1u) ? -1.0 : 1.0;
    float3 e[3] = {float3(1, 0, 0), float3(0, 1, 0), float3(0, 0, 1)};
    float3 n = e[axis] * s;
    float3 ej = e[(axis + 1u) % 3u], ek = e[(axis + 2u) % 3u];
    float3 T = s > 0.0 ? ek : ej;
    float3 B = s > 0.0 ? ej : ek;
    local = n * 0.5 + T * (c.x - 0.5) + B * (c.y - 0.5);
    nLocal = n;
    // texture uv: top / bottom use x,z; sides run along the face with the texture's top at the top
    if (axis == 1u) uv = local.xz + 0.5;
    else uv = float2((axis == 0u ? local.z * s : -local.x * s) + 0.5, 0.5 - local.y);
}

BoxOut BuildVertex(uint vid, uint iid)
{
    BoxInstance b = gBoxes[gBoxBase.x + iid];
    float3 local, nLocal;
    uint face;
    float2 uv;
    CubeVertex(vid, b, local, face, uv, nLocal);
    uint flags = (b.packed >> 16) & 255u;

    float3 c0 = float3(b.r0.x, b.r1.x, b.r2.x), c1 = float3(b.r0.y, b.r1.y, b.r2.y), c2 = float3(b.r0.z, b.r1.z, b.r2.z);
    float det = dot(cross(c0, c1), c2);
    // inverse-transpose of an axis normal: the cross product of the other two columns
    uint axis = face >> 1;
    float3 nW = axis == 0u ? cross(c1, c2) : (axis == 1u ? cross(c2, c0) : cross(c0, c1));
    nW = normalize(nW * (nLocal.x + nLocal.y + nLocal.z) * (det < 0.0 ? -1.0 : 1.0) + 1e-7);

    float3 p = TransformPoint(b, local);
    BoxOut o;
#ifdef BOX_VIEW
    o.pos = mul(float4(p, 1.0), gProj);
    o.wp = mul(float4(p, 1.0), gInvView).xyz;
    o.N = normalize(mul(nW, (float3x3)gInvView));
    o.flashDepth.y = p.z;
#else
    if (flags & BOXF_WAVING) p += WindOffset(p, VFLAG_WAVING_PLANT) * (local.y + 0.5);
    o.pos = mul(float4(p, 1.0), gViewProj);
    o.wp = p;
    o.N = nW;
    o.flashDepth.y = mul(float4(p, 1.0), gView).z;
#endif
    o.color = UnpackColor(b.color);
    uint layer = b.packed & 0xFFFFu;
    o.uvLayer = float3(uv, layer == BOX_NO_TEXTURE ? -1.0 : (float)layer);
    // pixel noise cells in world units along the face (the face's tangent axes scaled by the box size)
    float3 cs = float3(length(c0), length(c1), length(c2));
    float2 faceSize = axis == 0u ? cs.zy : (axis == 1u ? cs.xz : cs.xy);
    o.cellY = float3(uv * faceSize * b.density, local.y + 0.5);
    o.flashDepth.x = b.flash;
    uint hashC = (b.color * 2654435761u) >> 19;
    o.info = flags | (((b.packed >> 24) & 255u) << 8) | (face << 16) | (hashC << 19);
    return o;
}

BoxOut VSMain(uint vid : SV_VertexID, uint iid : SV_InstanceID)
{
    return BuildVertex(vid, iid);
}

float4 VSShadow(uint vid : SV_VertexID, uint iid : SV_InstanceID) : SV_Position
{
    BoxInstance b = gBoxes[gBoxBase.x + iid];
    float3 local, nLocal;
    uint face;
    float2 uv;
    CubeVertex(vid, b, local, face, uv, nLocal);
    float3 p = TransformPoint(b, local);
    if ((b.packed >> 16) & BOXF_WAVING) p += WindOffset(p, VFLAG_WAVING_PLANT) * (local.y + 0.5);
    return mul(float4(p, 1.0), gShadowViewProj[gPassInfo.x]);
}

float BoxHash(float3 p) { return frac(sin(dot(p, float3(12.9898, 78.233, 37.719))) * 43758.5453); }

float4 PSMain(BoxOut i) : SV_Target
{
    uint flags = i.info & 255u;
    float emissive = float((i.info >> 8) & 255u) / 255.0;
    uint face = (i.info >> 16) & 7u;
    float t = gCameraPos.w;

#ifdef BOX_TRANSLUCENT
    // manual depth test: hidden behind opaque geometry -> gone; behind a water surface -> seen through it
    int3 pix = int3(i.pos.xy, 0);
    float sceneD = gDepthNoWater.Load(pix);
    if (i.pos.z > sceneD) discard;
    float waterD = gDepthWater.Load(pix);
#endif

    float3 albedo = i.color.rgb;
    float layerF = i.uvLayer.z;
    if (layerF >= 0.0) albedo *= gBlockTextures.Sample(gPointWrap, float3(i.uvLayer.xy, layerF)).rgb;
    // pixel-art grain: a stable value per cell of the face (cells sized by pixelDensity)
    [branch] if (dot(i.cellY.xy, i.cellY.xy) > 0.0)
    {
        float n = BoxHash(float3(floor(i.cellY.xy), face * 17.0 + float(i.info >> 19) * 0.013));
        albedo *= 1.0 + (n - 0.5) * 0.14;
    }

    float3 wp = i.wp;
    float3 toEye = gCameraPos.xyz - wp;
    float dist = length(toEye);
    float3 V = toEye / max(dist, 1e-4);
    float3 N = normalize(i.N);
    float3 color;

    [branch] if (flags & BOXF_UNLIT)
    {
        color = albedo;
    }
    else
    {
#ifdef BOX_VIEW
        float3 probeP = gCameraPos.xyz; // held items share the camera's light
        float viewDepth = 0.2;
#else
        float3 probeP = wp;
        float viewDepth = i.flashDepth.y;
#endif
        // ---- Sky visibility (top-down occluder map) and contact darkening near the ground ----
        float skyVis = 1.0, contact = 1.0;
        float waterLevel = NO_SURFACE;
        int2 texel;
        if (HeightMapTexel(probeP.xz, texel))
        {
            float occ = OccluderHeight(texel);
            waterLevel = WaterHeight(texel);
            float above = probeP.y - occ;
            skyVis = above > -0.05 ? 1.0 : exp(above * 0.25); // under a roof / canopy: less sky
#ifndef BOX_VIEW
            if (above > -0.05) contact = lerp(0.55, 1.0, smoothstep(0.0, 0.9, above)); // near the ground
            if (occ > wp.y + 0.3 && occ < waterLevel) waterLevel = NO_SURFACE;      // under a lake bed
#endif
        }
        if (gDimAmbient.w > 0.5) skyVis = min(skyVis, 0.5);
        // a little darker toward the bottom of each box (cheap ambient occlusion)
        float ao = contact * lerp(0.82, 1.0, saturate(i.cellY.z + N.y * 0.3));

        // ---- Sun / moon ----
        float sunVis = ShadowFactor(probeP, N, viewDepth);
        float shadowFar = gCascadeSplits.w;
        float beyond = saturate((viewDepth - shadowFar * 0.9) / (shadowFar * 0.1));
        sunVis = lerp(sunVis, smoothstep(0.6, 0.95, skyVis), beyond);
        sunVis *= smoothstep(0.0, 0.2, skyVis) * CloudShadow(probeP);
        float3 L = gSunDir.xyz, Lm = gMoonDir.xyz;
        float3 direct = (gSunColor.rgb * saturate(dot(N, L)) + MoonColor() * saturate(dot(N, Lm))) * sunVis;

        // ---- Under water: absorbed sunlight and caustics ----
        float depthBelow = waterLevel - wp.y;
        float ambientScale = 1.0;
        [branch] if (depthBelow > 0.0)
        {
            float pathDown = depthBelow / max(ShadowLightDir().y, 0.25);
            direct *= exp(-WATER_ABSORPTION * pathDown) * lerp(1.0, Caustics(wp, dist, waterLevel), exp(-depthBelow * 0.05));
            ambientScale = exp(-WATER_ABSORPTION.g * depthBelow * 0.7);
        }

        // ---- Sky ambient + ground bounce, point lights ----
        float up = N.y * 0.5 + 0.5;
        float3 bounce = gSunColor.rgb * saturate(gSunDir.y) * 0.07 * float3(0.95, 0.82, 0.62) * (1.0 - up);
        float3 ambient = (gAmbientColor.rgb * lerp(0.62, 1.0, up) + bounce) * AmbientSkyFactor(skyVis) * ambientScale;
        ambient += float3(0.016, 0.017, 0.021); // never pitch black in a cave
#ifdef BOX_VIEW
        ambient = max(ambient, float3(0.07, 0.065, 0.06)); // the held item stays readable at night
#endif
        float3 points = gLightCount.x > 0u ? PointLightDiffuse(wp + N * 0.02, N, 0.15) : 0.0;

        // ---- Rain: darker, glossier where the sky reaches ----
        float wet = depthBelow > 0.0 ? 0.0 : gWeather.y * smoothstep(0.6, 0.95, skyVis) * (1.0 - gEnv2.x);
        albedo *= lerp(1.0, 0.7, wet);

        color = albedo * (direct + (ambient + points) * ao);

        // soft sheen, stronger when wet
        float rough = lerp(0.55, 0.22, wet);
        float3 H = normalize(V + L);
        float ldh = saturate(dot(L, H));
        float spec = D_GGX(saturate(dot(N, H)), rough * rough) * FresnelSchlick(ldh, 0.03) * saturate(dot(N, L)) /
                     max(4.0 * ldh * ldh, 0.1);
        color += gSunColor.rgb * min(spec, 20.0) * sunVis * lerp(0.25, 1.0, wet);
        [branch] if (gLightCount.x > 0u) color += PointLightSpecular(wp, N, V, rough * rough) * lerp(0.2, 1.0, wet);
    }

    // ---- Self-lit parts (feed the bloom) ----
    if (flags & BOXF_EMISSIVE) color += i.color.rgb * (4.0 * emissive);
    if (layerF >= 0.0 && IsEmissiveLayer((uint)layerF)) color += albedo * 4.0;

    // ---- Interaction highlight: a soft warm rim that breathes ----
    [branch] if (flags & BOXF_OUTLINE)
    {
        float rim = pow(1.0 - saturate(dot(N, V)), 2.5);
        color = color * 1.08 + float3(1.0, 0.9, 0.68) * (rim * (0.9 + 0.35 * sin(t * 4.0)) + 0.03);
    }

    // ---- Hit flash ----
    color = lerp(color, float3(2.2, 2.2, 2.2), saturate(i.flashDepth.x) * 0.85);

#ifndef BOX_VIEW
    color = ApplyFog(color, wp);
#endif

#ifdef BOX_TRANSLUCENT
    float a = i.color.a;
    [branch] if (i.pos.z > waterD + 1e-6)
    {
        // seen through a water surface: absorbed along the path below it, toward the water's own colour
        float rayScale = dist / max(i.flashDepth.y, 1e-3);
        float thick = max(LinearDepth(i.pos.z) - LinearDepth(waterD), 0.0) * rayScale;
        float3 tr = exp(-WATER_ABSORPTION * thick);
        color = color * tr + WATER_SCATTER * gAmbientColor.rgb * (1.0 - tr);
        a *= lerp(0.6, 1.0, tr.g);
    }
    return float4(color * a, a);
#else
    return float4(color, 1.0);
#endif
}
