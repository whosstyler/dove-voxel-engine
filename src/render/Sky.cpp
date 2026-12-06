// STUB - replaced by the sky/post agent.
#include "render/Sky.h"

struct SkyRenderer::Impl
{
};

SkyRenderer::SkyRenderer() : m(std::make_unique<Impl>()) {}
SkyRenderer::~SkyRenderer() = default;
bool SkyRenderer::Init(ID3D11Device*) { return true; }
bool SkyRenderer::ReloadShaders(ID3D11Device*) { return true; }
void SkyRenderer::Render(ID3D11DeviceContext*) {}
void SkyRenderer::Shutdown() {}
