// HUD renderer: hotbar with isometric block icons, block-name popup, F3 debug overlay with a built-in 8x8 font.
// Everything is a batch of screen-space quads drawn with one draw call (shaders/hud.hlsl).
#include "render/Hud.h"

#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "core/Log.h"
#include "render/ShaderUtil.h"

using Microsoft::WRL::ComPtr;

namespace
{
// Classic public-domain 8x8 font, ASCII 32..126, one byte per row, bit 0 = leftmost pixel.
const unsigned char FONT8X8[95][8] = {
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, {0x18, 0x3C, 0x3C, 0x18, 0x18, 0x00, 0x18, 0x00},
    {0x36, 0x36, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, {0x36, 0x36, 0x7F, 0x36, 0x7F, 0x36, 0x36, 0x00},
    {0x0C, 0x3E, 0x03, 0x1E, 0x30, 0x1F, 0x0C, 0x00}, {0x00, 0x63, 0x33, 0x18, 0x0C, 0x66, 0x63, 0x00},
    {0x1C, 0x36, 0x1C, 0x6E, 0x3B, 0x33, 0x6E, 0x00}, {0x06, 0x06, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00},
    {0x18, 0x0C, 0x06, 0x06, 0x06, 0x0C, 0x18, 0x00}, {0x06, 0x0C, 0x18, 0x18, 0x18, 0x0C, 0x06, 0x00},
    {0x00, 0x66, 0x3C, 0xFF, 0x3C, 0x66, 0x00, 0x00}, {0x00, 0x0C, 0x0C, 0x3F, 0x0C, 0x0C, 0x00, 0x00},
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C, 0x06}, {0x00, 0x00, 0x00, 0x3F, 0x00, 0x00, 0x00, 0x00},
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C, 0x00}, {0x60, 0x30, 0x18, 0x0C, 0x06, 0x03, 0x01, 0x00},
    {0x3E, 0x63, 0x73, 0x7B, 0x6F, 0x67, 0x3E, 0x00}, {0x0C, 0x0E, 0x0C, 0x0C, 0x0C, 0x0C, 0x3F, 0x00},
    {0x1E, 0x33, 0x30, 0x1C, 0x06, 0x33, 0x3F, 0x00}, {0x1E, 0x33, 0x30, 0x1C, 0x30, 0x33, 0x1E, 0x00},
    {0x38, 0x3C, 0x36, 0x33, 0x7F, 0x30, 0x78, 0x00}, {0x3F, 0x03, 0x1F, 0x30, 0x30, 0x33, 0x1E, 0x00},
    {0x1C, 0x06, 0x03, 0x1F, 0x33, 0x33, 0x1E, 0x00}, {0x3F, 0x33, 0x30, 0x18, 0x0C, 0x0C, 0x0C, 0x00},
    {0x1E, 0x33, 0x33, 0x1E, 0x33, 0x33, 0x1E, 0x00}, {0x1E, 0x33, 0x33, 0x3E, 0x30, 0x18, 0x0E, 0x00},
    {0x00, 0x0C, 0x0C, 0x00, 0x00, 0x0C, 0x0C, 0x00}, {0x00, 0x0C, 0x0C, 0x00, 0x00, 0x0C, 0x0C, 0x06},
    {0x18, 0x0C, 0x06, 0x03, 0x06, 0x0C, 0x18, 0x00}, {0x00, 0x00, 0x3F, 0x00, 0x00, 0x3F, 0x00, 0x00},
    {0x06, 0x0C, 0x18, 0x30, 0x18, 0x0C, 0x06, 0x00}, {0x1E, 0x33, 0x30, 0x18, 0x0C, 0x00, 0x0C, 0x00},
    {0x3E, 0x63, 0x7B, 0x7B, 0x7B, 0x03, 0x1E, 0x00}, {0x0C, 0x1E, 0x33, 0x33, 0x3F, 0x33, 0x33, 0x00},
    {0x3F, 0x66, 0x66, 0x3E, 0x66, 0x66, 0x3F, 0x00}, {0x3C, 0x66, 0x03, 0x03, 0x03, 0x66, 0x3C, 0x00},
    {0x1F, 0x36, 0x66, 0x66, 0x66, 0x36, 0x1F, 0x00}, {0x7F, 0x46, 0x16, 0x1E, 0x16, 0x46, 0x7F, 0x00},
    {0x7F, 0x46, 0x16, 0x1E, 0x16, 0x06, 0x0F, 0x00}, {0x3C, 0x66, 0x03, 0x03, 0x73, 0x66, 0x7C, 0x00},
    {0x33, 0x33, 0x33, 0x3F, 0x33, 0x33, 0x33, 0x00}, {0x1E, 0x0C, 0x0C, 0x0C, 0x0C, 0x0C, 0x1E, 0x00},
    {0x78, 0x30, 0x30, 0x30, 0x33, 0x33, 0x1E, 0x00}, {0x67, 0x66, 0x36, 0x1E, 0x36, 0x66, 0x67, 0x00},
    {0x0F, 0x06, 0x06, 0x06, 0x46, 0x66, 0x7F, 0x00}, {0x63, 0x77, 0x7F, 0x7F, 0x6B, 0x63, 0x63, 0x00},
    {0x63, 0x67, 0x6F, 0x7B, 0x73, 0x63, 0x63, 0x00}, {0x1C, 0x36, 0x63, 0x63, 0x63, 0x36, 0x1C, 0x00},
    {0x3F, 0x66, 0x66, 0x3E, 0x06, 0x06, 0x0F, 0x00}, {0x1E, 0x33, 0x33, 0x33, 0x3B, 0x1E, 0x38, 0x00},
    {0x3F, 0x66, 0x66, 0x3E, 0x36, 0x66, 0x67, 0x00}, {0x1E, 0x33, 0x07, 0x0E, 0x38, 0x33, 0x1E, 0x00},
    {0x3F, 0x2D, 0x0C, 0x0C, 0x0C, 0x0C, 0x1E, 0x00}, {0x33, 0x33, 0x33, 0x33, 0x33, 0x33, 0x3F, 0x00},
    {0x33, 0x33, 0x33, 0x33, 0x33, 0x1E, 0x0C, 0x00}, {0x63, 0x63, 0x63, 0x6B, 0x7F, 0x77, 0x63, 0x00},
    {0x63, 0x63, 0x36, 0x1C, 0x1C, 0x36, 0x63, 0x00}, {0x33, 0x33, 0x33, 0x1E, 0x0C, 0x0C, 0x1E, 0x00},
    {0x7F, 0x63, 0x31, 0x18, 0x4C, 0x66, 0x7F, 0x00}, {0x1E, 0x06, 0x06, 0x06, 0x06, 0x06, 0x1E, 0x00},
    {0x03, 0x06, 0x0C, 0x18, 0x30, 0x60, 0x40, 0x00}, {0x1E, 0x18, 0x18, 0x18, 0x18, 0x18, 0x1E, 0x00},
    {0x08, 0x1C, 0x36, 0x63, 0x00, 0x00, 0x00, 0x00}, {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF},
    {0x0C, 0x0C, 0x18, 0x00, 0x00, 0x00, 0x00, 0x00}, {0x00, 0x00, 0x1E, 0x30, 0x3E, 0x33, 0x6E, 0x00},
    {0x07, 0x06, 0x06, 0x3E, 0x66, 0x66, 0x3B, 0x00}, {0x00, 0x00, 0x1E, 0x33, 0x03, 0x33, 0x1E, 0x00},
    {0x38, 0x30, 0x30, 0x3E, 0x33, 0x33, 0x6E, 0x00}, {0x00, 0x00, 0x1E, 0x33, 0x3F, 0x03, 0x1E, 0x00},
    {0x1C, 0x36, 0x06, 0x0F, 0x06, 0x06, 0x0F, 0x00}, {0x00, 0x00, 0x6E, 0x33, 0x33, 0x3E, 0x30, 0x1F},
    {0x07, 0x06, 0x36, 0x6E, 0x66, 0x66, 0x67, 0x00}, {0x0C, 0x00, 0x0E, 0x0C, 0x0C, 0x0C, 0x1E, 0x00},
    {0x30, 0x00, 0x30, 0x30, 0x30, 0x33, 0x33, 0x1E}, {0x07, 0x06, 0x66, 0x36, 0x1E, 0x36, 0x67, 0x00},
    {0x0E, 0x0C, 0x0C, 0x0C, 0x0C, 0x0C, 0x1E, 0x00}, {0x00, 0x00, 0x33, 0x7F, 0x7F, 0x6B, 0x63, 0x00},
    {0x00, 0x00, 0x1F, 0x33, 0x33, 0x33, 0x33, 0x00}, {0x00, 0x00, 0x1E, 0x33, 0x33, 0x33, 0x1E, 0x00},
    {0x00, 0x00, 0x3B, 0x66, 0x66, 0x3E, 0x06, 0x0F}, {0x00, 0x00, 0x6E, 0x33, 0x33, 0x3E, 0x30, 0x78},
    {0x00, 0x00, 0x3B, 0x6E, 0x66, 0x06, 0x0F, 0x00}, {0x00, 0x00, 0x3E, 0x03, 0x1E, 0x30, 0x1F, 0x00},
    {0x08, 0x0C, 0x3E, 0x0C, 0x0C, 0x2C, 0x18, 0x00}, {0x00, 0x00, 0x33, 0x33, 0x33, 0x33, 0x6E, 0x00},
    {0x00, 0x00, 0x33, 0x33, 0x33, 0x1E, 0x0C, 0x00}, {0x00, 0x00, 0x63, 0x6B, 0x7F, 0x7F, 0x36, 0x00},
    {0x00, 0x00, 0x63, 0x36, 0x1C, 0x36, 0x63, 0x00}, {0x00, 0x00, 0x33, 0x33, 0x33, 0x3E, 0x30, 0x1F},
    {0x00, 0x00, 0x3F, 0x19, 0x0C, 0x26, 0x3F, 0x00}, {0x38, 0x0C, 0x0C, 0x07, 0x0C, 0x0C, 0x38, 0x00},
    {0x18, 0x18, 0x18, 0x00, 0x18, 0x18, 0x18, 0x00}, {0x07, 0x0C, 0x0C, 0x38, 0x0C, 0x0C, 0x07, 0x00},
    {0x6E, 0x3B, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},
};

