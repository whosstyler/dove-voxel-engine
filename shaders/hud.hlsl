// HUD / game UI: screen-space quads (rounded rects, soft shadows, block-texture icons, bitmap-font glyphs,
// item sprites from an atlas, UI images). Vertex positions are in pixels; colours arrive already linear
// (the back buffer RTV is sRGB).

cbuffer HudCB : register(b1)
{
    float2 gHudScreen;
    float2 gHudPad;
};

Texture2DArray<float4> gBlockTex : register(t0);
Texture2D<float> gFont : register(t1);
Texture2D<float4> gAtlas : register(t2); // item sprite atlas (sRGB view)
Texture2D<float4> gImage : register(t3); // UiImage (sRGB view)
SamplerState gHudSampler : register(s5); // point, clamp
SamplerState gHudLinear : register(s6);  // bilinear, clamp

static const float2 FONT_TEX_SIZE = float2(128.0, 48.0);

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

// "Sharp bilinear": keeps texels crisp at any (also fractional) scale and only blends inside the one screen
// pixel around a texel edge. dUV = fwidth(uv).
float2 SharpUV(float2 uv, float2 texSize, float2 dUV)
{
    float2 t = uv * texSize;
    float2 fw = max(dUV * texSize, 1e-4);
    float2 base = floor(t);
    float2 cd = (t - base) - 0.5;
    float2 range = max(0.5 - 0.5 * fw, 0.0);
    float2 f = (cd - clamp(cd, -range, range)) / fw + 0.5;
    return (base + f) / texSize;
}

float4 PSMain(VSOut i) : SV_Target
{
    int kind = (int)(i.params.x + 0.5);
    float4 c = i.color;
    float2 dUV = fwidth(i.uv);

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
        c.a *= gFont.SampleLevel(gHudLinear, SharpUV(i.uv, FONT_TEX_SIZE, dUV), 0);
    }
    else if (kind == 3) // soft shadow of a rounded box (params.w = softness in px; quad is expanded by 2*softness)
    {
        float2 p = (i.uv - 0.5) * i.size;
        float s = max(i.params.w, 1.0);
        float d = SdRoundBox(p, i.size * 0.5 - s, i.params.z);
        float a = 1.0 - smoothstep(-s, s, d);
        c.a *= a * a;
    }
    else if (kind == 4) // item sprite from the atlas
    {
        float2 sz;
        gAtlas.GetDimensions(sz.x, sz.y);
        float4 t = gAtlas.SampleLevel(gHudLinear, SharpUV(i.uv, sz, dUV), 0);
        c = float4(t.rgb * c.rgb, t.a * c.a);
    }
    else // 5: UiImage, optionally masked by a rounded box (params.z = radius, 0 = none)
    {
        float2 sz;
        gImage.GetDimensions(sz.x, sz.y);
        float4 t = gImage.SampleLevel(gHudLinear, SharpUV(i.uv, sz, dUV), 0);
        c = float4(t.rgb * c.rgb, t.a * c.a);
        if (i.params.z > 0.0)
        {
            float2 p = (i.uv - 0.5) * i.size;
            c.a *= saturate(0.5 - SdRoundBox(p, i.size * 0.5, i.params.z));
        }
    }
    if (c.a <= 0.002) discard;
    return c;
}
