// In-world museum exhibits (box models): fish tanks with swimming fish, wall cases with bugs, spot-lit pedestals
// for relics and gems. Everything is derived from the donated-items list; only sites near the player are built.
#include "game/shops/MuseumDisplays.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "game/GameState.h"
#include "game/Player.h"
#include "game/Rig.h"
#include "game/shops/ShopCommon.h"
#include "world/World.h"

namespace Shops
{
namespace
{
constexpr float VIEW_RANGE = 40.0f;
constexpr int MAX_LIGHTS_PER_CALL = 12;

float Frac(float v) { return v - std::floor(v); }
uint32_t WithAlpha(uint32_t c, uint32_t a) { return (c & 0x00FFFFFFu) | (a << 24); }
uint32_t Lerp(uint32_t a, uint32_t b, float t)
{
    auto ch = [&](int s) {
        const float v = static_cast<float>((a >> s) & 255u) * (1.0f - t) + static_cast<float>((b >> s) & 255u) * t;
        return static_cast<uint32_t>(std::clamp(v, 0.0f, 255.0f)) << s;
    };
    return ch(0) | ch(8) | ch(16) | 0xFF000000u;
}

bool Has(const std::string& s, const char* w) { return s.find(w) != std::string::npos; }

int BugVariant(const ItemDef& d, uint32_t h)
{
    if (Has(d.key, "firefly") || Has(d.key, "glow")) return 3;
    if (Has(d.key, "butterfly") || Has(d.key, "moth")) return 0;
    if (Has(d.key, "dragonfly") || Has(d.key, "damsel") || Has(d.key, "bee") || Has(d.key, "wasp") || Has(d.key, "fly")) return 2;
    if (Has(d.key, "beetle") || Has(d.key, "ladybug") || Has(d.key, "ant") || Has(d.key, "scarab") || Has(d.key, "stag")) return 1;
    return static_cast<int>(h % 3u);
}
} // namespace

const MuseumDisplays::Palette& MuseumDisplays::PaletteOf(ItemId id)
{
    auto it = m_pal.find(id);
    if (it != m_pal.end()) return it->second;
    const ItemDef& d = Items::Get(id);
    Palette p;
    const uint32_t h = HashString(d.key);
    uint32_t px[256] = {};
    double ur = 0, ug = 0, ub = 0, un = 0, lr = 0, lg = 0, lb = 0, ln = 0;
    float bestSat = -1.0f;
    uint32_t acc = 0;
    if (d.paintIcon)
    {
        d.paintIcon(px, 16);
        for (int y = 0; y < 16; ++y)
            for (int x = 0; x < 16; ++x)
            {
                const uint32_t c = px[y * 16 + x];
                if ((c >> 24) < 128) continue;
                const int r = static_cast<int>(c & 255u), g = static_cast<int>((c >> 8) & 255u), b = static_cast<int>((c >> 16) & 255u);
                if (y < 8) ur += r, ug += g, ub += b, un += 1;
                else lr += r, lg += g, lb += b, ln += 1;
                const int mx = std::max({r, g, b}), mn = std::min({r, g, b});
                const float sat = static_cast<float>(mx - mn) * (mx > 40 ? 1.0f : 0.3f);
                if (sat > bestSat) bestSat = sat, acc = RGBA8(static_cast<uint32_t>(r), static_cast<uint32_t>(g), static_cast<uint32_t>(b));
            }
    }
    if (un + ln < 1.0)
    {
        p.body = p.belly = p.accent = WithAlpha(d.iconColor, 255);
    }
    else
    {
        auto avg = [](double r, double g, double b, double n) {
            return RGBA8(static_cast<uint32_t>(r / n), static_cast<uint32_t>(g / n), static_cast<uint32_t>(b / n));
        };
        p.body = un > 0 ? avg(ur, ug, ub, un) : avg(lr, lg, lb, ln);
        p.belly = ln > 0 ? avg(lr, lg, lb, ln) : p.body;
        p.accent = acc ? acc : p.body;
    }
    p.size = 0.8f + static_cast<float>(h % 100u) / 250.0f + static_cast<float>(d.rarity) * 0.07f;
    p.variant = d.category == ItemCategory::Bug ? BugVariant(d, h >> 8) : static_cast<int>((h >> 8) % 3u);
    return m_pal.emplace(id, p).first->second;
}

const std::vector<MuseumDisplays::Voxel>& MuseumDisplays::VoxelsOf(ItemId id)
{
    auto it = m_vox.find(id);
    if (it != m_vox.end()) return it->second;
    std::vector<Voxel> v;
    const ItemDef& d = Items::Get(id);
    uint32_t px[256] = {};
    if (d.paintIcon) d.paintIcon(px, 16);
    uint32_t cell[8][8] = {};
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 8; ++x)
        {
            int n = 0, r = 0, g = 0, b = 0;
            for (int j = 0; j < 4; ++j)
            {
                const uint32_t c = px[(y * 2 + j / 2) * 16 + x * 2 + (j & 1)];
                if ((c >> 24) < 128) continue;
                ++n, r += static_cast<int>(c & 255u), g += static_cast<int>((c >> 8) & 255u), b += static_cast<int>((c >> 16) & 255u);
            }
            if (n < 2) continue;
            auto q = [&](int c) { return static_cast<uint32_t>(std::min(255, ((c / n) >> 5 << 5) + 16)); };
            cell[y][x] = RGBA8(q(r), q(g), q(b));
        }
    if (!d.paintIcon) // block-style icon: a simple gem-like diamond in the icon colour
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x)
                if (std::abs(x - 3) + std::abs(y - 3) <= 3 || std::abs(x - 4) + std::abs(y - 3) <= 3) cell[y][x] = WithAlpha(d.iconColor, 255);
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 8;)
        {
            if (!cell[y][x])
            {
                ++x;
                continue;
            }
            int e = x + 1;
            while (e < 8 && cell[y][e] == cell[y][x]) ++e;
            v.push_back({static_cast<float>(x), static_cast<float>(7 - y), static_cast<float>(e - x), 1.0f, cell[y][x]});
            x = e;
        }
    return m_vox.emplace(id, std::move(v)).first->second;
}

