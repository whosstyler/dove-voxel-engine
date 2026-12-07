// Opaque and cutout terrain. Entry points: VSMain, PSMain (compiled twice: with CUTOUT defined for the
// alpha-tested pass of leaves, glass and plants).
// Sun / moon light with cascaded and cloud shadows, hemispheric sky ambient, torch light. Foliage (VBIT_FOLIAGE)
// gets a large-scale colour drift, leaves and plants wrapped diffuse, back-lit translucency and a soft sheen.
// Weather (gWeather.y wetness) darkens and glosses whatever rain can reach (top-down occluder height map,
// weather.hlsli): sky reflections, puddles with raindrop rings on flat ground, beads on leaves. Caustics and
// wet shorelines follow the water height map, so lakes and rivers above sea level get them too.
#include "weather.hlsli"

Texture2DArray gBlockTextures : register(t0);

// Seasons (gEnv.y) recolour the green of foliage: fresh spring with blossoms, deep summer, autumn leaves turning
// orange / red / gold and grass drying to straw, a grey-green winter. Snow cover (gEnv.z) settles wherever the
// rain could reach, with sparkles. Point lights (common.hlsli) add to every surface. Self-lit layers come from
// IsEmissiveLayer (common.hlsli, list in Renderer.cpp BuildShaderSet). In the underground dimensions the
// layer's ambient (gDimAmbient) replaces the sky light and block light leads.

// Texture layers with special shading (values injected by the Renderer from TextureId).
#ifndef TEX_ICE
#define TEX_ICE 12
#endif
#ifndef TEX_SNOW
#define TEX_SNOW 10
#endif
#ifndef TEX_SAND
#define TEX_SAND 4
#endif
#ifndef TEX_SPRUCE_LEAVES
#define TEX_SPRUCE_LEAVES 0xFFFF
#endif

struct VSOut
{
    float4 pos : SV_Position;
    float3 worldPos : WORLDPOS;
    float3 uvLayer : TEXCOORD0;
    float4 light : TEXCOORD1; // x sky light, y block light, z ambient occlusion, w view depth
    nointerpolation uint face : FACEIDX;
    nointerpolation uint flags : FLAGS;
    nointerpolation uint bits : BITS; // VBIT_PLANT | VBIT_FOLIAGE (set on every vertex, unlike the wave flags)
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
    o.bits = v.data & (VBIT_PLANT | VBIT_FOLIAGE);
    return o;
}

// Large-scale hue / brightness drift for grass and leaves so meadows and forests are not one flat green:
// sun-dried yellowish patches, lush blue-green hollows, finer brightness mottling.
float3 FoliageTint(float3 wp)
{
    float n1 = gWaterNoise.SampleLevel(gLinearWrap, wp.xz * (1.0 / 197.0), 0).b;
    float n2 = gWaterNoise.SampleLevel(gLinearWrap, wp.xz * (1.0 / 47.0) + 0.37, 0).b;
    float n3 = gWaterNoise.SampleLevel(gLinearWrap, (wp.xz + wp.y * 0.7) * (1.0 / 11.0) + 0.71, 0).a;
    float dry = smoothstep(0.3, 0.7, n1);
    float3 tint = lerp(float3(0.84, 1.0, 0.95), float3(1.1, 1.04, 0.78), dry);
    return tint * lerp(0.84, 1.12, smoothstep(0.25, 0.75, n2)) * lerp(0.93, 1.06, n3);
}

float Hash31(float3 p) { return frac(sin(dot(p, float3(12.9898, 78.233, 37.719))) * 43758.5453); }

