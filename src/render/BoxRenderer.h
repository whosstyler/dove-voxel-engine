#pragma once
#include <d3d11.h>

#include <cstdint>
#include <utility>
#include <vector>

#include "core/MathTypes.h"
#include "render/RenderBox.h"
#include "render/ShaderUtil.h"

// GPU side of FrameParams::boxes (render/RenderBox.h). Once per frame Prepare() sorts the boxes into draw
// ranges and uploads them as 64-byte records into one dynamic structured buffer (grown by doubling):
//   [shadow casters | opaque, no shadow | translucent, far -> near | view space]
// Draw() binds the buffer (VS t8) and the range's first record (b4, BoxPassCB in shaders/boxes.hlsl) and
// issues one instanced draw of the 36-vertex cube; the caller sets the shaders and pipeline state.
// No per-frame allocations once the scratch vectors and the buffer have grown to the scene's box count.
class BoxRenderer
{
public:
    enum Range
    {
        RANGE_CASTERS,     // opaque boxes casting shadows (shadow pass)
        RANGE_OPAQUE,      // every opaque world-space box (casters included)
        RANGE_TRANSLUCENT, // alpha < 255, sorted back to front
        RANGE_VIEW,        // BOX_VIEW_SPACE (held items), drawn last
        RANGE_COUNT
    };

    bool Init(ID3D11Device* device);
    void Shutdown();
    // Sorts and uploads this frame's boxes (null = none). eye = camera position (translucent sorting).
    void Prepare(ID3D11Device* device, ID3D11DeviceContext* ctx, const std::vector<RenderBox>* boxes, const Vec3& eye);
    UINT Count(Range r) const { return m_count[r]; }
    // One instanced draw of range r (nothing if it is empty). Leaves t8 / b4 bound; call Unbind when done.
    void Draw(ID3D11DeviceContext* ctx, Range r);
    void Unbind(ID3D11DeviceContext* ctx);

private:
    bool EnsureCapacity(ID3D11Device* device, UINT count);

    ComPtr<ID3D11Buffer> m_buffer;
    ComPtr<ID3D11ShaderResourceView> m_srv;
    ComPtr<ID3D11Buffer> m_cb;
    UINT m_capacity = 0;
    UINT m_first[RANGE_COUNT] = {};
    UINT m_count[RANGE_COUNT] = {};
    std::vector<uint32_t> m_casters, m_noShadow, m_view;
    std::vector<std::pair<float, uint32_t>> m_translucent;
};