constexpr int FONT_COLS = 16;
constexpr int FONT_ROWS = 6;
constexpr int FONT_TEX_W = FONT_COLS * 8;
constexpr int FONT_TEX_H = FONT_ROWS * 8;
constexpr int GLYPH_ADVANCE = 7; // glyph cells are 8 wide but the ink uses at most 7 columns
constexpr size_t MAX_VERTS = 24576;

struct Vtx
{
    float x, y, u, v;
    float r, g, b, a;
    float kind, layer, radius, border;
    float w, h;
};

struct HudCBData
{
    float screenW, screenH, pad0, pad1;
};

struct Col
{
    float r, g, b, a;
};

// UI colours are written as sRGB (what you see); the sRGB back buffer wants linear.
Col Srgb(float r, float g, float b, float a = 1.0f)
{
    return {std::pow(r, 2.2f), std::pow(g, 2.2f), std::pow(b, 2.2f), a};
}

float Saturate(float x) { return std::max(0.0f, std::min(1.0f, x)); }
float HudSmooth(float a, float b, float x)
{
    float t = Saturate((x - a) / (b - a));
    return t * t * (3.0f - 2.0f * t);
}

const char* FacingName(float yaw)
{
    // forward = (sin yaw, cos yaw) on (x, z): yaw 0 looks along +Z.
    float deg = std::fmod(yaw * 57.2957795f, 360.0f);
    if (deg < 0.0f) deg += 360.0f;
    static const char* names[8] = {"South (+Z)",     "South-West (+Z -X)", "West (-X)",       "North-West (-Z -X)",
                                   "North (-Z)",     "North-East (-Z +X)", "East (+X)",       "South-East (+Z +X)"};
    // yaw increases towards +X (east): 90 deg = east, so the compass runs S, SE, E, ...
    static const char* byYaw[8] = {names[0], names[7], names[6], names[5], names[4], names[3], names[2], names[1]};
    return byYaw[static_cast<int>((deg + 22.5f) / 45.0f) & 7];
}
} // namespace

