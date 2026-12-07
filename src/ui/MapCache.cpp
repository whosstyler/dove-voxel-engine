#include "ui/MapCache.h"

#include <algorithm>
#include <cmath>

#include "game/SaveFile.h"
#include "render/TextureGen.h"
#include "ui/Widgets.h"
#include "world/Block.h"
#include "world/World.h"

namespace
{
constexpr int SURFACE_RADIUS = 6;      // tiles around the player explored in the surface view
constexpr int UNDERGROUND_RADIUS = 3;
constexpr float SURFACE_REFRESH = 25.0f;
constexpr float UNDERGROUND_REFRESH = 1.5f;
constexpr uint32_t WATER_SHALLOW = 0xFFE8D36Cu; // 0xAABBGGRR (turquoise)
constexpr uint32_t WATER_DEEP = 0xFF9E5C2Cu;

uint64_t Key(int cx, int cz) { return (static_cast<uint64_t>(static_cast<uint32_t>(cx)) << 32) | static_cast<uint32_t>(cz); }

uint32_t Pack(float r, float g, float b)
{
    auto c = [](float v) { return static_cast<uint32_t>(std::max(0.0f, std::min(255.0f, v * 255.0f + 0.5f))); };
    return 0xFF000000u | (c(b) << 16) | (c(g) << 8) | c(r);
}

// Average colour of the block's top face as sRGB, 0 for invisible blocks. Built once.
uint32_t BlockMapColor(BlockId id)
{
    static uint32_t table[256];
    static bool built = false;
    if (!built)
    {
        built = true;
        for (int i = 1; i < static_cast<int>(BlockId::Count); ++i)
        {
            const BlockInfo& info = GetBlockInfo(static_cast<BlockId>(i));
            if (info.render == RenderType::None) continue;
            float rgb[3];
            GetTextureAverageColor(static_cast<int>(info.tex[FACE_POS_Y]), rgb);
            const float inv = 1.0f / 2.2f;
            // Slightly lifted and saturated so the map reads well at 1 pixel per block.
            float c[3] = {std::pow(rgb[0], inv), std::pow(rgb[1], inv), std::pow(rgb[2], inv)};
            const float lum = 0.3f * c[0] + 0.59f * c[1] + 0.11f * c[2];
            for (float& v : c) v = std::min(1.0f, (lum + (v - lum) * 1.2f) * 1.06f);
            table[i] = Pack(c[0], c[1], c[2]);
        }
    }
    return table[static_cast<uint8_t>(id)];
}

uint32_t Scale(uint32_t c, float f)
{
    auto ch = [&](int shift) {
        return static_cast<uint32_t>(std::max(0.0f, std::min(255.0f, static_cast<float>((c >> shift) & 255) * f)));
    };
    return 0xFF000000u | (ch(16) << 16) | (ch(8) << 8) | ch(0);
}

bool IsPlantLike(RenderType t) { return t == RenderType::Cross || t == RenderType::Flat; }
} // namespace

MapCache::Mode MapCache::ModeFor(Dimension d, Region r)
{
    if (d == Dimension::Surface) return r == Region::Caves ? Mode::Underground : Mode::Surface;
    if (d == Dimension::Sky) return Mode::Surface;
    return Mode::Underground;
}

void MapCache::Clear()
{
    for (auto& perDim : m_tiles)
        for (auto& m : perDim) m.clear();
    ++m_revision;
}

