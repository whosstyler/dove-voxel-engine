#pragma once
#include <d3d11.h>

#include <cstdint>
#include <vector>

#include "core/MathTypes.h"
#include "render/ChunkRenderer.h"
#include "render/ShaderUtil.h"

// Tileable noise used by the water, caustics and particle shaders (bound at t4):
//   rg = slopes of a fractal height field in texture-uv units, encoded as slope / RANGE * 0.5 + 0.5
//   b  = the height field itself (0..1), a = an independent fractal noise (foam patterns).
constexpr int WATER_NOISE_SIZE = 256;
constexpr float WATER_NOISE_SLOPE_RANGE = 24.0f;

bool CreateWaterNoiseTexture(ID3D11Device* device, ID3D11ShaderResourceView** outSrv);

// Camera-centred map of where waterfalls land (bound at t5 for the water shader), one texel per block:
// r = foam intensity falling off around each impact, g / b = lowest / highest impact height / 255 among
// the impacts reaching the texel (a cascade over a stepped cliff lands on many ledges at different heights;
// all of them churn white). Rebuilt on the CPU only when the impact set changes or the camera moves to
// another 32-block cell.
class FoamMap
{
public:
    static constexpr int SIZE = 256;

    bool Init(ID3D11Device* device);
    void Update(ID3D11DeviceContext* ctx, const ChunkRenderer& chunks, const Vec3& eye, bool impactsChanged);
    ID3D11ShaderResourceView* SRV() const { return m_srv.Get(); }
    // World XZ of texel (0,0)'s corner.
    float OriginX() const { return static_cast<float>(m_originX); }
    float OriginZ() const { return static_cast<float>(m_originZ); }

private:
    ComPtr<ID3D11Texture2D> m_tex;
    ComPtr<ID3D11ShaderResourceView> m_srv;
    std::vector<uint8_t> m_pixels;
    std::vector<WaterImpact> m_impacts;
    int m_originX = 0, m_originZ = 0;
    bool m_valid = false;
};
