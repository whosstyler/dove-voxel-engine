// STUB - replaced by the sky/post agent.
#include "render/PostProcess.h"

struct PostProcess::Impl
{
};

PostProcess::PostProcess() : m(std::make_unique<Impl>()) {}
PostProcess::~PostProcess() = default;
bool PostProcess::Init(ID3D11Device*, int, int) { return true; }
void PostProcess::Resize(ID3D11Device*, int, int) {}
bool PostProcess::ReloadShaders(ID3D11Device*) { return true; }
void PostProcess::Apply(ID3D11DeviceContext*, ID3D11ShaderResourceView*, ID3D11ShaderResourceView*,
                        ID3D11RenderTargetView*)
{
}
void PostProcess::Shutdown() {}
