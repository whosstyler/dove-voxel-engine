#include "render/ShadowCascades.h"

using namespace DirectX;

void ComputeShadowCascades(FXMMATRIX invView, float fovY, float aspect, float nearZ, float shadowFar,
                           const Vec3& lightDir, ShadowCascadeSetup& out)
{
    const float splits[SHADOW_CASCADES] = {16.0f, 48.0f, 128.0f, std::max(shadowFar, 160.0f)};
    const float tanHalf = std::tan(fovY * 0.5f);
    // Squared distance of a frustum corner from the view axis, per unit of view depth squared.
    const float k = tanHalf * tanHalf * (1.0f + aspect * aspect);

    XMVECTOR L = XMVector3Normalize(ToXM(lightDir));
    XMVECTOR up = std::fabs(lightDir.y) > 0.99f ? XMVectorSet(0.0f, 0.0f, 1.0f, 0.0f) : XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
    // Rotation only (eye at the origin) so texel snapping in light space is consistent everywhere.
    XMMATRIX lightView = XMMatrixLookToLH(XMVectorZero(), XMVectorNegate(L), up);

    float prev = nearZ;
    for (int c = 0; c < SHADOW_CASCADES; ++c)
    {
        const float n = prev;
        const float f = splits[c];

        // Minimal sphere around the slice [n, f]: centre on the view axis at zc where the near and far
        // corners are equidistant (or the far-plane centre if that lies beyond f).
        float zc = 0.5f * (f + n) * (1.0f + k);
        float radius;
        if (zc >= f)
        {
            zc = f;
            radius = f * std::sqrt(k);
        }
        else
        {
            radius = std::sqrt(f * f * k + (f - zc) * (f - zc));
        }
        radius = std::ceil(radius * 16.0f) / 16.0f;

        XMVECTOR centerWS = XMVector3TransformCoord(XMVectorSet(0.0f, 0.0f, zc, 1.0f), invView);
        XMFLOAT3 cl;
        XMStoreFloat3(&cl, XMVector3TransformCoord(centerWS, lightView));

        const float texel = 2.0f * radius / static_cast<float>(SHADOW_MAP_SIZE);
        cl.x = std::floor(cl.x / texel) * texel;
        cl.y = std::floor(cl.y / texel) * texel;

        constexpr float Z_EXTRA = 4.0f;
        XMMATRIX proj = XMMatrixOrthographicOffCenterLH(cl.x - radius, cl.x + radius, cl.y - radius, cl.y + radius,
                                                        cl.z - radius - Z_EXTRA, cl.z + radius);
        XMStoreFloat4x4(&out.viewProj[c], lightView * proj);
        out.splits[c] = f;
        prev = f;
    }
}