// Seasonal colour of the green part of foliage. green = how green the texel is relative to its brightness, so
// flowers, cherry blossom and maple leaves keep their own colours; leaves = leaf blocks (autumn turns them, grass
// only dries); evergreen = spruce (keeps its needles). uv = texture coordinates (spring blossoms per texel).
float3 SeasonalFoliage(float3 albedo, float3 wp, float green, bool leaves, bool evergreen, float2 uv, float3 faceN)
{
    float4 sw = SeasonWeights();
    float luma = dot(albedo, float3(0.2126, 0.7152, 0.0722));
    // spring: fresh, lighter yellow-green, a sprinkle of blossoms on leaf blocks and tiny flowers in the grass
    float3 spring = albedo * float3(1.08, 1.12, 0.80) + float3(0.010, 0.016, 0.0);
    [branch] if (sw.x > 0.01 && !evergreen)
    {
        float2 tex = floor(frac(uv) * 16.0); // 2x2-texel specks on the 32x32 textures
        float h = Hash31(float3(tex, dot(floor(wp), float3(1.0, 57.0, 113.0)) + dot(faceN, float3(3.0, 5.0, 7.0))));
        float rate = leaves ? 0.07 : 0.012;
        if (h < rate)
        {
            float k = h / rate;
            float3 petal = k < 0.55 ? float3(0.98, 0.62, 0.78) : (k < 0.85 ? float3(1.0, 0.96, 0.92) : float3(1.0, 0.86, 0.35));
            spring = lerp(spring, petal * max(luma * 4.0, 0.55), 0.9);
        }
    }
    // summer: deep and saturated
    float3 summer = max(lerp(luma.xxx, albedo, 1.2), 0.0) * float3(0.97, 1.0, 0.94);
    // autumn: leaves turn in patches (a tree-sized noise + per block); grass dries to straw
    float patch = gWaterNoise.SampleLevel(gLinearWrap, wp.xz * (1.0 / 23.0) + 0.21, 0).b;
    float blk = Hash31(floor(wp));
    float3 warm = lerp(float3(1.0, 0.40, 0.07), float3(0.85, 0.12, 0.05), smoothstep(0.42, 0.62, patch));
    warm = lerp(warm, float3(1.0, 0.70, 0.10), smoothstep(0.7, 0.95, blk) * 0.8);
    float3 autumnLeaf = lerp(luma * 2.4 * warm, albedo * float3(1.05, 0.9, 0.6), smoothstep(0.78, 0.9, patch) * 0.6);
    float3 autumnGrass = lerp(albedo, luma * 1.9 * float3(0.98, 0.80, 0.36), 0.6);
    float3 autumn = evergreen ? albedo * float3(0.95, 0.92, 0.85) : (leaves ? autumnLeaf : autumnGrass);
    // winter: leaves turn a cool grey-green; grass is rimed with a patchy white-blue frost (strongest on tops,
    // sparkling per texel), so bare grass between the snow drifts reads wintry instead of dead brown
    float3 winter = lerp(luma.xxx, albedo, evergreen ? 0.7 : 0.35) * float3(0.86, 0.9, 0.96);
    [branch] if (sw.w > 0.01 && !leaves && !evergreen)
    {
        float rime = gWaterNoise.SampleLevel(gLinearWrap, wp.xz * 0.37 + wp.y * 0.21 + 0.13, 0).a;
        float2 tex = floor(frac(uv) * 16.0);
        float speck = Hash31(float3(tex, dot(floor(wp), float3(1.0, 57.0, 113.0)) + dot(faceN, float3(3.0, 5.0, 7.0)) + 0.5));
        float frostK = saturate((faceN.y > 0.5 ? 0.8 : 0.6) * lerp(0.7, 1.15, rime));
        float3 frost = float3(0.72, 0.80, 0.93) * lerp(0.9, 1.08, speck);
        winter = lerp(winter, frost, frostK);
    }
    float3 c = spring * sw.x + summer * sw.y + autumn * sw.z + winter * sw.w;
    return lerp(albedo, c, green);
}

// Ground snow coverage 0..1 (gEnv.z). exposure = how open the point is to falling snow (top-down occluder test),
// topOpen = the top of this block is open (side faces grow a ragged fringe below their top edge).
float SnowCoverage(float3 wp, float3 faceN, float exposure, bool topOpen, bool leaves, bool plant)
{
    float cover = gEnv.z;
    float n = gWaterNoise.SampleLevel(gLinearWrap, wp.xz * 0.11 + wp.y * 0.07 + 0.3, 0).a;
    float amt;
    if (plant) amt = 0.45 * cover * smoothstep(0.3, 0.9, frac(wp.y)); // frosted tips
    else if (faceN.y > 0.5) amt = saturate(cover * 1.6 - n * 0.6 * (1.0 - cover));
    else if (faceN.y < -0.5) amt = 0.0;
    else
    {
        float fy = wp.y - floor(wp.y - 1e-3);
        float ragged = gWaterNoise.SampleLevel(gLinearWrap, float2(wp.x + wp.z, wp.y) * float2(0.9, 0.2), 0).a;
        float edge = 1.0 - cover * (0.14 + 0.16 * ragged);
        amt = topOpen ? smoothstep(edge - 0.02, edge + 0.02, fy) * saturate(cover * 2.0) : 0.0;
        exposure = 1.0; // the fringe belongs to the open top, not to the column the face looks into
    }
    if (leaves) amt *= lerp(0.35, 1.0, n);
    return saturate(amt * exposure);
}

