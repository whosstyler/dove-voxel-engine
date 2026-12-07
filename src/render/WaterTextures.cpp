#include "render/WaterTextures.h"

#include <algorithm>
#include <cmath>

#include "core/Log.h"

namespace
{
uint32_t Hash(int x, int y, uint32_t seed)
{
    uint32_t h = static_cast<uint32_t>(x) * 0x8da6b343u ^ static_cast<uint32_t>(y) * 0xd8163841u ^ seed * 0xcb1ab31fu;
    h ^= h >> 13;
    h *= 0x5bd1e995u;
    h ^= h >> 15;
    return h;
}

float Fade(float t) { return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f); }

// Gradient noise on a lattice that wraps every `period` cells.
float PeriodicPerlin(float x, float y, int period, uint32_t seed)
{
    int x0 = FloorToInt(x), y0 = FloorToInt(y);
    float fx = x - static_cast<float>(x0), fy = y - static_cast<float>(y0);
    auto grad = [&](int ix, int iy, float dx, float dy) {
        uint32_t h = Hash(FloorMod(ix, period), FloorMod(iy, period), seed);
        float a = static_cast<float>(h & 0xffffu) * (2.0f * PI / 65536.0f);
        return std::cos(a) * dx + std::sin(a) * dy;
    };
    float n00 = grad(x0, y0, fx, fy);
    float n10 = grad(x0 + 1, y0, fx - 1.0f, fy);
    float n01 = grad(x0, y0 + 1, fx, fy - 1.0f);
    float n11 = grad(x0 + 1, y0 + 1, fx - 1.0f, fy - 1.0f);
    float u = Fade(fx), v = Fade(fy);
    return Lerp(Lerp(n00, n10, u), Lerp(n01, n11, u), v);
}

// Tileable fBm over u,v in [0,1).
float PeriodicFbm(float u, float v, int baseFreq, int octaves, float gain, uint32_t seed)
{
    float sum = 0.0f, amp = 1.0f;
    int freq = baseFreq;
    for (int i = 0; i < octaves; ++i)
    {
        sum += amp * PeriodicPerlin(u * freq, v * freq, freq, seed + static_cast<uint32_t>(i) * 101u);
        amp *= gain;
        freq *= 2;
    }
    return sum;
}

void Normalize01(std::vector<float>& v)
{
    auto [mn, mx] = std::minmax_element(v.begin(), v.end());
    float lo = *mn, range = std::max(*mx - *mn, 1e-6f);
    for (float& x : v) x = (x - lo) / range;
}

uint8_t ToUnorm8(float v) { return static_cast<uint8_t>(std::lround(Saturate(v) * 255.0f)); }
} // namespace

bool CreateWaterNoiseTexture(ID3D11Device* device, ID3D11ShaderResourceView** outSrv)
{
    constexpr int N = WATER_NOISE_SIZE;
    std::vector<float> height(N * N), foam(N * N);
    for (int y = 0; y < N; ++y)
    {
        for (int x = 0; x < N; ++x)
        {
            float u = (x + 0.5f) / N, v = (y + 0.5f) / N;
            height[y * N + x] = PeriodicFbm(u, v, 4, 5, 0.5f, 17u);
            foam[y * N + x] = PeriodicFbm(u, v, 8, 4, 0.55f, 991u);
        }
    }
    Normalize01(height);
    Normalize01(foam);

    // Level 0, then box-filtered mips (computed on the CPU, all channels filter linearly).
    std::vector<std::vector<uint8_t>> levels;
    std::vector<uint8_t> base(N * N * 4);
    for (int y = 0; y < N; ++y)
    {
        for (int x = 0; x < N; ++x)
        {
            auto h = [&](int xx, int yy) { return height[FloorMod(yy, N) * N + FloorMod(xx, N)]; };
            // Central differences, in height units per texture uv unit.
            float dhdu = (h(x + 1, y) - h(x - 1, y)) * (N * 0.5f);
            float dhdv = (h(x, y + 1) - h(x, y - 1)) * (N * 0.5f);
            uint8_t* p = &base[(y * N + x) * 4];
            p[0] = ToUnorm8(dhdu / WATER_NOISE_SLOPE_RANGE * 0.5f + 0.5f);
            p[1] = ToUnorm8(dhdv / WATER_NOISE_SLOPE_RANGE * 0.5f + 0.5f);
            p[2] = ToUnorm8(h(x, y));
            p[3] = ToUnorm8(foam[y * N + x]);
        }
    }
    levels.push_back(std::move(base));
    for (int size = N / 2; size >= 1; size /= 2)
    {
        const std::vector<uint8_t>& src = levels.back();
        const int srcSize = size * 2;
        std::vector<uint8_t> dst(size * size * 4);
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x)
                for (int c = 0; c < 4; ++c)
                {
                    int s = src[((2 * y) * srcSize + 2 * x) * 4 + c] + src[((2 * y) * srcSize + 2 * x + 1) * 4 + c] +
                            src[((2 * y + 1) * srcSize + 2 * x) * 4 + c] + src[((2 * y + 1) * srcSize + 2 * x + 1) * 4 + c];
                    dst[(y * size + x) * 4 + c] = static_cast<uint8_t>((s + 2) / 4);
                }
        levels.push_back(std::move(dst));
    }

    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = desc.Height = N;
    desc.MipLevels = static_cast<UINT>(levels.size());
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    std::vector<D3D11_SUBRESOURCE_DATA> init(levels.size());
    for (size_t i = 0; i < levels.size(); ++i)
    {
        init[i].pSysMem = levels[i].data();
        init[i].SysMemPitch = static_cast<UINT>((N >> i) * 4);
    }
    ComPtr<ID3D11Texture2D> tex;
    if (FAILED(device->CreateTexture2D(&desc, init.data(), tex.GetAddressOf()))) return false;
    return SUCCEEDED(device->CreateShaderResourceView(tex.Get(), nullptr, outSrv));
}

