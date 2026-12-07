// HUD: screen-space quads (rounded rects, soft shadows, block-texture icons, bitmap-font glyphs).
// Vertex positions are in pixels; colours arrive already linear (the back buffer RTV is sRGB).

cbuffer HudCB : register(b1)
{
    float2 gHudScreen;
    float2 gHudPad;
};

Texture2DArray<float4> gBlockTex : register(t0);
Texture2D<float> gFont : register(t1);
SamplerState gHudSampler : register(s5); // point, clamp

struct VSIn
{
    float2 pos : POSITION;
    float2 uv : TEXCOORD0;
    float4 color : COLOR0;
    float4 params : TEXCOORD1; // kind, layer, radius, border/softness
    float2 size : TEXCOORD2;   // quad size in pixels (rounded rects)
};

struct VSOut
{
    float4 pos : SV_Position;
    float2 uv : TEXCOORD0;
    float4 color : COLOR0;
    nointerpolation float4 params : TEXCOORD1;
    nointerpolation float2 size : TEXCOORD2;
};

VSOut VSMain(VSIn i)
{
    VSOut o;
    o.pos = float4(i.pos.x / gHudScreen.x * 2.0 - 1.0, 1.0 - i.pos.y / gHudScreen.y * 2.0, 0.0, 1.0);
    o.uv = i.uv;
    o.color = i.color;
    o.params = i.params;
    o.size = i.size;
    return o;
}

float SdRoundBox(float2 p, float2 halfSize, float r)
{
    float2 q = abs(p) - halfSize + r;
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}

float4 PSMain(VSOut i) : SV_Target
{
    int kind = (int)(i.params.x + 0.5);
    float4 c = i.color;

    if (kind == 0) // rounded rect, filled or ring (params.w = ring width in px)
    {
        float2 p = (i.uv - 0.5) * i.size;
        float d = SdRoundBox(p, i.size * 0.5, i.params.z);
        float a = saturate(0.5 - d);
        if (i.params.w > 0.0)
            a *= 1.0 - saturate(0.5 - (d + i.params.w));
        c.a *= a;
    }
    else if (kind == 1) // block texture (point sampled), tint in colour.rgb
    {
        float4 t = gBlockTex.SampleLevel(gHudSampler, float3(i.uv, i.params.y), 0);
        if (t.a < 0.15) discard;
        c = float4(t.rgb * c.rgb, c.a);
    }
    else if (kind == 2) // font glyph
    {
        c.a *= gFont.SampleLevel(gHudSampler, i.uv, 0);
    }
    else // 3: soft shadow of a rounded box (params.w = softness in px; quad is expanded by 2*softness)
    {
        float2 p = (i.uv - 0.5) * i.size;
        float s = max(i.params.w, 1.0);
        float d = SdRoundBox(p, i.size * 0.5 - s, i.params.z);
        float a = 1.0 - smoothstep(-s, s, d);
        c.a *= a * a;
    }
    if (c.a <= 0.002) discard;
    return c;
}
