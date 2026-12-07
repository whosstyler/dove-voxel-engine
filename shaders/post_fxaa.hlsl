// FXAA 3.11 (quality preset ~12 search steps) on the sRGB-encoded LDR image, then the crosshair.
// Writes linear colour: the back buffer view is sRGB and performs the encode.
#include "post_common.hlsli"

Texture2D<float4> gLdr : register(t0);

float FxLuma(float3 c) { return dot(c, float3(0.299, 0.587, 0.114)); }

float FxLumaAt(float2 uv) { return FxLuma(gLdr.SampleLevel(gLinearClamp, uv, 0).rgb); }

float3 FXAA(float2 uv)
{
    float2 rcp2 = gScreenSize.zw;
    float3 rgbM = gLdr.SampleLevel(gLinearClamp, uv, 0).rgb;
    float lumaM = FxLuma(rgbM);
    float lumaS = FxLumaAt(uv + float2(0, 1) * rcp2);
    float lumaN = FxLumaAt(uv + float2(0, -1) * rcp2);
    float lumaW = FxLumaAt(uv + float2(-1, 0) * rcp2);
    float lumaE = FxLumaAt(uv + float2(1, 0) * rcp2);

    float rangeMax = max(max(lumaN, lumaS), max(max(lumaW, lumaE), lumaM));
    float rangeMin = min(min(lumaN, lumaS), min(min(lumaW, lumaE), lumaM));
    float range = rangeMax - rangeMin;
    if (range < max(0.0312, rangeMax * 0.125)) return rgbM;

    float lumaNW = FxLumaAt(uv + float2(-1, -1) * rcp2);
    float lumaNE = FxLumaAt(uv + float2(1, -1) * rcp2);
    float lumaSW = FxLumaAt(uv + float2(-1, 1) * rcp2);
    float lumaSE = FxLumaAt(uv + float2(1, 1) * rcp2);

    float lumaNS = lumaN + lumaS;
    float lumaWE = lumaW + lumaE;
    float lumaNWSW = lumaNW + lumaSW;
    float lumaNESE = lumaNE + lumaSE;
    float lumaNWNE = lumaNW + lumaNE;
    float lumaSWSE = lumaSW + lumaSE;

    // Second-derivative edge detectors: horizontal edges vs vertical edges.
    float edgeHorz = abs(-2.0 * lumaW + lumaNWSW) + abs(-2.0 * lumaM + lumaNS) * 2.0 + abs(-2.0 * lumaE + lumaNESE);
    float edgeVert = abs(-2.0 * lumaN + lumaNWNE) + abs(-2.0 * lumaM + lumaWE) * 2.0 + abs(-2.0 * lumaS + lumaSWSE);
    bool horzSpan = edgeHorz >= edgeVert;

    float lengthSign = horzSpan ? rcp2.y : rcp2.x;
    float luma1 = horzSpan ? lumaN : lumaW; // neighbour on the negative side across the edge
    float luma2 = horzSpan ? lumaS : lumaE; // ... and the positive side
    float gradient1 = luma1 - lumaM;
    float gradient2 = luma2 - lumaM;
    bool is1Steepest = abs(gradient1) >= abs(gradient2);
    float gradientScaled = 0.25 * max(abs(gradient1), abs(gradient2));
    float lumaLocalAverage;
    if (is1Steepest)
    {
        lengthSign = -lengthSign;
        lumaLocalAverage = 0.5 * (luma1 + lumaM);
    }
    else
    {
        lumaLocalAverage = 0.5 * (luma2 + lumaM);
    }

    // Sub-pixel aliasing test.
    float lumaAverage = (1.0 / 12.0) * (2.0 * (lumaNS + lumaWE) + lumaNWSW + lumaNESE);
    float subpixC = saturate(abs(lumaAverage - lumaM) / range);
    float subpixF = (-2.0 * subpixC + 3.0) * subpixC * subpixC;
    float subpixH = subpixF * subpixF * 0.75;

    float2 currentUv = uv;
    if (horzSpan) currentUv.y += lengthSign * 0.5;
    else currentUv.x += lengthSign * 0.5;

    float2 offset = horzSpan ? float2(rcp2.x, 0.0) : float2(0.0, rcp2.y);
    float2 uv1 = currentUv - offset;
    float2 uv2 = currentUv + offset;
    float lumaEnd1 = FxLumaAt(uv1) - lumaLocalAverage;
    float lumaEnd2 = FxLumaAt(uv2) - lumaLocalAverage;
    bool reached1 = abs(lumaEnd1) >= gradientScaled;
    bool reached2 = abs(lumaEnd2) >= gradientScaled;
    bool reachedBoth = reached1 && reached2;
    if (!reached1) uv1 -= offset;
    if (!reached2) uv2 += offset;

    const float STEPS[10] = {1.5, 2.0, 2.0, 2.0, 2.0, 2.0, 2.0, 2.0, 4.0, 8.0};
    if (!reachedBoth)
    {
        [unroll]
        for (int i = 0; i < 10; ++i)
        {
            if (!reached1)
            {
                lumaEnd1 = FxLumaAt(uv1) - lumaLocalAverage;
                reached1 = abs(lumaEnd1) >= gradientScaled;
            }
            if (!reached2)
            {
                lumaEnd2 = FxLumaAt(uv2) - lumaLocalAverage;
                reached2 = abs(lumaEnd2) >= gradientScaled;
            }
            reachedBoth = reached1 && reached2;
            if (!reached1) uv1 -= offset * STEPS[i];
            if (!reached2) uv2 += offset * STEPS[i];
            if (reachedBoth) break;
        }
    }

    float dist1 = horzSpan ? (uv.x - uv1.x) : (uv.y - uv1.y);
    float dist2 = horzSpan ? (uv2.x - uv.x) : (uv2.y - uv.y);
    bool isDirection1 = dist1 < dist2;
    float distFinal = min(dist1, dist2);
    float edgeThickness = dist1 + dist2;
    float pixelOffset = -distFinal / edgeThickness + 0.5;

    bool isLumaCenterSmaller = lumaM < lumaLocalAverage;
    bool correctVariation = ((isDirection1 ? lumaEnd1 : lumaEnd2) < 0.0) != isLumaCenterSmaller;
    float finalOffset = correctVariation ? pixelOffset : 0.0;
    finalOffset = max(finalOffset, subpixH);

    float2 finalUv = uv;
    if (horzSpan) finalUv.y += finalOffset * lengthSign;
    else finalUv.x += finalOffset * lengthSign;
    return gLdr.SampleLevel(gLinearClamp, finalUv, 0).rgb;
}