bool FoamMap::Init(ID3D11Device* device)
{
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = desc.Height = SIZE;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    m_pixels.assign(SIZE * SIZE * 4, 0);
    D3D11_SUBRESOURCE_DATA init{m_pixels.data(), SIZE * 4, 0};
    if (FAILED(device->CreateTexture2D(&desc, &init, m_tex.GetAddressOf()))) return false;
    if (FAILED(device->CreateShaderResourceView(m_tex.Get(), nullptr, m_srv.GetAddressOf()))) return false;
    m_valid = false;
    return true;
}

void FoamMap::Update(ID3D11DeviceContext* ctx, const ChunkRenderer& chunks, const Vec3& eye, bool impactsChanged)
{
    if (!m_tex) return;
    constexpr int CELL = 32;
    const int ox = FloorDiv(FloorToInt(eye.x), CELL) * CELL - SIZE / 2;
    const int oz = FloorDiv(FloorToInt(eye.z), CELL) * CELL - SIZE / 2;
    if (m_valid && !impactsChanged && ox == m_originX && oz == m_originZ) return;
    m_originX = ox;
    m_originZ = oz;
    m_valid = true;

    constexpr float RADIUS = 4.5f;
    constexpr int R = 5;
    std::fill(m_pixels.begin(), m_pixels.end(), static_cast<uint8_t>(0));
    m_impacts.clear();
    chunks.GatherImpacts(ox - R, oz - R, ox + SIZE + R, oz + SIZE + R, m_impacts);
    for (const WaterImpact& w : m_impacts)
    {
        const int bx = FloorToInt(w.x), bz = FloorToInt(w.z);
        const uint8_t height = static_cast<uint8_t>(Clamp(std::round(w.y), 0.0f, 255.0f));
        for (int dz = -R; dz <= R; ++dz)
        {
            for (int dx = -R; dx <= R; ++dx)
            {
                const int tx = bx + dx - ox, tz = bz + dz - oz;
                if (tx < 0 || tz < 0 || tx >= SIZE || tz >= SIZE) continue;
                const float ddx = (bx + dx + 0.5f) - w.x, ddz = (bz + dz + 0.5f) - w.z;
                float k = 1.0f - std::sqrt(ddx * ddx + ddz * ddz) / RADIUS;
                if (k <= 0.0f) continue;
                k = k * k * (3.0f - 2.0f * k);
                const uint8_t v = ToUnorm8(k);
                if (v == 0) continue;
                uint8_t* p = &m_pixels[(tz * SIZE + tx) * 4];
                if (p[0] == 0)
                {
                    p[1] = p[2] = height;
                }
                else
                {
                    p[1] = std::min(p[1], height);
                    p[2] = std::max(p[2], height);
                }
                p[0] = std::max(p[0], v);
            }
        }
    }
    ctx->UpdateSubresource(m_tex.Get(), 0, nullptr, m_pixels.data(), SIZE * 4, 0);
}