struct HudRenderer::Impl
{
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11InputLayout> layout;
    ComPtr<ID3D11Buffer> vb;
    ComPtr<ID3D11Buffer> cb;
    ComPtr<ID3D11ShaderResourceView> fontSrv;
    ComPtr<ID3D11SamplerState> sampler;
    ComPtr<ID3D11BlendState> blend;
    ComPtr<ID3D11RasterizerState> raster;
    ComPtr<ID3D11DepthStencilState> depth;
    ID3D11ShaderResourceView* blockTex = nullptr; // not owned
    bool shadersOk = false;

    std::vector<Vtx> verts;

    // Selected-slot / block change tracking for the animations.
    int lastSlot = -1;
    BlockId lastBlock = BlockId::Air;
    float changeTime = -100.0f;

    // ---- batching helpers -------------------------------------------------------------------------------
    void Quad(const float px[4], const float py[4], const float u[4], const float v[4], Col c, float kind,
              float layer, float radius, float border, float w, float h)
    {
        if (verts.size() + 6 > MAX_VERTS) return;
        static const int order[6] = {0, 1, 2, 0, 2, 3};
        for (int k : order)
            verts.push_back({px[k], py[k], u[k], v[k], c.r, c.g, c.b, c.a, kind, layer, radius, border, w, h});
    }

