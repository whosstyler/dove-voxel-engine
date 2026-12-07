#pragma once
#include <cmath>
#include <vector>

#include "core/MathTypes.h"
#include "render/RenderBox.h"

// ---------------------------------------------------------------------------------------------
// Tiny affine-transform helpers for building box-rigged models (creatures, NPCs, props).
// Mat34: row-major 3x4, column 3 = translation; p' = M * (p, 1). Compose parent * child.
// Typical rig:
//   Mat34 root = Mat34::Translate(pos) * Mat34::RotateY(yaw);
//   Mat34 head = root * Mat34::Translate({0, 0.6f, 0.3f}) * Mat34::RotateX(nod);
//   PushBox(out, head, {0, 0, 0}, {0.3f, 0.3f, 0.3f}, RGBA8(140, 90, 50));
// Models face +Z (yaw 0 = +Z, matching the camera convention).
// ---------------------------------------------------------------------------------------------
struct Mat34
{
    float m[3][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}};

    static Mat34 Identity() { return {}; }
    static Mat34 Translate(const Vec3& t)
    {
        Mat34 r;
        r.m[0][3] = t.x, r.m[1][3] = t.y, r.m[2][3] = t.z;
        return r;
    }
    static Mat34 Scale(const Vec3& s)
    {
        Mat34 r;
        r.m[0][0] = s.x, r.m[1][1] = s.y, r.m[2][2] = s.z;
        return r;
    }
    static Mat34 RotateY(float a) // yaw: +a turns +Z towards +X
    {
        Mat34 r;
        float c = std::cos(a), s = std::sin(a);
        r.m[0][0] = c, r.m[0][2] = s;
        r.m[2][0] = -s, r.m[2][2] = c;
        return r;
    }
    static Mat34 RotateX(float a) // pitch: +a tips +Z downwards (nod)
    {
        Mat34 r;
        float c = std::cos(a), s = std::sin(a);
        r.m[1][1] = c, r.m[1][2] = -s;
        r.m[2][1] = s, r.m[2][2] = c;
        return r;
    }
    static Mat34 RotateZ(float a) // roll
    {
        Mat34 r;
        float c = std::cos(a), s = std::sin(a);
        r.m[0][0] = c, r.m[0][1] = -s;
        r.m[1][0] = s, r.m[1][1] = c;
        return r;
    }

    Mat34 operator*(const Mat34& b) const
    {
        Mat34 r;
        for (int i = 0; i < 3; ++i)
        {
            for (int j = 0; j < 4; ++j)
            {
                float v = m[i][0] * b.m[0][j] + m[i][1] * b.m[1][j] + m[i][2] * b.m[2][j];
                if (j == 3) v += m[i][3];
                r.m[i][j] = v;
            }
        }
        return r;
    }
    Vec3 Point(const Vec3& p) const
    {
        return {m[0][0] * p.x + m[0][1] * p.y + m[0][2] * p.z + m[0][3],
                m[1][0] * p.x + m[1][1] * p.y + m[1][2] * p.z + m[1][3],
                m[2][0] * p.x + m[2][1] * p.y + m[2][2] * p.z + m[2][3]};
    }
    Vec3 Dir(const Vec3& d) const
    {
        return {m[0][0] * d.x + m[0][1] * d.y + m[0][2] * d.z, m[1][0] * d.x + m[1][1] * d.y + m[1][2] * d.z,
                m[2][0] * d.x + m[2][1] * d.y + m[2][2] * d.z};
    }
};

// Appends a box centred at `center` (in `parent` space) with full extents `size`.
inline RenderBox& PushBox(std::vector<RenderBox>& out, const Mat34& parent, const Vec3& center, const Vec3& size,
                          uint32_t color, uint8_t flags = BOX_NONE, float flash = 0.0f)
{
    Mat34 w = parent * Mat34::Translate(center) * Mat34::Scale(size);
    RenderBox b;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 4; ++j) b.m[i][j] = w.m[i][j];
    b.color = color;
    b.flags = flags;
    b.flash = flash;
    out.push_back(b);
    return out.back();
}

// Pivoted limb: a box hanging from `pivot` (e.g. hip/shoulder) rotated by rotX (swing) then extending
// downwards by size.y. Returns the limb's end transform (for chaining feet/hands).
inline Mat34 PushLimb(std::vector<RenderBox>& out, const Mat34& parent, const Vec3& pivot, const Vec3& size,
                      float rotX, uint32_t color, uint8_t flags = BOX_NONE, float flash = 0.0f, float rotZ = 0.0f)
{
    Mat34 j = parent * Mat34::Translate(pivot) * Mat34::RotateX(rotX) * Mat34::RotateZ(rotZ);
    PushBox(out, j, Vec3(0, -size.y * 0.5f, 0), size, color, flags, flash);
    return j * Mat34::Translate(Vec3(0, -size.y, 0));
}

// Multiplies an RGBA8 colour's RGB by f (0..2) - handy for shading variants of a palette colour.
inline uint32_t ShadeColor(uint32_t c, float f)
{
    auto ch = [&](int shift) {
        float v = static_cast<float>((c >> shift) & 255u) * f;
        return static_cast<uint32_t>(v < 0 ? 0 : v > 255 ? 255 : v) << shift;
    };
    return ch(0) | ch(8) | ch(16) | (c & 0xFF000000u);
}
