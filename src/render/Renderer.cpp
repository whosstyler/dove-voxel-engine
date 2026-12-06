// STUB - replaced by the render-core agent.
#include "render/Renderer.h"

#include "world/Mesh.h"

struct Renderer::Impl
{
};

Renderer::Renderer() : m(std::make_unique<Impl>()) {}
Renderer::~Renderer() = default;
bool Renderer::Init(HWND, int, int) { return true; }
void Renderer::Shutdown() {}
void Renderer::Resize(int, int) {}
void Renderer::SetVSync(bool) {}
void Renderer::UploadChunkMesh(const ChunkMesh&) {}
void Renderer::RemoveChunkMesh(const ChunkCoord&) {}
void Renderer::RenderFrame(const FrameParams&, const std::vector<Particle>&) {}
bool Renderer::ReloadShaders() { return true; }
void Renderer::RequestScreenshot(const wchar_t*) {}
