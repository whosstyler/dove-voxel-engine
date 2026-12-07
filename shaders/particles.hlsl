// Particles: camera-facing billboards, one instance per particle (instance buffer built every frame by
// the Renderer), drawn as a 4-vertex strip. Premultiplied alpha, depth test on, no depth write, soft
// against the scene depth (t3, includes water). Mist = big soft puffs that glow when backlit by the sun,
// Droplet = small bright streaks stretched along their velocity, Debris = small lit squares.
#include "lighting.hlsli"

Texture2D<float> gSceneDepth : register(t3);

#define PT_MIST 0
#define PT_DROPLET 1
#define PT_DEBRIS 2

struct VSIn
{
    float4 posSize : POSITION;  // xyz world position, w size (world width)
    float4 velFade : TEXCOORD0; // xyz velocity, w fade 0..1
    float4 color : COLOR0;      // linear rgb + alpha
    uint type : TEXCOORD1;
    uint vid : SV_VertexID;
};

struct VSOut
{
    float4 pos : SV_Position;
    float2 uv : TEXCOORD0; // -1..1 across the quad
    float4 color : COLOR0; // rgb = lit colour, a = alpha (incl. fade)
    float3 worldPos : WORLDPOS;
    nointerpolation uint type : PTYPE;
    nointerpolation float seed : SEED;
};

float HenyeyGreenstein(float cosTheta, float g)
{
    float g2 = g * g;
    return (1.0 - g2) / (4.0 * PI * pow(abs(1.0 + g2 - 2.0 * g * cosTheta), 1.5));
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
    float seed = frac(sin(dot(center, float3(12.9898, 78.233, 37.719))) * 43758.5453);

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

    float3 wp = center + right * (corner.x * halfW) + up * (corner.y * halfH);
    o.pos = mul(float4(wp, 1.0), gViewProj);
    o.uv = corner;
    o.worldPos = wp;
    o.type = v.type;
    o.seed = seed;

    // per-particle lighting
    float viewDepth = mul(float4(center, 1.0), gView).z;
    float sunVis = ShadowFactor(center, 0.0, viewDepth);
    float3 Ls = ShadowLightDir();
    float3 lightCol = ShadowLightColor();
    float3 viewDir = normalize(center - gCameraPos.xyz);
    float3 direct;
    if (v.type == PT_MIST)
        direct = lightCol * (0.35 + 4.0 * HenyeyGreenstein(dot(viewDir, Ls), 0.6)); // glows when backlit
    else if (v.type == PT_DROPLET)
        direct = lightCol * (0.6 + 6.0 * HenyeyGreenstein(dot(viewDir, Ls), 0.75));
    else
        direct = lightCol * 0.7;
    float3 lit = v.color.rgb * (direct * sunVis + gAmbientColor.rgb * 1.1 + 0.01);
    o.color = float4(lit, saturate(v.color.a * v.velFade.w));
    return o;
}

float4 PSMain(VSOut i) : SV_Target
{
    float r2 = dot(i.uv, i.uv);
    float alpha = i.color.a;
    float softness;
    if (i.type == PT_MIST)
    {
        float disk = saturate(1.0 - r2);
        float n = gWaterNoise.SampleLevel(gLinearWrap, i.uv * 0.22 + i.seed * 7.31, 0).b;
        alpha *= disk * disk * lerp(0.45, 1.25, n);
        softness = 1.5;
    }
    else if (i.type == PT_DROPLET)
    {
        float disk = saturate(1.0 - r2);
        alpha *= disk * disk;
        softness = 0.2;
    }
    else
    {
        softness = 0.05; // debris: hard-edged square
    }

    float sceneZ = LinearDepth(gSceneDepth.Load(int3(i.pos.xy, 0)));
    alpha *= saturate((sceneZ - i.pos.w) / softness);
    if (alpha <= 0.002) discard;

    float3 rgb = ApplyFog(i.color.rgb, i.worldPos);
    return float4(rgb * alpha, alpha);
}
