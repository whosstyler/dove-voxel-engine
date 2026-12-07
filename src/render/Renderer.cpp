// DirectX 11 renderer: device / swap chain, render targets, per-frame constants, cascaded shadows,
// terrain, boxes (BoxRenderer), water, rain / snow, particles, selection outline, point lights, dimension
// lighting, and the hand-off to SkyRenderer / PostProcess.
#include "render/Renderer.h"

#include <d3d11.h>
#include <dxgi1_6.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>

#include "core/Log.h"
#include "render/BoxRenderer.h"
#include "render/ChunkRenderer.h"
#include "render/FrameConstants.h"
#include "render/PostProcess.h"
#include "render/Screenshot.h"
#include "render/ShaderUtil.h"
#include "render/ShadowCascades.h"
#include "render/Sky.h"
#include "render/TextureGen.h"
#include "render/WaterTextures.h"
#include "world/Mesh.h"

using namespace DirectX;

namespace
{
constexpr DXGI_FORMAT HDR_FORMAT = DXGI_FORMAT_R16G16B16A16_FLOAT;
constexpr DXGI_FORMAT BACKBUFFER_FORMAT = DXGI_FORMAT_R8G8B8A8_UNORM;
constexpr DXGI_FORMAT BACKBUFFER_RTV_FORMAT = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
constexpr float NEAR_PLANE = 0.05f;
constexpr UINT SRV_SLOTS = 8; // t0..t7 used by the scene passes

// Camera-centred top-down height maps (shaders/weather.hlsli): one texel per block column, re-rendered when
// the camera crosses a HEIGHT_MAP_SNAP grid line or chunk meshes change. Depth 0 = HEIGHT_MAP_TOP,
// depth 1 = HEIGHT_MAP_TOP - HEIGHT_MAP_RANGE (cleared = no surface).
constexpr int HEIGHT_MAP_SIZE = 256;
constexpr int HEIGHT_MAP_SNAP = 16;
constexpr float HEIGHT_MAP_TOP = static_cast<float>(CHUNK_HEIGHT + 8);
constexpr float HEIGHT_MAP_RANGE = static_cast<float>(CHUNK_HEIGHT + 72);

// Rain instance counts at full intensity (shaders/rain.hlsl); scaled by gWeather.x.
constexpr float RAIN_DROPS = 14000.0f;
constexpr float RAIN_SPLASHES = 1400.0f;
// Snow flakes at full snowfall (VSSnow in shaders/rain.hlsl); scaled by gEnv2.x.
constexpr float SNOW_FLAKES = 9000.0f;

// Self-lit block texture layers: the ONE list of glowing textures. The terrain shader (and boxes using these
// layers) adds their own light on top of the lit colour, so they glow, breathe softly and feed the bloom.
// Append new emissive TextureIds here (crystals, lava, lanterns, ...); BuildShaderSet turns the list into the
// EMISSIVE_MASK_0..7 bit mask read by IsEmissiveLayer() in shaders/common.hlsli.
const TextureId EMISSIVE_TEXTURES[] = {
    TextureId::Glowstone,
    TextureId::GlowMushroom,
    // Underworld layers (dark bases on purpose: only veins / cores glow)
    TextureId::CrystalCyan,
    TextureId::CrystalViolet,
    TextureId::CrystalPink,
    TextureId::CrystalShard,
    TextureId::GlowMoss,
    TextureId::GlowVines,
    TextureId::GlowFlower,
    TextureId::GlowCapBlue,
    TextureId::GlowCapPink,
    TextureId::RuneStone,
    TextureId::Lava,
    TextureId::MagmaRock,
    TextureId::EmberVentTop,
    TextureId::NebulaCrystal,
    TextureId::DreamLeaves,
    TextureId::DreamFlower,
    TextureId::RiftStone,
    // Surface landmarks / villages
    TextureId::GlowWorms,
    TextureId::Lantern,
    TextureId::PaperLantern,
    TextureId::SpireCrystal,
};

// Lighting of the enclosed underground dimensions (no sun, moon or sky): the ambient that replaces sky light,
// the colour of the void / fog, and the fog extinction per block.
struct DimensionPalette
{
    Vec3 ambient;
    Vec3 fog;
    float density;
};
bool UndergroundPalette(Dimension d, DimensionPalette& out)
{
    switch (d)
    {
    case Dimension::Crystal: // cool cyan caverns with a violet hint, clear air for the glints
        out = {Vec3(0.048f, 0.092f, 0.140f), Vec3(0.024f, 0.060f, 0.098f), 0.016f};
        return true;
    case Dimension::LostJungle: // bioluminescent teal mist, damp and overgrown
        out = {Vec3(0.032f, 0.098f, 0.088f), Vec3(0.016f, 0.074f, 0.070f), 0.024f};
        return true;
    case Dimension::Magma: // ember-orange glowing haze (the heat shimmer comes from gEnv2.y)
        out = {Vec3(0.135f, 0.056f, 0.022f), Vec3(0.255f, 0.088f, 0.020f), 0.016f};
        return true;
    case Dimension::Dream: // deep indigo / violet under a starfield
        out = {Vec3(0.070f, 0.050f, 0.130f), Vec3(0.030f, 0.020f, 0.070f), 0.010f};
        return true;
    default:
        return false;
    }
}

// Mist tint (rgb) and dust haze (w) of the region at the camera; neutral = (1, 1, 1, 0).
XMFLOAT4 RegionAtmosphere(Region r)
{
    switch (r)
    {
    case Region::Desert: return XMFLOAT4(1.14f, 1.0f, 0.78f, 0.6f);
    case Region::Savanna: return XMFLOAT4(1.08f, 1.0f, 0.84f, 0.3f);
    case Region::Swamp: return XMFLOAT4(0.86f, 1.0f, 0.86f, 0.0f);
    default: return XMFLOAT4(1.0f, 1.0f, 1.0f, 0.0f);
    }
}

// Mirrors `cbuffer PassCB : register(b1)` in shaders/chunk_common.hlsli.
struct PassConstants
{
    XMFLOAT4 foamMap;     // xy = foam map origin (world XZ), z = 1 / size in blocks
    uint32_t passInfo[4]; // x = shadow cascade
    XMFLOAT4 heightMap;   // xy = height map origin (world XZ), z = 1 / size, w = size (0 = not built yet)
    XMFLOAT4 heightMapY;  // x = world y at depth 0, y = world y range of depth 0..1
    XMFLOAT4X4 heightViewProj;
};
static_assert(sizeof(PassConstants) % 16 == 0, "cbuffer size must be a multiple of 16");

// Per-instance particle data (shaders/particles.hlsl VSIn).
struct ParticleInstance
{
    float posSize[4]; // xyz position, w size
    float velFade[4]; // xyz velocity, w fade
    float color[4];
    uint32_t type;
    float seed; // stable per-particle random 0..1 (spins, blinks)
    float age;  // seconds since spawn
    uint32_t pad;
};
static_assert(sizeof(ParticleInstance) == 64, "particle instance layout");

struct ColorTarget
{
    ComPtr<ID3D11Texture2D> tex;
    ComPtr<ID3D11RenderTargetView> rtv;
    ComPtr<ID3D11ShaderResourceView> srv;
    void Reset() { *this = ColorTarget{}; }
};

struct DepthTarget
{
    ComPtr<ID3D11Texture2D> tex;
    ComPtr<ID3D11DepthStencilView> dsv;
    ComPtr<ID3D11DepthStencilView> dsvReadOnly; // allows sampling the same texture while depth-testing
    ComPtr<ID3D11ShaderResourceView> srv;
    void Reset() { *this = DepthTarget{}; }
};

struct ShaderSet
{
    ComPtr<ID3D11VertexShader> terrainVS, shadowVS, heightVS, waterVS, particleVS, selectionVS, blitVS, rainVS, splashVS,
        snowVS, boxVS, boxViewVS, boxShadowVS;
    ComPtr<ID3D11PixelShader> terrainPS, terrainCutoutPS, shadowCutoutPS, waterPS, particlePS, selectionPS, blitPS,
        rainPS, splashPS, snowPS, boxPS, boxTranslucentPS, boxViewPS;
    ComPtr<ID3D11InputLayout> chunkLayout, particleLayout;
};

// Compiles every shader owned by the renderer. Returns false (leaving `out` partially filled) if any fails;
// all failures are logged, not just the first.
bool BuildShaderSet(ID3D11Device* device, ShaderSet& out)
{
    const std::string shadowSize = std::to_string(SHADOW_MAP_SIZE);
    const std::string slopeRange = std::to_string(WATER_NOISE_SLOPE_RANGE);
    auto tex = [](TextureId t) { return std::to_string(static_cast<int>(t)); };
    const std::string texIce = tex(TextureId::Ice), texSnow = tex(TextureId::Snow), texSand = tex(TextureId::Sand),
                      texSpruce = tex(TextureId::SpruceLeaves);

    // EMISSIVE_TEXTURES -> 256-bit mask (8 x uint) for IsEmissiveLayer()
    uint32_t emissiveMask[8] = {};
    for (TextureId t : EMISSIVE_TEXTURES)
    {
        const unsigned layer = static_cast<unsigned>(t);
        emissiveMask[layer >> 5] |= 1u << (layer & 31u);
    }
    static const char* const MASK_NAMES[8] = {"EMISSIVE_MASK_0", "EMISSIVE_MASK_1", "EMISSIVE_MASK_2", "EMISSIVE_MASK_3",
                                              "EMISSIVE_MASK_4", "EMISSIVE_MASK_5", "EMISSIVE_MASK_6", "EMISSIVE_MASK_7"};
    std::string maskValues[8];
    for (int i = 0; i < 8; ++i) maskValues[i] = std::to_string(emissiveMask[i]) + "u";

    std::vector<D3D_SHADER_MACRO> base = {
        {"SHADOW_MAP_SIZE", shadowSize.c_str()}, {"WATER_NOISE_SLOPE_RANGE", slopeRange.c_str()},
        {"TEX_ICE", texIce.c_str()},             {"TEX_SNOW", texSnow.c_str()},
        {"TEX_SAND", texSand.c_str()},           {"TEX_SPRUCE_LEAVES", texSpruce.c_str()}};
    for (int i = 0; i < 8; ++i) base.push_back(D3D_SHADER_MACRO{MASK_NAMES[i], maskValues[i].c_str()});
    base.push_back(D3D_SHADER_MACRO{nullptr, nullptr});
    auto variant = [&base](const char* name) {
        std::vector<D3D_SHADER_MACRO> v = base;
        v.insert(v.end() - 1, D3D_SHADER_MACRO{name, "1"});
        return v;
    };
    const std::vector<D3D_SHADER_MACRO> cutout = variant("CUTOUT");
    const std::vector<D3D_SHADER_MACRO> boxTranslucent = variant("BOX_TRANSLUCENT");
    const std::vector<D3D_SHADER_MACRO> boxView = variant("BOX_VIEW");
    const D3D_SHADER_MACRO* d = base.data();

    ComPtr<ID3DBlob> terrainCode, particleCode;
    bool ok = true;
    ok = CreateVertexShader(device, L"terrain.hlsl", "VSMain", out.terrainVS.GetAddressOf(), terrainCode.GetAddressOf(), d) && ok;
    ok = CreatePixelShader(device, L"terrain.hlsl", "PSMain", out.terrainPS.GetAddressOf(), d) && ok;
    ok = CreatePixelShader(device, L"terrain.hlsl", "PSMain", out.terrainCutoutPS.GetAddressOf(), cutout.data()) && ok;
    ok = CreateVertexShader(device, L"shadow.hlsl", "VSMain", out.shadowVS.GetAddressOf(), nullptr, d) && ok;
    ok = CreatePixelShader(device, L"shadow.hlsl", "PSCutout", out.shadowCutoutPS.GetAddressOf(), d) && ok;
    ok = CreateVertexShader(device, L"shadow.hlsl", "VSHeight", out.heightVS.GetAddressOf(), nullptr, d) && ok;
    ok = CreateVertexShader(device, L"rain.hlsl", "VSRain", out.rainVS.GetAddressOf(), nullptr, d) && ok;
    ok = CreatePixelShader(device, L"rain.hlsl", "PSRain", out.rainPS.GetAddressOf(), d) && ok;
    ok = CreateVertexShader(device, L"rain.hlsl", "VSSplash", out.splashVS.GetAddressOf(), nullptr, d) && ok;
    ok = CreatePixelShader(device, L"rain.hlsl", "PSSplash", out.splashPS.GetAddressOf(), d) && ok;
    ok = CreateVertexShader(device, L"rain.hlsl", "VSSnow", out.snowVS.GetAddressOf(), nullptr, d) && ok;
    ok = CreatePixelShader(device, L"rain.hlsl", "PSSnow", out.snowPS.GetAddressOf(), d) && ok;
    ok = CreateVertexShader(device, L"boxes.hlsl", "VSMain", out.boxVS.GetAddressOf(), nullptr, d) && ok;
    ok = CreateVertexShader(device, L"boxes.hlsl", "VSShadow", out.boxShadowVS.GetAddressOf(), nullptr, d) && ok;
    ok = CreatePixelShader(device, L"boxes.hlsl", "PSMain", out.boxPS.GetAddressOf(), d) && ok;
    ok = CreatePixelShader(device, L"boxes.hlsl", "PSMain", out.boxTranslucentPS.GetAddressOf(), boxTranslucent.data()) && ok;
    ok = CreateVertexShader(device, L"boxes.hlsl", "VSMain", out.boxViewVS.GetAddressOf(), nullptr, boxView.data()) && ok;
    ok = CreatePixelShader(device, L"boxes.hlsl", "PSMain", out.boxViewPS.GetAddressOf(), boxView.data()) && ok;
    ok = CreateVertexShader(device, L"water.hlsl", "VSMain", out.waterVS.GetAddressOf(), nullptr, d) && ok;
    ok = CreatePixelShader(device, L"water.hlsl", "PSMain", out.waterPS.GetAddressOf(), d) && ok;
    ok = CreateVertexShader(device, L"particles.hlsl", "VSMain", out.particleVS.GetAddressOf(), particleCode.GetAddressOf(), d) && ok;
    ok = CreatePixelShader(device, L"particles.hlsl", "PSMain", out.particlePS.GetAddressOf(), d) && ok;
    ok = CreateVertexShader(device, L"selection.hlsl", "VSMain", out.selectionVS.GetAddressOf(), nullptr, d) && ok;
    ok = CreatePixelShader(device, L"selection.hlsl", "PSMain", out.selectionPS.GetAddressOf(), d) && ok;
    ok = CreateVertexShader(device, L"blit.hlsl", "VSMain", out.blitVS.GetAddressOf(), nullptr, d) && ok;
    ok = CreatePixelShader(device, L"blit.hlsl", "PSMain", out.blitPS.GetAddressOf(), d) && ok;
    if (!ok) return false;

    const D3D11_INPUT_ELEMENT_DESC chunkElems[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 1, DXGI_FORMAT_R32G32_FLOAT, 0, 20, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"DATA", 0, DXGI_FORMAT_R32_UINT, 0, 28, D3D11_INPUT_PER_VERTEX_DATA, 0}};
    if (FAILED(device->CreateInputLayout(chunkElems, 4, terrainCode->GetBufferPointer(), terrainCode->GetBufferSize(),
                                         out.chunkLayout.GetAddressOf())))
    {
        LogError("Failed to create the chunk vertex input layout");
        return false;
    }
    const D3D11_INPUT_ELEMENT_DESC particleElems[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16, D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 32, D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"TEXCOORD", 1, DXGI_FORMAT_R32_UINT, 0, 48, D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"TEXCOORD", 2, DXGI_FORMAT_R32G32_FLOAT, 0, 52, D3D11_INPUT_PER_INSTANCE_DATA, 1}};
    if (FAILED(device->CreateInputLayout(particleElems, 5, particleCode->GetBufferPointer(),
                                         particleCode->GetBufferSize(), out.particleLayout.GetAddressOf())))
    {
        LogError("Failed to create the particle input layout");
        return false;
    }
    return true;
}