// Plus-shaped crosshair at the screen centre: inverted colour core with a dark outline.
float3 Crosshair(float3 col, float2 pix)
{
    float scale = max(1.0, round(gScreenSize.y / 540.0));
    float2 d = abs(pix - gScreenSize.xy * 0.5);
    float thick = scale;          // half thickness in pixels (-> 2*scale px wide arm)
    float arm = 9.0 * scale;
    float outline = max(1.0, scale * 0.5 + 0.5);

    bool coreH = d.x <= arm && d.y <= thick;
    bool coreV = d.y <= arm && d.x <= thick;
    bool core = coreH || coreV;
    bool outH = d.x <= arm + outline && d.y <= thick + outline;
    bool outV = d.y <= arm + outline && d.x <= thick + outline;
    bool outl = outH || outV;

    if (core)
    {
        float3 inv = 1.0 - col;
        float l = FxLuma(col);
        // Mid-grey backgrounds would make the inverted colour invisible: push towards white there.
        return lerp(inv, float3(1, 1, 1), saturate(1.0 - abs(l - 0.5) * 5.0));
    }
    if (outl) return col * 0.25;
    return col;
}

float4 PSMain(PostVSOut i) : SV_Target
{
    float3 c = FXAA(i.uv);
    c = Crosshair(c, i.pos.xy);
    return float4(SRGBToLinear(saturate(c)), 1.0);
}