    void Rect(float x, float y, float w, float h, Col c, float kind, float layer, float radius, float border,
              float u0 = 0.0f, float v0 = 0.0f, float u1 = 1.0f, float v1 = 1.0f)
    {
        float px[4] = {x, x + w, x + w, x};
        float py[4] = {y, y, y + h, y + h};
        float u[4] = {u0, u1, u1, u0};
        float v[4] = {v0, v0, v1, v1};
        Quad(px, py, u, v, c, kind, layer, radius, border, w, h);
    }

    void RoundRect(float x, float y, float w, float h, float radius, Col c, float ring = 0.0f)
    {
        Rect(x, y, w, h, c, 0.0f, 0.0f, radius, ring);
    }

    void SoftShadow(float x, float y, float w, float h, float radius, float soft, Col c)
    {
        Rect(x - soft, y - soft, w + 2 * soft, h + 2 * soft, c, 3.0f, 0.0f, radius, soft);
    }

    float TextWidth(const char* s, int scale) const { return static_cast<float>(std::strlen(s) * GLYPH_ADVANCE * scale); }

    void Text(float x, float y, const char* s, int scale, Col c)
    {
        float sz = static_cast<float>(8 * scale);
        for (; *s; ++s, x += static_cast<float>(GLYPH_ADVANCE * scale))
        {
            int ch = static_cast<unsigned char>(*s);
            if (ch <= 32 || ch > 126) continue;
            int idx = ch - 32;
            float u0 = static_cast<float>((idx % FONT_COLS) * 8) / FONT_TEX_W;
            float v0 = static_cast<float>((idx / FONT_COLS) * 8) / FONT_TEX_H;
            Rect(x, y, sz, sz, c, 2.0f, 0.0f, 0.0f, 0.0f, u0, v0, u0 + 8.0f / FONT_TEX_W, v0 + 8.0f / FONT_TEX_H);
        }
    }

    void TextShadowed(float x, float y, const char* s, int scale, Col c)
    {
        Text(x + scale, y + scale, s, scale, Srgb(0.0f, 0.0f, 0.0f, c.a * 0.75f));
        Text(x, y, s, scale, c);
    }