// Flat per-layer colours (sRGB) used only if the procedural block textures can't be created.
constexpr uint8_t FALLBACK_COLORS[][3] = {
    {128, 128, 128}, {134, 96, 67},   {95, 159, 53},   {120, 110, 70},  {219, 207, 163}, {136, 126, 122},
    {40, 90, 200},   {102, 81, 51},   {160, 130, 80},  {60, 120, 40},   {240, 245, 250}, {200, 200, 200},
    {160, 190, 240}, {216, 203, 155}, {220, 210, 165}, {160, 166, 179}, {110, 110, 110}, {162, 130, 78},
    {200, 230, 240}, {80, 140, 50},   {200, 40, 40},   {230, 210, 50},  {70, 120, 50},   {90, 140, 60},
    {215, 215, 205}, {90, 140, 60},   {60, 45, 30},    {45, 85, 50},    {90, 90, 90},    {150, 130, 120},
    {60, 60, 60},    {250, 210, 120}, {100, 120, 90},
    // round 2 (Nature): cherry leaves/log side/log top, maple orange/red/yellow, willow, acacia log/leaves, vines,
    // lily pad, reeds, reeds top, fern, bush, mushrooms red/brown/glow, cornflower, daisy, allium, tulip, petals,
    // mud, log side (horizontal), autumn/dry/swamp grass top+side, dry tall grass
    {236, 150, 190}, {110, 80, 74},   {228, 168, 158}, {222, 116, 26},  {176, 44, 30},   {228, 186, 44},
    {100, 146, 54},  {124, 112, 100}, {118, 166, 42},  {60, 120, 40},   {46, 126, 48},   {104, 150, 56},
    {104, 150, 56},  {50, 118, 44},   {50, 118, 44},   {200, 40, 40},   {130, 90, 56},   {70, 200, 230},
    {70, 100, 230},  {240, 240, 240}, {170, 110, 210}, {240, 110, 160}, {240, 160, 200}, {70, 54, 44},
    {96, 72, 42},    {156, 128, 40},  {156, 128, 40},  {166, 154, 64},  {166, 154, 64},  {62, 98, 40},
    {62, 98, 40},    {206, 186, 92},
    // Later layers (Surface3 / Underworld / Gameplay sections) fall back to grey; no entry needed.
};
static_assert(sizeof(FALLBACK_COLORS) / sizeof(FALLBACK_COLORS[0]) <= static_cast<size_t>(TextureId::Count),
              "at most one fallback colour per texture layer");
constexpr size_t FALLBACK_COUNT = sizeof(FALLBACK_COLORS) / sizeof(FALLBACK_COLORS[0]);

float SmoothStepF(float e0, float e1, float x) { return SmoothStep(e0, e1, x); }

uint32_t FloatBits(float f)
{
    uint32_t u;
    std::memcpy(&u, &f, sizeof(u));
    return u;
}

// Stable random 0..1 per particle from values fixed at spawn (lifetime and colour are randomised there), so
// shader-side spins and blinks don't jump from frame to frame as the particle moves.
float ParticleSeed(const Particle& p)
{
    uint32_t h = FloatBits(p.maxLife) * 0x9E3779B1u ^ FloatBits(p.color[0]) * 0x85EBCA77u ^
                 FloatBits(p.color[1]) * 0xC2B2AE3Du ^ FloatBits(p.color[3]) * 0x27D4EB2Fu ^
                 static_cast<uint32_t>(p.type) * 0x165667B1u;
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    return static_cast<float>(h >> 8) * (1.0f / 16777216.0f);
}
} // namespace

struct Renderer::Impl
{
    // ---- Device ----
    HWND hwnd = nullptr;
    int width = 0, height = 0;
    bool vsync = true;
    bool allowTearing = false;
    UINT swapChainFlags = 0;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<IDXGISwapChain1> swapChain;
    ComPtr<ID3D11InfoQueue> infoQueue; // debug layer (debug builds only, when installed)
    int debugMessagesLogged = 0;
    ComPtr<ID3D11Texture2D> backBuffer;
    ComPtr<ID3D11RenderTargetView> backBufferRTV;

    // ---- Size-dependent targets ----
    ColorTarget hdr;     // scene colour
    ColorTarget hdrCopy; // scene before water (refraction, SSR)
    DepthTarget depth;   // scene depth (water included after the water pre-pass)
    DepthTarget depthCopy; // depth before water

    // ---- Shadows ----
    ComPtr<ID3D11Texture2D> shadowTex;
    ComPtr<ID3D11DepthStencilView> shadowDSV[SHADOW_CASCADES];
    ComPtr<ID3D11ShaderResourceView> shadowSRV;
    bool shadowsEnabled = false;
    bool shadowMapsCleared = false;

    // ---- Top-down height maps (rain occluders t6, water surfaces t7) ----
    DepthTarget occluderMap, waterMap;
    int heightOriginX = 0, heightOriginZ = 0;
    bool heightValid = false;
    bool heightDirty = true;     // chunk meshes changed since the last build
    int heightFramesSinceBuild = 0;
    std::vector<const GpuChunk*> heightChunks;

    // ---- Resources ----
    ComPtr<ID3D11ShaderResourceView> blockTextures;
    ComPtr<ID3D11ShaderResourceView> waterNoise;
    FoamMap foamMap;
    ComPtr<ID3D11Buffer> frameCB, passCB, lightsCB;
    ComPtr<ID3D11Buffer> particleVB;
    UINT particleCapacity = 0;
    std::vector<ParticleInstance> particleScratch;
    std::vector<std::pair<float, uint32_t>> particleOrder;

    // ---- Fixed-function state ----
    ComPtr<ID3D11SamplerState> samplers[5];
    ComPtr<ID3D11RasterizerState> rsSolid, rsNoCull, rsShadow, rsShadowNoCull;
    ComPtr<ID3D11DepthStencilState> dsWrite, dsRead, dsOff;
    ComPtr<ID3D11BlendState> bsOpaque, bsPremul, bsAlpha;