// Rain beads on wet leaves: sparse droplets on a 7x7-per-block grid of the face, creeping down side faces at
// per-column speeds. Returns the droplet coverage; Nd = the bead's normal for its highlight.
float LeafDroplets(float3 wp, float3 faceN, float amount, out float3 Nd)
{
    bool side = abs(faceN.y) < 0.5;
    float3 T = (side && abs(faceN.x) > 0.5) ? float3(0.0, 0.0, 1.0) : float3(1.0, 0.0, 0.0);
    float3 B = side ? float3(0.0, 1.0, 0.0) : float3(0.0, 0.0, 1.0);
    float2 g = float2(dot(wp, T), dot(wp, B)) * 7.0;
    if (side) g.y += gCameraPos.w * (0.3 + 1.2 * RainHash(float2(floor(g.x), 3.7)));
    float2 cell = floor(g);
    float2 f = frac(g) - 0.5;
    float2 c = (float2(RainHash(cell + 5.1), RainHash(cell + 9.4)) - 0.5) * 0.4;
    float2 d = (f - c) * float2(1.0, side ? 0.75 : 1.0) / 0.2;
    float r2 = dot(d, d);
    float mask = (RainHash(cell + 11.3) < amount * 0.15) ? saturate((1.0 - r2) * 4.0) : 0.0;
    Nd = normalize(faceN * sqrt(saturate(1.0 - r2)) + (T * d.x + B * d.y) * 0.8);
    return mask;
}