    // One textured isometric cube / flat sprite centred at (cx, cy) with "radius" r (centre to top corner).
    void BlockIcon(BlockId id, float cx, float cy, float r)
    {
        if (id == BlockId::Air) return;
        const BlockInfo& info = GetBlockInfo(id);
        const Col white = {1, 1, 1, 1};
        Col foliage = Srgb(0.50f, 0.76f, 0.28f);

        if (info.render == RenderType::Cross)
        {
            float s = r * 1.55f;
            Col tint = (id == BlockId::TallGrass) ? foliage : white;
            Rect(cx - s * 0.5f, cy - s * 0.5f, s, s, tint, 1.0f, static_cast<float>(info.tex[FACE_POS_Z]), 0, 0);
            return;
        }

        const float k = 0.8660254f;
        // Hexagon corners relative to the centre.
        const float topX = 0, topY = -r;
        const float urX = k * r, urY = -0.5f * r;
        const float lrX = k * r, lrY = 0.5f * r;
        const float botX = 0, botY = r;
        const float llX = -k * r, llY = 0.5f * r;
        const float ulX = -k * r, ulY = -0.5f * r;

        auto face = [&](Face f, const float xs[4], const float ys[4], float shade)
        {
            Col tint = {shade, shade, shade, 1.0f};
            if (info.foliageFaces & (1u << f))
            {
                tint.r *= foliage.r;
                tint.g *= foliage.g;
                tint.b *= foliage.b;
            }
            float px[4], py[4];
            for (int i = 0; i < 4; ++i)
            {
                px[i] = cx + xs[i];
                py[i] = cy + ys[i];
            }
            const float u[4] = {0, 1, 1, 0};
            const float v[4] = {0, 0, 1, 1};
            Quad(px, py, u, v, tint, 1.0f, static_cast<float>(info.tex[f]), 0, 0, 0, 0);
        };
        // Top: UL, top, UR, centre.
        {
            const float xs[4] = {ulX, topX, urX, 0};
            const float ys[4] = {ulY, topY, urY, 0};
            face(FACE_POS_Y, xs, ys, 1.0f);
        }
        // Left side (+Z): UL, centre, bottom, LL.
        {
            const float xs[4] = {ulX, 0, botX, llX};
            const float ys[4] = {ulY, 0, botY, llY};
            face(FACE_POS_Z, xs, ys, 0.78f);
        }
        // Right side (+X): centre, UR, LR, bottom.
        {
            const float xs[4] = {0, urX, lrX, botX};
            const float ys[4] = {0, urY, lrY, botY};
            face(FACE_POS_X, xs, ys, 0.56f);
        }
    }

    // ---- shaders ----------------------------------------------------------------------------------------
    bool CompileShaders(ID3D11Device* device)
    {
        ComPtr<ID3D11VertexShader> nvs;
        ComPtr<ID3D11PixelShader> nps;
        ComPtr<ID3DBlob> code;
        bool ok = CreateVertexShader(device, L"hud.hlsl", "VSMain", nvs.GetAddressOf(), code.GetAddressOf());
        ok = CreatePixelShader(device, L"hud.hlsl", "PSMain", nps.GetAddressOf()) && ok;
        if (!ok) return false;

        static const D3D11_INPUT_ELEMENT_DESC elems[] = {
            {"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 32, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 2, DXGI_FORMAT_R32G32_FLOAT, 0, 48, D3D11_INPUT_PER_VERTEX_DATA, 0},
        };
        ComPtr<ID3D11InputLayout> nl;
        if (FAILED(device->CreateInputLayout(elems, 5, code->GetBufferPointer(), code->GetBufferSize(),
                                             nl.GetAddressOf())))
        {
            LogError("HUD: CreateInputLayout failed");
            return false;
        }
        vs = nvs;
        ps = nps;
        layout = nl;
        shadersOk = true;
        return true;
    }
};

HudRenderer::HudRenderer() : m(std::make_unique<Impl>()) {}
HudRenderer::~HudRenderer() = default;

bool HudRenderer::Init(ID3D11Device* device, ID3D11ShaderResourceView* blockTextures)
{
    m->blockTex = blockTextures;
    m->verts.reserve(MAX_VERTS);

    if (!m->CompileShaders(device)) return false;

    // Dynamic vertex buffer + constant buffer.
    D3D11_BUFFER_DESC bd = {};
    bd.ByteWidth = static_cast<UINT>(MAX_VERTS * sizeof(Vtx));
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(device->CreateBuffer(&bd, nullptr, m->vb.ReleaseAndGetAddressOf()))) return false;
    bd.ByteWidth = sizeof(HudCBData);
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    if (FAILED(device->CreateBuffer(&bd, nullptr, m->cb.ReleaseAndGetAddressOf()))) return false;

    // Font atlas: 16x6 cells of 8x8 pixels, R8.
    std::vector<unsigned char> px(FONT_TEX_W * FONT_TEX_H, 0);
    for (int i = 0; i < 95; ++i)
    {
        int ox = (i % FONT_COLS) * 8, oy = (i / FONT_COLS) * 8;
        for (int row = 0; row < 8; ++row)
            for (int col = 0; col < 8; ++col)
                if (FONT8X8[i][row] & (1 << col)) px[(oy + row) * FONT_TEX_W + ox + col] = 255;
    }
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = FONT_TEX_W;
    td.Height = FONT_TEX_H;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA sd = {px.data(), FONT_TEX_W, 0};
    ComPtr<ID3D11Texture2D> tex;
    if (FAILED(device->CreateTexture2D(&td, &sd, tex.GetAddressOf()))) return false;
    if (FAILED(device->CreateShaderResourceView(tex.Get(), nullptr, m->fontSrv.ReleaseAndGetAddressOf()))) return false;