    ShaderSet shaders;
    ChunkRenderer chunks;
    BoxRenderer boxes;
    bool waterDrawn = false; // depthCopy holds this frame's pre-water depth

    // ---- Point lights (b3) ----
    LightConstants lights{};
    std::vector<std::pair<float, uint32_t>> lightOrder;

    // ---- Dimension / region atmosphere ----
    bool underground = false;     // enclosed dimension: no sun, sky or clouds
    XMFLOAT4 regionFog{1.0f, 1.0f, 1.0f, 0.0f}; // smoothed toward the region at the camera
    float regionFogTime = -1.0f;
    float swampMurk = 0.0f; // smoothed: 1 while the camera is in a swamp (murky water)

    bool impactsDirty = true;
    std::vector<const GpuChunk*> visible, casters;

    // VOXEL_STATS=N (env): log the average / worst frame time over every N frames (default 240).
    int statsEvery = -1; // -1 = not read yet, 0 = off
    int statsFrames = 0;
    double statsSumMs = 0.0, statsMaxMs = 0.0;
    std::chrono::steady_clock::time_point statsLast{};
    Frustum frustum;

    SkyRenderer sky;
    PostProcess post;
    HudRenderer hud;
    bool postReady = false;
    bool hudReady = false;
    bool internalTonemap = false; // VOXEL_NO_POST or PostProcess init failure

    FrameConstants fc{};
    XMFLOAT4X4 lastViewProj{};
    bool hasLastViewProj = false;
    PassConstants pass{};
    std::wstring screenshotPath;

    // ------------------------------------------------------------------------------------------
    bool CreateDevice()
    {
        UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
#ifdef _DEBUG
        flags |= D3D11_CREATE_DEVICE_DEBUG;
#endif
        const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
        D3D_FEATURE_LEVEL got{};
        auto create = [&](D3D_DRIVER_TYPE type, UINT f) {
            HRESULT hr = D3D11CreateDevice(nullptr, type, nullptr, f, levels, 2, D3D11_SDK_VERSION,
                                           device.ReleaseAndGetAddressOf(), &got, ctx.ReleaseAndGetAddressOf());
            if (hr == E_INVALIDARG) // runtime without 11.1 support
                hr = D3D11CreateDevice(nullptr, type, nullptr, f, levels + 1, 1, D3D11_SDK_VERSION,
                                       device.ReleaseAndGetAddressOf(), &got, ctx.ReleaseAndGetAddressOf());
            return hr;
        };

        const bool forceWarp = std::getenv("VOXEL_WARP") != nullptr;
        HRESULT hr = forceWarp ? E_FAIL : create(D3D_DRIVER_TYPE_HARDWARE, flags);
        if (FAILED(hr) && !forceWarp && (flags & D3D11_CREATE_DEVICE_DEBUG))
            hr = create(D3D_DRIVER_TYPE_HARDWARE, flags & ~D3D11_CREATE_DEVICE_DEBUG); // debug layer not installed
        if (FAILED(hr))
        {
            LogInfo("No hardware D3D11 device; falling back to WARP (software)");
            hr = create(D3D_DRIVER_TYPE_WARP, flags);
            if (FAILED(hr)) hr = create(D3D_DRIVER_TYPE_WARP, flags & ~D3D11_CREATE_DEVICE_DEBUG);
        }
        if (FAILED(hr))
        {
            LogError("D3D11CreateDevice failed (hr=0x%08X)", static_cast<unsigned>(hr));
            return false;
        }

#ifdef _DEBUG
        if (SUCCEEDED(device.As(&infoQueue)))
        {
            // Skip the noisy "object destroyed while still bound" style INFO messages; keep warnings/errors.
            infoQueue->SetMuteDebugOutput(FALSE);
            LogInfo("D3D11 debug layer enabled");
        }
#endif
        return true;
    }

    bool CreateSwapChain()
    {
        ComPtr<IDXGIDevice> dxgiDevice;
        ComPtr<IDXGIAdapter> adapter;
        ComPtr<IDXGIFactory2> factory;
        if (FAILED(device.As(&dxgiDevice)) || FAILED(dxgiDevice->GetAdapter(adapter.GetAddressOf())) ||
            FAILED(adapter->GetParent(IID_PPV_ARGS(factory.GetAddressOf()))))
        {
            LogError("Failed to get the DXGI factory");
            return false;
        }
        DXGI_ADAPTER_DESC ad{};
        adapter->GetDesc(&ad);
        LogInfo("GPU: %ls (%llu MB dedicated video memory)", ad.Description,
                static_cast<unsigned long long>(ad.DedicatedVideoMemory / (1024 * 1024)));

        ComPtr<IDXGIFactory5> factory5;
        if (SUCCEEDED(factory.As(&factory5)))
        {
            BOOL tearing = FALSE;
            if (SUCCEEDED(factory5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tearing, sizeof(tearing))))
                allowTearing = tearing == TRUE;
        }
        swapChainFlags = allowTearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;