bool MuseumDisplays::Resolve(const GameContext& ctx, MuseumSite& s) const
{
    auto solid = [&](int x, int y, int z) { return GetBlockInfo(ctx.world->GetBlock(x, y, z)).solid; };
    const int dx = s.vcx - s.ax, dz = s.vcz - s.az;
    int prefX = 0, prefZ = 0; // inward = away from the village centre
    if (std::abs(dx) > std::abs(dz)) prefX = dx > 0 ? -1 : 1;
    else prefZ = dz > 0 ? -1 : 1;
    const int dirs[4][2] = {{prefX, prefZ}, {0, 1}, {0, -1}, {1, 0}};
    const int dirs2[4][2] = {{-prefX, -prefZ}, {-1, 0}, {1, 0}, {0, -1}};
    int best = -1, bx = 0, bz = 1, by = s.ay;
    for (int k = 0; k < 8; ++k)
    {
        const int fx = k < 4 ? dirs[k][0] : dirs2[k - 4][0], fz = k < 4 ? dirs[k][1] : dirs2[k - 4][1];
        if (fx == 0 && fz == 0) continue;
        const int sx = fz, sz = -fx; // lateral
        for (int y0 = s.ay - 1; y0 <= s.ay + 1; ++y0)
        {
            int sc = 0;
            const int dxp = s.ax + fx, dzp = s.az + fz;       // door cell
            const int ixp = s.ax + 2 * fx, izp = s.az + 2 * fz; // first interior cell
            sc += solid(dxp + sx, y0, dzp + sz) + solid(dxp - sx, y0, dzp - sz);
            sc += solid(dxp + sx, y0 + 1, dzp + sz) + solid(dxp - sx, y0 + 1, dzp - sz);
            sc += !solid(dxp, y0, dzp) + !solid(dxp, y0 + 1, dzp);
            sc += !solid(ixp, y0, izp) + !solid(ixp, y0 + 1, izp);
            sc += solid(ixp, y0 - 1, izp);
            if (sc > best) best = sc, bx = fx, bz = fz, by = y0;
        }
    }
    if (best < 8) return false;
    s.fzx = bx, s.fzz = bz, s.floorY = by;
    s.state = 1;
    return true;
}