    D3D11_SAMPLER_DESC ss = {};
    ss.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    ss.AddressU = ss.AddressV = ss.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    ss.MaxLOD = D3D11_FLOAT32_MAX;
    ss.ComparisonFunc = D3D11_COMPARISON_NEVER;
    if (FAILED(device->CreateSamplerState(&ss, m->sampler.ReleaseAndGetAddressOf()))) return false;

    D3D11_BLEND_DESC bld = {};
    bld.RenderTarget[0].BlendEnable = TRUE;
    bld.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
    bld.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    bld.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    bld.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    bld.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    bld.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    bld.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    if (FAILED(device->CreateBlendState(&bld, m->blend.ReleaseAndGetAddressOf()))) return false;

    D3D11_RASTERIZER_DESC rd = {};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    if (FAILED(device->CreateRasterizerState(&rd, m->raster.ReleaseAndGetAddressOf()))) return false;

    D3D11_DEPTH_STENCIL_DESC dd = {};
    dd.DepthEnable = FALSE;
    dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    dd.DepthFunc = D3D11_COMPARISON_ALWAYS;
    if (FAILED(device->CreateDepthStencilState(&dd, m->depth.ReleaseAndGetAddressOf()))) return false;
    return true;
}

bool HudRenderer::ReloadShaders(ID3D11Device* device) { return m->CompileShaders(device); }

void HudRenderer::Shutdown()
{
    m->vs.Reset();
    m->ps.Reset();
    m->layout.Reset();
    m->vb.Reset();
    m->cb.Reset();
    m->fontSrv.Reset();
    m->sampler.Reset();
    m->blend.Reset();
    m->raster.Reset();
    m->depth.Reset();
    m->blockTex = nullptr;
    m->shadersOk = false;
}

