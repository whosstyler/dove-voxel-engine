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
//   Snow    = soft flake with a faint six-armed star when close; sun-glinting
//   Petal   = notched cherry petal, tumbling while it falls and lying flat once it floats / has landed
//   Sand    = thin streak stretched along the wind
//   Spray   = soft white puff (sea spray, foam, ground mist, cloud wisps), like Mist but neutral and lighter
//   Seed    = dandelion fluff: radial pappus around a dot, with a stem
//   Spore   = slow emissive orb with a soft halo (additive)
//   Bubble  = ring with a refractive highlight
//   Ember   = hot flickering emissive spark that cools from yellow to dark red as it fades (additive)
//   Breath  = faint small puff
//   Sparkle = four-point twinkling star glint (additive)
//   DustMote= pollen-like mote that is only visible where it is lit by direct sun (light shafts)
//   HitSpark= emissive streak stretched along its velocity (additive)
//   Heart   = unlit pink heart
//   Smoke   = dark soft puff, lit by sun + ambient
//   Glow    = soft emissive orb (additive)
//   Tumbleweed = rolling ball of twigs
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
#define PT_SNOW 6
#define PT_PETAL 7
#define PT_SAND 8
#define PT_SPRAY 9
#define PT_SEED 10
#define PT_SPORE 11
#define PT_BUBBLE 12
#define PT_EMBER 13
#define PT_BREATH 14
#define PT_SPARKLE 15
#define PT_DUST 16
#define PT_HITSPARK 17
#define PT_HEART 18
#define PT_SMOKE 19
#define PT_GLOW 20
#define PT_TUMBLEWEED 21

struct VSIn
{
    float4 posSize : POSITION;  // xyz world position, w size (world width)
    float4 velFade : TEXCOORD0; // xyz velocity, w fade 0..1
    float4 color : COLOR0;      // linear rgb + alpha (additive types: rgb = emission)
    uint type : TEXCOORD1;
    float2 seedAge : TEXCOORD2; // x = stable random 0..1, y = age in seconds
    uint vid : SV_VertexID;
};

