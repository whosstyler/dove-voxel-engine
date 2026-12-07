#include <algorithm>
#include <array>
#include <cmath>
#include <utility>
#include <vector>

#include "game/Items.h"
#include "game/home/Furniture.h"

// Item icons of the furniture catalogue: each model is ray-cast into the sprite from a 3/4 view (orthographic,
// lambert + ambient, translucent parts blended, a dark outline), so icons always match the placed pieces.
namespace Home
{
namespace
{
constexpr int MAX_ICONS = 64;

struct IconBox
{
    float inv[3][3]; // world -> box local (unit cube) linear part
    Vec3 c;          // centre
    float axisN[3][3]; // unit world normals of the +x, +y, +z faces
    uint32_t color;
    bool emissive;
    float sx0, sy0, sx1, sy1; // projected screen bounds (view units)
};

bool Invert3(const float m[3][3], float out[3][3])
{
    const float det = m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) +
                      m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
    if (std::fabs(det) < 1e-12f) return false;
    const float id = 1.0f / det;
    out[0][0] = (m[1][1] * m[2][2] - m[1][2] * m[2][1]) * id;
    out[0][1] = (m[0][2] * m[2][1] - m[0][1] * m[2][2]) * id;
    out[0][2] = (m[0][1] * m[1][2] - m[0][2] * m[1][1]) * id;
    out[1][0] = (m[1][2] * m[2][0] - m[1][0] * m[2][2]) * id;
    out[1][1] = (m[0][0] * m[2][2] - m[0][2] * m[2][0]) * id;
    out[1][2] = (m[0][2] * m[1][0] - m[0][0] * m[1][2]) * id;
    out[2][0] = (m[1][0] * m[2][1] - m[1][1] * m[2][0]) * id;
    out[2][1] = (m[0][1] * m[2][0] - m[0][0] * m[2][1]) * id;
    out[2][2] = (m[0][0] * m[1][1] - m[0][1] * m[1][0]) * id;
    return true;
}

float ToLin(uint32_t c, int sh) { return static_cast<float>((c >> sh) & 255u) / 255.0f; }

void PaintFurnitureIcon(int index, uint32_t* rgba, int size)
{
    const auto& cat = Catalog();
    if (index < 0 || index >= static_cast<int>(cat.size())) return;
    const FurnitureDef& def = cat[index];

    std::vector<RenderBox> boxes;
    ModelCtx m;
    m.out = &boxes;
    m.lit = (def.flags & (FF_LIGHT | FF_ALWAYS_LIT)) != 0;
    m.on = true;
    m.t = 0.6f;
    m.hour = 10.2f;
    m.seed = 3;
    m.spin = 0.2f;
    BuildModel(def, m);
    if (boxes.empty()) return;

    // Camera: in front, to the right and above (wall items straight-ish from the front).
    const bool wall = def.mount == Mount::Wall;
    const Vec3 toCam = Normalize(wall ? Vec3(0.35f, 0.25f, 1.0f) : Vec3(0.62f, 0.58f, 1.0f));
    const Vec3 fwd = -toCam;
    const Vec3 right = Normalize(Cross(Vec3(0, 1, 0), fwd));
    const Vec3 up = Cross(fwd, right);
    const Vec3 lightDir = Normalize(Vec3(0.35f, 0.9f, 0.55f));

    std::vector<IconBox> ib;
    ib.reserve(boxes.size());
    float minX = 1e9f, minY = 1e9f, maxX = -1e9f, maxY = -1e9f;
    for (const RenderBox& b : boxes)
    {
        IconBox x{};
        float lin[3][3];
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) lin[i][j] = b.m[i][j];
        if (!Invert3(lin, x.inv)) continue;
        x.c = Vec3(b.m[0][3], b.m[1][3], b.m[2][3]);
        for (int k = 0; k < 3; ++k)
        {
            const Vec3 n = Normalize(Vec3(x.inv[k][0], x.inv[k][1], x.inv[k][2]));
            x.axisN[k][0] = n.x, x.axisN[k][1] = n.y, x.axisN[k][2] = n.z;
        }
        x.color = b.color;
        x.emissive = (b.flags & BOX_EMISSIVE) != 0;
        x.sx0 = x.sy0 = 1e9f;
        x.sx1 = x.sy1 = -1e9f;
        for (int k = 0; k < 8; ++k)
        {
            const Vec3 l((k & 1) ? 0.5f : -0.5f, (k & 2) ? 0.5f : -0.5f, (k & 4) ? 0.5f : -0.5f);
            const Vec3 p(b.m[0][0] * l.x + b.m[0][1] * l.y + b.m[0][2] * l.z + b.m[0][3],
                         b.m[1][0] * l.x + b.m[1][1] * l.y + b.m[1][2] * l.z + b.m[1][3],
                         b.m[2][0] * l.x + b.m[2][1] * l.y + b.m[2][2] * l.z + b.m[2][3]);
            const float sx = Dot(p, right), sy = Dot(p, up);
            x.sx0 = std::min(x.sx0, sx), x.sx1 = std::max(x.sx1, sx);
            x.sy0 = std::min(x.sy0, sy), x.sy1 = std::max(x.sy1, sy);
        }
        if ((b.color >> 24) >= 40)
        {
            minX = std::min(minX, x.sx0), maxX = std::max(maxX, x.sx1);
            minY = std::min(minY, x.sy0), maxY = std::max(maxY, x.sy1);
        }
        ib.push_back(x);
    }
    if (ib.empty() || maxX <= minX) return;