void HudRenderer::Render(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* backBuffer, int width, int height,
                         const HudData& hudIn, const UiDrawList* /*ui: drawn by the UI work item*/)
{
    Impl& s = *m;
    if (!s.shadersOk || !s.vb || width <= 0 || height <= 0) return;

    HudData hud = hudIn;
    static const bool forceDebug = [] {
        const char* e = std::getenv("VOXEL_HUD_DEBUG");
        return e && e[0] == '1';
    }();
    if (forceDebug) hud.showDebug = true;

    const float W = static_cast<float>(width), H = static_cast<float>(height);
    s.verts.clear();

    // ---- change tracking ---------------------------------------------------------------------------------
    int slot = std::max(0, std::min(8, hud.hotbarSlot));
    BlockId selBlock = hud.hotbar[slot];
    if (slot != s.lastSlot || selBlock != s.lastBlock)
    {
        s.changeTime = hud.time;
        s.lastSlot = slot;
        s.lastBlock = selBlock;
    }
    float sinceChange = hud.time - s.changeTime;

    // ---- hotbar ------------------------------------------------------------------------------------------
    const float S = std::max(24.0f, std::round(H / 18.0f)); // slot size
    const float u = S / 50.0f;                              // UI unit
    const float gap = 4.0f * u;
    const float pad = 6.0f * u;
    const float panelW = 9 * S + 8 * gap + 2 * pad;
    const float panelH = S + 2 * pad;
    const float panelX = std::round((W - panelW) * 0.5f);
    const float panelY = std::round(H - panelH - S * 0.35f);

    s.SoftShadow(panelX, panelY + 3 * u, panelW, panelH, 12 * u, 14 * u, Srgb(0, 0, 0, 0.45f));
    s.RoundRect(panelX, panelY, panelW, panelH, 12 * u, Srgb(0.05f, 0.06f, 0.08f, 0.62f));
    s.RoundRect(panelX, panelY, panelW, panelH, 12 * u, Srgb(1, 1, 1, 0.14f), std::max(1.0f, u));

    // Selection pop: quick overshoot that settles.
    float pop = 0.0f;
    if (sinceChange >= 0.0f && sinceChange < 0.25f)
    {
        float t = sinceChange / 0.25f;
        pop = (1.0f - t) * (1.0f - t) * std::sin(t * 3.1415926f * 0.5f + 0.9f) * 0.9f;
    }

    // Draw unselected slots first so the enlarged selected one overlaps its neighbours.
    for (int pass = 0; pass < 2; ++pass)
    {
        for (int i = 0; i < 9; ++i)
        {
            bool sel = (i == slot);
            if (sel != (pass == 1)) continue;
            float x = panelX + pad + i * (S + gap);
            float y = panelY + pad;
            float cx = x + S * 0.5f, cy = y + S * 0.5f;
            float scale = sel ? 1.0f + 0.10f + 0.12f * pop : 1.0f;
            float size = S * scale;
            float sx = cx - size * 0.5f, sy = cy - size * 0.5f;

            if (!sel)
            {
                s.RoundRect(sx, sy, size, size, 8 * u, Srgb(1, 1, 1, 0.07f));
            }
            else
            {
                s.SoftShadow(sx, sy + 2 * u, size, size, 8 * u, 8 * u, Srgb(0, 0, 0, 0.5f));
                s.RoundRect(sx, sy, size, size, 8 * u, Srgb(0.12f, 0.13f, 0.16f, 0.85f));
                s.RoundRect(sx, sy, size, size, 8 * u, Srgb(1, 1, 1, 0.16f));
            }
            // Block icon: the hexagon is 2*r tall; a bit of bob on the selected one.
            float r = size * 0.36f;
            float bob = sel ? -1.5f * u : 0.0f;
            s.BlockIcon(hud.hotbar[i], cx, cy + bob + (GetBlockInfo(hud.hotbar[i]).render == RenderType::Cross ? 0.0f : 0.0f), r);
            if (sel) s.RoundRect(sx, sy, size, size, 8 * u, Srgb(1, 1, 1, 0.95f), std::max(2.0f, 2.5f * u));
        }
    }

    // ---- block name popup ----------------------------------------------------------------------------------
    if (selBlock != BlockId::Air && sinceChange < 1.7f)
    {
        float fade = 1.0f - HudSmooth(1.1f, 1.7f, sinceChange);
        float rise = (1.0f - HudSmooth(0.0f, 0.2f, sinceChange)) * 6.0f * u; // slides up into place
        int ts = std::max(1, static_cast<int>(std::round(H / 330.0f)));
        const char* name = GetBlockInfo(selBlock).name;
        float tw = s.TextWidth(name, ts), th = 8.0f * ts;
        float tx = std::round((W - tw) * 0.5f);
        float ty = std::round(panelY - th - 14 * u + rise);
        s.SoftShadow(tx - 10 * u, ty - 4 * u, tw + 20 * u, th + 8 * u, 8 * u, 10 * u, Srgb(0, 0, 0, 0.5f * fade));
        s.TextShadowed(tx, ty, name, ts, Srgb(1.0f, 1.0f, 1.0f, fade));
    }

    // ---- F3 debug overlay ----------------------------------------------------------------------------------
    if (hud.showDebug)
    {
        int ts = std::max(1, static_cast<int>(std::round(H / 450.0f)));
        float lineH = 8.0f * ts + 4.0f * ts;
        float x = 8.0f * ts, y = 8.0f * ts;

        auto line = [&](Col textCol, const char* fmt, ...)
        {
            char buf[160];
            va_list ap;
            va_start(ap, fmt);
            std::vsnprintf(buf, sizeof(buf), fmt, ap);
            va_end(ap);
            float tw = s.TextWidth(buf, ts);
            s.RoundRect(x - 2 * ts, y - 1 * ts, tw + 5 * ts, lineH - 1 * ts, 2.0f * ts, Srgb(0.02f, 0.03f, 0.05f, 0.62f));
            s.Text(x, y + 1.0f * ts, buf, ts, textCol);
            y += lineH;
        };

        const Col head = Srgb(1.0f, 0.86f, 0.45f);
        const Col norm = Srgb(0.93f, 0.95f, 0.98f);
        const Col dim = Srgb(0.68f, 0.78f, 0.9f);

        line(head, "VOXEL ENGINE");
        Col fpsCol = hud.fps >= 60.0f ? Srgb(0.55f, 1.0f, 0.55f) : (hud.fps >= 30.0f ? Srgb(1.0f, 0.9f, 0.4f) : Srgb(1.0f, 0.5f, 0.45f));
        line(fpsCol, "FPS: %.0f  (%.2f ms)", hud.fps, hud.frameMs);
        line(norm, "XYZ: %.2f / %.2f / %.2f", hud.position.x, hud.position.y, hud.position.z);
        line(norm, "Block: %d / %d / %d", static_cast<int>(std::floor(hud.position.x)),
             static_cast<int>(std::floor(hud.position.y)), static_cast<int>(std::floor(hud.position.z)));
        line(norm, "Facing: %s  (yaw %.1f pitch %.1f)", FacingName(hud.yaw), hud.yaw * 57.2957795f, hud.pitch * 57.2957795f);
        float hours = hud.timeOfDay * 24.0f;
        int hh = static_cast<int>(hours) % 24;
        int mm = static_cast<int>((hours - std::floor(hours)) * 60.0f) % 60;
        line(norm, "Time: %02d:%02d", hh, mm);
        line(norm, "Biome: %s", hud.biome ? hud.biome : "");
        line(norm, "Weather: %s", hud.weather ? hud.weather : "");
        y += 4.0f * ts;
        line(dim, "Render distance: %d chunks", hud.renderDistance);
        line(dim, "Pending chunk work: %d", hud.pendingWork);
        line(dim, "Particles: %d", hud.particleCount);
        line(dim, "Mode: %s%s%s", hud.flying ? "flying" : "walking", hud.underwater ? ", underwater" : "", "");
        line(dim, "Seed: %u", hud.seed);
    }

    if (s.verts.empty()) return;

    // ---- upload + draw ------------------------------------------------------------------------------------
    D3D11_MAPPED_SUBRESOURCE map;
    if (FAILED(ctx->Map(s.vb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &map))) return;
    std::memcpy(map.pData, s.verts.data(), s.verts.size() * sizeof(Vtx));
    ctx->Unmap(s.vb.Get(), 0);

    if (SUCCEEDED(ctx->Map(s.cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &map)))
    {
        HudCBData cbd = {W, H, 0, 0};
        std::memcpy(map.pData, &cbd, sizeof(cbd));
        ctx->Unmap(s.cb.Get(), 0);
    }

    D3D11_VIEWPORT vp = {0, 0, W, H, 0, 1};
    ctx->RSSetViewports(1, &vp);
    ctx->RSSetState(s.raster.Get());
    ctx->OMSetRenderTargets(1, &backBuffer, nullptr);
    const float bf[4] = {0, 0, 0, 0};
    ctx->OMSetBlendState(s.blend.Get(), bf, 0xFFFFFFFF);
    ctx->OMSetDepthStencilState(s.depth.Get(), 0);

    UINT stride = sizeof(Vtx), offset = 0;
    ID3D11Buffer* vbs[1] = {s.vb.Get()};
    ctx->IASetVertexBuffers(0, 1, vbs, &stride, &offset);
    ctx->IASetInputLayout(s.layout.Get());
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    ctx->VSSetShader(s.vs.Get(), nullptr, 0);
    ctx->HSSetShader(nullptr, nullptr, 0);
    ctx->DSSetShader(nullptr, nullptr, 0);
    ctx->GSSetShader(nullptr, nullptr, 0);
    ctx->PSSetShader(s.ps.Get(), nullptr, 0);
    ID3D11Buffer* cbs[1] = {s.cb.Get()};
    ctx->VSSetConstantBuffers(1, 1, cbs);
    ID3D11ShaderResourceView* srvs[2] = {s.blockTex, s.fontSrv.Get()};
    ctx->PSSetShaderResources(0, 2, srvs);
    ID3D11SamplerState* smp[1] = {s.sampler.Get()};
    ctx->PSSetSamplers(5, 1, smp);

    ctx->Draw(static_cast<UINT>(s.verts.size()), 0);

    ID3D11ShaderResourceView* nullSrvs[2] = {nullptr, nullptr};
    ctx->PSSetShaderResources(0, 2, nullSrvs);
    ID3D11Buffer* nullVb[1] = {nullptr};
    ctx->IASetVertexBuffers(0, 1, nullVb, &stride, &offset);
}