        DXGI_SWAP_CHAIN_DESC1 desc{};
        desc.Width = static_cast<UINT>(width);
        desc.Height = static_cast<UINT>(height);
        desc.Format = BACKBUFFER_FORMAT;
        desc.SampleDesc.Count = 1;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount = 2;
        desc.Scaling = DXGI_SCALING_STRETCH;
        desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        desc.AlphaMode = DXGI_ALPHA_MODE_UNSPECIFIED;
        desc.Flags = swapChainFlags;
        HRESULT hr = factory->CreateSwapChainForHwnd(device.Get(), hwnd, &desc, nullptr, nullptr,
                                                     swapChain.GetAddressOf());
        if (FAILED(hr))
        {
            LogError("CreateSwapChainForHwnd failed (hr=0x%08X)", static_cast<unsigned>(hr));
            return false;
        }
        factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);
        return CreateBackBufferViews();
    }

    bool CreateBackBufferViews()
    {
        if (FAILED(swapChain->GetBuffer(0, IID_PPV_ARGS(backBuffer.ReleaseAndGetAddressOf())))) return false;
        D3D11_RENDER_TARGET_VIEW_DESC rtv{};
        rtv.Format = BACKBUFFER_RTV_FORMAT; // hardware sRGB encode on write
        rtv.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
        return SUCCEEDED(device->CreateRenderTargetView(backBuffer.Get(), &rtv, backBufferRTV.ReleaseAndGetAddressOf()));
    }

    bool CreateColorTarget(ColorTarget& t, bool renderTarget)
    {
        t.Reset();
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = static_cast<UINT>(width);
        desc.Height = static_cast<UINT>(height);
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = HDR_FORMAT;
        desc.SampleDesc.Count = 1;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | (renderTarget ? D3D11_BIND_RENDER_TARGET : 0);
        if (FAILED(device->CreateTexture2D(&desc, nullptr, t.tex.GetAddressOf()))) return false;
        if (renderTarget && FAILED(device->CreateRenderTargetView(t.tex.Get(), nullptr, t.rtv.GetAddressOf())))
            return false;
        return SUCCEEDED(device->CreateShaderResourceView(t.tex.Get(), nullptr, t.srv.GetAddressOf()));
    }

    // size 0 = the window size
    bool CreateDepthTarget(DepthTarget& t, bool depthStencil, int size = 0)
    {
        t.Reset();
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = static_cast<UINT>(size > 0 ? size : width);
        desc.Height = static_cast<UINT>(size > 0 ? size : height);
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_R32_TYPELESS;
        desc.SampleDesc.Count = 1;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | (depthStencil ? D3D11_BIND_DEPTH_STENCIL : 0);
        if (FAILED(device->CreateTexture2D(&desc, nullptr, t.tex.GetAddressOf()))) return false;
        if (depthStencil)
        {
            D3D11_DEPTH_STENCIL_VIEW_DESC dsv{};
            dsv.Format = DXGI_FORMAT_D32_FLOAT;
            dsv.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
            if (FAILED(device->CreateDepthStencilView(t.tex.Get(), &dsv, t.dsv.GetAddressOf()))) return false;
            dsv.Flags = D3D11_DSV_READ_ONLY_DEPTH;
            if (FAILED(device->CreateDepthStencilView(t.tex.Get(), &dsv, t.dsvReadOnly.GetAddressOf()))) return false;
        }
        D3D11_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Format = DXGI_FORMAT_R32_FLOAT;
        srv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        srv.Texture2D.MipLevels = 1;
        return SUCCEEDED(device->CreateShaderResourceView(t.tex.Get(), &srv, t.srv.GetAddressOf()));
    }

    bool CreateSizeDependent()
    {
        if (!CreateColorTarget(hdr, true) || !CreateColorTarget(hdrCopy, false) || !CreateDepthTarget(depth, true) ||
            !CreateDepthTarget(depthCopy, false))
        {
            LogError("Failed to create the %dx%d scene render targets", width, height);
            return false;
        }
        return true;
    }

    bool CreateShadowMaps()
    {
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = desc.Height = SHADOW_MAP_SIZE;
        desc.MipLevels = 1;
        desc.ArraySize = SHADOW_CASCADES;
        desc.Format = DXGI_FORMAT_R32_TYPELESS;
        desc.SampleDesc.Count = 1;
        desc.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(device->CreateTexture2D(&desc, nullptr, shadowTex.GetAddressOf()))) return false;
        for (int c = 0; c < SHADOW_CASCADES; ++c)
        {
            D3D11_DEPTH_STENCIL_VIEW_DESC dsv{};
            dsv.Format = DXGI_FORMAT_D32_FLOAT;
            dsv.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2DARRAY;
            dsv.Texture2DArray.FirstArraySlice = static_cast<UINT>(c);
            dsv.Texture2DArray.ArraySize = 1;
            if (FAILED(device->CreateDepthStencilView(shadowTex.Get(), &dsv, shadowDSV[c].GetAddressOf()))) return false;
        }
        D3D11_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Format = DXGI_FORMAT_R32_FLOAT;
        srv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
        srv.Texture2DArray.MipLevels = 1;
        srv.Texture2DArray.ArraySize = SHADOW_CASCADES;
        if (FAILED(device->CreateShaderResourceView(shadowTex.Get(), &srv, shadowSRV.GetAddressOf()))) return false;
        for (auto& d : shadowDSV) ctx->ClearDepthStencilView(d.Get(), D3D11_CLEAR_DEPTH, 1.0f, 0);
        shadowMapsCleared = true;
        return true;
    }

    bool CreateStates()
    {
        // s0 point wrap (linear mips), s1 linear clamp, s2 shadow comparison, s3 linear wrap, s4 point clamp
        D3D11_SAMPLER_DESC sd{};
        sd.MaxLOD = D3D11_FLOAT32_MAX;
        sd.MaxAnisotropy = 1;
        sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
        auto sampler = [&](int slot, D3D11_FILTER filter, D3D11_TEXTURE_ADDRESS_MODE mode) {
            sd.Filter = filter;
            sd.AddressU = sd.AddressV = sd.AddressW = mode;
            return SUCCEEDED(device->CreateSamplerState(&sd, samplers[slot].GetAddressOf()));
        };
        bool ok = sampler(0, D3D11_FILTER_MIN_MAG_POINT_MIP_LINEAR, D3D11_TEXTURE_ADDRESS_WRAP);
        ok = ok && sampler(1, D3D11_FILTER_MIN_MAG_MIP_LINEAR, D3D11_TEXTURE_ADDRESS_CLAMP);
        ok = ok && sampler(3, D3D11_FILTER_MIN_MAG_MIP_LINEAR, D3D11_TEXTURE_ADDRESS_WRAP);
        ok = ok && sampler(4, D3D11_FILTER_MIN_MAG_MIP_POINT, D3D11_TEXTURE_ADDRESS_CLAMP);
        sd.Filter = D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
        sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_BORDER;
        sd.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL;
        sd.BorderColor[0] = sd.BorderColor[1] = sd.BorderColor[2] = sd.BorderColor[3] = 1.0f;
        ok = ok && SUCCEEDED(device->CreateSamplerState(&sd, samplers[2].GetAddressOf()));

        D3D11_RASTERIZER_DESC rd{};
        rd.FillMode = D3D11_FILL_SOLID;
        rd.CullMode = D3D11_CULL_BACK;
        rd.DepthClipEnable = TRUE;
        ok = ok && SUCCEEDED(device->CreateRasterizerState(&rd, rsSolid.GetAddressOf()));
        rd.CullMode = D3D11_CULL_NONE;
        ok = ok && SUCCEEDED(device->CreateRasterizerState(&rd, rsNoCull.GetAddressOf()));
        // Shadows: opaque blocks are closed solids, so rendering only their back faces (seen from the light)
        // puts the stored depth behind every lit surface (no acne). Depth clip off = pancaking of casters
        // in front of the cascade's near plane. Cutout geometry (leaves, plants) is two-sided.
        rd.CullMode = D3D11_CULL_FRONT;
        rd.DepthClipEnable = FALSE;
        rd.DepthBias = 0;
        rd.SlopeScaledDepthBias = 1.0f;
        rd.DepthBiasClamp = 0.0f;
        ok = ok && SUCCEEDED(device->CreateRasterizerState(&rd, rsShadow.GetAddressOf()));
        rd.CullMode = D3D11_CULL_NONE;
        rd.SlopeScaledDepthBias = 2.0f;
        ok = ok && SUCCEEDED(device->CreateRasterizerState(&rd, rsShadowNoCull.GetAddressOf()));

        D3D11_DEPTH_STENCIL_DESC dd{};
        dd.DepthEnable = TRUE;
        dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
        dd.DepthFunc = D3D11_COMPARISON_LESS;
        ok = ok && SUCCEEDED(device->CreateDepthStencilState(&dd, dsWrite.GetAddressOf()));
        dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
        dd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
        ok = ok && SUCCEEDED(device->CreateDepthStencilState(&dd, dsRead.GetAddressOf()));
        dd.DepthEnable = FALSE;
        ok = ok && SUCCEEDED(device->CreateDepthStencilState(&dd, dsOff.GetAddressOf()));

        D3D11_BLEND_DESC bd{};
        bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        ok = ok && SUCCEEDED(device->CreateBlendState(&bd, bsOpaque.GetAddressOf()));
        auto& rt = bd.RenderTarget[0];
        rt.BlendEnable = TRUE;
        rt.SrcBlend = D3D11_BLEND_ONE;
        rt.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        rt.BlendOp = D3D11_BLEND_OP_ADD;
        rt.SrcBlendAlpha = D3D11_BLEND_ONE;
        rt.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
        ok = ok && SUCCEEDED(device->CreateBlendState(&bd, bsPremul.GetAddressOf()));
        rt.SrcBlend = D3D11_BLEND_SRC_ALPHA;
        ok = ok && SUCCEEDED(device->CreateBlendState(&bd, bsAlpha.GetAddressOf()));

        D3D11_BUFFER_DESC cb{};
        cb.Usage = D3D11_USAGE_DYNAMIC;
        cb.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        cb.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        cb.ByteWidth = sizeof(FrameConstants);
        ok = ok && SUCCEEDED(device->CreateBuffer(&cb, nullptr, frameCB.GetAddressOf()));
        cb.ByteWidth = sizeof(PassConstants);
        ok = ok && SUCCEEDED(device->CreateBuffer(&cb, nullptr, passCB.GetAddressOf()));
        cb.ByteWidth = sizeof(LightConstants);
        ok = ok && SUCCEEDED(device->CreateBuffer(&cb, nullptr, lightsCB.GetAddressOf()));
        if (!ok) LogError("Failed to create renderer pipeline states");
        return ok;
    }

    bool CreateFallbackBlockTextures()
    {
        constexpr UINT layers = static_cast<UINT>(TextureId::Count);
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = desc.Height = 1;
        desc.MipLevels = 1;
        desc.ArraySize = layers;
        desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_IMMUTABLE;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        uint32_t texels[layers];
        D3D11_SUBRESOURCE_DATA init[layers];
        for (UINT i = 0; i < layers; ++i)
        {
            texels[i] = i < FALLBACK_COUNT ? FALLBACK_COLORS[i][0] | (FALLBACK_COLORS[i][1] << 8) |
                                                 (FALLBACK_COLORS[i][2] << 16) | 0xFF000000u
                                           : 0xFF808080u;
            init[i] = {&texels[i], 4, 4};
        }
        ComPtr<ID3D11Texture2D> tex;
        if (FAILED(device->CreateTexture2D(&desc, init, tex.GetAddressOf()))) return false;
        return SUCCEEDED(device->CreateShaderResourceView(tex.Get(), nullptr, blockTextures.ReleaseAndGetAddressOf()));
    }

    void EnsureParticleCapacity(UINT count)
    {
        if (count <= particleCapacity && particleVB) return;
        UINT cap = std::max(1024u, particleCapacity);
        while (cap < count) cap *= 2;
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = cap * sizeof(ParticleInstance);
        bd.Usage = D3D11_USAGE_DYNAMIC;
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        particleVB.Reset();
        particleCapacity = 0;
        if (SUCCEEDED(device->CreateBuffer(&bd, nullptr, particleVB.GetAddressOf()))) particleCapacity = cap;
    }

    // ------------------------------------------------------------------------------------------
    // Per-frame constants
    // ------------------------------------------------------------------------------------------
    void UpdateFrameConstants(const FrameParams& f)
    {
        const float aspect = static_cast<float>(width) / static_cast<float>(std::max(height, 1));
        const Vec3 fwd = ForwardFromYawPitch(f.yaw, f.pitch);
        const Vec3 up = ForwardFromYawPitch(f.yaw, f.pitch + PI * 0.5f); // always perpendicular to fwd
        const XMMATRIX view = XMMatrixLookToLH(ToXM(f.eye, 1.0f), ToXM(fwd), ToXM(up));
        const float farZ = std::max(static_cast<float>(f.renderDistanceChunks) * 16.0f * 1.5f, 256.0f);
        const XMMATRIX proj = XMMatrixPerspectiveFovLH(f.fovY, aspect, NEAR_PLANE, farZ);
        const XMMATRIX viewProj = view * proj;
        const XMMATRIX invView = XMMatrixInverse(nullptr, view);

        XMStoreFloat4x4(&fc.view, view);
        XMStoreFloat4x4(&fc.proj, proj);
        XMStoreFloat4x4(&fc.viewProj, viewProj);
        XMStoreFloat4x4(&fc.invView, invView);
        XMStoreFloat4x4(&fc.invProj, XMMatrixInverse(nullptr, proj));
        XMStoreFloat4x4(&fc.invViewProj, XMMatrixInverse(nullptr, viewProj));
        fc.prevViewProj = hasLastViewProj ? lastViewProj : fc.viewProj;
        lastViewProj = fc.viewProj;
        hasLastViewProj = true;
        frustum.Build(viewProj);

        // ---- Sun & moon: rises in +X (east) at 0.25, culminates at noon tilted toward +Z, sets in -X ----
        const float angle = (f.timeOfDay - 0.25f) * 2.0f * PI;
        // Sky realm: a low sun arc (at most ~30 degrees up) keeps the islands in a long golden afternoon.
        const float tilt = f.dimension == Dimension::Sky ? 1.05f : 0.42f;
        const Vec3 sunDir = Normalize(Vec3(std::cos(angle), std::sin(angle) * std::cos(tilt), std::sin(angle) * std::sin(tilt)));
        const Vec3 moonDir = -sunDir;
        const float elev = sunDir.y;

        const float sunIntensity = SmoothStepF(-0.04f, 0.12f, elev);
        float warmth = 1.0f - SmoothStepF(0.0f, 0.45f, elev);
        if (f.dimension == Dimension::Sky) warmth = std::max(warmth, 0.35f); // golden-hour bias, softer light
        const Vec3 sunTint = Lerp(Vec3(1.0f, 0.975f, 0.925f), Vec3(1.0f, 0.63f, 0.36f), warmth);
        // Overcast: same formula as SunCloudAttenuation() in common.hlsli.
        const float cloudAtten = 1.0f - 0.8f * SmoothStepF(0.45f, 1.0f, Clamp(f.cloudCover, 0.0f, 1.0f));
        Vec3 sunColor = sunTint * (2.7f * sunIntensity * cloudAtten);
        float moonIntensity = 0.2f * SmoothStepF(-0.04f, 0.12f, moonDir.y);
        float dayFactor = SmoothStepF(-0.12f, 0.18f, elev);

        // Sky fill: strong enough that shadowed faces keep their colour (about a third of direct sun),
        // tinted blue but not so much that shade turns navy.
        Vec3 ambient = Lerp(Vec3(0.035f, 0.05f, 0.095f), Vec3(0.80f, 0.89f, 1.06f), dayFactor);
        const float sunset = (1.0f - SmoothStepF(0.0f, 0.35f, std::fabs(elev))) * dayFactor;
        ambient = ambient * Lerp(Vec3(1.0f, 1.0f, 1.0f), Vec3(1.12f, 0.86f, 0.74f), sunset * 0.6f);
        // Overcast: a grey cloud deck instead of blue sky fills the shade, and less of it. Dimmed only to
        // ~55% so storms read as dark and moody while the world stays visible (the sun is already cut to 20%).
        const float overcast = SmoothStepF(0.4f, 1.0f, Clamp(f.cloudCover, 0.0f, 1.0f));
        const float ambLuma = 0.2126f * ambient.x + 0.7152f * ambient.y + 0.0722f * ambient.z;
        ambient = Lerp(ambient, Vec3(0.94f, 0.98f, 1.04f) * ambLuma, overcast * 0.8f) * (1.0f - 0.45f * overcast);
        // Lightning: a cold blue-white flash lighting everything open to the sky (ambient is sky light).
        ambient = ambient + Vec3(0.62f, 0.70f, 0.95f) * (1.8f * Clamp(f.lightning, 0.0f, 1.0f));

        // ---- Dimension: the enclosed layers have no sun, moon or sky, only their own ambient and haze ----
        DimensionPalette pal{};
        underground = UndergroundPalette(f.dimension, pal);
        float sunStrength = sunIntensity * 2.7f * cloudAtten;
        if (underground)
        {
            sunColor = Vec3(0.0f, 0.0f, 0.0f);
            sunStrength = 0.0f;
            moonIntensity = 0.0f;
            ambient = pal.ambient;
            dayFactor = 0.45f; // exposure key between day and night: dark places stay moody but readable
            fc.dimAmbient = XMFLOAT4(pal.ambient.x, pal.ambient.y, pal.ambient.z, 1.0f);
            fc.dimFog = XMFLOAT4(pal.fog.x, pal.fog.y, pal.fog.z, pal.density);
        }
        else
        {
            if (f.dimension == Dimension::Sky) ambient = ambient * 1.1f; // thin bright air above the clouds
            fc.dimAmbient = XMFLOAT4(0.0f, 0.0f, 0.0f, 0.0f);
            fc.dimFog = XMFLOAT4(0.0f, 0.0f, 0.0f, 0.0f);
        }
        // Region mist tint / dust haze, eased over a few seconds as the camera crosses biome borders.
        const XMFLOAT4 regionTarget = underground ? XMFLOAT4(1.0f, 1.0f, 1.0f, 0.0f) : RegionAtmosphere(f.region);
        const float regionDt = regionFogTime < 0.0f ? 1e3f : Clamp(f.time - regionFogTime, 0.0f, 0.25f);
        const float regionK = 1.0f - std::exp(-regionDt * 0.6f);
        regionFogTime = f.time;
        regionFog.x += (regionTarget.x - regionFog.x) * regionK;
        regionFog.y += (regionTarget.y - regionFog.y) * regionK;
        regionFog.z += (regionTarget.z - regionFog.z) * regionK;
        regionFog.w += (regionTarget.w - regionFog.w) * regionK;
        fc.regionFog = regionFog;
        const float murkTarget = (f.dimension == Dimension::Surface && f.region == Region::Swamp) ? 1.0f : 0.0f;
        swampMurk += (murkTarget - swampMurk) * regionK;
        fc.waterParams = XMFLOAT4(swampMurk, 0.0f, 0.0f, 0.0f);

        fc.sunDir = XMFLOAT4(sunDir.x, sunDir.y, sunDir.z, elev);
        fc.sunColor = XMFLOAT4(sunColor.x, sunColor.y, sunColor.z, sunStrength);
        fc.moonDir = XMFLOAT4(moonDir.x, moonDir.y, moonDir.z, moonIntensity);
        fc.ambientColor = XMFLOAT4(ambient.x, ambient.y, ambient.z, 0.0f);

        // ---- Cascaded shadows from whichever body is above the horizon ----
        const Vec3 lightDir = elev >= 0.0f ? sunDir : moonDir;
        shadowsEnabled = lightDir.y > 0.02f && !underground;
        const float shadowFar = Clamp(static_cast<float>(f.renderDistanceChunks) * 16.0f, 160.0f, 320.0f);
        ShadowCascadeSetup cascades;
        ComputeShadowCascades(invView, f.fovY, aspect, NEAR_PLANE, shadowFar, lightDir, cascades);
        for (int c = 0; c < SHADOW_CASCADES; ++c) fc.shadowViewProj[c] = cascades.viewProj[c];
        fc.cascadeSplits = XMFLOAT4(cascades.splits[0], cascades.splits[1], cascades.splits[2], cascades.splits[3]);

        // ---- Everything else ----
        fc.cameraPos = XMFLOAT4(f.eye.x, f.eye.y, f.eye.z, f.time);
        const float fogEnd = std::max(static_cast<float>(f.renderDistanceChunks) * 16.0f - 12.0f, 32.0f);
        fc.fogParams = XMFLOAT4(fogEnd * 0.72f, fogEnd, 0.012f, f.underwater ? 1.0f : 0.0f);
        fc.screenSize = XMFLOAT4(static_cast<float>(width), static_cast<float>(height), 1.0f / width, 1.0f / height);
        fc.timeParams = XMFLOAT4(f.timeOfDay, dayFactor, NEAR_PLANE, farZ);
        fc.selection = XMFLOAT4(static_cast<float>(f.selection[0]), static_cast<float>(f.selection[1]),
                                static_cast<float>(f.selection[2]), f.hasSelection ? 1.0f : 0.0f);
        const float windAngle = 0.6f + 0.35f * std::sin(f.time * 0.013f);
        const float windStrength = 0.6f + 0.25f * std::sin(f.time * 0.21f) + 0.15f * std::sin(f.time * 0.57f + 1.3f);
        fc.wind = XMFLOAT4(std::cos(windAngle), std::sin(windAngle), windStrength,
                           static_cast<float>(SEA_LEVEL) + WaterSurfaceHeight(0));
        fc.weather = XMFLOAT4(Clamp(f.rain, 0.0f, 1.0f), Clamp(f.wetness, 0.0f, 1.0f), Clamp(f.cloudCover, 0.0f, 1.0f),
                              Clamp(f.lightning, 0.0f, 1.0f));
        fc.env = XMFLOAT4(static_cast<float>(f.dimension), f.seasonPhase, Saturate(f.snowCover), Saturate(f.fog));
        fc.env2 = XMFLOAT4(Saturate(f.snowfall), Saturate(f.heat), Saturate(f.damageFlash), static_cast<float>(f.region));

        D3D11_MAPPED_SUBRESOURCE mapped;
        if (SUCCEEDED(ctx->Map(frameCB.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
        {
            std::memcpy(mapped.pData, &fc, sizeof(fc));
            ctx->Unmap(frameCB.Get(), 0);
        }
    }

    void UpdatePassConstants()
    {
        D3D11_MAPPED_SUBRESOURCE mapped;
        if (SUCCEEDED(ctx->Map(passCB.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
        {
            std::memcpy(mapped.pData, &pass, sizeof(pass));
            ctx->Unmap(passCB.Get(), 0);
        }
    }

    // Nearest point lights (up to MAX_POINT_LIGHTS) whose sphere touches the view frustum, flicker applied,
    // into LightsCB (b3).
    void UploadLights(const std::vector<PointLight>* src, float time)
    {
        lights.count[0] = 0;
        if (src && !src->empty())
        {
            const Vec3 eye(fc.cameraPos.x, fc.cameraPos.y, fc.cameraPos.z);
            lightOrder.clear();
            for (uint32_t i = 0; i < static_cast<uint32_t>(src->size()); ++i)
            {
                const PointLight& l = (*src)[i];
                if (l.radius <= 0.0f) continue;
                const Vec3 p(l.pos[0], l.pos[1], l.pos[2]);
                const Vec3 r(l.radius, l.radius, l.radius);
                if (!frustum.IntersectsAABB(p - r, p + r)) continue;
                lightOrder.emplace_back(std::max(Length(p - eye) - l.radius, 0.0f), i);
            }
            const size_t n = std::min(lightOrder.size(), static_cast<size_t>(MAX_POINT_LIGHTS));
            if (lightOrder.size() > n)
                std::nth_element(lightOrder.begin(), lightOrder.begin() + static_cast<std::ptrdiff_t>(n), lightOrder.end(),
                                 [](const auto& a, const auto& b) { return a.first < b.first; });
            for (size_t k = 0; k < n; ++k)
            {
                const PointLight& l = (*src)[lightOrder[k].second];
                // fire-like flicker: three detuned sines with a phase from the light's position
                float ph = std::sin(l.pos[0] * 12.9898f + l.pos[1] * 37.719f + l.pos[2] * 78.233f) * 43758.5453f;
                ph = (ph - std::floor(ph)) * 6.2832f;
                const float wobble = 0.5f + 0.5f * (0.5f * std::sin(time * 9.3f + ph) + 0.3f * std::sin(time * 23.1f + ph * 1.7f) +
                                                    0.2f * std::sin(time * 4.7f + ph * 0.3f));
                const float mult = 1.0f - Saturate(l.flicker) * 0.4f * wobble;
                lights.posRadius[k] = XMFLOAT4(l.pos[0], l.pos[1], l.pos[2], l.radius);
                lights.color[k] = XMFLOAT4(l.color[0] * mult, l.color[1] * mult, l.color[2] * mult, 0.0f);
            }
            lights.count[0] = static_cast<uint32_t>(n);
        }
        BinLightTiles();
        D3D11_MAPPED_SUBRESOURCE mapped;
        if (SUCCEEDED(ctx->Map(lightsCB.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
        {
            std::memcpy(mapped.pData, &lights, sizeof(lights));
            ctx->Unmap(lightsCB.Get(), 0);
        }
    }

    // Screen-tile light masks (LightsCB tiles, LightTileMask in shaders/common.hlsli): each light's sphere as a
    // view-space box, its corners projected to a conservative screen rectangle; a light whose
    // reach crosses the near plane covers every tile.
    void BinLightTiles()
    {
        constexpr int TX = 16, TY = 9;
        std::memset(lights.tiles, 0, sizeof(lights.tiles));
        const XMMATRIX view = XMLoadFloat4x4(&fc.view), proj = XMLoadFloat4x4(&fc.proj);
        const float zNear = fc.timeParams.z;
        for (uint32_t k = 0; k < lights.count[0]; ++k)
        {
            const XMFLOAT4& pr = lights.posRadius[k];
            const float reach = pr.w;
            XMFLOAT3 c;
            XMStoreFloat3(&c, XMVector3TransformCoord(XMVectorSet(pr.x, pr.y, pr.z, 1.0f), view));
            int x0 = 0, y0 = 0, x1 = TX - 1, y1 = TY - 1;
            if (c.z - reach > zNear)
            {
                float minX = 1e9f, minY = 1e9f, maxX = -1e9f, maxY = -1e9f;
                for (int corner = 0; corner < 8; ++corner)
                {
                    const XMVECTOR v = XMVectorSet(c.x + ((corner & 1) ? reach : -reach), c.y + ((corner & 2) ? reach : -reach),
                                                   c.z + ((corner & 4) ? reach : -reach), 1.0f);
                    XMFLOAT4 clip;
                    XMStoreFloat4(&clip, XMVector4Transform(v, proj));
                    const float x = clip.x / clip.w, y = clip.y / clip.w;
                    minX = std::min(minX, x); maxX = std::max(maxX, x);
                    minY = std::min(minY, y); maxY = std::max(maxY, y);
                }
                if (maxX < -1.0f || minX > 1.0f || maxY < -1.0f || minY > 1.0f) continue;
                // ndc -> tile (screen y runs down)
                x0 = std::clamp(static_cast<int>(std::floor((minX * 0.5f + 0.5f) * TX)), 0, TX - 1);
                x1 = std::clamp(static_cast<int>(std::floor((maxX * 0.5f + 0.5f) * TX)), 0, TX - 1);
                y0 = std::clamp(static_cast<int>(std::floor((0.5f - maxY * 0.5f) * TY)), 0, TY - 1);
                y1 = std::clamp(static_cast<int>(std::floor((0.5f - minY * 0.5f) * TY)), 0, TY - 1);
            }
            const uint32_t bit = 1u << (k & 31u), word = k >> 5;
            for (int ty = y0; ty <= y1; ++ty)
                for (int tx = x0; tx <= x1; ++tx)
                {
                    const int t = ty * TX + tx;
                    lights.tiles[t >> 1][(t & 1) * 2 + word] |= bit;
                }
        }
    }

    // b0 + samplers for VS/PS/CS, b1 for VS/PS, b3 (point lights) for VS/PS. Called at frame start and after
    // Sky/PostProcess.
    void BindFrameResources()
    {
        ID3D11Buffer* cbs[2] = {frameCB.Get(), passCB.Get()};
        ID3D11SamplerState* ss[5];
        for (int i = 0; i < 5; ++i) ss[i] = samplers[i].Get();
        ctx->VSSetConstantBuffers(0, 2, cbs);
        ctx->PSSetConstantBuffers(0, 2, cbs);
        ID3D11Buffer* lcb = lightsCB.Get();
        ctx->VSSetConstantBuffers(3, 1, &lcb);
        ctx->PSSetConstantBuffers(3, 1, &lcb);
        ctx->CSSetConstantBuffers(0, 1, cbs);
        ctx->VSSetSamplers(0, 5, ss);
        ctx->PSSetSamplers(0, 5, ss);
        ctx->CSSetSamplers(0, 5, ss);
    }

    void UnbindShaderResources()
    {
        ID3D11ShaderResourceView* nulls[SRV_SLOTS] = {};
        ctx->VSSetShaderResources(0, SRV_SLOTS, nulls);
        ctx->PSSetShaderResources(0, SRV_SLOTS, nulls);
    }

    void SetViewport(float w, float h)
    {
        D3D11_VIEWPORT vp{0.0f, 0.0f, w, h, 0.0f, 1.0f};
        ctx->RSSetViewports(1, &vp);
    }

    // ------------------------------------------------------------------------------------------
    // Passes
    // ------------------------------------------------------------------------------------------

    // Top-down depth of the chunk meshes around the camera: highest opaque/cutout surface per column
    // (where rain stops) and highest water surface (caustics / shores at any water level). Cheap, but only
    // redone when the camera crosses a snap line or (at most every 4th frame) when chunk meshes changed.
    void RenderHeightMaps(const Vec3& eye)
    {
        const int ox = FloorDiv(FloorToInt(eye.x), HEIGHT_MAP_SNAP) * HEIGHT_MAP_SNAP - HEIGHT_MAP_SIZE / 2;
        const int oz = FloorDiv(FloorToInt(eye.z), HEIGHT_MAP_SNAP) * HEIGHT_MAP_SNAP - HEIGHT_MAP_SIZE / 2;
        ++heightFramesSinceBuild;
        const bool moved = ox != heightOriginX || oz != heightOriginZ;
        if (heightValid && !moved && !(heightDirty && heightFramesSinceBuild >= 4)) return;
        heightOriginX = ox;
        heightOriginZ = oz;
        heightDirty = false;
        heightFramesSinceBuild = 0;
        heightValid = true;

        // x -> u, z -> v (row 0 at z = oz), y -> depth (TOP - y) / RANGE; row-vector convention.
        const float s = static_cast<float>(HEIGHT_MAP_SIZE);
        pass.heightViewProj = XMFLOAT4X4(2.0f / s, 0.0f, 0.0f, 0.0f,                     //
                                         0.0f, 0.0f, -1.0f / HEIGHT_MAP_RANGE, 0.0f,     //
                                         0.0f, -2.0f / s, 0.0f, 0.0f,                    //
                                         -2.0f * static_cast<float>(ox) / s - 1.0f,      //
                                         1.0f + 2.0f * static_cast<float>(oz) / s,       //
                                         HEIGHT_MAP_TOP / HEIGHT_MAP_RANGE, 1.0f);
        pass.heightMap = XMFLOAT4(static_cast<float>(ox), static_cast<float>(oz), 1.0f / s, s);
        pass.heightMapY = XMFLOAT4(HEIGHT_MAP_TOP, HEIGHT_MAP_RANGE, 0.0f, 0.0f);
        UpdatePassConstants();

        UnbindShaderResources();
        chunks.GatherArea(ox, oz, ox + HEIGHT_MAP_SIZE, oz + HEIGHT_MAP_SIZE, heightChunks);
        SetViewport(s, s);
        ctx->IASetInputLayout(shaders.chunkLayout.Get());
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(shaders.heightVS.Get(), nullptr, 0);
        ctx->PSSetShader(nullptr, nullptr, 0);
        ctx->RSSetState(rsNoCull.Get()); // the projection mirrors the winding; side faces are edge-on anyway
        ctx->OMSetDepthStencilState(dsWrite.Get(), 0);
        ctx->OMSetBlendState(bsOpaque.Get(), nullptr, 0xffffffff);

        ctx->OMSetRenderTargets(0, nullptr, occluderMap.dsv.Get());
        ctx->ClearDepthStencilView(occluderMap.dsv.Get(), D3D11_CLEAR_DEPTH, 1.0f, 0);
        ChunkRenderer::Draw(ctx.Get(), heightChunks, BUCKET_OPAQUE);
        ChunkRenderer::Draw(ctx.Get(), heightChunks, BUCKET_CUTOUT); // cross plants are edge-on: ignored

        ctx->OMSetRenderTargets(0, nullptr, waterMap.dsv.Get());
        ctx->ClearDepthStencilView(waterMap.dsv.Get(), D3D11_CLEAR_DEPTH, 1.0f, 0);
        ChunkRenderer::Draw(ctx.Get(), heightChunks, BUCKET_WATER);
        ctx->OMSetRenderTargets(0, nullptr, nullptr);
    }

    void RenderShadows()
    {
        UnbindShaderResources();
        if (!shadowsEnabled)
        {
            if (!shadowMapsCleared)
            {
                for (auto& d : shadowDSV) ctx->ClearDepthStencilView(d.Get(), D3D11_CLEAR_DEPTH, 1.0f, 0);
                shadowMapsCleared = true;
            }
            return;
        }
        shadowMapsCleared = false;

        SetViewport(static_cast<float>(SHADOW_MAP_SIZE), static_cast<float>(SHADOW_MAP_SIZE));
        ctx->IASetInputLayout(shaders.chunkLayout.Get());
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(shaders.shadowVS.Get(), nullptr, 0);
        ctx->PSSetShaderResources(0, 1, blockTextures.GetAddressOf());
        ctx->OMSetDepthStencilState(dsWrite.Get(), 0);
        ctx->OMSetBlendState(bsOpaque.Get(), nullptr, 0xffffffff);

        for (int c = 0; c < SHADOW_CASCADES; ++c)
        {
            pass.passInfo[0] = static_cast<uint32_t>(c);
            UpdatePassConstants();
            ctx->OMSetRenderTargets(0, nullptr, shadowDSV[c].Get());
            ctx->ClearDepthStencilView(shadowDSV[c].Get(), D3D11_CLEAR_DEPTH, 1.0f, 0);
            chunks.GatherShadowCasters(XMLoadFloat4x4(&fc.shadowViewProj[c]), casters);

            ctx->RSSetState(rsShadow.Get());
            ctx->PSSetShader(nullptr, nullptr, 0);
            ChunkRenderer::Draw(ctx.Get(), casters, BUCKET_OPAQUE);

            ctx->RSSetState(rsShadowNoCull.Get());
            ctx->PSSetShader(shaders.shadowCutoutPS.Get(), nullptr, 0);
            ChunkRenderer::Draw(ctx.Get(), casters, BUCKET_CUTOUT);

            // boxes are closed solids like blocks: back faces only
            if (boxes.Count(BoxRenderer::RANGE_CASTERS) > 0)
            {
                ctx->RSSetState(rsShadow.Get());
                ctx->PSSetShader(nullptr, nullptr, 0);
                ctx->VSSetShader(shaders.boxShadowVS.Get(), nullptr, 0);
                boxes.Draw(ctx.Get(), BoxRenderer::RANGE_CASTERS);
                ctx->VSSetShader(shaders.shadowVS.Get(), nullptr, 0);
                ctx->IASetInputLayout(shaders.chunkLayout.Get());
                ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            }
        }
        boxes.Unbind(ctx.Get());
        ctx->OMSetRenderTargets(0, nullptr, nullptr);
    }

    void RenderSkyAndClear()
    {
        const float k = std::max(fc.timeParams.y, 0.04f);
        const float clear[4] = {0.42f * k, 0.58f * k, 0.85f * k, 1.0f}; // stands in if the sky draws nothing
        ctx->ClearRenderTargetView(hdr.rtv.Get(), clear);
        ctx->ClearDepthStencilView(depth.dsv.Get(), D3D11_CLEAR_DEPTH, 1.0f, 0);
        SetViewport(static_cast<float>(width), static_cast<float>(height));
        ctx->OMSetRenderTargets(1, hdr.rtv.GetAddressOf(), nullptr);
        sky.Render(ctx.Get(), !underground);
        BindFrameResources();
    }

    void RenderTerrain()
    {
        SetViewport(static_cast<float>(width), static_cast<float>(height));
        ctx->OMSetRenderTargets(1, hdr.rtv.GetAddressOf(), depth.dsv.Get());
        ctx->OMSetDepthStencilState(dsWrite.Get(), 0);
        ctx->OMSetBlendState(bsOpaque.Get(), nullptr, 0xffffffff);
        ctx->IASetInputLayout(shaders.chunkLayout.Get());
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(shaders.terrainVS.Get(), nullptr, 0);

        ID3D11ShaderResourceView* srvs[SRV_SLOTS] = {blockTextures.Get(), shadowSRV.Get(),   nullptr,
                                                     nullptr,             waterNoise.Get(),  nullptr,
                                                     occluderMap.srv.Get(), waterMap.srv.Get()};
        ctx->PSSetShaderResources(0, SRV_SLOTS, srvs);

        ctx->RSSetState(rsSolid.Get());
        ctx->PSSetShader(shaders.terrainPS.Get(), nullptr, 0);
        ChunkRenderer::Draw(ctx.Get(), visible, BUCKET_OPAQUE); // front-to-back for early-z

        ctx->RSSetState(rsNoCull.Get()); // plants are single quads seen from both sides
        ctx->PSSetShader(shaders.terrainCutoutPS.Get(), nullptr, 0);
        ChunkRenderer::Draw(ctx.Get(), visible, BUCKET_CUTOUT);

        // Opaque boxes with the same resources bound: before water, so it refracts and reflects them.
        if (boxes.Count(BoxRenderer::RANGE_OPAQUE) > 0)
        {
            ctx->RSSetState(rsSolid.Get());
            ctx->VSSetShader(shaders.boxVS.Get(), nullptr, 0);
            ctx->PSSetShader(shaders.boxPS.Get(), nullptr, 0);
            boxes.Draw(ctx.Get(), BoxRenderer::RANGE_OPAQUE);
            boxes.Unbind(ctx.Get());
        }
    }

    // Translucent boxes after water, back to front, premultiplied. No hardware depth test: the shader tests
    // against the pre-water depth and tints what lies behind a water surface (jellyfish, ghosts, bubbles).
    void RenderTranslucentBoxes()
    {
        if (boxes.Count(BoxRenderer::RANGE_TRANSLUCENT) == 0) return;
        SetViewport(static_cast<float>(width), static_cast<float>(height));
        ctx->OMSetRenderTargets(1, hdr.rtv.GetAddressOf(), nullptr);
        ctx->OMSetDepthStencilState(dsOff.Get(), 0);
        ctx->OMSetBlendState(bsPremul.Get(), nullptr, 0xffffffff);
        ctx->RSSetState(rsSolid.Get());
        ID3D11ShaderResourceView* preWater = waterDrawn ? depthCopy.srv.Get() : depth.srv.Get();
        ID3D11ShaderResourceView* srvs[SRV_SLOTS] = {blockTextures.Get(), shadowSRV.Get(),      preWater,
                                                     depth.srv.Get(),     waterNoise.Get(),     nullptr,
                                                     occluderMap.srv.Get(), waterMap.srv.Get()};
        ctx->PSSetShaderResources(0, SRV_SLOTS, srvs);
        ctx->VSSetShader(shaders.boxVS.Get(), nullptr, 0);
        ctx->PSSetShader(shaders.boxTranslucentPS.Get(), nullptr, 0);
        boxes.Draw(ctx.Get(), BoxRenderer::RANGE_TRANSLUCENT);
        boxes.Unbind(ctx.Get());
        UnbindShaderResources();
    }

    // Held items (BOX_VIEW_SPACE): last, squeezed into the front 0.1% of the depth range so they never clip into
    // walls, lit with the light at the camera.
    void RenderViewBoxes()
    {
        if (boxes.Count(BoxRenderer::RANGE_VIEW) == 0) return;
        const D3D11_VIEWPORT vp{0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 0.0f, 0.001f};
        ctx->RSSetViewports(1, &vp);
        ctx->OMSetRenderTargets(1, hdr.rtv.GetAddressOf(), depth.dsv.Get());
        ctx->OMSetDepthStencilState(dsWrite.Get(), 0);
        ctx->OMSetBlendState(bsOpaque.Get(), nullptr, 0xffffffff);
        ctx->RSSetState(rsSolid.Get());
        ID3D11ShaderResourceView* srvs[SRV_SLOTS] = {blockTextures.Get(), shadowSRV.Get(),  nullptr,
                                                     nullptr,             waterNoise.Get(), nullptr,
                                                     occluderMap.srv.Get(), waterMap.srv.Get()};
        ctx->PSSetShaderResources(0, SRV_SLOTS, srvs);
        ctx->VSSetShader(shaders.boxViewVS.Get(), nullptr, 0);
        ctx->PSSetShader(shaders.boxViewPS.Get(), nullptr, 0);
        boxes.Draw(ctx.Get(), BoxRenderer::RANGE_VIEW);
        boxes.Unbind(ctx.Get());
        UnbindShaderResources();
        SetViewport(static_cast<float>(width), static_cast<float>(height));
    }

    void RenderWater()
    {
        waterDrawn = false;
        bool anyWater = false;
        for (const GpuChunk* c : visible) anyWater = anyWater || c->parts[BUCKET_WATER].indexCount > 0;
        if (!anyWater) return;
        waterDrawn = true;

        // Snapshot the scene without water for refraction, absorption and screen-space reflections.
        ctx->CopyResource(hdrCopy.tex.Get(), hdr.tex.Get());
        ctx->CopyResource(depthCopy.tex.Get(), depth.tex.Get());

        ctx->IASetInputLayout(shaders.chunkLayout.Get());
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(shaders.waterVS.Get(), nullptr, 0);
        ctx->RSSetState(rsNoCull.Get()); // surfaces are visible from below

        // 1) Depth pre-pass: the nearest water surface per pixel (also gives PostProcess water depth).
        ctx->OMSetRenderTargets(0, nullptr, depth.dsv.Get());
        ctx->OMSetDepthStencilState(dsWrite.Get(), 0);
        ctx->PSSetShader(nullptr, nullptr, 0);
        ChunkRenderer::Draw(ctx.Get(), visible, BUCKET_WATER);

        // 2) Colour: depth test LESS_EQUAL without writes shades exactly that nearest surface once, so
        //    overlapping layers (falling columns, back faces) never double-blend.
        ctx->OMSetRenderTargets(1, hdr.rtv.GetAddressOf(), depth.dsv.Get());
        ctx->OMSetDepthStencilState(dsRead.Get(), 0);
        ctx->OMSetBlendState(bsOpaque.Get(), nullptr, 0xffffffff); // refraction is composited in the shader
        ID3D11ShaderResourceView* srvs[SRV_SLOTS] = {nullptr,             shadowSRV.Get(),  hdrCopy.srv.Get(),
                                                     depthCopy.srv.Get(), waterNoise.Get(), foamMap.SRV(),
                                                     occluderMap.srv.Get(), waterMap.srv.Get()};
        ctx->PSSetShaderResources(0, SRV_SLOTS, srvs);
        ctx->PSSetShader(shaders.waterPS.Get(), nullptr, 0);
        ChunkRenderer::Draw(ctx.Get(), visible, BUCKET_WATER);
        UnbindShaderResources();
    }

    // Streaks and ground splashes, or snow flakes (shaders/rain.hlsl), generated in the vertex shader from the
    // instance id.
    void RenderRain()
    {
        const float rain = fc.weather.x, snow = fc.env2.x;
        if (rain < 0.005f && snow < 0.005f) return;
        const UINT drops = rain < 0.005f ? 0u : static_cast<UINT>(RAIN_DROPS * rain);
        const UINT splashes = rain < 0.005f ? 0u : static_cast<UINT>(RAIN_SPLASHES * rain);
        const UINT flakes = snow < 0.005f ? 0u : static_cast<UINT>(SNOW_FLAKES * snow);

        SetViewport(static_cast<float>(width), static_cast<float>(height));
        ctx->OMSetRenderTargets(1, hdr.rtv.GetAddressOf(), depth.dsvReadOnly.Get());
        ctx->OMSetDepthStencilState(dsRead.Get(), 0);
        ctx->OMSetBlendState(bsPremul.Get(), nullptr, 0xffffffff);
        ctx->RSSetState(rsNoCull.Get());
        ctx->IASetInputLayout(nullptr);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        ID3D11ShaderResourceView* maps[2] = {occluderMap.srv.Get(), waterMap.srv.Get()};
        ctx->VSSetShaderResources(6, 2, maps);

        if (drops > 0)
        {
            ctx->VSSetShader(shaders.rainVS.Get(), nullptr, 0);
            ctx->PSSetShader(shaders.rainPS.Get(), nullptr, 0);
            ctx->DrawInstanced(4, drops, 0, 0);
        }
        if (flakes > 0)
        {
            ctx->VSSetShader(shaders.snowVS.Get(), nullptr, 0);
            ctx->PSSetShader(shaders.snowPS.Get(), nullptr, 0);
            ctx->DrawInstanced(4, flakes, 0, 0);
        }
        if (splashes > 0)
        {
            ctx->VSSetShader(shaders.splashVS.Get(), nullptr, 0);
            ctx->PSSetShader(shaders.splashPS.Get(), nullptr, 0);
            ctx->DrawInstanced(4, splashes, 0, 0);
        }
        UnbindShaderResources();
    }

    void RenderParticles(const std::vector<Particle>& particles)
    {
        if (particles.empty()) return;
        const Vec3 eye(fc.cameraPos.x, fc.cameraPos.y, fc.cameraPos.z);

        particleOrder.clear();
        for (uint32_t i = 0; i < particles.size(); ++i)
        {
            const Particle& p = particles[i];
            if (p.life <= 0.0f || p.maxLife <= 0.0f) continue;
            const Vec3 d = p.pos - eye;
            particleOrder.emplace_back(Dot(d, d), i);
        }
        if (particleOrder.empty()) return;
        std::sort(particleOrder.begin(), particleOrder.end(),
                  [](const auto& a, const auto& b) { return a.first > b.first; }); // back-to-front

        const UINT count = static_cast<UINT>(particleOrder.size());
        EnsureParticleCapacity(count);
        if (!particleVB) return;
        D3D11_MAPPED_SUBRESOURCE mapped;
        if (FAILED(ctx->Map(particleVB.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return;
        auto* dst = static_cast<ParticleInstance*>(mapped.pData);
        for (UINT i = 0; i < count; ++i)
        {
            const Particle& p = particles[particleOrder[i].second];
            // Fade in over the first 10% of life, out over the last 30%.
            const float remaining = Saturate(p.life / p.maxLife);
            const float fade = SmoothStepF(0.0f, 0.1f, 1.0f - remaining) * SmoothStepF(0.0f, 0.3f, remaining);
            ParticleInstance& inst = dst[i];
            inst = ParticleInstance{{p.pos.x, p.pos.y, p.pos.z, p.size},
                                    {p.vel.x, p.vel.y, p.vel.z, fade},
                                    {p.color[0], p.color[1], p.color[2], p.color[3]},
                                    static_cast<uint32_t>(p.type),
                                    ParticleSeed(p),
                                    std::max(p.maxLife - p.life, 0.0f),
                                    0};
        }
        ctx->Unmap(particleVB.Get(), 0);

        // Read-only depth lets the shader sample the (water-inclusive) depth for soft edges.
        ctx->OMSetRenderTargets(1, hdr.rtv.GetAddressOf(), depth.dsvReadOnly.Get());
        ctx->OMSetDepthStencilState(dsRead.Get(), 0);
        ctx->OMSetBlendState(bsPremul.Get(), nullptr, 0xffffffff);
        ctx->RSSetState(rsNoCull.Get());
        ctx->IASetInputLayout(shaders.particleLayout.Get());
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        const UINT stride = sizeof(ParticleInstance), offset = 0;
        ctx->IASetVertexBuffers(0, 1, particleVB.GetAddressOf(), &stride, &offset);
        ctx->VSSetShader(shaders.particleVS.Get(), nullptr, 0);
        ctx->PSSetShader(shaders.particlePS.Get(), nullptr, 0);
        ID3D11ShaderResourceView* shadow = shadowSRV.Get();
        ctx->VSSetShaderResources(1, 1, &shadow);
        ID3D11ShaderResourceView* srvs[SRV_SLOTS] = {nullptr, nullptr, nullptr, depth.srv.Get(), waterNoise.Get(), nullptr};
        ctx->PSSetShaderResources(0, SRV_SLOTS, srvs);
        ctx->DrawInstanced(4, count, 0, 0);
        UnbindShaderResources();
    }

    void RenderSelection()
    {
        if (fc.selection.w < 0.5f) return;
        ctx->OMSetRenderTargets(1, hdr.rtv.GetAddressOf(), depth.dsv.Get());
        ctx->OMSetDepthStencilState(dsRead.Get(), 0);
        ctx->OMSetBlendState(bsAlpha.Get(), nullptr, 0xffffffff);
        ctx->RSSetState(rsNoCull.Get());
        ctx->IASetInputLayout(nullptr);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(shaders.selectionVS.Get(), nullptr, 0);
        ctx->PSSetShader(shaders.selectionPS.Get(), nullptr, 0);
        ctx->Draw(72, 0);
    }

    void Composite()
    {
        ctx->OMSetRenderTargets(0, nullptr, nullptr);
        UnbindShaderResources();
        if (!internalTonemap)
        {
            post.Apply(ctx.Get(), hdr.srv.Get(), depth.srv.Get(), backBufferRTV.Get(),
                       shadowsEnabled ? shadowSRV.Get() : nullptr, lights.count[0] > 0);
            BindFrameResources();
            return;
        }
        SetViewport(static_cast<float>(width), static_cast<float>(height));
        ctx->OMSetRenderTargets(1, backBufferRTV.GetAddressOf(), nullptr);
        ctx->OMSetDepthStencilState(dsOff.Get(), 0);
        ctx->OMSetBlendState(bsOpaque.Get(), nullptr, 0xffffffff);
        ctx->RSSetState(rsNoCull.Get());
        ctx->IASetInputLayout(nullptr);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(shaders.blitVS.Get(), nullptr, 0);
        ctx->PSSetShader(shaders.blitPS.Get(), nullptr, 0);
        ctx->PSSetShaderResources(0, 1, hdr.srv.GetAddressOf());
        ctx->Draw(3, 0);
        UnbindShaderResources();
    }

    void DrainDebugMessages()
    {
#ifdef _DEBUG
        if (!infoQueue) return;
        const UINT64 n = infoQueue->GetNumStoredMessages();
        for (UINT64 i = 0; i < n && debugMessagesLogged < 100; ++i)
        {
            SIZE_T len = 0;
            if (FAILED(infoQueue->GetMessage(i, nullptr, &len)) || len == 0) continue;
            std::vector<char> buf(len);
            auto* msg = reinterpret_cast<D3D11_MESSAGE*>(buf.data());
            if (FAILED(infoQueue->GetMessage(i, msg, &len))) continue;
            if (msg->Severity <= D3D11_MESSAGE_SEVERITY_WARNING)
            {
                LogError("D3D11: %.*s", static_cast<int>(msg->DescriptionByteLength), msg->pDescription);
                ++debugMessagesLogged;
            }
        }
        infoQueue->ClearStoredMessages();
#endif
    }
};

// ------------------------------------------------------------------------------------------------
// Public API
// ------------------------------------------------------------------------------------------------
Renderer::Renderer() : m(std::make_unique<Impl>()) {}

Renderer::~Renderer()
{
    Shutdown();
}

bool Renderer::Init(HWND hwnd, int width, int height)
{
    m->hwnd = hwnd;
    m->width = std::max(width, 1);
    m->height = std::max(height, 1);
    if (!m->CreateDevice() || !m->CreateSwapChain() || !m->CreateSizeDependent() || !m->CreateStates() ||
        !m->CreateShadowMaps())
        return false;

    if (!BuildShaderSet(m->device.Get(), m->shaders))
    {
        LogError("Renderer: shader compilation failed (fix the shader and press F5 to retry)");
        return false;
    }

    ID3D11ShaderResourceView* blockSrv = nullptr;
    if (CreateBlockTextureArray(m->device.Get(), m->ctx.Get(), &blockSrv) && blockSrv)
    {
        m->blockTextures.Attach(blockSrv);
    }
    else
    {
        if (blockSrv) blockSrv->Release();
        LogInfo("Block texture array unavailable; using flat fallback colours");
        if (!m->CreateFallbackBlockTextures()) return false;
    }
    if (!CreateWaterNoiseTexture(m->device.Get(), m->waterNoise.GetAddressOf()) || !m->foamMap.Init(m->device.Get()) ||
        !m->CreateDepthTarget(m->occluderMap, true, HEIGHT_MAP_SIZE) ||
        !m->CreateDepthTarget(m->waterMap, true, HEIGHT_MAP_SIZE))
    {
        LogError("Failed to create the water textures");
        return false;
    }

    if (!m->sky.Init(m->device.Get())) LogError("Sky renderer failed to initialise; the sky will be a flat colour");
    m->postReady = m->post.Init(m->device.Get(), m->width, m->height);
    m->internalTonemap = !m->postReady || std::getenv("VOXEL_NO_POST") != nullptr;
    if (!m->postReady) LogError("PostProcess failed to initialise; using the internal tonemap");
    else if (m->internalTonemap) LogInfo("VOXEL_NO_POST set: using the internal tonemap");
    if (!m->boxes.Init(m->device.Get())) LogError("Box renderer failed to initialise; entities will not be drawn");
    m->hudReady = m->hud.Init(m->device.Get(), m->blockTextures.Get());
    if (!m->hudReady) LogError("HUD failed to initialise; no HUD will be drawn");

    LogInfo("Renderer ready: %dx%d, %d shadow cascades of %d^2", m->width, m->height, SHADOW_CASCADES, SHADOW_MAP_SIZE);
    return true;
}

void Renderer::Shutdown()
{
    if (!m || !m->device) return;
    m->ctx->ClearState();
    m->ctx->Flush();
    m->sky.Shutdown();
    m->post.Shutdown();
    m->hud.Shutdown();
    m->boxes.Shutdown();
    m->chunks.Clear();
    m = std::make_unique<Impl>();
}

void Renderer::Resize(int width, int height)
{
    if (!m->swapChain || width <= 0 || height <= 0) return;
    if (width == m->width && height == m->height) return;
    m->width = width;
    m->height = height;

    m->ctx->ClearState();
    m->ctx->Flush();
    m->backBufferRTV.Reset();
    m->backBuffer.Reset();
    m->hdr.Reset();
    m->hdrCopy.Reset();
    m->depth.Reset();
    m->depthCopy.Reset();
    HRESULT hr = m->swapChain->ResizeBuffers(0, static_cast<UINT>(width), static_cast<UINT>(height),
                                             DXGI_FORMAT_UNKNOWN, m->swapChainFlags);
    if (FAILED(hr))
    {
        LogError("ResizeBuffers failed (hr=0x%08X)", static_cast<unsigned>(hr));
        return;
    }
    if (!m->CreateBackBufferViews() || !m->CreateSizeDependent()) return;
    if (m->postReady) m->post.Resize(m->device.Get(), width, height);
}

void Renderer::SetVSync(bool enabled)
{
    m->vsync = enabled;
}

void Renderer::UploadChunkMesh(const ChunkMesh& mesh)
{
    if (!m->device) return;
    if (m->chunks.Upload(m->device.Get(), mesh)) m->impactsDirty = true;
    m->heightDirty = true;
}

void Renderer::RemoveChunkMesh(const ChunkCoord& coord)
{
    if (m->chunks.Remove(coord)) m->impactsDirty = true;
    m->heightDirty = true;
}

void Renderer::ClearChunkMeshes()
{
    m->chunks.Clear();
    m->impactsDirty = true;
    m->heightDirty = true;
}

void Renderer::RenderFrame(const FrameParams& frame, const std::vector<Particle>& particles)
{
    Impl& r = *m;
    if (!r.device || !r.backBufferRTV || !r.hdr.rtv) return;

    r.UpdateFrameConstants(frame);
    r.UploadLights(frame.lights, frame.time);
    r.boxes.Prepare(r.device.Get(), r.ctx.Get(), frame.boxes, frame.eye);
    r.foamMap.Update(r.ctx.Get(), r.chunks, frame.eye, r.impactsDirty);
    r.impactsDirty = false;
    r.pass.foamMap = XMFLOAT4(r.foamMap.OriginX(), r.foamMap.OriginZ(), 1.0f / FoamMap::SIZE, 0.0f);
    r.pass.passInfo[0] = 0;
    r.UpdatePassConstants();
    r.BindFrameResources();

    r.RenderHeightMaps(frame.eye);
    r.RenderShadows();
    r.pass.passInfo[0] = 0;
    r.UpdatePassConstants();

    r.chunks.GatherVisible(r.frustum, frame.eye, r.visible);
    r.RenderSkyAndClear();
    r.RenderTerrain();
    r.RenderWater();
    r.RenderTranslucentBoxes();
    r.RenderRain();
    r.RenderParticles(particles);
    r.RenderSelection();
    r.RenderViewBoxes();
    r.Composite();
    if (r.hudReady && frame.hud.visible)
    {
        r.hud.Render(r.ctx.Get(), r.backBufferRTV.Get(), r.width, r.height, frame.hud, frame.ui);
        r.BindFrameResources();
    }

    if (!r.screenshotPath.empty())
    {
        SaveTextureToPng(r.device.Get(), r.ctx.Get(), r.backBuffer.Get(), r.screenshotPath.c_str());
        r.screenshotPath.clear();
    }

    const UINT presentFlags = (!r.vsync && r.allowTearing) ? DXGI_PRESENT_ALLOW_TEARING : 0;
    HRESULT hr = r.swapChain->Present(r.vsync ? 1 : 0, presentFlags);
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET)
        LogError("GPU device lost (reason 0x%08X)", static_cast<unsigned>(r.device->GetDeviceRemovedReason()));
    r.DrainDebugMessages();

    if (r.statsEvery < 0)
    {
        const char* env = std::getenv("VOXEL_STATS");
        r.statsEvery = env ? std::max(1, std::atoi(env) > 0 ? std::atoi(env) : 240) : 0;
        r.statsLast = std::chrono::steady_clock::now();
    }
    else if (r.statsEvery > 0)
    {
        const auto now = std::chrono::steady_clock::now();
        const double ms = std::chrono::duration<double, std::milli>(now - r.statsLast).count();
        r.statsLast = now;
        r.statsSumMs += ms;
        r.statsMaxMs = std::max(r.statsMaxMs, ms);
        if (++r.statsFrames >= r.statsEvery)
        {
            const double avg = r.statsSumMs / r.statsFrames;
            LogInfo("stats: %.2f ms avg (%.0f fps), %.2f ms worst over %d frames; %zu chunks drawn, %zu particles",
                    avg, 1000.0 / avg, r.statsMaxMs, r.statsFrames, r.visible.size(), particles.size());
            r.statsFrames = 0;
            r.statsSumMs = r.statsMaxMs = 0.0;
        }
    }
}

bool Renderer::ReloadShaders()
{
    if (!m->device) return false;
    ShaderSet fresh;
    bool ok = BuildShaderSet(m->device.Get(), fresh);
    if (ok) m->shaders = std::move(fresh);
    else LogError("Renderer shader reload failed; keeping the previous shaders");
    ok = m->sky.ReloadShaders(m->device.Get()) && ok;
    if (m->postReady) ok = m->post.ReloadShaders(m->device.Get()) && ok;
    if (m->hudReady) ok = m->hud.ReloadShaders(m->device.Get()) && ok;
    if (ok) LogInfo("Shaders reloaded");
    return ok;
}

void Renderer::RequestScreenshot(const wchar_t* pngPath)
{
    m->screenshotPath = pngPath ? pngPath : L"";
}