    const float margin = 1.5f;
    const float scale = (static_cast<float>(size) - 2.0f * margin) / std::max(maxX - minX, maxY - minY);
    const float cx = (minX + maxX) * 0.5f, cy = (minY + maxY) * 0.5f;
    const int SS = 2;
    struct Hit
    {
        float t;
        int box;
        int axis;
        float sign;
    };
    std::vector<float> acc(static_cast<size_t>(size * size) * 4, 0.0f);
    std::vector<Hit> hits;
    for (int py = 0; py < size; ++py)
        for (int px = 0; px < size; ++px)
        {
            float r = 0, g = 0, bl = 0, a = 0;
            for (int s = 0; s < SS * SS; ++s)
            {
                const float fx = px + (static_cast<float>(s % SS) + 0.5f) / SS, fy = py + (static_cast<float>(s / SS) + 0.5f) / SS;
                const float sx = cx + (fx - size * 0.5f) / scale, sy = cy - (fy - size * 0.5f) / scale;
                const Vec3 o = right * sx + up * sy - fwd * 50.0f;
                hits.clear();
                for (int bi = 0; bi < static_cast<int>(ib.size()); ++bi)
                {
                    const IconBox& b = ib[bi];
                    if (sx < b.sx0 || sx > b.sx1 || sy < b.sy0 || sy > b.sy1) continue;
                    const Vec3 ro = o - b.c;
                    float lo[3], ld[3];
                    for (int k = 0; k < 3; ++k)
                    {
                        lo[k] = b.inv[k][0] * ro.x + b.inv[k][1] * ro.y + b.inv[k][2] * ro.z;
                        ld[k] = b.inv[k][0] * fwd.x + b.inv[k][1] * fwd.y + b.inv[k][2] * fwd.z;
                    }
                    float t0 = -1e9f, t1 = 1e9f;
                    int axis = 0;
                    float sign = 1.0f;
                    bool miss = false;
                    for (int k = 0; k < 3 && !miss; ++k)
                    {
                        if (std::fabs(ld[k]) < 1e-9f)
                        {
                            if (lo[k] < -0.5f || lo[k] > 0.5f) miss = true;
                            continue;
                        }
                        float ta = (-0.5f - lo[k]) / ld[k], tb = (0.5f - lo[k]) / ld[k];
                        float sg = -1.0f;
                        if (ta > tb)
                        {
                            std::swap(ta, tb);
                            sg = 1.0f;
                        }
                        if (ta > t0)
                        {
                            t0 = ta;
                            axis = k;
                            sign = sg;
                        }
                        t1 = std::min(t1, tb);
                        if (t0 > t1) miss = true;
                    }
                    if (!miss && t1 > 0.0f) hits.push_back({t0, bi, axis, sign});
                }
                if (hits.empty()) continue;
                std::sort(hits.begin(), hits.end(), [](const Hit& x, const Hit& y) { return x.t < y.t; });
                // Front-to-back compositing until opaque.
                float cr = 0, cg = 0, cb = 0, ca = 0;
                for (const Hit& h : hits)
                {
                    const IconBox& b = ib[h.box];
                    const float al = ToLin(b.color, 24);
                    const Vec3 n = Vec3(b.axisN[h.axis][0], b.axisN[h.axis][1], b.axisN[h.axis][2]) * h.sign;
                    float shade = b.emissive ? 1.15f : 0.58f + 0.52f * std::max(0.0f, Dot(n, lightDir));
                    if (!b.emissive && h.axis == 1 && h.sign > 0) shade += 0.06f;
                    const float w = (1.0f - ca) * al;
                    cr += w * std::min(1.0f, ToLin(b.color, 0) * shade);
                    cg += w * std::min(1.0f, ToLin(b.color, 8) * shade);
                    cb += w * std::min(1.0f, ToLin(b.color, 16) * shade);
                    ca += w;
                    if (ca > 0.97f) break;
                }
                r += cr, g += cg, bl += cb, a += ca;
            }
            const float inv = 1.0f / (SS * SS);
            float* o = &acc[(static_cast<size_t>(py) * size + px) * 4];
            o[0] = r * inv, o[1] = g * inv, o[2] = bl * inv, o[3] = a * inv;
        }

