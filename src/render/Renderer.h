#pragma once
#include <windows.h>

#include <memory>
#include <vector>

#include "core/MathTypes.h"
#include "game/Particle.h"
#include "render/Hud.h"
#include "world/Chunk.h"

struct ChunkMesh;

struct FrameParams
{
    Vec3 eye;              // camera position (world)
    float yaw = 0.0f;      // radians, see MathTypes.h conventions
    float pitch = 0.0f;
    float fovY = 1.2217f;  // radians
    float time = 0.0f;     // seconds since start (animation)
    float timeOfDay = 0.3f; // 0..1: 0 = midnight, 0.25 = sunrise, 0.5 = noon, 0.75 = sunset
    bool underwater = false;
    bool hasSelection = false;
    int selection[3] = {};
    int renderDistanceChunks = 12;
    // Weather (see game/Weather.h); mirrored into FrameConstants::weather.
    float rain = 0.0f;        // 0..1 rain intensity
    float wetness = 0.0f;     // 0..1 surface wetness (lags rain)
    float cloudCover = 0.35f; // 0..1
    float lightning = 0.0f;   // 0..1 flash
    HudData hud;              // drawn after post-processing when hud.visible
};

// DirectX 11 renderer. Pipeline per frame:
//   cascaded shadow maps -> HDR target: sky (SkyRenderer) -> opaque terrain -> cutout terrain ->
//   copy scene colour/depth -> water (refraction, reflection, waves, foam, flow) -> particles ->
//   selection box -> PostProcess (SSAO, god rays, bloom, underwater, tonemap, FXAA, crosshair) -> present.
class Renderer
{
public:
    Renderer();
    ~Renderer();
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    bool Init(HWND hwnd, int width, int height);
    void Shutdown();
    void Resize(int width, int height);
    void SetVSync(bool enabled);

    // Replaces the GPU mesh for mesh.coord (an empty mesh removes it).
    void UploadChunkMesh(const ChunkMesh& mesh);
    void RemoveChunkMesh(const ChunkCoord& coord);

    void RenderFrame(const FrameParams& frame, const std::vector<Particle>& particles);

    // Recompiles every shader from disk (F5). Keeps the old shaders if compilation fails.
    bool ReloadShaders();
    // The next RenderFrame writes its final image (before Present) to this PNG file.
    void RequestScreenshot(const wchar_t* pngPath);

private:
    struct Impl;
    std::unique_ptr<Impl> m;
};