struct VSOut
{
    float4 pos : SV_Position;
    float2 uv : TEXCOORD0; // -1..1 across the quad
    float4 color : COLOR0; // rgb = lit colour (additive types: emission), a = alpha (incl. fade)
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

bool IsAdditive(uint t)
{
    return t == PT_FIREFLY || t == PT_SPORE || t == PT_EMBER || t == PT_SPARKLE || t == PT_GLOW || t == PT_HITSPARK;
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
    float t = gCameraPos.w;
    float alphaScale = 1.0;
    float viewDepth = mul(float4(center, 1.0), gView).z;
    float pixel = max(viewDepth, 0.05) * 2.0 / (gProj[1][1] * gScreenSize.y); // world size of one pixel
    float minPixels = 0.0;   // tiny particles stay this many pixels wide and fade instead of shimmering
    float haloScale = 1.0;   // additive types: the quad is this much larger than the core size
    float speed = length(v.velFade.xyz);

    if (v.type == PT_DROPLET || v.type == PT_SAND || v.type == PT_HITSPARK)
    {
        // stretch along the velocity as seen on screen
        float3 vel = v.velFade.xyz;
        float3 vp = vel - fwd * dot(vel, fwd);
        float len = length(vp);
        if (len > 0.05)
        {
            up = vp / len;
            right = normalize(cross(up, fwd));
            float k = v.type == PT_DROPLET ? 0.12 : (v.type == PT_SAND ? 0.28 : 0.1);
            halfH *= 1.0 + min(len * k, v.type == PT_SAND ? 7.0 : 4.0);
        }
        if (v.type == PT_SAND) halfW *= 0.55;
        if (v.type == PT_HITSPARK) { halfW *= 0.6; halfH *= 1.4; }
    }
    else if (v.type == PT_MIST || v.type == PT_SPRAY || v.type == PT_SMOKE || v.type == PT_BREATH)
    {
        // slow individual rotation breaks up the repetition
        float ang = seed * 6.2832 + t * (seed - 0.5) * 0.6;
        float s, c;
        sincos(ang, s, c);
        float3 r = right * c + up * s;
        up = up * c - right * s;
        right = r;
    }
    else if (v.type == PT_LEAF)
    {
        // tumble in world space about a per-leaf axis, with a flutter on top; settles flat once it stops moving
        float3 axis = normalize(float3(frac(seed * 13.7) - 0.5, frac(seed * 7.3) * 0.6 + 0.2, frac(seed * 3.1) - 0.5));
        float ang = seed * 6.2832 + age * (1.6 + 2.4 * frac(seed * 5.9)) + sin(age * 5.3 + seed * 20.0) * 0.4;
        float3 tr = RotateAxis(float3(1.0, 0.0, 0.0), axis, ang);
        float3 tu = RotateAxis(float3(0.0, 0.0, 1.0), axis, ang);
        float lying = 1.0 - smoothstep(0.05, 0.3, speed);
        float s, c;
        sincos(seed * 6.2832, s, c);
        right = normalize(lerp(tr, float3(c, 0.0, s), lying));
        up = normalize(lerp(tu, float3(-s, 0.0, c), lying));
        halfW *= 0.7; // leaf: longer than wide
    }
    else if (v.type == PT_PETAL)
    {
        // like a leaf, but lazier, and lying flat on the water / ground
        float3 axis = normalize(float3(frac(seed * 11.3) - 0.5, frac(seed * 5.7) * 0.5 + 0.35, frac(seed * 2.9) - 0.5));
        float ang = seed * 6.2832 + age * (1.1 + 1.8 * frac(seed * 4.3)) + sin(age * 4.1 + seed * 17.0) * 0.5;
        float3 tr = RotateAxis(float3(1.0, 0.0, 0.0), axis, ang);
        float3 tu = RotateAxis(float3(0.0, 0.0, 1.0), axis, ang);
        float lying = 1.0 - smoothstep(0.22, 0.42, speed);
        float s, c;
        sincos(seed * 6.2832 + age * 0.05, s, c);
        right = normalize(lerp(tr, float3(c, 0.0, s), lying));
        up = normalize(lerp(tu, float3(-s, 0.0, c), lying));
        halfW *= 0.8;
    }
    else if (v.type == PT_SPARKLE)
    {
        float ang = seed * 6.2832 + age * (seed - 0.5) * 1.2;
        float s, c;
        sincos(ang, s, c);
        float3 r = right * c + up * s;
        up = up * c - right * s;
        right = r;
        minPixels = 1.2;
        haloScale = 3.2;
    }
    else if (v.type == PT_SEED)
    {
        float ang = sin(age * 1.7 + seed * 20.0) * 0.5 + seed * 6.2832;
        float s, c;
        sincos(ang, s, c);
        float3 r = right * c + up * s;
        up = up * c - right * s;
        right = r;
        minPixels = 1.6;
    }
    else if (v.type == PT_HEART)
    {
        float ang = sin(age * 3.0 + seed * 10.0) * 0.2;
        float s, c;
        sincos(ang, s, c);
        float3 r = right * c + up * s;
        up = up * c - right * s;
        right = r;
    }
    else if (v.type == PT_TUMBLEWEED)
    {
        // rolls: the faster it moves the faster it spins (always in one direction on screen)
        float ang = seed * 6.2832 + age * length(v.velFade.xz) / max(halfW, 0.05) * (frac(seed * 7.1) > 0.5 ? 1.0 : -1.0);
        float s, c;
        sincos(ang, s, c);
        float3 r = right * c + up * s;
        up = up * c - right * s;
        right = r;
    }
    else if (v.type == PT_FIREFLY)
    {
        minPixels = 0.9;
        haloScale = 5.0;
    }
    else if (v.type == PT_SPORE || v.type == PT_GLOW)
    {
        minPixels = 0.9;
        haloScale = 4.0;
    }
    else if (v.type == PT_EMBER)
    {
        minPixels = 0.9;
        haloScale = 3.5;
    }
    else if (v.type == PT_POLLEN) minPixels = 0.7;
    else if (v.type == PT_DUST) minPixels = 0.7;
    else if (v.type == PT_SNOW) minPixels = 0.7;

    if (minPixels > 0.0)
    {
        float minHalf = pixel * minPixels;
        alphaScale = saturate(halfW / minHalf);
        alphaScale *= alphaScale;
        halfW = max(halfW, minHalf) * haloScale;
        halfH = halfW;
    }

    float3 wp = center + right * (corner.x * halfW) + up * (corner.y * halfH);
    o.pos = mul(float4(wp, 1.0), gViewProj);
    o.uv = corner;
    o.worldPos = wp;
    o.type = v.type;
    o.seed = seed;

    float alpha = saturate(v.color.a * v.velFade.w) * alphaScale;
    // particles right in front of the lens (big puffs especially) dissolve instead of slapping a white blob on screen
    alpha *= smoothstep(0.35, 1.0 + halfW * 2.5, viewDepth);
    if (IsAdditive(v.type))
    {
        float pulse = 1.0;
        float3 rgb = v.color.rgb;
        if (v.type == PT_FIREFLY)
        {
            // slow irregular blinking: mostly dim, glowing up for a second or two
            float b = 0.5 + 0.5 * sin(t * (0.9 + seed * 1.3) + seed * 40.0) * 0.7 + 0.5 * sin(t * (2.3 + seed) + seed * 17.0) * 0.3;
            pulse = 0.12 + 0.88 * smoothstep(0.45, 0.95, b);
        }
        else if (v.type == PT_SPORE)
            pulse = 0.35 + 0.65 * (0.5 + 0.5 * sin(t * (0.5 + seed * 0.7) + seed * 41.0));
        else if (v.type == PT_GLOW)
            pulse = 0.65 + 0.35 * sin(t * (1.1 + seed) + seed * 23.0);
        else if (v.type == PT_EMBER)
        {
            // flickers, and cools from the colour it was born with to dark red as it dies
            float fl = 0.7 + 0.3 * sin(t * (13.0 + seed * 9.0) + seed * 60.0) * sin(t * (7.0 + seed * 5.0) + seed * 9.0);
            rgb = lerp(float3(0.55, 0.05, 0.01), rgb, saturate(v.velFade.w * 1.3));
            pulse = fl;
        }
        else if (v.type == PT_SPARKLE)
        {
            float tw = 0.5 + 0.5 * sin(t * (3.5 + seed * 5.0) + seed * 50.0);
            pulse = 0.25 + 0.75 * tw * tw;
        }
        o.color = float4(rgb * pulse * alpha, 0.0);
        return o;
    }

    if (v.type == PT_HEART)
    {
        // unlit: friendly and bright regardless of the time of day
        o.color = float4(v.color.rgb * 1.15, saturate(alpha));
        return o;
    }

    // per-particle lighting
    float sunVis = ShadowFactor(center, 0.0, viewDepth) * CloudShadow(center);
    float3 Ls = ShadowLightDir();
    float3 lightCol = ShadowLightColor();
    float3 viewDir = normalize(center - gCameraPos.xyz);
    float3 direct;
    float ambientK = 1.1;
    float cosSun = dot(viewDir, Ls);
    if (v.type == PT_MIST)
        direct = lightCol * (0.35 + 4.0 * HenyeyGreenstein(cosSun, 0.6)); // glows when backlit
    else if (v.type == PT_SPRAY)
        direct = lightCol * (0.45 + 3.0 * HenyeyGreenstein(cosSun, 0.55));
    else if (v.type == PT_BREATH)
    {
        direct = lightCol * (0.3 + 2.5 * HenyeyGreenstein(cosSun, 0.6));
        ambientK = 1.0;
    }
    else if (v.type == PT_SMOKE)
    {
        direct = lightCol * (0.4 + 1.5 * HenyeyGreenstein(cosSun, 0.5));
        ambientK = 1.0;
    }
    else if (v.type == PT_DROPLET)
        direct = lightCol * (0.6 + 6.0 * HenyeyGreenstein(cosSun, 0.75));
    else if (v.type == PT_LEAF || v.type == PT_PETAL)
    {
        float3 n = normalize(cross(right, up));
        float ndl = abs(dot(n, Ls));                                       // two-sided
        float back = pow(saturate(cosSun), 4.0) * (v.type == PT_PETAL ? 1.6 : 1.2); // sun shining through it
        direct = lightCol * (ndl * 0.75 + 0.15 + back);
        ambientK = 0.9;
    }
    else if (v.type == PT_POLLEN)
    {
        direct = lightCol * (0.2 + 10.0 * HenyeyGreenstein(cosSun, 0.82));
        ambientK = 0.5;
        alpha *= 0.65 + 0.35 * sin(t * (3.0 + seed * 4.0) + seed * 30.0); // twinkle as it turns
    }
    else if (v.type == PT_DUST)
    {
        // only the motes inside a sun shaft show up
        direct = lightCol * (0.5 + 9.0 * HenyeyGreenstein(cosSun, 0.8));
        ambientK = 0.25;
        alpha *= smoothstep(0.15, 0.85, sunVis) * (0.7 + 0.3 * sin(t * (2.0 + seed * 3.0) + seed * 30.0));
    }
    else if (v.type == PT_SNOW)
    {
        direct = lightCol * (0.55 + 2.0 * HenyeyGreenstein(cosSun, 0.5));
        ambientK = 1.0;
        alpha *= 0.8 + 0.2 * sin(t * (4.0 + seed * 6.0) + seed * 30.0);
    }
    else if (v.type == PT_SEED)
    {
        direct = lightCol * (0.5 + 7.0 * HenyeyGreenstein(cosSun, 0.78));
        ambientK = 0.9;
    }
    else if (v.type == PT_SAND)
    {
        direct = lightCol * 0.85;
        ambientK = 0.9;
    }
    else if (v.type == PT_BUBBLE)
    {
        direct = lightCol * (0.4 + 3.0 * HenyeyGreenstein(cosSun, 0.5));
        ambientK = 1.4;
    }
    else
        direct = lightCol * 0.7;
    float3 lit = v.color.rgb * (direct * sunVis + gAmbientColor.rgb * ambientK + 0.01);
    o.color = float4(lit, saturate(alpha));
    return o;
}

// Four-point star with fading arms, uv in -1..1.
float StarShape(float2 uv)
{
    float2 a = abs(uv);
    float s = exp(-a.x * 16.0 - a.y * 2.4) + exp(-a.y * 16.0 - a.x * 2.4);
    float2 d = float2(uv.x + uv.y, uv.x - uv.y) * 0.7071;
    float2 b = abs(d);
    s += 0.35 * (exp(-b.x * 18.0 - b.y * 4.0) + exp(-b.y * 18.0 - b.x * 4.0));
    return s;
}

float4 PSMain(VSOut i) : SV_Target
{
    float r2 = dot(i.uv, i.uv);
    float alpha = i.color.a;
    float3 rgb = i.color.rgb;
    float softness;

    if (IsAdditive(i.type))
    {
        // additive: bright core + soft halo (the quad is several times the particle size)
        float glow;
        if (i.type == PT_FIREFLY)
            glow = exp(-r2 * 120.0) * 8.0 + exp(-r2 * 14.0) * 0.6 + exp(-r2 * 4.0) * 0.08;
        else if (i.type == PT_SPORE)
            glow = exp(-r2 * 70.0) * 3.0 + exp(-r2 * 10.0) * 0.5 + exp(-r2 * 3.0) * 0.07;
        else if (i.type == PT_GLOW)
            glow = exp(-r2 * 40.0) * 2.0 + exp(-r2 * 7.0) * 0.35 + exp(-r2 * 2.5) * 0.05;
        else if (i.type == PT_EMBER)
            glow = exp(-r2 * 140.0) * 6.0 + exp(-r2 * 20.0) * 0.9 + exp(-r2 * 5.0) * 0.1;
        else if (i.type == PT_SPARKLE)
            glow = exp(-r2 * 90.0) * 3.5 + StarShape(i.uv) * 2.2 * saturate(1.0 - r2);
        else // HitSpark: streak along the quad's long axis
            glow = (exp(-i.uv.x * i.uv.x * 30.0) * saturate(1.0 - abs(i.uv.y)) + exp(-r2 * 18.0)) * 2.5;
        float sceneZ = LinearDepth(gSceneDepth.Load(int3(i.pos.xy, 0)));
        glow *= saturate((sceneZ - i.pos.w) / 0.3);
        if (glow <= 0.001) discard;
        // fog fades the emission (fogging toward the fog colour would add light)
        float3 e = rgb * glow;
        e = ApplyFog(e, i.worldPos) - ApplyFog(0.0, i.worldPos);
        return float4(max(e, 0.0), 0.0);
    }

    if (i.type == PT_MIST)
    {
        float disk = saturate(1.0 - r2);
        float n = gWaterNoise.SampleLevel(gLinearWrap, i.uv * 0.22 + i.seed * 7.31, 0).b;
        alpha *= disk * disk * lerp(0.4, 1.15, n);
        softness = 1.5;
    }
    else if (i.type == PT_SPRAY || i.type == PT_SMOKE)
    {
        // noisy soft puff; Smoke has a more ragged, denser core
        float disk = saturate(1.0 - r2);
        float n = gWaterNoise.SampleLevel(gLinearWrap, i.uv * 0.3 + i.seed * 11.7, 0).b;
        float n2 = gWaterNoise.SampleLevel(gLinearWrap, i.uv * 0.8 - i.seed * 5.3, 0).g;
        float body = i.type == PT_SMOKE ? disk * lerp(0.5, 1.2, n) * lerp(0.7, 1.1, n2) : disk * disk * lerp(0.45, 1.15, n);
        alpha *= body;
        softness = i.type == PT_SMOKE ? 0.9 : 1.2;
    }
    else if (i.type == PT_BREATH)
    {
        float disk = saturate(1.0 - r2);
        float n = gWaterNoise.SampleLevel(gLinearWrap, i.uv * 0.5 + i.seed * 3.7, 0).b;
        alpha *= disk * disk * lerp(0.35, 1.2, n);
        softness = 0.15;
    }
    else if (i.type == PT_DROPLET)
    {
        float disk = saturate(1.0 - r2);
        alpha *= disk * disk;
        softness = 0.2;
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
    else if (i.type == PT_PETAL)
    {
        // teardrop that is widest near the notched end (t = 1), with a darker midrib and a paler rim
        float x = i.uv.x;
        float tt = i.uv.y * 0.5 + 0.5;
        float w = 0.9 * sin(PI * pow(saturate(tt), 0.75)) * (0.6 + 0.4 * tt);
        float notch = smoothstep(0.8, 1.0, tt) * exp(-x * x * 40.0) * 0.55;
        float inside = w - abs(x) - notch;
        alpha *= smoothstep(0.0, 0.08, inside);
        rgb *= lerp(0.82, 1.08, tt);
        rgb = lerp(rgb, rgb * float3(1.0, 0.8, 0.86), exp(-x * x * 55.0) * 0.5);
        rgb += 0.07 * (1.0 - smoothstep(0.0, 0.18, inside));
        softness = 0.05;
    }
    else if (i.type == PT_SNOW)
    {
        // soft flake; the six-armed crystal only shows up when it is large on screen
        float r = sqrt(r2);
        float ang = atan2(i.uv.y, i.uv.x);
        float star = pow(abs(cos(3.0 * ang)), 10.0) * smoothstep(1.0, 0.15, r) * 0.7;
        alpha *= saturate(exp(-r2 * 5.5) + star) * saturate(1.0 - r2);
        softness = 0.12;
    }
    else if (i.type == PT_SAND)
    {
        float disk = saturate(1.0 - r2);
        alpha *= disk * disk;
        softness = 0.2;
    }
    else if (i.type == PT_SEED)
    {
        // pappus: thin spokes around a bright dot, hanging from a short stem
        float r = sqrt(r2);
        float ang = atan2(i.uv.y, i.uv.x);
        float spokes = pow(abs(cos(5.0 * ang)), 24.0) * smoothstep(0.85, 0.15, r) * 0.9;
        float puff = exp(-r2 * 7.0) * 0.45;
        float2 q = i.uv - float2(0.0, -0.9);
        float stem = smoothstep(0.07, 0.0, abs(i.uv.x)) * step(-0.95, i.uv.y) * step(i.uv.y, -0.05);
        float seedDot = exp(-dot(q, q) * 120.0);
        alpha *= saturate(spokes + puff + stem * 0.5 + seedDot) * saturate(1.3 - r2);
        rgb = lerp(rgb, rgb * float3(0.8, 0.75, 0.6), saturate(stem + seedDot));
        softness = 0.1;
    }
    else if (i.type == PT_BUBBLE)
    {
        // thin rim, faint body and a bright window highlight
        float r = sqrt(r2);
        float rim = smoothstep(0.72, 0.9, r) * (1.0 - smoothstep(0.9, 1.0, r));
        float2 h = i.uv - float2(-0.38, 0.38);
        float hi = exp(-dot(h, h) * 45.0);
        float2 h2 = i.uv - float2(0.4, -0.45);
        float hi2 = exp(-dot(h2, h2) * 80.0) * 0.4;
        float body = 0.07 * (1.0 - smoothstep(0.85, 0.95, r));
        alpha *= saturate(rim * 0.75 + body + hi + hi2);
        rgb = rgb * (1.0 + 2.0 * (hi + hi2) + 0.4 * rim);
        softness = 0.08;
    }
    else if (i.type == PT_POLLEN || i.type == PT_DUST)
    {
        alpha *= exp(-r2 * 3.5) * saturate(1.0 - r2);
        softness = 0.1;
    }
    else if (i.type == PT_HEART)
    {
        // implicit heart curve (x^2+y^2-1)^3 - x^2 y^3 = 0
        float2 q = float2(i.uv.x * 1.18, i.uv.y * 1.12 + 0.12);
        float f = pow(q.x * q.x + q.y * q.y - 1.0, 3.0) - q.x * q.x * q.y * q.y * q.y;
        float inside = smoothstep(0.03, -0.03, f);
        float rimK = smoothstep(-0.25, 0.0, f);                 // darker toward the edge
        float2 hq = i.uv - float2(-0.4, 0.4);
        float shine = exp(-dot(hq, hq) * 18.0);
        rgb = rgb * (1.0 - 0.28 * rimK) + shine * 0.35;
        alpha *= inside;
        softness = 0.05;
    }
    else if (i.type == PT_TUMBLEWEED)
    {
        // ball of tangled twigs: crossing rings and spokes, see-through in places
        float r = sqrt(r2);
        float ang = atan2(i.uv.y, i.uv.x);
        float rings = pow(abs(sin(r * 16.0 + i.seed * 9.0 + sin(ang * 3.0) * 1.2)), 6.0);
        float spokes = pow(abs(sin(ang * 6.0 + r * 5.0 + i.seed * 13.0)), 5.0);
        float chords = pow(abs(sin((i.uv.x * 0.8 + i.uv.y * 0.6) * 11.0 + i.seed * 21.0)), 8.0);
        float twigs = saturate(rings * 0.55 + spokes * 0.5 + chords * 0.5);
        alpha *= smoothstep(1.0, 0.82, r) * saturate(twigs * 1.15 + 0.12 * (1.0 - r));
        rgb *= 0.75 + 0.5 * twigs - 0.25 * r;
        softness = 0.15;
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
