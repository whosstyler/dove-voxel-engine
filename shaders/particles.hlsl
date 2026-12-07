// Particles: one instance per particle (instance buffer built every frame by the Renderer), drawn as a
// 4-vertex strip. Premultiplied alpha, depth test on, no depth write, soft against the scene depth (t3,
// includes water).
//   Mist    = big soft camera-facing puffs that glow when backlit by the sun
//   Droplet = small bright streaks stretched along their velocity
//   Debris  = small lit squares
//   Firefly = tiny emissive point with a soft halo, blinking; additive (alpha 0), bright enough to bloom
//   Leaf    = small leaf-shaped quad tumbling in world space about a per-particle axis, lit on both sides
//             with back-lit translucency
//   Pollen  = tiny sunlit mote that lights up when looking toward the sun (strong forward scattering)
// Every instance carries a stable per-particle seed and its age (Renderer.cpp), so spins and blinks are
// continuous over its life.
#include "lighting.hlsli"

Texture2D<float> gSceneDepth : register(t3);

#define PT_MIST 0
#define PT_DROPLET 1
#define PT_DEBRIS 2
#define PT_FIREFLY 3
#define PT_LEAF 4
#define PT_POLLEN 5

struct VSIn
{
    float4 posSize : POSITION;  // xyz world position, w size (world width)
    float4 velFade : TEXCOORD0; // xyz velocity, w fade 0..1
    float4 color : COLOR0;      // linear rgb + alpha (Firefly: rgb = emission)
    uint type : TEXCOORD1;
    float2 seedAge : TEXCOORD2; // x = stable random 0..1, y = age in seconds
    uint vid : SV_VertexID;
};

struct VSOut
{
    float4 pos : SV_Position;
    float2 uv : TEXCOORD0; // -1..1 across the quad
    float4 color : COLOR0; // rgb = lit colour (Firefly: emission), a = alpha (incl. fade)
    float3 worldPos : WORLDPOS;
    nointerpolation uint type : PTYPE;
    nointerpolation float seed : SEED;
};

float HenyeyGreenstein(float cosTheta, float g)
{
    float g2 = g * g;
    return (1.0 - g2) / (4.0 * PI * pow(abs(1.0 + g2 - 2.0 * g * cosTheta), 1.5));
}

// Rodrigues rotation of v about a unit axis.
float3 RotateAxis(float3 v, float3 axis, float angle)
{
    float s, c;
    sincos(angle, s, c);
    return v * c + cross(axis, v) * s + axis * dot(axis, v) * (1.0 - c);
}

