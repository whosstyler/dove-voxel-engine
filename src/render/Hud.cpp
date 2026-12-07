// HUD renderer (stub; implemented by the HUD work item).
#include "render/Hud.h"

struct HudRenderer::Impl
{
};

HudRenderer::HudRenderer() : m(std::make_unique<Impl>()) {}
HudRenderer::~HudRenderer() = default;

bool HudRenderer::Init(ID3D11Device*, ID3D11ShaderResourceView*) { return true; }
bool HudRenderer::ReloadShaders(ID3D11Device*) { return true; }
void HudRenderer::Render(ID3D11DeviceContext*, ID3D11RenderTargetView*, int, int, const HudData&) {}
void HudRenderer::Shutdown() {}
