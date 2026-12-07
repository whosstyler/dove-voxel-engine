#pragma once
#include <d3d11.h>

#include <memory>

#include "core/MathTypes.h"
#include "ui/UiDraw.h"
#include "world/Block.h"

// Everything the HUD shows this frame (filled by main.cpp).
struct HudData
{
    bool visible = true;      // F1 hides the whole HUD
    BlockId hotbar[9] = {};   // block in each slot
    int hotbarSlot = 0;       // selected slot 0..8
    bool showDebug = false;   // F3 debug overlay
    float fps = 0.0f;
    float frameMs = 0.0f;
    Vec3 position;            // player feet position
    float yaw = 0.0f, pitch = 0.0f; // radians
    float timeOfDay = 0.0f;   // 0..1
    const char* biome = "";
    const char* weather = ""; // "Clear" / "Rain" / "Storm"
    int renderDistance = 0;
    int pendingWork = 0;
    int particleCount = 0;
    bool flying = false;
    bool underwater = false;
    unsigned seed = 0;
    float time = 0.0f;        // seconds since start (animation; the HUD detects slot changes itself)
};

// Screen-space HUD drawn onto the sRGB back buffer after post-processing: hotbar with isometric 3D block
// icons (sampled from the block texture array), selected-block name popup that fades out, and an F3 debug
// overlay drawn with a built-in bitmap font. Shader: shaders/hud.hlsl.
// Render() is called with FrameCB bound at b0 and samplers s0-s4 bound (see common.hlsli); it sets all other
// state it needs and must unbind its SRVs before returning.
class HudRenderer
{
public:
    HudRenderer();
    ~HudRenderer();
    bool Init(ID3D11Device* device, ID3D11ShaderResourceView* blockTextures);
    bool ReloadShaders(ID3D11Device* device);
    // ui: game UI commands drawn on top of the HUD (may be null).
    void Render(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* backBuffer, int width, int height,
                const HudData& hud, const UiDrawList* ui);
    void Shutdown();

private:
    struct Impl;
    std::unique_ptr<Impl> m;
};
