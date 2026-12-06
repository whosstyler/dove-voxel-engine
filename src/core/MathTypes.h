#pragma once
#include <DirectXMath.h>
#include <algorithm>
#include <cmath>
#include <cstdint>

// World coordinates (left-handed, DirectX convention):
//   +X = east/right, +Y = up, +Z = north/forward. One block = 1.0 unit.
// Block (x,y,z) occupies [x,x+1) x [y,y+1) x [z,z+1).
// Camera: yaw 0 looks toward +Z, positive yaw turns toward +X; pitch > 0 looks up (radians).

constexpr float PI = 3.14159265358979323846f;

struct Vec3
{
    float x = 0.0f, y = 0.0f, z = 0.0f;

    constexpr Vec3() = default;
    constexpr Vec3(float x_, float y_, float z_) : x(x_), y(y_), z(z_) {}

    constexpr Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    constexpr Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    constexpr Vec3 operator-() const { return {-x, -y, -z}; }
    constexpr Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
    constexpr Vec3 operator/(float s) const { return {x / s, y / s, z / s}; }
    constexpr Vec3 operator*(const Vec3& o) const { return {x * o.x, y * o.y, z * o.z}; }
    Vec3& operator+=(const Vec3& o) { x += o.x; y += o.y; z += o.z; return *this; }
    Vec3& operator-=(const Vec3& o) { x -= o.x; y -= o.y; z -= o.z; return *this; }
    Vec3& operator*=(float s) { x *= s; y *= s; z *= s; return *this; }
};

inline constexpr Vec3 operator*(float s, const Vec3& v) { return v * s; }
inline float Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 Cross(const Vec3& a, const Vec3& b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline float Length(const Vec3& v) { return std::sqrt(Dot(v, v)); }
inline Vec3 Normalize(const Vec3& v)
{
    float len = Length(v);
    return len > 1e-8f ? v / len : Vec3(0.0f, 0.0f, 0.0f);
}
inline float Lerp(float a, float b, float t) { return a + (b - a) * t; }
inline Vec3 Lerp(const Vec3& a, const Vec3& b, float t) { return a + (b - a) * t; }
inline float Clamp(float v, float lo, float hi) { return std::min(std::max(v, lo), hi); }
inline float Saturate(float v) { return Clamp(v, 0.0f, 1.0f); }
inline float SmoothStep(float e0, float e1, float x)
{
    float t = Saturate((x - e0) / (e1 - e0));
    return t * t * (3.0f - 2.0f * t);
}

inline int FloorToInt(float v) { return static_cast<int>(std::floor(v)); }
// Floor division / modulo for negative block coordinates.
inline constexpr int FloorDiv(int a, int b) { return (a >= 0) ? a / b : -((-a + b - 1) / b); }
inline constexpr int FloorMod(int a, int b)
{
    int m = a % b;
    return m < 0 ? m + b : m;
}

inline Vec3 ForwardFromYawPitch(float yaw, float pitch)
{
    float cp = std::cos(pitch);
    return {std::sin(yaw) * cp, std::sin(pitch), std::cos(yaw) * cp};
}

inline DirectX::XMVECTOR ToXM(const Vec3& v, float w = 0.0f) { return DirectX::XMVectorSet(v.x, v.y, v.z, w); }