float4 PSMain(VSOut i, bool frontFace : SV_IsFrontFace) : SV_Target
{
    float4 tex = gBlockTextures.Sample(gPointWrap, i.uvLayer);
#ifdef CUTOUT
    clip(tex.a - 0.5);
#endif
    uint layer = (uint)(i.uvLayer.z + 0.5);
    float3 albedo = tex.rgb;

    bool plant = (i.bits & VBIT_PLANT) != 0;
    bool leaves = (i.flags & VFLAG_WAVING_LEAVES) != 0;
    bool translucent = plant || leaves;
    float3 faceN = FACE_NORMALS[min(i.face, 5u)];
    if (!frontFace) faceN = -faceN;                     // two-sided cutout faces
    float3 N = plant ? float3(0.0, 1.0, 0.0) : faceN; // cross quads are lit like the ground they grow on

    float sky = i.light.x;
    float blockLight = i.light.y;
    float ao = i.light.z;
    float viewDepth = i.light.w;
    float3 wp = i.worldPos;
    float3 toEye = gCameraPos.xyz - wp;
    float dist = length(toEye);
    float3 V = toEye / max(dist, 1e-4);
    float skyF = sky * sky;
    float t = gCameraPos.w;

    // ---- Natural colour variation: grass tops and leaves, the green parts of plants and grass sides ----
    float green = saturate((albedo.g - max(albedo.r, albedo.b)) * 8.0);
    float tintMask = ((i.bits & VBIT_FOLIAGE) != 0 && !plant) ? 1.0 : green; // flower petals keep their colour
    [branch] if (tintMask > 0.0) albedo *= lerp(1.0, FoliageTint(wp), tintMask);
    // seasons recolour only what is green relative to its own brightness: blossoms and maple keep their colours
    float seasonGreen = saturate((albedo.g - max(albedo.r, albedo.b)) / max(albedo.g, 1e-3) * 3.0);
    [branch] if (seasonGreen > 0.0 && gDimAmbient.w < 0.5) // the enclosed layers have no seasons
        albedo = SeasonalFoliage(albedo, wp, seasonGreen, leaves, layer == TEX_SPRUCE_LEAVES, i.uvLayer.xy, faceN);

    // ---- Water nearby (height maps): caustics under any water surface, wet shorelines ----
    float2 probe = wp.xz + N.xz * 0.5; // side faces look into the column they face
    int2 texel;
    bool mapped = HeightMapTexel(probe, texel);
    float waterLevel = gWind.w, shoreLevel = gWind.w, occ = NO_SURFACE;
    if (mapped)
    {
        occ = OccluderHeight(texel);
        waterLevel = WaterHeight(texel);
        // an opaque surface between this point and the water above it: a cave under a lake bed
        if (occ > wp.y + 0.3 && occ < waterLevel) waterLevel = NO_SURFACE;
        shoreLevel = WaterHeightNear(probe);
    }
    float depthBelow = waterLevel - wp.y;
    float hs = wp.y - shoreLevel;
    float shoreWet = (hs > -0.05 && shoreLevel > NO_SURFACE + 1.0) ? saturate(1.0 - hs / 0.4) * smoothstep(0.6, 0.9, sky) : 0.0;

    // ---- Rain: wet where it can reach (outside the map: open sky light), not under water ----
    float exposure = mapped ? saturate((wp.y - occ) * 3.0 + 1.0) : smoothstep(0.8, 0.97, sky);
    float rainWet = depthBelow > 0.0 ? 0.0 : gWeather.y * exposure;

    // ---- Snow cover: settles where the snow can fall (same exposure as rain), side faces get a fringe ----
    float snowAmt = 0.0;
    [branch] if (gEnv.z > 0.001 && depthBelow <= 0.0 && !IsEmissiveLayer(layer))
    {
        bool topOpen = true;
        int2 ownTexel;
        if (abs(faceN.y) < 0.5 && HeightMapTexel(wp.xz - faceN.xz * 0.5, ownTexel))
            topOpen = OccluderHeight(ownTexel) <= ceil(wp.y - 1e-3) + 0.01; // nothing on top of this block
        snowAmt = SnowCoverage(wp, faceN, exposure, topOpen, leaves, plant);
        float sn = gWaterNoise.SampleLevel(gLinearWrap, wp.xz * 0.6 + wp.y * 0.3, 0).a;
        float3 snowCol = float3(0.86, 0.9, 0.96) * lerp(0.9, 1.04, sn);
        albedo = lerp(albedo, snowCol, snowAmt);
    }
    rainWet *= 1.0 - gEnv2.x * 0.8; // falling snow does not soak the ground

    // Material response: snow stays powdery, sand soaks up water (darker, matte, drains without puddles),
    // near-white surfaces barely change, foliage darkens less.
    float white = smoothstep(0.5, 0.75, min(albedo.r, min(albedo.g, albedo.b)));
    float darkK = 1.0 - white, glossK = 1.0;
    float puddleK = (N.y > 0.5 && !translucent) ? (1.0 - white) * (1.0 - gEnv2.x) : 0.0;
    if (layer == TEX_SAND)
    {
        darkK = 1.15;
        glossK = 0.3;
        puddleK = 0.0;
    }
    if (layer == TEX_SNOW || layer == TEX_ICE)
    {
        darkK = 0.0;
        glossK = 0.0;
        puddleK = 0.0;
    }
    bool foliage = (i.bits & VBIT_FOLIAGE) != 0;
    if (translucent)
    {
        darkK *= 0.5;
        glossK *= 0.4; // a leaf block is a jumble of small leaves, not a flat wet sheet
    }
    else if (foliage)
    {
        darkK *= 0.7;
        glossK *= 0.6; // wet grass: satin sheen, the blades break up the reflection
    }
    darkK *= 1.0 - snowAmt;
    glossK *= 1.0 - snowAmt;
    puddleK *= 1.0 - snowAmt;
    float dark = saturate(max(shoreWet, rainWet * 0.85) * darkK);
    float luma = dot(albedo, float3(0.2126, 0.7152, 0.0722));
    albedo = max(lerp(luma.xxx, albedo, 1.0 + 0.3 * dark), 0.0) * lerp(1.0, 0.55, dark);
    float gloss = saturate(max(shoreWet, rainWet * glossK));

    // Puddles in the low spots of a large noise field, growing as the ground soaks; raindrop rings on them.
    float puddle = 0.0;
    float3 Nspec = N;
    [branch] if (puddleK > 0.0 && rainWet > 0.05)
    {
        float pn = gWaterNoise.SampleLevel(gLinearWrap, wp.xz * 0.019 + 0.13, 0).b * 0.7 +
                   gWaterNoise.SampleLevel(gLinearWrap, wp.xz * 0.083 + 0.57, 0).b * 0.3;
        float thr = lerp(0.9, 0.55, rainWet);
        puddle = smoothstep(thr, thr + 0.02, 1.0 - pn) * puddleK;
        [branch] if (puddle > 0.0)
        {
            float2 rs = RainRippleSlope(wp.xz, t, gWeather.x) * saturate(1.0 - dist / 32.0);
            Nspec = normalize(lerp(N, float3(-rs.x, 1.0, -rs.y), puddle));
            albedo *= lerp(1.0, 0.45, puddle);
        }
    }

    // ---- Sun / moon ----
    float sunVis = ShadowFactor(wp, N, viewDepth);
    float shadowFar = gCascadeSplits.w;
    float beyond = saturate((viewDepth - shadowFar * 0.9) / (shadowFar * 0.1));
    sunVis = lerp(sunVis, smoothstep(0.6, 0.95, sky), beyond); // past the cascades: estimate from sky light
    float skyGate = smoothstep(0.0, 0.2, sky);                  // no sun deep underground
    float cloud = CloudShadow(wp);
    sunVis *= skyGate * cloud;

    float3 L = gSunDir.xyz;
    float3 Lm = gMoonDir.xyz;
    float ndl = dot(N, L);
    float ndlm = dot(N, Lm);
    float diffSun = translucent ? saturate(ndl * 0.6 + 0.4) : saturate(ndl); // wrap = light through leaves
    float diffMoon = translucent ? saturate(ndlm * 0.6 + 0.4) : saturate(ndlm);
    float3 direct = (gSunColor.rgb * diffSun + MoonColor() * diffMoon) * sunVis;

    // ---- Back-lit translucency: sunlight through leaves and blades when the sun is behind them ----
    float3 transmit = 0.0;
    [branch] if (translucent && gSunDir.y > 0.0 && skyGate > 0.0)
    {
        float back = saturate(dot(-V, L));
        back *= back * back;
        [branch] if (back > 0.01)
        {
            // the leaf's own block shadows its far side in the shadow map: test a point toward the sun
            float vis = lerp(ShadowFactor(wp + L * 0.9, 0.0, viewDepth), smoothstep(0.6, 0.95, sky), beyond);
            transmit = gSunColor.rgb * (back * 1.5 * vis * skyGate * cloud);
        }
    }

    // ---- Under a water surface: absorbed, caustic sunlight ----
    float ambientScale = 1.0;
    [branch] if (depthBelow > 0.0)
    {
        float pathDown = depthBelow / max(ShadowLightDir().y, 0.25);
        float caustic = Caustics(wp, dist, waterLevel);
        direct *= exp(-WATER_ABSORPTION * pathDown) * lerp(1.0, caustic, exp(-depthBelow * 0.05));
        ambientScale = exp(-WATER_ABSORPTION.g * depthBelow * 0.7);
    }

    // ---- Sky ambient (hemispheric) + warm ground bounce ----
    float aoF = lerp(0.28, 1.0, ao);
    float up = N.y * 0.5 + 0.5;
    float hemi = lerp(0.62, 1.0, up);
    float3 bounce = gSunColor.rgb * saturate(gSunDir.y) * 0.07 * float3(0.95, 0.82, 0.62) * (1.0 - up);
    float3 ambient = (gAmbientColor.rgb * hemi + bounce) * AmbientSkyFactor(skyF) * aoF * ambientScale;
    ambient += float3(0.010, 0.011, 0.014) * aoF; // caves are never pitch black

    // ---- Block light (torch-ish; it leads in the enclosed dimensions) ----
    float torchK = gDimAmbient.w > 0.5 ? 1.25 : 1.0;
    float3 torch = TORCH_COLOR * (pow(blockLight, 2.2) * 2.4 * torchK) * lerp(0.55, 1.0, ao);

    // ---- Dynamic point lights (lanterns, fireflies, glowing creatures) ----
    float3 points = 0.0;
    [branch] if (gLightCount.x > 0u)
        points = PointLightDiffuse(wp + N * 0.02, N, translucent ? 0.5 : 0.0) * lerp(0.6, 1.0, ao);

    float3 color = albedo * (direct + ambient + torch + points);
    color += albedo * transmit * lerp(1.0, albedo * 3.0, 0.5); // filtered twice through the leaf: richer green
    // self-lit blocks breathe softly, each block on its own phase
    if (IsEmissiveLayer(layer))
        color += albedo * 4.0 * (0.9 + 0.1 * sin(t * 1.7 + Hash31(floor(wp - faceN * 0.01)) * 6.2832));

    // ---- Specular: ice, wet ground, puddles, a soft sheen on grass ----
    // wet grass and leaves stay satin (a blade is never a mirror); bare stone, dirt and wood get glossier
    float rough = lerp(0.45, foliage ? 0.32 : 0.2, gloss);
    float specW = gloss;
    if (layer == TEX_ICE)
    {
        specW = 1.0;
        rough = 0.12;
    }
    else if (foliage && !translucent && N.y > 0.5)
    {
        specW = max(specW, 0.2); // grass blades catching the light
    }
    rough = lerp(rough, 0.035, puddle);
    specW = max(specW, puddle);
    [branch] if (specW > 0.01)
    {
        float3 H = normalize(V + L);
        float ndh = saturate(dot(Nspec, H));
        float ldh = saturate(dot(L, H));
        float3 spec = gSunColor.rgb * (D_GGX(ndh, rough * rough) * FresnelSchlick(ldh, 0.02) * saturate(dot(Nspec, L)) /
                                       max(4.0 * ldh * ldh, 0.1)) * sunVis;
        color += min(spec, 40.0) * specW;
        // lantern glints on wet / glossy ground and ice (not the faint grass sheen: it would double the light loop)
        [branch] if (gLightCount.x > 0u && specW > 0.25)
            color += PointLightSpecular(wp, Nspec, V, max(rough * rough, 0.002)) * specW;

        // sky reflection: strong on ice, flat wet ground and puddles (mirror-like), weak on wet walls
        float3 R = reflect(-V, Nspec);
        R.y = abs(R.y);
        float F = FresnelSchlick(saturate(dot(Nspec, V)), 0.02);
        float3 env = GetSkyColor(R) * skyF;
        float envW = (layer == TEX_ICE) ? 1.0 : gloss * (N.y > 0.5 ? 1.0 : 0.2);
        color += env * F * envW * (1.0 - puddle);
        color = lerp(color, env, lerp(0.12, 1.0, F) * puddle); // a touch more than Fresnel: puddles read as mirrors
    }

    // ---- Snow sparkle: tiny ice facets glinting in the sun / moon ----
    [branch] if (snowAmt > 0.3 && dist < 40.0)
    {
        float3 cell = floor(wp * 20.0);
        float h = Hash31(cell);
        [branch] if (h < 0.25)
        {
            float3 jit = float3(Hash31(cell + 1.3), Hash31(cell + 2.7), Hash31(cell + 4.1)) - 0.5;
            float3 facetN = normalize(faceN + jit * 0.7);
            float gs = pow(saturate(dot(facetN, normalize(V + L))), 400.0);
            float gm = pow(saturate(dot(facetN, normalize(V + Lm))), 400.0);
            float fade = saturate(1.0 - dist / 40.0) * snowAmt;
            color += (gSunColor.rgb * gs + MoonColor() * gm * 4.0) * sunVis * 6.0 * fade;
        }
    }

    // ---- Rain beads on wet leaves ----
    [branch] if (leaves && rainWet > 0.05 && dist < 24.0)
    {
        float3 Nd;
        float m = LeafDroplets(wp, faceN, rainWet, Nd) * saturate(1.0 - dist / 24.0);
        [branch] if (m > 0.0)
        {
            float3 H = normalize(V + L);
            float glint = D_GGX(saturate(dot(Nd, H)), 0.004) * 0.05 * saturate(dot(Nd, L));
            float3 env = GetSkyColor(reflect(-V, Nd)) * skyF;
            float3 drop = color * 0.7 + gSunColor.rgb * min(glint, 30.0) * sunVis +
                          env * (0.04 + 0.5 * FresnelSchlick(saturate(dot(Nd, V)), 0.02));
            color = lerp(color, drop, m);
        }
    }

    color = ApplyFog(color, wp);
    return float4(color, 1.0);
}