    // Resolve (un-premultiply) and add a soft dark outline around the silhouette.
    for (int py = 0; py < size; ++py)
        for (int px = 0; px < size; ++px)
        {
            const float* s = &acc[(static_cast<size_t>(py) * size + px) * 4];
            uint32_t out = 0;
            if (s[3] > 0.02f)
            {
                const float ia = 1.0f / s[3];
                auto ch = [](float v) { return static_cast<uint32_t>(std::min(1.0f, std::max(0.0f, v)) * 255.0f + 0.5f); };
                out = ch(s[0] * ia) | (ch(s[1] * ia) << 8) | (ch(s[2] * ia) << 16) | (ch(s[3]) << 24);
            }
            else
            {
                float na = 0.0f;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx)
                    {
                        const int nx = px + dx, ny = py + dy;
                        if (nx < 0 || ny < 0 || nx >= size || ny >= size) continue;
                        na = std::max(na, acc[(static_cast<size_t>(ny) * size + nx) * 4 + 3]);
                    }
                if (na > 0.3f) out = RGBA8(58, 38, 24, static_cast<uint32_t>(std::min(1.0f, na) * 190.0f));
            }
            rgba[py * size + px] = out;
        }
}

template <int I> void PaintIconThunk(uint32_t* rgba, int size) { PaintFurnitureIcon(I, rgba, size); }
template <int... I> constexpr std::array<void (*)(uint32_t*, int), sizeof...(I)> MakeThunks(std::integer_sequence<int, I...>)
{
    return {&PaintIconThunk<I>...};
}
constexpr auto kIconThunks = MakeThunks(std::make_integer_sequence<int, MAX_ICONS>{});

uint32_t AverageColor(const FurnitureDef& def)
{
    std::vector<RenderBox> boxes;
    ModelCtx m;
    m.out = &boxes;
    if (def.build) def.build(m);
    float r = 0, g = 0, b = 0, w = 0;
    for (const RenderBox& x : boxes)
    {
        const float v = std::fabs(x.m[0][0] * x.m[1][1] * x.m[2][2]) + 1e-4f;
        r += ToLin(x.color, 0) * v, g += ToLin(x.color, 8) * v, b += ToLin(x.color, 16) * v, w += v;
    }
    if (w <= 0) return 0xFFFFFFFFu;
    return PackColor(r / w, g / w, b / w);
}
} // namespace

void RegisterItems()
{
    const auto& cat = Catalog();
    for (int i = 0; i < static_cast<int>(cat.size()) && i < MAX_ICONS; ++i)
    {
        const FurnitureDef& f = cat[i];
        if (Items::Find(f.key) != ITEM_NONE) continue;
        ItemDef d;
        d.key = f.key;
        d.name = f.name;
        std::string extra;
        switch (f.act)
        {
        case Act::Sit: extra = " RMB to sit."; break;
        default: break;
        }
        d.description = f.desc + extra + " (" + f.set + " set)";
        d.category = f.Decor() ? ItemCategory::Decor : ItemCategory::Furniture;
        d.maxStack = 20;
        d.buyPrice = f.price;
        d.sellPrice = std::max(1, f.price / 4);
        d.paintIcon = kIconThunks[static_cast<size_t>(i)];
        d.iconColor = AverageColor(f);
        d.furnitureId = static_cast<uint16_t>(i + 1);
        d.rarity = static_cast<uint8_t>(f.price >= 2000 ? 3 : f.price >= 1000 ? 2 : f.price >= 600 ? 1 : 0);
        d.flags = ITEMF_GIFTABLE | ((f.flags & (FF_LIGHT | FF_ALWAYS_LIT)) ? ITEMF_GLOWS : 0);
        Items::Register(d);
    }
}
} // namespace Home
