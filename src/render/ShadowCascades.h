#pragma once
#include <DirectXMath.h>

#include "core/MathTypes.h"

constexpr int SHADOW_CASCADES = 4;
constexpr int SHADOW_MAP_SIZE = 2048;

struct ShadowCascadeSetup
{
    DirectX::XMFLOAT4X4 viewProj[SHADOW_CASCADES]; // world -> shadow clip space
    float splits[SHADOW_CASCADES] = {};            // view-space far z of each cascade
};

// Stable cascaded shadow maps: each cascade is an orthographic projection around the bounding sphere
// of its slice of the view frustum (radius independent of camera rotation), snapped to whole shadow
// texels in light space so the shadows don't shimmer when the camera moves or turns.
// Cascades cover ~[near,16], [16,48], [48,128], [128,shadowFar]. lightDir = normalized direction TO the light.
// The light-space depth range only spans the sphere: casters in front of it are clamped onto the near
// plane by rendering with depth clipping disabled ("pancaking").
void ComputeShadowCascades(DirectX::FXMMATRIX invView, float fovY, float aspect, float nearZ, float shadowFar,
                           const Vec3& lightDir, ShadowCascadeSetup& out);