VSOut VSMain(VSIn v)
{
    VSOut o;
    float2 corner = float2((v.vid & 1) ? 1.0 : -1.0, (v.vid & 2) ? -1.0 : 1.0);
    float3 right = gInvView[0].xyz;
    float3 up = gInvView[1].xyz;
    float3 fwd = gInvView[2].xyz;
    float3 center = v.posSize.xyz;
    float halfW = v.posSize.w * 0.5;
    float halfH = halfW;
    float seed = v.seedAge.x;
    float age = v.seedAge.y;
    float alphaScale = 1.0;
    float viewDepth = mul(float4(center, 1.0), gView).z;
    float pixel = max(viewDepth, 0.05) * 2.0 / (gProj[1][1] * gScreenSize.y); // world size of one pixel

    if (v.type == PT_DROPLET)
    {
        // stretch along the velocity as seen on screen
        float3 vel = v.velFade.xyz;
        float3 vp = vel - fwd * dot(vel, fwd);
        float len = length(vp);
        if (len > 0.05)
        {
            up = vp / len;
            right = normalize(cross(up, fwd));
            halfH *= 1.0 + min(len * 0.12, 4.0);
        }
    }
    else if (v.type == PT_MIST)
    {
        // slow individual rotation breaks up the repetition
        float ang = seed * 6.2832 + gCameraPos.w * (seed - 0.5) * 0.6;
        float s, c;
        sincos(ang, s, c);
        float3 r = right * c + up * s;
        up = up * c - right * s;
        right = r;
    }
    else if (v.type == PT_LEAF)
    {
        // tumble in world space about a per-leaf axis, with a flutter on top
        float3 axis = normalize(float3(frac(seed * 13.7) - 0.5, frac(seed * 7.3) * 0.6 + 0.2, frac(seed * 3.1) - 0.5));
        float ang = seed * 6.2832 + age * (1.6 + 2.4 * frac(seed * 5.9)) + sin(age * 5.3 + seed * 20.0) * 0.4;
        right = RotateAxis(float3(1.0, 0.0, 0.0), axis, ang);
        up = RotateAxis(float3(0.0, 0.0, 1.0), axis, ang);
        halfW *= 0.7; // leaf: longer than wide
    }
    else if (v.type == PT_FIREFLY || v.type == PT_POLLEN)
    {
        // points smaller than a pixel would shimmer: keep them a pixel wide and fade instead
        float minHalf = pixel * (v.type == PT_FIREFLY ? 0.9 : 0.7);
        alphaScale = saturate(halfW / minHalf);
        alphaScale *= alphaScale;
        halfW = max(halfW, minHalf);
        if (v.type == PT_FIREFLY) halfW *= 5.0; // room for the halo around the core
        halfH = halfW;
    }

    float3 wp = center + right * (corner.x * halfW) + up * (corner.y * halfH);
    o.pos = mul(float4(wp, 1.0), gViewProj);
    o.uv = corner;
    o.worldPos = wp;
    o.type = v.type;
    o.seed = seed;

    float alpha = saturate(v.color.a * v.velFade.w) * alphaScale;
    if (v.type == PT_FIREFLY)
    {
        // slow irregular blinking: mostly dim, glowing up for a second or two
        float t = gCameraPos.w;
        float b = 0.5 + 0.5 * sin(t * (0.9 + seed * 1.3) + seed * 40.0) * 0.7 + 0.5 * sin(t * (2.3 + seed) + seed * 17.0) * 0.3;
        float pulse = 0.12 + 0.88 * smoothstep(0.45, 0.95, b);
        o.color = float4(v.color.rgb * pulse * alpha, 0.0);
        return o;
    }

    // per-particle lighting
    float sunVis = ShadowFactor(center, 0.0, viewDepth) * CloudShadow(center);
    float3 Ls = ShadowLightDir();
    float3 lightCol = ShadowLightColor();
    float3 viewDir = normalize(center - gCameraPos.xyz);
    float3 direct;
    float ambientK = 1.1;
    if (v.type == PT_MIST)
        direct = lightCol * (0.35 + 4.0 * HenyeyGreenstein(dot(viewDir, Ls), 0.6)); // glows when backlit
    else if (v.type == PT_DROPLET)
        direct = lightCol * (0.6 + 6.0 * HenyeyGreenstein(dot(viewDir, Ls), 0.75));
    else if (v.type == PT_LEAF)
    {
        float3 n = normalize(cross(right, up));
        float ndl = abs(dot(n, Ls));                                       // two-sided
        float back = pow(saturate(dot(viewDir, Ls)), 4.0) * 1.2;          // sun shining through it
        direct = lightCol * (ndl * 0.75 + 0.15 + back);
        ambientK = 0.9;
    }
    else if (v.type == PT_POLLEN)
    {
        direct = lightCol * (0.2 + 10.0 * HenyeyGreenstein(dot(viewDir, Ls), 0.82));
        ambientK = 0.5;
        alpha *= 0.65 + 0.35 * sin(gCameraPos.w * (3.0 + seed * 4.0) + seed * 30.0); // twinkle as it turns
    }
    else
        direct = lightCol * 0.7;
    float3 lit = v.color.rgb * (direct * sunVis + gAmbientColor.rgb * ambientK + 0.01);
    o.color = float4(lit, saturate(alpha));
    return o;
}

float4 PSMain(VSOut i) : SV_Target
{
    float r2 = dot(i.uv, i.uv);
    float alpha = i.color.a;
    float3 rgb = i.color.rgb;
    float softness;
    if (i.type == PT_MIST)
    {
        float disk = saturate(1.0 - r2);
        float n = gWaterNoise.SampleLevel(gLinearWrap, i.uv * 0.22 + i.seed * 7.31, 0).b;
        alpha *= disk * disk * lerp(0.4, 1.15, n);
        softness = 1.5;
    }
    else if (i.type == PT_DROPLET)
    {
        float disk = saturate(1.0 - r2);
        alpha *= disk * disk;
        softness = 0.2;
    }
    else if (i.type == PT_FIREFLY)
    {
        // additive: bright core (the quad is 5x the particle size) + soft halo
        float glow = exp(-r2 * 120.0) * 8.0 + exp(-r2 * 14.0) * 0.6 + exp(-r2 * 4.0) * 0.08;
        float sceneZ = LinearDepth(gSceneDepth.Load(int3(i.pos.xy, 0)));
        glow *= saturate((sceneZ - i.pos.w) / 0.3);
        if (glow <= 0.001) discard;
        // fog fades the emission (fogging toward the fog colour would add light)
        float3 e = rgb * glow;
        e = ApplyFog(e, i.worldPos) - ApplyFog(0.0, i.worldPos);
        return float4(max(e, 0.0), 0.0);
    }
    else if (i.type == PT_LEAF)
    {
        // leaf silhouette along uv.y with a pointed tip and a darker midrib
        float y = i.uv.y;
        float halfWidth = 0.85 * sqrt(saturate(1.0 - y * y)) * (1.0 - 0.3 * y);
        alpha *= smoothstep(0.0, 0.08, halfWidth - abs(i.uv.x));
        rgb *= 1.0 - 0.3 * exp(-i.uv.x * i.uv.x * 300.0);
        softness = 0.05;
    }
    else if (i.type == PT_POLLEN)
    {
        alpha *= exp(-r2 * 3.5) * saturate(1.0 - r2);
        softness = 0.1;
    }
    else
    {
        softness = 0.05; // debris: hard-edged square
    }

    float sceneZ = LinearDepth(gSceneDepth.Load(int3(i.pos.xy, 0)));
    alpha *= saturate((sceneZ - i.pos.w) / softness);
    if (alpha <= 0.002) discard;

    rgb = ApplyFog(rgb, i.worldPos);
    return float4(rgb * alpha, alpha);
}