bool MapCache::SampleTile(World& world, Dimension, Mode m, int cx, int cz, int playerY, Tile& out) const
{
    const int x0 = cx * TILE, z0 = cz * TILE;
    if (m == Mode::Surface)
    {
        int h[TILE + 1][TILE + 1]; // heights of x0-1.. x z0-1..
        for (int j = 0; j <= TILE; ++j)
            for (int i = 0; i <= TILE; ++i) h[j][i] = world.GetSurfaceHeight(x0 - 1 + i, z0 - 1 + j);
        for (int j = 1; j <= TILE; ++j)
            for (int i = 1; i <= TILE; ++i)
            {
                const int x = x0 + i - 1, z = z0 + j - 1;
                int y = h[j][i];
                uint32_t col;
                if (y < 0)
                {
                    out.px[(j - 1) * TILE + i - 1] = 0xFF1A1410u;
                    continue;
                }
                BlockId b = world.GetBlock(x, y, z);
                for (int k = 0; k < 3 && y > 0 && IsPlantLike(GetBlockInfo(b).render); ++k) b = world.GetBlock(x, --y, z);
                float shade = 1.0f;
                if (b == BlockId::Water)
                {
                    int depth = 0, yy = y;
                    while (yy > 0 && depth < 14 && world.GetBlock(x, yy, z) == BlockId::Water) --yy, ++depth;
                    const float t = std::min(1.0f, static_cast<float>(depth) / 11.0f);
                    col = UiColor::Mix(WATER_SHALLOW, WATER_DEEP, t);
                    // A hint of the floor shows through shallow water.
                    const uint32_t floorCol = BlockMapColor(world.GetBlock(x, yy, z));
                    if (floorCol && depth < 5) col = UiColor::Mix(col, floorCol, 0.35f * (1.0f - static_cast<float>(depth) / 5.0f));
                }
                else
                {
                    col = BlockMapColor(b);
                    if (!col) col = 0xFF303030u;
                    const int ref = h[j - 1][i - 1];
                    if (ref >= 0) shade = 1.0f - 0.055f * static_cast<float>(std::max(-5, std::min(5, ref - h[j][i])));
                }
                out.px[(j - 1) * TILE + i - 1] = Scale(col, shade);
            }
    }
    else
    {
        const int top = std::min(255, playerY + 3);
        const int bottom = std::max(0, playerY - 40);
        for (int j = 0; j < TILE; ++j)
            for (int i = 0; i < TILE; ++i)
            {
                const int x = x0 + i, z = z0 + j;
                uint32_t col = 0xFF14121Au; // void / nothing found below
                BlockId first = world.GetBlock(x, top, z);
                if (first != BlockId::Air && GetBlockInfo(first).opaque)
                    col = Scale(BlockMapColor(first) ? BlockMapColor(first) : 0xFF303030u, 0.42f); // solid rock at head height
                else
                    for (int y = top; y >= bottom; --y)
                    {
                        const BlockId b = world.GetBlock(x, y, z);
                        const BlockInfo& info = GetBlockInfo(b);
                        if (b == BlockId::Air || (IsPlantLike(info.render) && b != BlockId::Water)) continue;
                        if (b == BlockId::Water)
                            col = UiColor::Mix(WATER_SHALLOW, WATER_DEEP, std::min(1.0f, static_cast<float>(top - y) / 24.0f));
                        else
                        {
                            const float depthShade = 1.0f - 0.55f * std::min(1.0f, static_cast<float>(playerY - y) / 32.0f);
                            const float glow = info.emission > 0 ? 1.0f + 0.05f * static_cast<float>(info.emission) : 1.0f;
                            col = Scale(BlockMapColor(b) ? BlockMapColor(b) : 0xFF303030u, std::max(0.35f, depthShade) * glow);
                        }
                        break;
                    }
                out.px[j * TILE + i] = col;
            }
    }
    return true;
}

void MapCache::Update(World& world, Dimension d, Mode m, const Vec3& player, float now)
{
    ++m_frame;
    auto& tiles = m_tiles[static_cast<int>(d)][static_cast<int>(m)];
    const int pcx = FloorDiv(FloorToInt(player.x), TILE), pcz = FloorDiv(FloorToInt(player.z), TILE);
    const int R = m == Mode::Surface ? SURFACE_RADIUS : UNDERGROUND_RADIUS;
    const float refresh = m == Mode::Surface ? SURFACE_REFRESH : UNDERGROUND_REFRESH;

    // Pick up to `budget` tiles: unexplored ones nearest first, then the stalest.
    const int budget = m == Mode::Surface ? 2 : 1;
    for (int n = 0; n < budget; ++n)
    {
        float bestScore = 0.0f;
        int bestX = 0, bestZ = 0;
        bool found = false;
        for (int dz = -R; dz <= R; ++dz)
            for (int dx = -R; dx <= R; ++dx)
            {
                const int d2 = dx * dx + dz * dz;
                if (d2 > R * R + 2) continue;
                auto it = tiles.find(Key(pcx + dx, pcz + dz));
                float score;
                if (it == tiles.end()) score = 1000.0f - static_cast<float>(d2);
                else
                {
                    const float age = now - it->second.sampledAt;
                    if (age < refresh) continue;
                    score = std::min(age, 900.0f) / (1.0f + static_cast<float>(d2) * 0.2f);
                    if (n > 0 && m == Mode::Surface) continue; // refreshes: one per frame
                }
                if (score > bestScore && world.IsChunkLoaded({pcx + dx, pcz + dz}))
                {
                    bestScore = score, bestX = pcx + dx, bestZ = pcz + dz, found = true;
                }
            }
        if (!found) break;
        Tile& t = tiles[Key(bestX, bestZ)];
        if (SampleTile(world, d, m, bestX, bestZ, FloorToInt(player.y), t))
        {
            t.sampledAt = now;
            ++m_revision;
        }
    }
}

