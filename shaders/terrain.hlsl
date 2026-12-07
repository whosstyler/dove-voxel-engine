// Opaque and cutout terrain. Entry points: VSMain, PSMain (compiled twice: with CUTOUT defined for the
// alpha-tested pass of leaves, glass and plants).
#include "chunk_common.hlsli"
#include "lighting.hlsli"

Texture2DArray gBlockTextures : register(t0);

// Texture layers with special shading (values injected by the Renderer from TextureId).
#ifndef TEX_GLOWSTONE
#define TEX_GLOWSTONE 31
#endif
#ifndef TEX_ICE
#define TEX_ICE 12
#endif
#ifndef TEX_TALL_GRASS
#define TEX_TALL_GRASS 19
#endif
#ifndef TEX_FLOWER_RED
#define TEX_FLOWER_RED 20
#endif
#ifndef TEX_FLOWER_YELLOW
#define TEX_FLOWER_YELLOW 21
#endif

struct VSOut
{
    float4 pos : SV_Position;
    float3 worldPos : WORLDPOS;
    float3 uvLayer : TEXCOORD0;
    float4 light : TEXCOORD1; // x sky light, y block light, z ambient occlusion, w view depth
    nointerpolation uint face : FACEIDX;
    nointerpolation uint flags : FLAGS;
};

VSOut VSMain(ChunkVSIn v)
{
    VSOut o;
    uint flags = VtxFlags(v.data);
    float3 p = v.pos + WindOffset(v.pos, flags);
    o.pos = mul(float4(p, 1.0), gViewProj);
    o.worldPos = p;
    o.uvLayer = float3(v.uv, (float)VtxTexLayer(v.data));
    o.light = float4(VtxSkyLight(v.data), VtxBlockLight(v.data), VtxAO(v.data), mul(float4(p, 1.0), gView).z);
    o.face = VtxFace(v.data);
    o.flags = flags;
    return o;
}

bool IsPlantLayer(uint layer)
{
    return layer == TEX_TALL_GRASS || layer == TEX_FLOWER_RED || layer == TEX_FLOWER_YELLOW;
}

float4 PSMain(VSOut i, bool frontFace : SV_IsFrontFace) : SV_Target
{
    float4 tex = gBlockTextures.Sample(gPointWrap, i.uvLayer);
#ifdef CUTOUT
    clip(tex.a - 0.5);
#endif
    uint layer = (uint)(i.uvLayer.z + 0.5);
    float3 albedo = tex.rgb;

    bool plant = IsPlantLayer(layer);
    bool foliage = plant || (i.flags & VFLAG_WAVING_LEAVES) != 0;
    float3 N = FACE_NORMALS[min(i.face, 5u)];
    if (plant) N = float3(0.0, 1.0, 0.0); // cross quads are lit like the ground they grow on
    else if (!frontFace) N = -N;          // two-sided cutout faces

    float sky = i.light.x;
    float blockLight = i.light.y;
    float ao = i.light.z;
    float viewDepth = i.light.w;
    float3 wp = i.worldPos;
    float3 toEye = gCameraPos.xyz - wp;
    float dist = length(toEye);
    float3 V = toEye / max(dist, 1e-4);
    float waterLevel = gWind.w;
    float skyF = sky * sky;

    // Wet band along the shoreline: darker albedo + glossy highlight.
    float h = wp.y - waterLevel;
    float wet = (h > -0.05) ? saturate(1.0 - h / 0.4) * smoothstep(0.6, 0.9, sky) : 0.0;
    albedo *= lerp(1.0, 0.62, wet);

    // ---- Sun / moon ----
    float sunVis = ShadowFactor(wp, N, viewDepth);
    float shadowFar = gCascadeSplits.w;
    float beyond = saturate((viewDepth - shadowFar * 0.9) / (shadowFar * 0.1));
    sunVis = lerp(sunVis, smoothstep(0.6, 0.95, sky), beyond); // past the cascades: estimate from sky light
    sunVis *= smoothstep(0.0, 0.2, sky);                         // no sun deep underground

    float3 L = gSunDir.xyz;
    float3 Lm = gMoonDir.xyz;
    float ndl = dot(N, L);
    float ndlm = dot(N, Lm);
    float diffSun = foliage ? saturate(ndl * 0.6 + 0.4) : saturate(ndl); // wrap = light through leaves
    float diffMoon = foliage ? saturate(ndlm * 0.6 + 0.4) : saturate(ndlm);
    float3 direct = (gSunColor.rgb * diffSun + MoonColor() * diffMoon) * sunVis;

    // ---- Under the water surface: absorbed, caustic sunlight ----
    float ambientScale = 1.0;
    float depthBelow = waterLevel - wp.y;
    [branch] if (depthBelow > 0.0)
    {
        float pathDown = depthBelow / max(ShadowLightDir().y, 0.25);
        float caustic = Caustics(wp, dist);
        direct *= exp(-WATER_ABSORPTION * pathDown) * lerp(1.0, caustic, exp(-depthBelow * 0.05));
        ambientScale = exp(-WATER_ABSORPTION.g * depthBelow * 0.7);
    }

    // ---- Sky ambient (hemispheric) + warm ground bounce ----
    float aoF = lerp(0.28, 1.0, ao);
    float up = N.y * 0.5 + 0.5;
    float hemi = lerp(0.62, 1.0, up);
    float3 bounce = gSunColor.rgb * saturate(gSunDir.y) * 0.07 * float3(0.95, 0.82, 0.62) * (1.0 - up);
    float3 ambient = (gAmbientColor.rgb * hemi + bounce) * skyF * aoF * ambientScale;
    ambient += float3(0.010, 0.011, 0.014) * aoF; // caves are never pitch black

    // ---- Block light (torch-ish) ----
    float3 torch = TORCH_COLOR * (pow(blockLight, 2.2) * 2.4) * lerp(0.55, 1.0, ao);

    float3 color = albedo * (direct + ambient + torch);
    if (layer == TEX_GLOWSTONE) color += albedo * 4.0;

    // ---- Specular for ice and wet ground ----
    float specAmount = (layer == TEX_ICE) ? 1.0 : wet;
    [branch] if (specAmount > 0.01)
    {
        float rough = (layer == TEX_ICE) ? 0.12 : 0.2;
        float3 H = normalize(V + L);
        float ndh = saturate(dot(N, H));
        float ldh = saturate(dot(L, H));
        float3 spec = gSunColor.rgb * (D_GGX(ndh, rough * rough) * FresnelSchlick(ldh, 0.02) * saturate(ndl) /
                                       max(4.0 * ldh * ldh, 0.1)) * sunVis;
        float3 env = GetSkyColor(reflect(-V, N)) * FresnelSchlick(saturate(dot(N, V)), 0.02) * skyF;
        color += min(spec, 40.0) * specAmount + env * specAmount;
    }

    color = ApplyFog(color, wp);
    return float4(color, 1.0);
}