void MuseumDisplays::Collect(const GameContext& ctx, std::vector<MuseumSite>& sites, const std::vector<ItemId>& donated, RenderList& out)
{
    if (sites.empty() || donated.empty() || ctx.dimension != Dimension::Surface || !ctx.player || !ctx.world) return;
    const Vec3 pp = ctx.player->Position();
    std::vector<ItemId> fish, bugs, rares;
    for (ItemId id : donated)
    {
        switch (Items::Get(id).category)
        {
        case ItemCategory::Fish: fish.push_back(id); break;
        case ItemCategory::Bug: bugs.push_back(id); break;
        case ItemCategory::Relic:
        case ItemCategory::Gem: rares.push_back(id); break;
        default: break;
        }
    }
    const float t = ctx.time;
    const bool night = ctx.calendar && ctx.calendar->IsNight();
    int lights = 0;

    for (MuseumSite& s : sites)
    {
        const float ddx = pp.x - (static_cast<float>(s.ax) + 0.5f), ddz = pp.z - (static_cast<float>(s.az) + 0.5f);
        if (ddx * ddx + ddz * ddz > VIEW_RANGE * VIEW_RANGE) continue;
        if (s.state == 0)
        {
            if (ctx.time < s.retryAt) continue;
            if (!Resolve(ctx, s))
            {
                s.retryAt = ctx.time + 1.5;
                continue;
            }
        }
        // Local frame: (u, y, v) with u along the width (cell units), v inward; cell lx spans [lx, lx+1].
        const int fxx = s.fzz, fxz = -s.fzx;
        const float ox = static_cast<float>(s.ax - 6 * fxx + s.fzx) + 0.5f, oz = static_cast<float>(s.az - 6 * fxz + s.fzz) + 0.5f;
        const Mat34 base = Mat34::Translate(Vec3(ox, static_cast<float>(s.floorY), oz)) * Mat34::RotateY(std::atan2(static_cast<float>(s.fzx), static_cast<float>(s.fzz)));
        auto at = [&](float u, float y, float v) { return base * Mat34::Translate(Vec3(u - 0.5f, y, v - 0.5f)); };
        auto push = [&](const Mat34& m, const Vec3& c, const Vec3& sz, uint32_t col, uint8_t fl = BOX_NONE, uint8_t em = 0) {
            RenderBox& b = PushBox(out.boxes, m, c, sz, col, fl);
            b.emissive = em;
        };
        auto light = [&](const Mat34& m, const Vec3& p, float radius, float r, float g, float b) {
            if (lights >= MAX_LIGHTS_PER_CALL) return;
            ++lights;
            PointLight l;
            const Vec3 w = m.Point(p);
            l.pos[0] = w.x, l.pos[1] = w.y, l.pos[2] = w.z;
            l.radius = radius;
            l.color[0] = r, l.color[1] = g, l.color[2] = b;
            out.lights.push_back(l);
        };
        const float dayK = night ? 1.0f : 0.6f;

        // ---- fish tanks ----
        static const float tu[2] = {4.6f, 8.4f}, tv[3] = {2.5f, 5.0f, 7.5f};
        for (int i = 0; i < 6 && i < static_cast<int>(fish.size()); ++i)
        {
            const Mat34 T = at(tu[i % 2], 0.0f, tv[i / 2]);
            push(T, Vec3(0, 0.35f, 0), Vec3(1.8f, 0.7f, 1.2f), RGBA8(232, 226, 214));
            push(T, Vec3(0, 0.72f, 0), Vec3(1.9f, 0.06f, 1.3f), RGBA8(120, 84, 52));
            push(T, Vec3(0, 0.82f, 0), Vec3(1.66f, 0.12f, 1.06f), RGBA8(214, 190, 140));
            push(T, Vec3(0, 1.4f, 0), Vec3(1.7f, 1.1f, 1.1f), RGBA8(110, 198, 232, 104), BOX_NO_SHADOW);
            for (int c = 0; c < 4; ++c)
                push(T, Vec3((c & 1 ? 0.88f : -0.88f), 1.4f, (c & 2 ? 0.58f : -0.58f)), Vec3(0.06f, 1.16f, 0.06f), RGBA8(150, 108, 70));
            push(T, Vec3(0, 1.98f, 0), Vec3(1.84f, 0.07f, 1.24f), RGBA8(150, 108, 70));
            push(T, Vec3(0, 1.93f, 0), Vec3(1.5f, 0.03f, 0.9f), RGBA8(255, 244, 214), BOX_EMISSIVE | BOX_NO_SHADOW, static_cast<uint8_t>(night ? 200 : 140));
            for (int k = 0; k < 2; ++k) // kelp
            {
                const float sway = std::sin(t * 1.3f + static_cast<float>(i * 3 + k)) * 0.04f;
                push(T, Vec3(k ? 0.62f : -0.66f, 1.12f + sway * 0.2f, k ? 0.28f : -0.3f), Vec3(0.06f, 0.5f, 0.06f), RGBA8(58, 152, 92), BOX_WAVING | BOX_NO_SHADOW);
                push(T, Vec3(k ? 0.66f : -0.7f, 1.0f, k ? 0.2f : -0.2f), Vec3(0.05f, 0.34f, 0.05f), RGBA8(76, 172, 104), BOX_WAVING | BOX_NO_SHADOW);
            }
            for (int b = 0; b < 3; ++b) // bubbles
            {
                const float f = Frac(t * 0.28f + static_cast<float>(b) * 0.37f + static_cast<float>(i) * 0.19f);
                push(T, Vec3(-0.62f + static_cast<float>(b) * 0.07f + std::sin(f * 9.0f) * 0.03f, 0.95f + f * 0.9f, -0.3f), Vec3(0.035f, 0.035f, 0.035f), RGBA8(220, 245, 255, 150), BOX_NO_SHADOW);
            }
            // fish (up to three per tank)
            const int per = 3;
            int nfish = 0;
            for (int k = 0; k < per; ++k)
            {
                const size_t idx = static_cast<size_t>(i + k * 6);
                if (idx >= fish.size()) break;
                ++nfish;
                const ItemId fid = fish[idx];
                const Palette& pal = PaletteOf(fid);
                const ItemDef& fd = Items::Get(fid);
                const uint32_t fh = HashString(fd.key);
                const float spd = 0.45f + static_cast<float>(fh % 50u) / 120.0f;
                const float dir = (fh & 64u) ? 1.0f : -1.0f;
                const float a = t * spd * dir + static_cast<float>(fh % 628u) * 0.01f;
                const float rx = 0.52f - static_cast<float>(k) * 0.06f, rz = 0.26f;
                const float py = 1.2f + static_cast<float>(k) * 0.22f + std::sin(t * 1.3f + static_cast<float>(fh % 7u)) * 0.07f;
                const Vec3 ppos(std::cos(a) * rx, py, std::sin(a) * rz);
                const Vec3 vel(-std::sin(a) * rx * dir, 0, std::cos(a) * rz * dir);
                const Mat34 F = T * Mat34::Translate(ppos) * Mat34::RotateY(std::atan2(vel.x, vel.z));
                float len = 0.34f, hgt = 0.16f, wid = 0.1f;
                if (pal.variant == 1) len = 0.26f, hgt = 0.26f, wid = 0.07f;
                else if (pal.variant == 2) len = 0.5f, hgt = 0.1f, wid = 0.09f;
                const float sc = std::min(1.25f, pal.size);
                len *= sc, hgt *= sc, wid *= sc;
                const uint8_t gl = (fd.flags & ITEMF_GLOWS) || fd.rarity >= 3 ? BOX_EMISSIVE : BOX_NONE;
                push(F, Vec3(0, 0, 0), Vec3(wid, hgt, len), pal.body, gl, 90);
                push(F, Vec3(0, -hgt * 0.28f, 0.02f), Vec3(wid * 1.04f, hgt * 0.5f, len * 0.8f), pal.belly, gl, 90);
                push(F, Vec3(0, hgt * 0.04f, len * 0.5f + 0.02f), Vec3(wid * 0.85f, hgt * 0.8f, len * 0.16f), pal.body, gl, 90);
                push(F, Vec3(0, hgt * 0.55f, -len * 0.05f), Vec3(wid * 0.25f, hgt * 0.45f, len * 0.4f), pal.accent, gl, 110);
                for (int e = -1; e <= 1; e += 2)
                {
                    push(F, Vec3(static_cast<float>(e) * wid * 0.46f, hgt * 0.12f, len * 0.42f), Vec3(0.02f, 0.035f, 0.035f), RGBA8(20, 20, 30));
                    push(F, Vec3(static_cast<float>(e) * wid * 0.6f, -hgt * 0.15f, len * 0.1f), Vec3(0.02f, hgt * 0.2f, len * 0.18f), pal.accent, BOX_NO_SHADOW);
                }
                const Mat34 tail = F * Mat34::Translate(Vec3(0, 0, -len * 0.5f)) * Mat34::RotateY(std::sin(t * 7.0f * spd + static_cast<float>(k)) * 0.5f);
                push(tail, Vec3(0, 0, -len * 0.16f), Vec3(wid * 0.25f, hgt * 1.25f, len * 0.34f), pal.accent, gl, 110);
            }
            if (nfish > 0) light(T, Vec3(0, 1.5f, 0), 3.4f, 0.35f * dayK + 0.2f, 0.6f * dayK + 0.2f, 0.9f * dayK + 0.2f);
        }

        // ---- wall bug cases ----
        static const float cv[4] = {2.0f, 3.4f, 7.0f, 8.2f};
        for (int j = 0; j < 8 && j < static_cast<int>(bugs.size()); ++j)
        {
            const int side = j & 1, slot = j >> 1;
            const Mat34 C = at(side ? 11.87f : 1.13f, 1.4f, cv[slot]) * Mat34::RotateY(side ? -PI * 0.5f : PI * 0.5f);
            push(C, Vec3(0, 0, -0.09f), Vec3(1.1f, 0.9f, 0.04f), RGBA8(236, 220, 184));
            push(C, Vec3(0, 0.47f, 0), Vec3(1.22f, 0.07f, 0.22f), RGBA8(110, 74, 44));
            push(C, Vec3(0, -0.47f, 0), Vec3(1.22f, 0.07f, 0.22f), RGBA8(110, 74, 44));
            push(C, Vec3(-0.58f, 0, 0), Vec3(0.07f, 0.9f, 0.22f), RGBA8(110, 74, 44));
            push(C, Vec3(0.58f, 0, 0), Vec3(0.07f, 0.9f, 0.22f), RGBA8(110, 74, 44));
            push(C, Vec3(0, 0, 0.1f), Vec3(1.08f, 0.88f, 0.02f), RGBA8(196, 228, 242, 52), BOX_NO_SHADOW);
            push(C, Vec3(0, 0.41f, 0.0f), Vec3(0.9f, 0.02f, 0.1f), RGBA8(255, 244, 214), BOX_EMISSIVE | BOX_NO_SHADOW, static_cast<uint8_t>(night ? 210 : 150));
            push(C, Vec3(0, -0.5f, 0.1f), Vec3(0.46f, 0.08f, 0.04f), RGBA8(214, 170, 80), BOX_EMISSIVE | BOX_NO_SHADOW, 40);
            push(C * Mat34::RotateZ(0.12f), Vec3(0, -0.28f, -0.03f), Vec3(0.9f, 0.04f, 0.04f), RGBA8(104, 74, 46));
            for (int k = 0; k < 2; ++k)
            {
                const size_t idx = static_cast<size_t>(j + k * 8);
                if (idx >= bugs.size()) break;
                const Palette& pal = PaletteOf(bugs[idx]);
                const float bx = (k == 0 ? -0.2f : 0.22f) * (bugs.size() > static_cast<size_t>(j + 8) ? 1.0f : (k == 0 ? 0.0f : 1.0f));
                const float ph = static_cast<float>(HashString(Items::Get(bugs[idx]).key) % 100u) * 0.1f;
                switch (pal.variant)
                {
                case 0: // butterfly: wings flap slowly
                {
                    const float flap = 0.35f + 0.4f * std::sin(t * 4.0f + ph);
                    const Mat34 B = C * Mat34::Translate(Vec3(bx + std::sin(t * 0.6f + ph) * 0.1f, 0.1f + std::sin(t * 0.9f + ph) * 0.05f, 0.02f));
                    push(B, Vec3(0, 0, 0), Vec3(0.03f, 0.2f, 0.03f), ShadeColor(pal.body, 0.4f));
                    for (int w = -1; w <= 1; w += 2)
                    {
                        const Mat34 W = B * Mat34::RotateY(static_cast<float>(w) * flap);
                        push(W, Vec3(static_cast<float>(w) * 0.1f, 0.05f, 0), Vec3(0.2f, 0.17f, 0.012f), pal.accent);
                        push(W, Vec3(static_cast<float>(w) * 0.08f, -0.07f, 0), Vec3(0.14f, 0.11f, 0.012f), pal.body);
                    }
                    break;
                }
                case 1: // beetle crawling along the twig
                {
                    const float cx = bx + std::sin(t * 0.35f + ph) * 0.18f;
                    const float face = std::cos(t * 0.35f + ph) >= 0 ? 1.0f : -1.0f;
                    const Mat34 B = C * Mat34::Translate(Vec3(cx, -0.2f, 0.0f));
                    push(B, Vec3(0, 0.03f, 0), Vec3(0.2f, 0.12f, 0.12f), pal.body);
                    push(B, Vec3(0, 0.07f, 0), Vec3(0.17f, 0.04f, 0.1f), pal.accent);
                    push(B, Vec3(face * 0.12f, 0.02f, 0), Vec3(0.06f, 0.06f, 0.08f), ShadeColor(pal.body, 0.5f));
                    for (int l = 0; l < 3; ++l)
                    {
                        const float lx = (static_cast<float>(l) - 1.0f) * 0.06f + std::sin(t * 6.0f + static_cast<float>(l)) * 0.01f;
                        push(B, Vec3(lx, -0.05f, 0.07f), Vec3(0.015f, 0.07f, 0.015f), RGBA8(30, 24, 20), BOX_NO_SHADOW);
                        push(B, Vec3(lx, -0.05f, -0.07f), Vec3(0.015f, 0.07f, 0.015f), RGBA8(30, 24, 20), BOX_NO_SHADOW);
                    }
                    break;
                }
                case 2: // dragonfly hovering
                {
                    const Mat34 B = C * Mat34::Translate(Vec3(bx, 0.08f + std::sin(t * 1.7f + ph) * 0.05f, 0.03f));
                    push(B, Vec3(0, 0, 0), Vec3(0.34f, 0.025f, 0.025f), pal.body);
                    push(B, Vec3(0.18f, 0, 0), Vec3(0.06f, 0.05f, 0.05f), pal.accent);
                    const float buzz = std::sin(t * 40.0f) * 0.08f;
                    for (int w = -1; w <= 1; w += 2)
                    {
                        push(B * Mat34::RotateX(static_cast<float>(w) * buzz), Vec3(0.06f, 0.0f, static_cast<float>(w) * 0.1f), Vec3(0.12f, 0.008f, 0.19f), RGBA8(210, 235, 245, 150), BOX_NO_SHADOW);
                        push(B * Mat34::RotateX(static_cast<float>(w) * buzz), Vec3(-0.04f, 0.0f, static_cast<float>(w) * 0.09f), Vec3(0.1f, 0.008f, 0.15f), RGBA8(210, 235, 245, 130), BOX_NO_SHADOW);
                    }
                    break;
                }
                default: // firefly: glowing abdomen
                {
                    const float glow = 0.5f + 0.5f * std::sin(t * 1.8f + ph);
                    const Mat34 B = C * Mat34::Translate(Vec3(bx + std::sin(t * 0.5f + ph) * 0.12f, 0.0f + std::sin(t * 0.8f + ph) * 0.08f, 0.02f));
                    push(B, Vec3(0, 0.03f, 0), Vec3(0.07f, 0.1f, 0.06f), RGBA8(44, 36, 30));
                    push(B, Vec3(0, -0.05f, 0), Vec3(0.08f, 0.08f, 0.07f), RGBA8(250, 240, 120), BOX_EMISSIVE | BOX_NO_SHADOW, static_cast<uint8_t>(90 + 160 * glow));
                    push(B, Vec3(0.06f, 0.05f, 0), Vec3(0.09f, 0.01f, 0.07f), RGBA8(220, 230, 235, 140), BOX_NO_SHADOW);
                    push(B, Vec3(-0.06f, 0.05f, 0), Vec3(0.09f, 0.01f, 0.07f), RGBA8(220, 230, 235, 140), BOX_NO_SHADOW);
                    break;
                }
                }
            }
        }

        // ---- relic / gem pedestals ----
        static const float pu[8] = {2.5f, 2.5f, 10.5f, 10.5f, 1.7f, 3.0f, 10.0f, 11.3f};
        static const float pv[8] = {3.5f, 6.5f, 3.5f, 6.5f, 8.45f, 8.45f, 8.45f, 8.45f};
        for (int i = 0; i < 8 && i < static_cast<int>(rares.size()); ++i)
        {
            const bool floorPed = i >= 4;
            const float top = floorPed ? 0.95f : 2.0f;
            const Mat34 P = at(pu[i], 0.0f, pv[i]);
            if (floorPed)
            {
                push(P, Vec3(0, 0.45f, 0), Vec3(0.64f, 0.9f, 0.64f), RGBA8(232, 226, 212));
                push(P, Vec3(0, 0.92f, 0), Vec3(0.78f, 0.06f, 0.78f), RGBA8(214, 170, 80));
                push(P, Vec3(0, 0.05f, 0), Vec3(0.76f, 0.1f, 0.76f), RGBA8(196, 188, 172));
            }
            const ItemDef& rd = Items::Get(rares[static_cast<size_t>(i)]);
            const Palette& pal = PaletteOf(rares[static_cast<size_t>(i)]);
            const float cy = top + 0.42f + std::sin(t * 1.6f + static_cast<float>(i)) * 0.05f;
            const Mat34 R = P * Mat34::Translate(Vec3(0, cy, 0)) * Mat34::RotateY(t * 0.8f + static_cast<float>(i) * 1.3f);
            const uint8_t gl = (rd.flags & ITEMF_GLOWS) || rd.category == ItemCategory::Gem ? BOX_EMISSIVE : BOX_NONE;
            for (const Voxel& vx : VoxelsOf(rares[static_cast<size_t>(i)]))
            {
                RenderBox& b = PushBox(out.boxes, R, Vec3((vx.x + vx.w * 0.5f - 4.0f) * 0.065f, (vx.y - 3.5f) * 0.065f, 0), Vec3(vx.w * 0.065f, 0.065f, 0.1f), vx.color, gl);
                b.emissive = 70;
                b.pixelDensity = 0.0f;
            }
            // Spotlight: fixture on the ceiling, soft beams down to the pedestal, glow disc on top.
            const float ceil = 3.95f;
            push(P, Vec3(0, ceil, 0), Vec3(0.22f, 0.1f, 0.22f), RGBA8(60, 52, 46));
            push(P, Vec3(0, ceil - 0.07f, 0), Vec3(0.14f, 0.03f, 0.14f), RGBA8(255, 240, 200), BOX_EMISSIVE | BOX_NO_SHADOW, 255);
            const float bh = ceil - 0.1f - top;
            push(P, Vec3(0, top + bh * 0.5f, 0), Vec3(0.62f, bh, 0.62f), RGBA8(255, 236, 176, night ? 20 : 12), BOX_EMISSIVE | BOX_NO_SHADOW, 120);
            push(P, Vec3(0, top + bh * 0.5f, 0), Vec3(0.34f, bh, 0.34f), RGBA8(255, 240, 190, night ? 26 : 16), BOX_EMISSIVE | BOX_NO_SHADOW, 160);
            push(P, Vec3(0, top + 0.015f, 0), Vec3(0.6f, 0.02f, 0.6f), WithAlpha(Lerp(pal.accent, RGBA8(255, 236, 176), 0.6f), 255), BOX_EMISSIVE | BOX_NO_SHADOW, 150);
            light(P, Vec3(0, top + 0.8f, 0), 4.6f, 1.25f * dayK + 0.15f, 0.98f * dayK + 0.1f, 0.62f * dayK);
        }
    }
}
} // namespace Shops