uint32_t MapCache::ColorAt(Dimension d, Mode m, int x, int z) const
{
    const auto& tiles = m_tiles[static_cast<int>(d)][static_cast<int>(m)];
    auto it = tiles.find(Key(FloorDiv(x, TILE), FloorDiv(z, TILE)));
    if (it == tiles.end()) return 0;
    return it->second.px[FloorMod(z, TILE) * TILE + FloorMod(x, TILE)];
}

void MapCache::Compose(UiImage& img, Dimension d, Mode m, int originX, int originZ, int bpp, uint32_t unknown) const
{
    const auto& tiles = m_tiles[static_cast<int>(d)][static_cast<int>(m)];
    img.pixels.resize(static_cast<size_t>(img.width) * static_cast<size_t>(img.height));
    const Tile* last = nullptr;
    int lcx = 0, lcz = 0;
    bool haveLast = false;
    bpp = std::max(1, bpp);
    for (int j = 0; j < img.height; ++j)
    {
        const int z = originZ - j * bpp - bpp / 2; // +Z is north: the top row is the northernmost
        for (int i = 0; i < img.width; ++i)
        {
            const int x = originX + i * bpp + bpp / 2;
            const int cx = FloorDiv(x, TILE), cz = FloorDiv(z, TILE);
            if (!haveLast || cx != lcx || cz != lcz)
            {
                auto it = tiles.find(Key(cx, cz));
                last = it == tiles.end() ? nullptr : &it->second;
                lcx = cx, lcz = cz, haveLast = true;
            }
            const uint32_t c = last ? last->px[FloorMod(z, TILE) * TILE + FloorMod(x, TILE)] : 0u;
            img.pixels[static_cast<size_t>(j) * static_cast<size_t>(img.width) + static_cast<size_t>(i)] = c ? c : unknown;
        }
    }
    ++img.version;
}

// ---- persistence ----
void MapCache::Save(SaveWriter& w) const
{
    w.I32(static_cast<int32_t>(Dimension::Count));
    for (int d = 0; d < static_cast<int>(Dimension::Count); ++d)
    {
        const auto& tiles = m_tiles[d][0];
        w.I32(static_cast<int32_t>(tiles.size()));
        for (const auto& [key, t] : tiles)
        {
            w.U32(static_cast<uint32_t>(key >> 32));
            w.U32(static_cast<uint32_t>(key & 0xFFFFFFFFu));
            uint16_t row[TILE * TILE];
            for (int i = 0; i < TILE * TILE; ++i)
            {
                const uint32_t c = t.px[i];
                row[i] = static_cast<uint16_t>((((c & 255) >> 3) << 11) | ((((c >> 8) & 255) >> 2) << 5) | (((c >> 16) & 255) >> 3));
            }
            w.Raw(row, sizeof(row));
        }
    }
}

void MapCache::Load(SaveReader& r)
{
    Clear();
    const int dims = r.I32();
    for (int d = 0; d < dims && r.Ok(); ++d)
    {
        const int n = r.I32();
        for (int k = 0; k < n && r.Ok(); ++k)
        {
            const uint32_t hi = r.U32(), lo = r.U32();
            uint16_t row[TILE * TILE];
            r.Raw(row, sizeof(row));
            if (!r.Ok() || d >= static_cast<int>(Dimension::Count)) break;
            Tile& t = m_tiles[d][0][(static_cast<uint64_t>(hi) << 32) | lo];
            for (int i = 0; i < TILE * TILE; ++i)
            {
                const uint32_t v = row[i];
                const uint32_t rr = ((v >> 11) & 31) << 3 | ((v >> 13) & 7), gg = ((v >> 5) & 63) << 2 | ((v >> 9) & 3),
                               bb = (v & 31) << 3 | ((v >> 2) & 7);
                t.px[i] = 0xFF000000u | (bb << 16) | (gg << 8) | rr;
            }
            t.sampledAt = -1000.0f; // refresh as soon as the area is loaded again
        }
    }
    ++m_revision;
}
