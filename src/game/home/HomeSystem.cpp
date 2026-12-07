#include "game/home/HomeSystem.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "audio/SoundCue.h"
#include "game/Game.h"
#include "game/GameState.h"
#include "game/Particles.h"
#include "game/Player.h"
#include "game/SaveFile.h"
#include "game/home/HomeScreens.h"
#include "ui/Screen.h"
#include "ui/Widgets.h"
#include "world/World.h"

REGISTER_GAME_SYSTEM(HomeSystem, SYS_ORDER_HOME);

using namespace Home;

namespace
{
constexpr float REACH = 5.0f;
constexpr float DRAW_DIST = 96.0f, SMALL_DIST = 56.0f, ANIM_DIST = 48.0f, LIGHT_DIST = 48.0f, FX_DIST = 32.0f;
constexpr int MAX_LIGHTS = 8;
constexpr float LIGHT_GAIN = 2.4f; // LightSpec colours are 0..1; the renderer's lamps run at ~2-3 (HDR)
constexpr float PICKUP_TIME = 0.45f;
constexpr float SLEEP_DARK = 1.3f, SLEEP_HOLD = 2.4f, SLEEP_END = 3.6f;
constexpr uint32_t SAVE_FORMAT = 1;

std::string EnvStr(const char* name)
{
#ifdef _MSC_VER
    char* v = nullptr;
    size_t n = 0;
    if (_dupenv_s(&v, &n, name) != 0 || !v) return {};
    std::string s(v);
    free(v);
    return s;
#else
    const char* v = std::getenv(name);
    return v ? v : "";
#endif
}

uint32_t g_rng = 0x51CA7E5Du;
float Rand01()
{
    g_rng = g_rng * 1664525u + 1013904223u;
    return static_cast<float>(g_rng >> 8) / 16777216.0f;
}
float RandS() { return Rand01() * 2.0f - 1.0f; }

// World axes of a model rotated by r quarter turns: local +X -> (xx, xz), local +Z -> (zx, zz).
void RotAxes(int r, int& xx, int& xz, int& zx, int& zz)
{
    switch (r & 3)
    {
    case 0: xx = 1, xz = 0, zx = 0, zz = 1; break;
    case 1: xx = 0, xz = -1, zx = 1, zz = 0; break;
    case 2: xx = -1, xz = 0, zx = 0, zz = -1; break;
    default: xx = 0, xz = 1, zx = -1, zz = 0; break;
    }
}
int FacingRot(float dx, float dz)
{
    const int r = static_cast<int>(std::lround(std::atan2(dx, dz) / (PI * 0.5f)));
    return ((r % 4) + 4) % 4;
}

bool Blocked(const World& w, int x, int y, int z)
{
    const BlockId b = w.GetBlock(x, y, z);
    return GetBlockInfo(b).solid || b == BlockId::Water;
}
bool SolidAt(const World& w, int x, int y, int z) { return GetBlockInfo(w.GetBlock(x, y, z)).solid; }

bool RayBox(const Vec3& o, const Vec3& d, const Vec3& mn, const Vec3& mx, float& t)
{
    float t0 = 0.0f, t1 = 1e9f;
    const float os[3] = {o.x, o.y, o.z}, ds[3] = {d.x, d.y, d.z}, lo[3] = {mn.x, mn.y, mn.z}, hi[3] = {mx.x, mx.y, mx.z};
    for (int k = 0; k < 3; ++k)
    {
        if (std::fabs(ds[k]) < 1e-8f)
        {
            if (os[k] < lo[k] || os[k] > hi[k]) return false;
            continue;
        }
        float a = (lo[k] - os[k]) / ds[k], b = (hi[k] - os[k]) / ds[k];
        if (a > b) std::swap(a, b);
        t0 = std::max(t0, a);
        t1 = std::min(t1, b);
        if (t0 > t1) return false;
    }
    t = t0;
    return true;
}

uint32_t MixColor(uint32_t a, uint32_t b, float t, uint32_t alpha)
{
    auto ch = [&](int s) {
        const float x = static_cast<float>((a >> s) & 255u), y = static_cast<float>((b >> s) & 255u);
        return static_cast<uint32_t>(x + (y - x) * t + 0.5f) << s;
    };
    return ch(0) | ch(8) | ch(16) | (alpha << 24);
}

void Burst(ParticleSystem* ps, ParticleType type, const Vec3& pos, int n, float r, float g, float b, float speed, float size,
           float life, float up, float spread)
{
    if (!ps) return;
    const float c[4] = {r, g, b, 1.0f};
    ps->SpawnBurst(type, pos, n, c, speed, size, life, up, spread);
}

enum class Kind
{
    Floor,
    Rug,
    Wall,
    Ceiling
};
Kind KindOf(const FurnitureDef& d)
{
    if (d.mount == Mount::Wall) return Kind::Wall;
    if (d.mount == Mount::Ceiling) return Kind::Ceiling;
    return (d.flags & FF_RUG) ? Kind::Rug : Kind::Floor;
}

const char* ActionLabel(const FurnitureDef& d, bool on)
{
    switch (d.act)
    {
    case Act::Sit: return "RMB: Sit";
    case Act::Sleep: return "RMB: Sleep";
    case Act::Light: return on ? "RMB: Turn off" : "RMB: Turn on";
    case Act::Fire: return on ? "RMB: Put out the fire" : "RMB: Light the fire";
    case Act::MusicBox: return on ? "RMB: Stop the tune" : "RMB: Play a tune";
    case Act::Kick:
        if (d.key.find("windchime") != std::string::npos) return "RMB: Ring";
        if (d.key.find("snowglobe") != std::string::npos) return "RMB: Shake";
        if (d.key.find("parrot") != std::string::npos) return "RMB: Say hi";
        if (d.key.find("drum") != std::string::npos) return "RMB: Drum";
        return "RMB: Spin";
    default: return nullptr;
    }
}
} // namespace

// =============================================================================================
// Setup
// =============================================================================================
void HomeSystem::RegisterContent() { Home::RegisterItems(); }

void HomeSystem::Init(GameContext& ctx)
{
    if (ctx.ui) ctx.ui->RegisterScreen("home_upgrade", [] { return MakeHomeUpgradeScreen(); });
}

void HomeSystem::OnNewGame(GameContext& ctx)
{
    m_level = m_builtLevel = 0;
    m_starterPending = true;
    if (ctx.inventory)
        for (const char* key : {"furniture.rustic_chair", "decor.cozy_sunflower_pot", "decor.cozy_windchime"})
        {
            const ItemId id = Items::Find(key);
            if (id != ITEM_NONE) ctx.inventory->Add(id, 1);
        }
}

void HomeSystem::OnDimensionChanged(GameContext& ctx)
{
    (void)ctx;
    m_sitUid = 0;
    m_pickUid = 0;
    m_ghostVisible = m_ghostWasVisible = false;
    m_houseSearch = 0.0f;
}

HomeSystem::Piece* HomeSystem::Get(uint32_t uid)
{
    for (Piece& p : m_pieces)
        if (p.uid == uid) return &p;
    return nullptr;
}

Mat34 HomeSystem::Root(const Piece& p) const { return Mat34::Translate(p.pos) * Mat34::RotateY(static_cast<float>(p.rot) * PI * 0.5f); }

bool HomeSystem::HoldingFurniture(const GameContext& ctx, const FurnitureDef** def) const
{
    if (!ctx.inventory) return false;
    const ItemStack& s = ctx.inventory->Selected();
    if (s.Empty()) return false;
    const ItemDef& it = Items::Get(s.id);
    if (!it.furnitureId) return false;
    const FurnitureDef* d = Find(it.furnitureId);
    if (!d || d->key != it.key) return false;
    if (def) *def = d;
    return true;
}

bool HomeSystem::IsDark(const GameContext& ctx) const
{
    if (ctx.dimension != Dimension::Surface) return true;
    const float tod = ctx.calendar ? ctx.calendar->timeOfDay : 0.5f;
    if (tod < 0.27f || tod > 0.77f) return true;
    return ctx.particles && ctx.particles->Environment().rain > 0.6f;
}

// =============================================================================================
// Geometry
// =============================================================================================
void HomeSystem::MakePos(Placement& p) const
{
    if (p.parent) return;
    int xx, xz, zx, zz;
    RotAxes(p.rot, xx, xz, zx, zz);
    switch (p.def->mount)
    {
    case Mount::Floor:
        p.pos = Vec3(static_cast<float>(p.x0 + p.x1 + 1) * 0.5f, static_cast<float>(p.y), static_cast<float>(p.z0 + p.z1 + 1) * 0.5f);
        break;
    case Mount::Wall:
        p.pos = Vec3(static_cast<float>(p.x0) + 0.5f - zx * 0.5f, static_cast<float>(p.y), static_cast<float>(p.z0) + 0.5f - zz * 0.5f);
        break;
    case Mount::Ceiling:
        p.pos = Vec3(static_cast<float>(p.x0) + 0.5f, static_cast<float>(p.y + 1), static_cast<float>(p.z0) + 0.5f);
        break;
    }
}

// Footprint of a floor piece whose front-centre cell is (ax, ay, az).
void HomeSystem::Footprint(const FurnitureDef& d, uint8_t rot, int ax, int ay, int az, Placement& p) const
{
    int xx, xz, zx, zz;
    RotAxes(rot, xx, xz, zx, zz);
    const int aix = (d.w - 1) / 2, aiz = d.d - 1;
    p.x0 = p.z0 = 1 << 30;
    p.x1 = p.z1 = -(1 << 30);
    for (int iz = 0; iz < d.d; ++iz)
        for (int ix = 0; ix < d.w; ++ix)
        {
            const int dx = ix - aix, dz = iz - aiz;
            const int wx = ax + dx * xx + dz * zx, wz = az + dx * xz + dz * zz;
            p.x0 = std::min(p.x0, wx), p.x1 = std::max(p.x1, wx);
            p.z0 = std::min(p.z0, wz), p.z1 = std::max(p.z1, wz);
        }
    p.y = ay;
    p.rot = rot;
    p.def = &d;
    p.parent = 0;
    MakePos(p);
}

void HomeSystem::Bounds(const Piece& p, Vec3& mn, Vec3& mx, bool collision) const
{
    const FurnitureDef& d = *p.def;
    switch (d.mount)
    {
    case Mount::Floor:
        if (p.parent || (d.flags & FF_SMALL))
        {
            const float hw = 0.24f;
            mn = p.pos - Vec3(hw, 0.0f, hw);
            mx = p.pos + Vec3(hw, std::max(d.h, 0.12f), hw);
        }
        else
        {
            const float s = collision ? 0.06f : 0.0f;
            mn = Vec3(static_cast<float>(p.x0) + s, p.pos.y, static_cast<float>(p.z0) + s);
            mx = Vec3(static_cast<float>(p.x1 + 1) - s, p.pos.y + std::max(d.h, 0.07f), static_cast<float>(p.z1 + 1) - s);
        }
        break;
    case Mount::Wall:
    {
        int xx, xz, zx, zz;
        RotAxes(p.rot, xx, xz, zx, zz);
        const float wx = p.pos.x, wz = p.pos.z;
        const float ax = wx + zx * 0.22f, az = wz + zz * 0.22f;
        mn = Vec3(std::min(wx, ax), p.pos.y + 0.05f, std::min(wz, az));
        mx = Vec3(std::max(wx, ax), p.pos.y + 0.95f, std::max(wz, az));
        if (zx == 0) mn.x = static_cast<float>(p.x0) + 0.05f, mx.x = static_cast<float>(p.x0) + 0.95f;
        else mn.z = static_cast<float>(p.z0) + 0.05f, mx.z = static_cast<float>(p.z0) + 0.95f;
        break;
    }
    case Mount::Ceiling:
        mn = Vec3(static_cast<float>(p.x0) + 0.3f, p.pos.y - d.h, static_cast<float>(p.z0) + 0.3f);
        mx = Vec3(static_cast<float>(p.x0) + 0.7f, p.pos.y, static_cast<float>(p.z0) + 0.7f);
        break;
    }
}

int HomeSystem::Pick(const GameContext& ctx, const Vec3& eye, const Vec3& dir, float maxT, float& tOut) const
{
    int best = -1;
    tOut = maxT;
    for (int i = 0; i < static_cast<int>(m_pieces.size()); ++i)
    {
        const Piece& p = m_pieces[static_cast<size_t>(i)];
        if (p.dim != ctx.dimension) continue;
        const Vec3 dv = p.pos - eye;
        if (Dot(dv, dv) > (maxT + 3.0f) * (maxT + 3.0f)) continue;
        Vec3 mn, mx;
        Bounds(p, mn, mx, false);
        float t;
        if (RayBox(eye, dir, mn, mx, t) && t < tOut)
        {
            tOut = t;
            best = i;
        }
    }
    return best;
}

int HomeSystem::HoverPiece(const GameContext& ctx, const UseAction* use, float* tOut) const
{
    if (!ctx.player) return -1;
    const Player& pl = *ctx.player;
    const Vec3 eye = use ? use->eye : pl.EyePosition();
    const Vec3 dir = use ? use->dir : pl.LookDir();
    float t;
    const int i = Pick(ctx, eye, dir, REACH, t);
    if (i < 0) return -1;
    if (pl.HasTarget() && pl.TargetDistance() + 0.02f < t) return -1;
    if (ctx.entities)
    {
        float te = 0.0f;
        const Entity* e = ctx.entities->Raycast(eye, dir, t, KIND_CREATURE, &te);
        if (e && te < t) return -1;
    }
    if (tOut) *tOut = t;
    return i;
}

// =============================================================================================
// Placement
// =============================================================================================
bool HomeSystem::ComputeGhost(GameContext& ctx, const FurnitureDef& d, Placement& p, std::string& why)
{
    why.clear();
    Player& pl = *ctx.player;
    const Vec3 eye = pl.EyePosition(), dir = pl.LookDir(), feet = pl.Position();
    float t;
    const int hi = Pick(ctx, eye, dir, REACH, t);
    const bool blockFirst = pl.HasTarget() && (hi < 0 || pl.TargetDistance() <= t + 0.02f);
    if (hi >= 0 && !blockFirst)
    {
        const Piece& s = m_pieces[static_cast<size_t>(hi)];
        if (!(s.def->flags & FF_RUG))
        {
            if (!(d.flags & FF_SMALL) || !(s.def->flags & FF_SURFACE) || s.parent || d.mount != Mount::Floor)
            {
                why = (d.flags & FF_SMALL) ? "" : "Something is in the way";
                return false;
            }
            const Vec3 hit = eye + dir * t;
            const float top = s.pos.y + s.def->topY;
            if (hit.y < top - 0.12f) return false;
            Vec3 mn, mx;
            Bounds(s, mn, mx, false);
            auto clampAxis = [](float v, float lo, float hi2) {
                if (lo + 0.16f > hi2 - 0.16f) return (lo + hi2) * 0.5f;
                return std::clamp(v, lo + 0.16f, hi2 - 0.16f);
            };
            const float hx = std::round(clampAxis(hit.x, mn.x, mx.x) * 8.0f) / 8.0f;
            const float hz = std::round(clampAxis(hit.z, mn.z, mx.z) * 8.0f) / 8.0f;
            p.def = &d;
            p.parent = s.uid;
            p.x0 = s.x0, p.x1 = s.x1, p.z0 = s.z0, p.z1 = s.z1, p.y = s.y;
            p.rot = static_cast<uint8_t>((FacingRot(feet.x - hx, feet.z - hz) + m_rotOffset) & 3);
            p.pos = Vec3(hx, top, hz);
            return true;
        }
    }
    if (!pl.HasTarget()) return false;
    const int bx = pl.TargetX(), by = pl.TargetY(), bz = pl.TargetZ();
    const int nx = pl.TargetNormalX(), ny = pl.TargetNormalY(), nz = pl.TargetNormalZ();
    int cx = bx + nx, cy = by + ny, cz = bz + nz;
    switch (d.mount)
    {
    case Mount::Floor:
    {
        if (ny != 1)
            for (int drop = 0; drop < 3 && !SolidAt(*ctx.world, cx, cy - 1, cz); ++drop) --cy;
        const uint8_t rot = static_cast<uint8_t>((FacingRot(feet.x - (cx + 0.5f), feet.z - (cz + 0.5f)) + m_rotOffset) & 3);
        Footprint(d, rot, cx, cy, cz, p);
        return true;
    }
    case Mount::Wall:
    {
        if (ny != 0)
        {
            why = "Aim at a wall to hang it";
            return false;
        }
        p.def = &d;
        p.parent = 0;
        p.rot = static_cast<uint8_t>(FacingRot(static_cast<float>(nx), static_cast<float>(nz)));
        p.x0 = p.x1 = cx, p.z0 = p.z1 = cz, p.y = cy;
        MakePos(p);
        return true;
    }
    case Mount::Ceiling:
    {
        if (ny != -1)
        {
            why = "Aim at a ceiling or eave to hang it";
            return false;
        }
        p.def = &d;
        p.parent = 0;
        p.rot = static_cast<uint8_t>((FacingRot(feet.x - (cx + 0.5f), feet.z - (cz + 0.5f)) + m_rotOffset) & 3);
        p.x0 = p.x1 = cx, p.z0 = p.z1 = cz, p.y = cy;
        MakePos(p);
        return true;
    }
    }
    return false;
}

bool HomeSystem::CanPlace(const GameContext& ctx, const Placement& p, std::string& why, bool checkPieces) const
{
    const FurnitureDef& d = *p.def;
    const World& w = *ctx.world;
    if (p.parent)
    {
        for (const Piece& q : m_pieces)
            if (q.parent == p.parent && q.dim == ctx.dimension)
            {
                const float dx = q.pos.x - p.pos.x, dz = q.pos.z - p.pos.z;
                if (dx * dx + dz * dz < 0.3f * 0.3f)
                {
                    why = "Too close to another piece";
                    return false;
                }
            }
        return true;
    }
    const Kind k = KindOf(d);
    int xx, xz, zx, zz;
    RotAxes(p.rot, xx, xz, zx, zz);
    switch (k)
    {
    case Kind::Floor:
    case Kind::Rug:
        for (int z = p.z0; z <= p.z1; ++z)
            for (int x = p.x0; x <= p.x1; ++x)
            {
                for (int y = p.y; y < p.y + (k == Kind::Rug ? 1 : d.Cells()); ++y)
                    if (Blocked(w, x, y, z))
                    {
                        why = "Something is in the way";
                        return false;
                    }
                if (!SolidAt(w, x, p.y - 1, z))
                {
                    why = "Needs solid ground underneath";
                    return false;
                }
            }
        break;
    case Kind::Wall:
        if (Blocked(w, p.x0, p.y, p.z0))
        {
            why = "Something is in the way";
            return false;
        }
        if (!SolidAt(w, p.x0 - zx, p.y, p.z0 - zz))
        {
            why = "Hang it on a solid wall";
            return false;
        }
        break;
    case Kind::Ceiling:
        if (Blocked(w, p.x0, p.y, p.z0))
        {
            why = "Something is in the way";
            return false;
        }
        if (!SolidAt(w, p.x0, p.y + 1, p.z0))
        {
            why = "Needs a ceiling above";
            return false;
        }
        break;
    }
    if (!checkPieces) return true;
    // Other pieces.
    const int py0 = p.y, py1 = k == Kind::Floor ? p.y + d.Cells() - 1 : p.y;
    for (const Piece& q : m_pieces)
    {
        if (q.dim != ctx.dimension || q.parent) continue;
        if (std::fabs(q.pos.x - p.pos.x) > 6.0f || std::fabs(q.pos.z - p.pos.z) > 6.0f) continue;
        const Kind qk = KindOf(*q.def);
        if ((k == Kind::Rug) != (qk == Kind::Rug)) continue;
        if (k == Kind::Wall && qk == Kind::Wall && q.rot != p.rot) continue;
        const int qy0 = q.y, qy1 = qk == Kind::Floor ? q.y + q.def->Cells() - 1 : q.y;
        if (q.x1 < p.x0 || q.x0 > p.x1 || q.z1 < p.z0 || q.z0 > p.z1 || qy1 < py0 || qy0 > py1) continue;
        why = std::string("The ") + q.def->name + " is in the way";
        return false;
    }
    // The player.
    if ((d.flags & FF_SOLID) && ctx.player && !ctx.player->IsFlying())
    {
        const Vec3 f = ctx.player->Position();
        const float fx0 = static_cast<float>(p.x0), fx1 = static_cast<float>(p.x1 + 1), fz0 = static_cast<float>(p.z0),
                    fz1 = static_cast<float>(p.z1 + 1);
        if (f.x + 0.3f > fx0 && f.x - 0.3f < fx1 && f.z + 0.3f > fz0 && f.z - 0.3f < fz1 && f.y < p.pos.y + d.h && f.y + 1.8f > p.pos.y)
        {
            why = "You're standing there!";
            return false;
        }
    }
    return true;
}

uint32_t HomeSystem::AddPiece(GameContext& ctx, const Placement& p, bool fx)
{
    Piece n;
    n.uid = m_nextUid++;
    n.def = p.def;
    n.dim = ctx.dimension;
    n.x0 = p.x0, n.x1 = p.x1, n.z0 = p.z0, n.z1 = p.z1, n.y = p.y;
    n.rot = p.rot;
    n.pos = p.pos;
    n.parent = p.parent;
    n.on = true;
    n.lit = (p.def->flags & FF_ALWAYS_LIT) || IsDark(ctx);
    n.glow = n.lit ? 1.0f : 0.0f;
    n.bounce = fx ? 1.0f : 0.0f;
    m_pieces.push_back(std::move(n));
    if (fx)
    {
        const Vec3 c = p.pos + Vec3(0, std::min(p.def->h, 1.2f) * 0.5f, 0);
        Burst(ctx.particles, ParticleType::Sparkle, c, 12, 1.0f, 0.85f, 0.5f, 1.4f, 0.09f, 0.7f, 0.9f, 0.45f);
        Burst(ctx.particles, ParticleType::Debris, p.pos + Vec3(0, 0.05f, 0), 8, 0.75f, 0.6f, 0.45f, 1.2f, 0.06f, 0.45f, 0.8f, 0.4f);
        PostSound("item.craft.furniture", c, 0.7f, 1.1f);
    }
    ctx.Post(GameEventType::Custom, "home:furniture_placed", m_nextUid - 1, Items::Find(p.def->key));
    return m_nextUid - 1;
}

void HomeSystem::RemovePiece(GameContext& ctx, uint32_t uid, bool toInventory, bool fx)
{
    std::vector<uint32_t> ids{uid};
    for (const Piece& q : m_pieces)
        if (q.parent == uid) ids.push_back(q.uid);
    if (toInventory && ctx.inventory)
    {
        // All of it must fit (children included).
        Inventory trial = *ctx.inventory;
        for (uint32_t id : ids)
            if (const Piece* p = Get(id))
                if (trial.Add(Items::Find(p->def->key), 1) > 0)
                {
                    ctx.Toast("Your bag is full!", 0xFF8080FFu);
                    PostUiSound("ui.error", 0.7f);
                    return;
                }
    }
    for (uint32_t id : ids)
    {
        Piece* p = Get(id);
        if (!p) continue;
        const Vec3 c = p->pos + Vec3(0, std::min(p->def->h, 1.2f) * 0.5f, 0);
        if (toInventory && ctx.game) ctx.game->GiveItem(Items::Find(p->def->key), 1, true);
        if (fx)
        {
            Burst(ctx.particles, ParticleType::Glow, c, 10, 1.0f, 0.9f, 0.6f, 1.0f, 0.07f, 0.6f, 0.6f, 0.4f);
            PostSound("item.pickup.furniture", c, 0.8f);
        }
        if (m_sitUid == id) m_sitUid = 0;
        const size_t idx = static_cast<size_t>(p - m_pieces.data());
        m_pieces.erase(m_pieces.begin() + static_cast<std::ptrdiff_t>(idx));
    }
}

uint32_t HomeSystem::PlaceLocal(GameContext& ctx, const char* key, int lx, int ly, int lz, int localRot, uint32_t parent, float offX,
                                float offZ)
{
    const FurnitureDef* d = FindKey(key);
    if (!d || !m_house.valid) return 0;
    const int frameRot = FacingRot(static_cast<float>(m_house.bx), static_cast<float>(m_house.bz));
    Placement p;
    p.def = d;
    p.rot = static_cast<uint8_t>((frameRot + localRot) & 3);
    if (parent)
    {
        const Piece* s = Get(parent);
        if (!s) return 0;
        p.parent = parent;
        p.x0 = s->x0, p.x1 = s->x1, p.z0 = s->z0, p.z1 = s->z1, p.y = s->y;
        const float wx = offX * m_house.ax + offZ * m_house.bx, wz = offX * m_house.az + offZ * m_house.bz;
        p.pos = Vec3(s->pos.x + wx, s->pos.y + s->def->topY, s->pos.z + wz);
    }
    else
    {
        int W = d->w, D = d->d;
        if (d->mount != Mount::Floor) W = D = 1;
        if (localRot & 1) std::swap(W, D);
        int x0, y0, z0, x1, y1, z1;
        m_house.W(lx, ly, lz, x0, y0, z0);
        m_house.W(lx + W - 1, ly, lz + D - 1, x1, y1, z1);
        p.x0 = std::min(x0, x1), p.x1 = std::max(x0, x1);
        p.z0 = std::min(z0, z1), p.z1 = std::max(z0, z1);
        p.y = y0;
        MakePos(p);
    }
    std::string why;
    if (!CanPlace(ctx, p, why))
    {
        std::printf("[Home] can't place %s at local (%d,%d,%d): %s\n", key, lx, ly, lz, why.c_str());
        return 0;
    }
    return AddPiece(ctx, p, false);
}

// =============================================================================================
// Interaction
// =============================================================================================
void HomeSystem::StartSit(GameContext& ctx, const Piece& p)
{
    m_sitUid = p.uid;
    m_sitTime = 0.0f;
    const Vec3 seat = Root(p).Point(Vec3(0, 0, 0.05f));
    ctx.player->SetPose(Vec3(seat.x, p.pos.y + 0.01f, seat.z), static_cast<float>(p.rot) * PI * 0.5f, -0.1f, false);
    PostSound("ui.click.sit", seat, 0.5f, 0.8f);
    static bool told = false;
    if (!told)
    {
        told = true;
        ctx.Toast("Resting... (move or jump to get up)", 0xFFC8E8FFu);
    }
}

void HomeSystem::StartSleep(GameContext& ctx, const Vec3& feet, float yaw)
{
    m_sleepT = 0.0f;
    m_slept = false;
    m_sleepFeet = feet;
    m_sleepYaw = yaw;
    m_sitUid = 0;
    PostUiSound("ui.open.sleep", 0.6f);
    ctx.Post(GameEventType::Custom, "home:sleep");
}

void HomeSystem::Interact(GameContext& ctx, Piece& p)
{
    const FurnitureDef& d = *p.def;
    const Vec3 c = p.pos + Vec3(0, std::min(d.h, 1.2f) * 0.6f, 0);
    switch (d.act)
    {
    case Act::Sit: StartSit(ctx, p); break;
    case Act::Sleep:
    {
        const float tod = ctx.calendar ? ctx.calendar->timeOfDay : 0.5f;
        if (tod >= 0.75f || tod < 0.25f)
        {
            const Vec3 bed = Root(p).Point(Vec3(0, 0, 0));
            StartSleep(ctx, Vec3(bed.x, p.pos.y + d.seatY * 0.5f, bed.z), static_cast<float>(p.rot) * PI * 0.5f);
        }
        else
        {
            ctx.Toast("Not sleepy yet... (you can sleep after 6 PM)", 0xFFC8E8FFu);
            StartSit(ctx, p);
        }
        break;
    }
    case Act::Light:
    case Act::Fire:
    case Act::MusicBox:
        p.on = !p.on;
        p.cacheValid = false;
        p.bounce = 0.5f;
        if (p.on)
        {
            Burst(ctx.particles, d.act == Act::Fire ? ParticleType::Ember : ParticleType::Sparkle, c, 8, 1.0f, 0.8f, 0.45f, 0.9f, 0.06f, 0.6f, 0.6f, 0.25f);
            PostSound(d.act == Act::MusicBox ? "ui.quest.musicbox" : d.act == Act::Fire ? "world.lever.fire" : "world.lever.lamp", c, 0.6f, 1.2f);
        }
        else
        {
            if (d.act == Act::Fire) Burst(ctx.particles, ParticleType::Smoke, c, 6, 0.4f, 0.38f, 0.36f, 0.5f, 0.2f, 1.4f, 0.8f, 0.2f);
            PostSound("world.lever.lamp", c, 0.5f, 0.9f);
        }
        break;
    case Act::Kick:
        p.kick = 1.0f;
        if (d.cue) PostSound(d.cue, c, 0.8f, 0.9f + 0.2f * Rand01());
        if (d.key.find("parrot") != std::string::npos)
            Burst(ctx.particles, ParticleType::Heart, c + Vec3(0, 0.6f, 0), 2, 1.0f, 0.5f, 0.6f, 0.4f, 0.12f, 1.0f, 0.8f, 0.1f);
        else
            Burst(ctx.particles, ParticleType::Sparkle, c, 5, 0.9f, 0.95f, 1.0f, 0.6f, 0.06f, 0.6f, 0.4f, 0.2f);
        break;
    case Act::None:
        p.bounce = 0.6f;
        PostSound("ui.click.furniture", c, 0.4f, 1.3f);
        break;
    }
}

// =============================================================================================
// Update
// =============================================================================================
void HomeSystem::Update(GameContext& ctx, float dt)
{
    m_time += dt;
    if (!ctx.world || !ctx.player || !ctx.inventory) return;
    for (Piece& p : m_pieces)
    {
        p.kick = std::max(0.0f, p.kick - dt * 0.6f);
        p.spin += p.kick * p.kick * dt * 9.0f;
        p.bounce = std::max(0.0f, p.bounce - dt / 0.45f);
    }
    UpdateHouse(ctx);
    UpdatePlayer(ctx, dt);
    Collide(ctx);
    UpdateAmbience(ctx, dt);
}

void HomeSystem::UpdateHouse(GameContext& ctx)
{
    if (ctx.dimension != Dimension::Surface || !ctx.game) return;
    if (!m_house.valid)
    {
        m_houseSearch -= ctx.dt;
        if (m_houseSearch > 0.0f) return;
        m_houseSearch = 1.0f;
        const Vec3 hp = ctx.game->HomePosition();
        std::vector<StructureInfo> found;
        ctx.world->FindStructures(FloorToInt(hp.x) - 48, FloorToInt(hp.z) - 48, FloorToInt(hp.x) + 48, FloorToInt(hp.z) + 48, found);
        for (const StructureInfo& s : found)
            if (s.type == StructureType::PlayerHome && DetectHouse(*ctx.world, s, m_house)) break;
        if (!m_house.valid) return;
    }
    if (!m_logged)
    {
        m_logged = true;
        const Vec3 in = m_house.Point(3.5f, 2.62f, 1.2f), out = m_house.Point(3.5f, 4.2f, -9.0f);
        const float yawDeg = m_house.YawZ() * 180.0f / PI;
        std::printf("[Home] cottage origin (%d,%d,%d) +X=(%d,%d) +Z=(%d,%d) level %d\n", m_house.ox, m_house.oy, m_house.oz, m_house.ax,
                    m_house.az, m_house.bx, m_house.bz, m_level);
        std::printf("[Home] interior cam: --cam %.1f %.1f %.1f %.1f -12   exterior cam: --cam %.1f %.1f %.1f %.1f -10\n", in.x, in.y,
                    in.z, yawDeg, out.x, out.y, out.z, yawDeg);
    }
    if (!m_envLevelDone)
    {
        m_envLevelDone = true;
        const std::string lv = EnvStr("VOXEL_HOME_LEVEL");
        if (!lv.empty()) m_level = std::max(m_level, std::clamp(std::atoi(lv.c_str()), 0, MAX_HOME_LEVEL));
    }
    if (!HouseAreaLoaded(*ctx.world, m_house)) return;
    if (m_builtLevel < m_level)
    {
        for (int l = m_builtLevel + 1; l <= m_level; ++l) BuildUpgrade(*ctx.world, m_house, l);
        m_builtLevel = m_level;
        ValidatePieces(ctx);
        if (m_celebrate) Celebrate(ctx);
    }
    if (m_starterPending)
    {
        m_starterPending = false;
        PlaceStarter(ctx);
    }
    if (!m_demoDone && EnvStr("VOXEL_HOME_DEMO") == "1")
    {
        m_demoDone = true;
        PlaceDemo(ctx);
    }
}

void HomeSystem::UpdatePlayer(GameContext& ctx, float dt)
{
    Player& pl = *ctx.player;
    const InputState* in = ctx.input;
    const bool uiOpen = ctx.ui && ctx.ui->IsOpen();

    // Sleeping: fade out, sleep, fade in (the HUD draws the fade).
    if (m_sleepT >= 0.0f)
    {
        m_sleepT += dt;
        pl.SetPose(m_sleepFeet, m_sleepYaw, -0.3f, false);
        if (!m_slept && m_sleepT >= SLEEP_DARK)
        {
            m_slept = true;
            if (ctx.game) ctx.game->SleepUntilMorning();
            ctx.Toast("Good morning! You feel well rested.", 0xFF9EE6FFu);
            PostUiSound("ui.quest.morning", 0.6f);
        }
        if (m_sleepT >= SLEEP_END) m_sleepT = -1.0f;
        m_ghostVisible = m_ghostWasVisible = false;
        return;
    }

    // Sitting: stay on the seat until a move key is pressed.
    if (m_sitUid)
    {
        Piece* p = Get(m_sitUid);
        bool leave = !p || p->dim != ctx.dimension;
        if (in && !uiOpen)
            leave = leave || in->keyDown['W'] || in->keyDown['A'] || in->keyDown['S'] || in->keyDown['D'] || in->keyPressed[0x20];
        if (leave)
        {
            m_sitUid = 0;
            if (p)
            {
                const Vec3 front = Root(*p).Point(Vec3(0, 0, static_cast<float>(p->def->d) * 0.5f + 0.4f));
                if (!Blocked(*ctx.world, FloorToInt(front.x), p->y, FloorToInt(front.z)) &&
                    !Blocked(*ctx.world, FloorToInt(front.x), p->y + 1, FloorToInt(front.z)))
                    pl.SetPose(Vec3(front.x, p->pos.y + 0.01f, front.z), pl.Yaw(), pl.Pitch(), false);
            }
        }
        else
        {
            const Vec3 seat = Root(*p).Point(Vec3(0, 0, 0.05f));
            pl.SetPose(Vec3(seat.x, p->pos.y + 0.01f, seat.z), pl.Yaw(), pl.Pitch(), false);
            m_sitTime += dt;
            if (ctx.stats) ctx.stats->energy = std::min(ctx.stats->maxEnergy, ctx.stats->energy + 0.8f * dt);
        }
    }

    // Holding a furniture item: wheel / R rotate the ghost.
    const FurnitureDef* hd = nullptr;
    bool holding = !uiOpen && HoldingFurniture(ctx, &hd);
    if (in && !uiOpen && m_ghostWasVisible && in->wheelSteps != 0 && ctx.inventory->SelectedIndex() != m_prevSlot)
    {
        ctx.inventory->Select(m_prevSlot); // Game already moved the hotbar selection: undo it, rotate instead
        m_rotOffset += in->wheelSteps > 0 ? 1 : -1;
        PostUiSound("ui.click.rotate", 0.35f);
        holding = HoldingFurniture(ctx, &hd);
    }
    if (holding && in && in->keyPressed['R'])
    {
        ++m_rotOffset;
        const_cast<InputState*>(in)->keyPressed['R'] = false; // R also opens crafting (CraftingSystem runs later)
        PostUiSound("ui.click.rotate", 0.35f);
    }
    m_ghostVisible = false;
    m_ghostWhy.clear();
    if (holding && !m_sitUid)
    {
        m_ghostVisible = ComputeGhost(ctx, *hd, m_ghost, m_ghostWhy);
        if (m_ghostVisible) m_ghostValid = CanPlace(ctx, m_ghost, m_ghostWhy);
    }
    m_ghostWasVisible = m_ghostVisible;
    m_prevSlot = ctx.inventory->SelectedIndex();
    m_ghostPulse += dt;

    // Hover and hold-to-pick-up.
    const int hi = uiOpen || m_sitUid ? -1 : HoverPiece(ctx, nullptr);
    m_hoverUid = hi >= 0 ? m_pieces[static_cast<size_t>(hi)].uid : 0;
    if (m_pickUid)
    {
        if (!in || !in->mouseDown[0] || uiOpen || m_hoverUid != m_pickUid)
        {
            m_pickUid = 0;
            m_pickTimer = 0.0f;
        }
        else
        {
            m_pickTimer += dt;
            if (m_pickTimer >= PICKUP_TIME)
            {
                RemovePiece(ctx, m_pickUid, true, true);
                m_pickUid = 0;
                m_pickTimer = 0.0f;
            }
        }
    }
}

void HomeSystem::Collide(GameContext& ctx)
{
    Player& pl = *ctx.player;
    if (m_sitUid || m_sleepT >= 0.0f || pl.IsFlying()) return;
    Vec3 f = pl.Position();
    for (const Piece& p : m_pieces)
    {
        if (p.dim != ctx.dimension || p.parent || !(p.def->flags & FF_SOLID) || p.def->mount != Mount::Floor) continue;
        if (std::fabs(p.pos.x - f.x) > 4.0f || std::fabs(p.pos.z - f.z) > 4.0f || std::fabs(p.pos.y - f.y) > 4.0f) continue;
        Vec3 mn, mx;
        Bounds(p, mn, mx, true);
        const Vec3 pmn = f - Vec3(0.3f, 0.0f, 0.3f), pmx = f + Vec3(0.3f, 1.8f, 0.3f);
        if (pmx.x <= mn.x || pmn.x >= mx.x || pmx.z <= mn.z || pmn.z >= mx.z || pmx.y <= mn.y || pmn.y >= mx.y) continue;
        const float pen[4] = {pmx.x - mn.x, mx.x - pmn.x, pmx.z - mn.z, mx.z - pmn.z};
        static const Vec3 dirs[4] = {Vec3(-1, 0, 0), Vec3(1, 0, 0), Vec3(0, 0, -1), Vec3(0, 0, 1)};
        int k = 0;
        for (int i = 1; i < 4; ++i)
            if (pen[i] < pen[k]) k = i;
        const Vec3 n = dirs[k];
        const Vec3 nf = f + n * (pen[k] + 0.001f);
        if (Blocked(*ctx.world, FloorToInt(nf.x), FloorToInt(nf.y + 0.1f), FloorToInt(nf.z))) continue;
        Vec3 vel = pl.Velocity();
        const float vn = Dot(vel, n);
        if (vn < 0.0f) vel -= n * vn;
        pl.SetPose(nf, pl.Yaw(), pl.Pitch(), false);
        pl.ApplyImpulse(vel);
        f = nf;
    }
}

void HomeSystem::UpdateAmbience(GameContext& ctx, float dt)
{
    const bool dark = IsDark(ctx);
    const Vec3 pp = ctx.player->Position();
    const float wind = ctx.particles ? ctx.particles->Environment().windStrength : 0.3f;
    const int hour = ctx.calendar ? ctx.calendar->Hour() : 12;
    const bool newHour = m_lastHour >= 0 && hour != m_lastHour;
    m_lastHour = hour;
    for (Piece& p : m_pieces)
    {
        if (p.dim != ctx.dimension) continue;
        const FurnitureDef& d = *p.def;
        const bool lit = p.on && ((d.flags & FF_ALWAYS_LIT) || dark);
        const Vec3 dv = p.pos - pp;
        const float d2 = Dot(dv, dv);
        if (lit != p.lit)
        {
            p.lit = lit;
            if (lit && (d.flags & FF_LIGHT) && d2 < 24.0f * 24.0f)
                Burst(ctx.particles, ParticleType::Glow, Root(p).Point(Vec3(0, d.light.y, d.light.z)), 3, d.light.r, d.light.g, d.light.b, 0.3f, 0.1f, 0.7f, 0.2f, 0.1f);
        }
        p.glow += ((lit ? 1.0f : 0.0f) - p.glow) * std::min(1.0f, dt * 2.5f);
        if (d2 > FX_DIST * FX_DIST || !ctx.particles) continue;
        const Mat34 root = Root(p);
        auto every = [&](float rate) {
            p.fx += dt * rate;
            if (p.fx < 1.0f) return false;
            p.fx -= 1.0f;
            return true;
        };
        if (d.act == Act::Fire && p.on && every(7.0f))
        {
            Particle e;
            e.type = ParticleType::Ember;
            e.pos = root.Point(Vec3(RandS() * 0.3f, 0.35f, -0.1f + RandS() * 0.1f));
            e.vel = Vec3(RandS() * 0.15f, 0.6f + Rand01() * 0.6f, RandS() * 0.15f);
            e.color[0] = 1.0f, e.color[1] = 0.5f + 0.2f * Rand01(), e.color[2] = 0.15f, e.color[3] = 1.0f;
            e.size = 0.04f + 0.03f * Rand01();
            e.life = e.maxLife = 0.8f + 0.6f * Rand01();
            ctx.particles->Spawn(e);
        }
        else if (d.act == Act::MusicBox && p.on)
        {
            if (every(2.2f))
            {
                static const float notes[4][3] = {{1.0f, 0.6f, 0.75f}, {0.6f, 0.85f, 1.0f}, {1.0f, 0.9f, 0.5f}, {0.7f, 1.0f, 0.75f}};
                const float* c = notes[g_rng % 4];
                Particle s;
                s.type = ParticleType::Sparkle;
                s.pos = root.Point(Vec3(RandS() * 0.1f, 0.35f, RandS() * 0.1f));
                s.vel = Vec3(RandS() * 0.15f, 0.35f + 0.2f * Rand01(), RandS() * 0.15f);
                s.color[0] = c[0], s.color[1] = c[1], s.color[2] = c[2], s.color[3] = 1.0f;
                s.size = 0.08f;
                s.life = s.maxLife = 1.6f;
                ctx.particles->Spawn(s);
            }
            if (std::fmod(m_time + static_cast<float>(p.uid % 7), 3.4f) < dt) PostSound("ui.quest.musicbox", p.pos, 0.35f, 1.0f + 0.1f * RandS());
        }
        else if (d.key == "furniture.fish_tank" && every(1.6f))
        {
            Particle b;
            b.type = ParticleType::Bubble;
            b.pos = root.Point(Vec3(0.7f + RandS() * 0.05f, 0.72f, -0.2f));
            b.vel = Vec3(0, 0.3f + 0.1f * Rand01(), 0);
            b.color[0] = 0.85f, b.color[1] = 0.95f, b.color[2] = 1.0f, b.color[3] = 0.8f;
            b.size = 0.035f + 0.02f * Rand01();
            b.life = b.maxLife = 1.4f;
            ctx.particles->Spawn(b);
        }
        else if (d.set == "Crystal" && lit && (d.flags & FF_ALWAYS_LIT) && every(1.0f))
        {
            Particle s;
            s.type = ParticleType::Glow;
            s.pos = root.Point(Vec3(RandS() * 0.3f, d.h * (0.3f + 0.7f * Rand01()), RandS() * 0.3f));
            s.vel = Vec3(RandS() * 0.05f, 0.12f, RandS() * 0.05f);
            s.color[0] = d.light.r, s.color[1] = d.light.g, s.color[2] = d.light.b, s.color[3] = 1.0f;
            s.size = 0.06f;
            s.life = s.maxLife = 1.8f;
            ctx.particles->Spawn(s);
        }
        else if (d.key == "furniture.jungle_tiki_torch" && lit && every(2.5f))
        {
            Particle e;
            e.type = ParticleType::Ember;
            e.pos = root.Point(Vec3(RandS() * 0.06f, 1.75f, RandS() * 0.06f));
            e.vel = Vec3(RandS() * 0.2f, 0.8f + Rand01() * 0.5f, RandS() * 0.2f);
            e.color[0] = 1.0f, e.color[1] = 0.55f, e.color[2] = 0.15f, e.color[3] = 1.0f;
            e.size = 0.04f;
            e.life = e.maxLife = 1.0f;
            ctx.particles->Spawn(e);
        }
        else if (d.key == "decor.cozy_windchime")
        {
            const bool indoors = InsideHome(m_house, m_builtLevel, p.x0, p.y, p.z0);
            const float w = indoors ? 0.0f : wind;
            if (Rand01() < dt * (w * w * 0.6f) && d2 < 20.0f * 20.0f) PostSound("ui.toast.chime", p.pos, 0.15f + 0.35f * w, 0.9f + 0.3f * Rand01());
        }
        if (newHour && d.key == "furniture.grandfather_clock" && d2 < 20.0f * 20.0f) PostSound("ui.toast.clock", p.pos, 0.6f, 0.8f);
    }
    // The cozy home mood.
    if (ctx.mood && m_house.valid && ctx.dimension == Dimension::Surface &&
        InsideHome(m_house, m_builtLevel, FloorToInt(pp.x), FloorToInt(pp.y + 0.1f), FloorToInt(pp.z)))
    {
        ctx.mood->indoors = true;
        if (!ctx.mood->musicOverride) ctx.mood->musicOverride = "home";
    }
}

// =============================================================================================
// House
// =============================================================================================
void HomeSystem::ValidatePieces(GameContext& ctx)
{
    std::vector<uint32_t> bad;
    for (const Piece& p : m_pieces)
    {
        if (p.dim != ctx.dimension || p.parent) continue;
        if (!ctx.world->IsBlockLoaded(p.x0, p.z0)) continue;
        Placement pl;
        pl.def = p.def;
        pl.x0 = p.x0, pl.x1 = p.x1, pl.z0 = p.z0, pl.z1 = p.z1, pl.y = p.y, pl.rot = p.rot, pl.pos = p.pos;
        std::string why;
        if (!CanPlace(ctx, pl, why, false)) bad.push_back(p.uid); // world checks only
    }
    for (uint32_t uid : bad)
    {
        if (const Piece* p = Get(uid)) ctx.Toast("Your " + p->def->name + " was moved to your bag", 0xFFC8E8FFu);
        RemovePiece(ctx, uid, true, false);
        if (Get(uid)) // bag full: drop it from the world anyway rather than leave it inside a wall
        {
            Piece* p = Get(uid);
            const size_t idx = static_cast<size_t>(p - m_pieces.data());
            m_pieces.erase(m_pieces.begin() + static_cast<std::ptrdiff_t>(idx));
        }
    }
}

void HomeSystem::PlaceStarter(GameContext& ctx)
{
    PlaceLocal(ctx, "decor.cozy_round_rug", 2, 1, 2, 0);
    PlaceLocal(ctx, "furniture.rustic_lantern", 5, 2, 3, 2);
    PlaceLocal(ctx, "decor.cozy_potted_fern", 1, 1, 2, 1);
    PlaceLocal(ctx, "decor.cozy_painting_landscape", 3, 2, 5, 2);
    PlaceLocal(ctx, "furniture.cozy_fairy_lights", 3, 3, 1, 0);
}

void HomeSystem::PlaceDemo(GameContext& ctx)
{
    // Clear the pieces and the generated furniture blocks of the house (transient edits), then furnish it.
    std::vector<uint32_t> old;
    for (const Piece& p : m_pieces)
        if (p.dim == ctx.dimension && !p.parent) old.push_back(p.uid);
    for (uint32_t uid : old) RemovePiece(ctx, uid, false, false);
    for (int ly = 1; ly <= 2; ++ly)
        for (int lz = 1; lz <= 5; ++lz)
            for (int lx = 1; lx <= 5; ++lx)
            {
                int x, y, z;
                m_house.W(lx, ly, lz, x, y, z);
                const BlockId b = ctx.world->GetBlock(x, y, z);
                if (b == BlockId::Bed || b == BlockId::Bookshelf || b == BlockId::Table || b == BlockId::Bench || b == BlockId::Barrel)
                    ctx.world->SetBlock(x, y, z, BlockId::Air, 0, false);
            }
    struct E
    {
        const char* key;
        int x, y, z, rot;
    };
    // Main room (rustic / cozy). Upgrades open the west arch (level 1, x=0 z=2..4), the back doorway (level 2,
    // (3,1..2,6)) and the loft stairs (level 3, (5,1,1)..(5,3,3)): the layout keeps those clear.
    struct LE
    {
        E e;
        int lo, hi; // built levels the entry applies to
    };
    static const LE main[] = {
        {{"furniture.rustic_bed", 1, 1, 4, 2}, 0, 3},
        {{"furniture.rustic_bookshelf", 2, 1, 5, 2}, 0, 3},
        {{"furniture.fireplace", 3, 1, 5, 2}, 0, 1},
        {{"furniture.fireplace", 4, 1, 5, 2}, 2, 3},
        {{"furniture.cozy_floor_lamp", 5, 1, 5, 2}, 0, 1},
        {{"furniture.cozy_floor_lamp", 2, 1, 4, 2}, 2, 3},
        {{"furniture.cozy_sofa", 1, 1, 2, 1}, 0, 0},
        {{"furniture.cozy_sofa", 2, 1, 2, 1}, 1, 3},
        {{"furniture.fish_tank", 5, 1, 3, 3}, 0, 3},
        {{"decor.cozy_round_rug", 2, 1, 2, 0}, 0, 3},
        {{"furniture.rustic_table", 3, 1, 3, 0}, 0, 3},
        {{"furniture.rustic_chair", 4, 1, 2, 3}, 0, 3},
        {{"furniture.grandfather_clock", 1, 1, 1, 0}, 0, 3},
        {{"decor.jungle_monstera", 5, 1, 1, 3}, 0, 2},
        {{"decor.cozy_potted_fern", 2, 1, 1, 0}, 0, 3},
        {{"decor.cozy_painting_landscape", 3, 3, 5, 2}, 0, 3},
        {{"decor.cozy_painting_cat", 1, 2, 3, 1}, 0, 0},
        {{"decor.cozy_painting_cat", 1, 2, 5, 1}, 1, 3},
        {{"decor.cozy_wall_clock", 5, 2, 2, 3}, 0, 2},
        {{"furniture.cozy_fairy_lights", 1, 3, 5, 2}, 0, 3},
        {{"furniture.cozy_fairy_lights", 2, 3, 5, 2}, 0, 3},
        {{"furniture.cozy_fairy_lights", 4, 3, 5, 2}, 0, 3},
        {{"furniture.cozy_fairy_lights", 5, 3, 5, 2}, 0, 3},
    };
    for (const LE& l : main)
        if (m_builtLevel >= l.lo && m_builtLevel <= l.hi) PlaceLocal(ctx, l.e.key, l.e.x, l.e.y, l.e.z, l.e.rot);
    const int fireX = m_builtLevel >= 2 ? 4 : 3;
    auto onTop = [&](const char* surfaceKey, int lx, int ly, int lz, const char* key, float ox, float oz, int rot) {
        for (const Piece& p : m_pieces)
        {
            if (p.def->key != surfaceKey || p.dim != ctx.dimension) continue;
            int x, y, z;
            m_house.W(lx, ly, lz, x, y, z);
            if (x < p.x0 || x > p.x1 || z < p.z0 || z > p.z1 || y != p.y) continue;
            PlaceLocal(ctx, key, 0, 0, 0, rot, p.uid, ox, oz);
            return;
        }
    };
    onTop("furniture.rustic_table", 3, 1, 3, "furniture.rustic_lantern", -0.15f, 0.1f, 0);
    onTop("furniture.rustic_table", 3, 1, 3, "furniture.music_box", 0.2f, -0.1f, 0);
    onTop("furniture.fireplace", fireX, 1, 5, "furniture.cabin_candles", 0.55f, 0.0f, 2);
    onTop("furniture.fireplace", fireX, 1, 5, "decor.cabin_snowglobe", -0.55f, 0.0f, 2);
    if (m_builtLevel >= 1)
    {
        static const E wing[] = {
            {"furniture.cherry_futon", -5, 1, 4, 1},  {"furniture.cherry_low_table", -3, 1, 3, 0}, {"furniture.cherry_cushion", -3, 1, 2, 0},
            {"furniture.cherry_cushion", -3, 1, 4, 2}, {"furniture.cherry_paper_lamp", -5, 1, 5, 2}, {"decor.cherry_screen", -2, 1, 5, 2},
            {"decor.cherry_scroll", -5, 2, 3, 1},     {"furniture.crystal_lamp", -1, 1, 1, 0},     {"decor.crystal_cluster", -5, 1, 1, 1},
            {"decor.jungle_parrot_perch", -2, 1, 1, 0}, {"decor.crystal_moon_mirror", -3, 2, 1, 0}, {"decor.cherry_bonsai", -4, 1, 1, 0},
        };
        for (const E& e : wing) PlaceLocal(ctx, e.key, e.x, e.y, e.z, e.rot);
        onTop("furniture.cherry_low_table", -3, 1, 3, "decor.cherry_bonsai", -0.2f, 0.0f, 0);
        onTop("furniture.cherry_low_table", -3, 1, 3, "decor.crystal_orb", 0.22f, 0.05f, 0);
    }
    if (m_builtLevel >= 2)
    {
        static const E back[] = {
            {"furniture.cabin_bed", 1, 1, 10, 2},       {"decor.cabin_fur_rug", 2, 1, 8, 0},        {"furniture.cabin_armchair", 3, 1, 9, 3},
            {"decor.cabin_firewood", 5, 1, 11, 2},      {"furniture.seaside_deck_chair", 2, 1, 8, 2}, {"decor.cabin_wreath", 3, 2, 11, 2},
            {"decor.seaside_life_ring", 5, 2, 9, 3},    {"decor.seaside_ship_wheel", 1, 2, 8, 1},   {"furniture.jungle_tiki_torch", 5, 1, 7, 3},
        };
        for (const E& e : back) PlaceLocal(ctx, e.key, e.x, e.y, e.z, e.rot);
        onTop("decor.cabin_firewood", 5, 1, 11, "decor.seaside_bottle", 0.0f, 0.0f, 2);
    }
    if (m_builtLevel >= 3)
    {
        static const E loft[] = {
            {"furniture.crystal_canopy_bed", 1, 5, 4, 2}, {"furniture.rustic_dresser", 2, 5, 5, 2}, {"furniture.jungle_rattan_chair", 3, 5, 4, 2},
            {"decor.jungle_drum", 4, 5, 5, 2},            {"decor.crystal_floating_book", 1, 5, 1, 1}, {"decor.jungle_mask", 1, 6, 2, 1},
            {"decor.cabin_fur_rug", 2, 5, 2, 0},          {"furniture.cozy_fairy_lights", 2, 7, 5, 2}, {"furniture.cozy_fairy_lights", 3, 7, 5, 2},
        };
        for (const E& e : loft) PlaceLocal(ctx, e.key, e.x, e.y, e.z, e.rot);
        onTop("furniture.rustic_dresser", 2, 5, 5, "furniture.seaside_lighthouse", 0.0f, 0.0f, 2);
    }
    // Outdoor set in front of the door.
    static const E outside[] = {
        {"furniture.rustic_bench", 1, 1, -5, 2},       {"furniture.jungle_tiki_torch", 0, 1, -5, 2}, {"furniture.jungle_tiki_torch", 6, 1, -5, 2},
        {"furniture.seaside_deck_chair", 4, 1, -5, 2}, {"furniture.seaside_deck_chair", 5, 1, -5, 2}, {"decor.cozy_sunflower_pot", 3, 1, -6, 2},
        {"furniture.seaside_shell_lamp", 7, 1, -4, 2}, {"decor.cozy_windchime", 2, 3, -1, 2},        {"decor.cozy_windchime", 1, 3, -1, 2},
    };
    for (const E& e : outside) PlaceLocal(ctx, e.key, e.x, e.y, e.z, e.rot);
    std::printf("[Home] demo: %d pieces placed (level %d)\n", static_cast<int>(m_pieces.size()), m_builtLevel);
}

void HomeSystem::Celebrate(GameContext& ctx)
{
    m_celebrate = false;
    for (int i = 0; i < 6; ++i)
    {
        const Vec3 p = m_house.Point(-2.0f + 2.0f * i, 5.0f + Rand01() * 2.0f, 3.5f + RandS() * 3.0f);
        Burst(ctx.particles, ParticleType::Sparkle, p, 14, 1.0f, 0.85f, 0.45f, 2.2f, 0.12f, 1.2f, 1.0f, 1.2f);
    }
    PostUiSound("ui.quest.upgrade", 0.8f);
    ctx.Toast("Your home grew: " + std::string(Upgrade(m_level).name) + "!", 0xFF9EE6FFu);
}

bool HomeSystem::CanAffordUpgrade(const GameContext& ctx) const
{
    if (m_level >= MAX_HOME_LEVEL || !ctx.stats || !ctx.inventory) return false;
    const UpgradeInfo& u = Upgrade(m_level + 1);
    if (ctx.stats->coins < u.coins) return false;
    for (const UpgradeCost& c : u.mats)
    {
        if (!c.key) continue;
        const ItemId id = Items::Find(c.key);
        if (id != ITEM_NONE && ctx.inventory->CountOf(id) < c.count) return false;
    }
    return true;
}

bool HomeSystem::BuyUpgrade(GameContext& ctx)
{
    if (!CanAffordUpgrade(ctx))
    {
        PostUiSound("ui.error", 0.7f);
        return false;
    }
    const UpgradeInfo& u = Upgrade(m_level + 1);
    ctx.stats->coins -= u.coins;
    for (const UpgradeCost& c : u.mats)
    {
        if (!c.key) continue;
        const ItemId id = Items::Find(c.key);
        if (id != ITEM_NONE) ctx.inventory->Remove(id, c.count);
    }
    ++m_level;
    m_celebrate = true;
    PostUiSound("ui.coin", 0.8f);
    ctx.Post(GameEventType::Custom, "home:upgraded", m_level);
    if (!m_house.valid || ctx.dimension != Dimension::Surface) ctx.Toast("Construction starts as soon as you're home!", 0xFFC8E8FFu);
    return true;
}

void HomeSystem::OpenUpgradeScreen(GameContext& ctx)
{
    if (!ctx.ui) return;
    ctx.ui->Open(MakeHomeUpgradeScreen(), ctx);
    PostUiSound("ui.open", 0.6f);
}

void HomeSystem::GetTalkOptions(GameContext& ctx, const NpcInfo& npc, std::vector<NpcTalkOption>& out)
{
    (void)ctx;
    if (npc.role != "mayor" && npc.role != "shop:blacksmith") return;
    NpcTalkOption o;
    o.label = m_level >= MAX_HOME_LEVEL ? "About my house..." : "Upgrade my house";
    o.priority = 4;
    o.onPick = [this](GameContext& c) { OpenUpgradeScreen(c); };
    out.push_back(std::move(o));
}

// =============================================================================================
// Use
// =============================================================================================
bool HomeSystem::OnUse(GameContext& ctx, UseAction& use)
{
    if (!ctx.player || !ctx.world) return false;
    if (m_sleepT >= 0.0f) return true;
    if (use.button == 1 && use.pressed && m_sitUid)
    {
        m_sitUid = 0;
        return true;
    }
    float t = 0.0f;
    const int hi = HoverPiece(ctx, &use, &t);
    const FurnitureDef* hd = nullptr;
    const bool holding = HoldingFurniture(ctx, &hd);

    if (use.button == 0)
    {
        if (hi < 0) return false;
        if (use.pressed)
        {
            m_pickUid = m_pieces[static_cast<size_t>(hi)].uid;
            m_pickTimer = 0.0f;
        }
        return true; // don't mine the block behind a piece
    }
    if (use.button != 1) return false;
    if (!use.pressed) return holding || hi >= 0;

    if (holding)
    {
        if (m_ghostVisible && m_ghostValid && m_ghost.def == hd)
        {
            AddPiece(ctx, m_ghost, true);
            ctx.inventory->ConsumeSelected(1);
            return true;
        }
        if (hi >= 0)
        {
            Interact(ctx, m_pieces[static_cast<size_t>(hi)]);
            return true;
        }
        if (!m_ghostWhy.empty()) ctx.Toast(m_ghostWhy, 0xFF8080FFu);
        PostUiSound("ui.error", 0.5f);
        return true;
    }
    if (hi >= 0)
    {
        Interact(ctx, m_pieces[static_cast<size_t>(hi)]);
        return true;
    }
    if (use.hasBlock && m_house.valid && ctx.dimension == Dimension::Surface)
    {
        const int bx = use.block[0], by = use.block[1], bz = use.block[2];
        const BlockId b = ctx.world->GetBlock(bx, by, bz);
        int mx, my, mz;
        m_house.W(5, 1, -1, mx, my, mz);
        if (b == BlockId::Mailbox && bx == mx && by == my && bz == mz)
        {
            OpenUpgradeScreen(ctx);
            return true;
        }
        if (b == BlockId::Bed && InsideHome(m_house, m_builtLevel, bx, by, bz))
        {
            const float tod = ctx.calendar ? ctx.calendar->timeOfDay : 0.5f;
            if (tod >= 0.75f || tod < 0.25f) StartSleep(ctx, Vec3(bx + 0.5f, static_cast<float>(by + 1), bz + 0.5f), ctx.player->Yaw());
            else ctx.Toast("Not sleepy yet... (you can sleep after 6 PM)", 0xFFC8E8FFu);
            return true;
        }
    }
    return false;
}

void HomeSystem::OnEvent(GameContext& ctx, const GameEvent& e)
{
    if (e.type != GameEventType::BlockBroken && e.type != GameEventType::BlockPlaced) return;
    const int bx = FloorToInt(e.x), by = FloorToInt(e.y), bz = FloorToInt(e.z);
    const bool broken = e.type == GameEventType::BlockBroken;
    std::vector<uint32_t> hit;
    for (const Piece& p : m_pieces)
    {
        if (p.dim != ctx.dimension || p.parent) continue;
        const Kind k = KindOf(*p.def);
        int xx, xz, zx, zz;
        RotAxes(p.rot, xx, xz, zx, zz);
        bool affected = false;
        if (broken)
        {
            if (k == Kind::Floor || k == Kind::Rug) affected = by == p.y - 1 && bx >= p.x0 && bx <= p.x1 && bz >= p.z0 && bz <= p.z1;
            else if (k == Kind::Wall) affected = bx == p.x0 - zx && by == p.y && bz == p.z0 - zz;
            else affected = bx == p.x0 && by == p.y + 1 && bz == p.z0;
        }
        else
        {
            const int top = k == Kind::Floor ? p.y + p.def->Cells() - 1 : p.y;
            affected = by >= p.y && by <= top && bx >= p.x0 && bx <= p.x1 && bz >= p.z0 && bz <= p.z1;
        }
        if (affected) hit.push_back(p.uid);
    }
    for (uint32_t uid : hit) RemovePiece(ctx, uid, true, true);
}

// =============================================================================================
// Rendering
// =============================================================================================
void HomeSystem::Build(const Piece& p, const GameContext& ctx, std::vector<RenderBox>& out, bool anim, const Mat34* rootOverride) const
{
    ModelCtx m;
    m.out = &out;
    m.root = rootOverride ? *rootOverride : Root(p);
    m.lit = p.lit;
    m.on = p.on;
    m.t = m_time + static_cast<float>(p.uid % 17) * 0.37f;
    m.wind = ctx.particles ? ctx.particles->Environment().windStrength : 0.3f;
    if (p.def->mount == Mount::Ceiling && m_house.valid && InsideHome(m_house, m_builtLevel, p.x0, p.y, p.z0)) m.wind = 0.03f;
    m.hour = ctx.calendar ? ctx.calendar->HourF() : 12.0f;
    m.kick = p.kick;
    m.spin = p.spin;
    m.season = ctx.calendar ? static_cast<int>(ctx.calendar->season) : 0;
    m.seed = p.uid * 2654435761u;
    if (!anim)
    {
        if (p.def->build) p.def->build(m);
    }
    else if (p.def->anim)
        p.def->anim(m);
}

void HomeSystem::CollectRender(const GameContext& ctx, RenderList& out)
{
    if (!ctx.player) return;
    const Vec3 eye = ctx.player->EyePosition(), fwd = ctx.player->LookDir();
    const float aspect = static_cast<float>(std::max(1, ctx.screenW)) / static_cast<float>(std::max(1, ctx.screenH));
    const float halfV = ctx.player->FovY() * 0.5f, halfH = std::atan(std::tan(halfV) * aspect);
    const float half = std::max(halfV, halfH) + 0.08f;
    const int season = ctx.calendar ? static_cast<int>(ctx.calendar->season) : 0;

    struct LightCand
    {
        float d2;
        PointLight l;
    };
    LightCand lights[32];
    int nLights = 0;
    for (Piece& p : m_pieces)
    {
        if (p.dim != ctx.dimension) continue;
        const FurnitureDef& d = *p.def;
        const Vec3 c = p.pos + Vec3(0, d.h * 0.5f, 0);
        const Vec3 v = c - eye;
        const float dist = Length(v);
        if ((d.flags & FF_LIGHT) && p.glow > 0.02f && dist < LIGHT_DIST)
        {
            LightCand lc;
            lc.d2 = dist * dist;
            const Vec3 lp = Root(p).Point(Vec3(0, d.light.y, d.light.z));
            lc.l.pos[0] = lp.x, lc.l.pos[1] = lp.y, lc.l.pos[2] = lp.z;
            lc.l.radius = d.light.radius;
            const float k = p.glow * LIGHT_GAIN;
            lc.l.color[0] = d.light.r * k, lc.l.color[1] = d.light.g * k, lc.l.color[2] = d.light.b * k;
            lc.l.flicker = d.light.flicker;
            if (nLights < 32) lights[nLights++] = lc;
            else
            {
                int worst = 0;
                for (int i = 1; i < nLights; ++i)
                    if (lights[i].d2 > lights[worst].d2) worst = i;
                if (lc.d2 < lights[worst].d2) lights[worst] = lc;
            }
        }
        const bool small = (d.flags & (FF_SMALL | FF_RUG)) || d.mount != Mount::Floor || p.parent;
        if (dist > (small ? SMALL_DIST : DRAW_DIST)) continue;
        const float r = 0.5f * static_cast<float>(std::max(std::max(p.x1 - p.x0 + 1, p.z1 - p.z0 + 1), 1)) + d.h * 0.5f + 0.3f;
        if (dist > r)
        {
            const float ang = std::acos(std::clamp(Dot(v, fwd) / dist, -1.0f, 1.0f));
            if (ang - std::asin(std::min(1.0f, r / dist)) > half) continue;
        }
        const size_t first = out.boxes.size();
        if (p.bounce > 0.0f)
        {
            const float b = p.bounce, s = std::sin((1.0f - b) * PI * 3.0f) * b * 0.16f;
            const Mat34 root = Root(p) * Mat34::Scale(Vec3(1.0f + s * 0.7f, 1.0f - s, 1.0f + s * 0.7f));
            Build(p, ctx, out.boxes, false, &root);
            Build(p, ctx, out.boxes, true, &root);
        }
        else
        {
            if (!p.cacheValid || p.cacheLit != p.lit || p.cacheSeason != season)
            {
                p.cache.clear();
                Build(p, ctx, p.cache, false, nullptr);
                p.cacheValid = true;
                p.cacheLit = p.lit;
                p.cacheSeason = season;
            }
            out.boxes.insert(out.boxes.end(), p.cache.begin(), p.cache.end());
            if (d.anim && dist < ANIM_DIST) Build(p, ctx, out.boxes, true, nullptr);
        }
        if (p.uid == m_hoverUid)
            for (size_t i = first; i < out.boxes.size(); ++i) out.boxes[i].flags |= BOX_OUTLINE;
    }
    // Only the nearest lamps emit (budget).
    std::sort(lights, lights + nLights, [](const LightCand& a, const LightCand& b) { return a.d2 < b.d2; });
    for (int i = 0; i < std::min(nLights, MAX_LIGHTS); ++i) out.lights.push_back(lights[i].l);

    // Soft ceiling fill per room after dusk: furniture boxes don't receive the baked block light that warms
    // the walls and floor, so without it they read as dark holes in a lamplit room.
    if (m_house.valid && ctx.dimension == Dimension::Surface && IsDark(ctx))
    {
        struct Room
        {
            int level;
            float x, y, z;
        };
        static const Room rooms[] = {{0, 3.5f, 2.5f, 3.5f}, {1, -2.0f, 2.5f, 3.5f}, {2, 3.5f, 2.5f, 9.0f}, {3, 3.5f, 6.5f, 3.5f}};
        for (const Room& r : rooms)
        {
            if (r.level > m_builtLevel) continue;
            const Vec3 c = m_house.Point(r.x, r.y, r.z);
            if (Dot(c - eye, c - eye) > 16.0f * 16.0f) continue;
            PointLight l;
            l.pos[0] = c.x, l.pos[1] = c.y, l.pos[2] = c.z;
            l.radius = 9.0f;
            l.color[0] = 2.6f, l.color[1] = 1.95f, l.color[2] = 1.3f;
            out.lights.push_back(l);
        }
    }

    // Ghost preview.
    if (m_ghostVisible && m_ghost.def)
    {
        Piece g;
        g.def = m_ghost.def;
        g.rot = m_ghost.rot;
        g.pos = m_ghost.pos;
        g.x0 = m_ghost.x0, g.x1 = m_ghost.x1, g.z0 = m_ghost.z0, g.z1 = m_ghost.z1, g.y = m_ghost.y;
        g.lit = (g.def->flags & FF_ALWAYS_LIT) || IsDark(ctx);
        g.on = true;
        g.uid = 7;
        std::vector<RenderBox> tmp;
        Build(g, ctx, tmp, false, nullptr);
        Build(g, ctx, tmp, true, nullptr);
        const uint32_t tint = m_ghostValid ? RGBA8(150, 255, 180) : RGBA8(255, 110, 100);
        const float mixT = m_ghostValid ? 0.32f : 0.55f;
        const uint32_t alpha = static_cast<uint32_t>(140.0f + 30.0f * std::sin(m_ghostPulse * 5.0f));
        for (RenderBox b : tmp)
        {
            b.color = MixColor(b.color, tint, mixT, std::min(alpha, b.color >> 24));
            b.flags = static_cast<uint8_t>((b.flags & ~(BOX_WAVING | BOX_OUTLINE)) | BOX_NO_SHADOW);
            out.boxes.push_back(b);
        }
        if (m_ghost.def->mount == Mount::Floor && !m_ghost.parent)
        {
            // footprint frame on the floor
            const float x0 = static_cast<float>(m_ghost.x0), x1 = static_cast<float>(m_ghost.x1 + 1), z0 = static_cast<float>(m_ghost.z0),
                        z1 = static_cast<float>(m_ghost.z1 + 1), y = m_ghost.pos.y + 0.015f, t = 0.05f;
            const uint32_t fc = (tint & 0x00FFFFFFu) | (210u << 24);
            const uint8_t fl = BOX_UNLIT | BOX_NO_SHADOW | BOX_EMISSIVE;
            auto edge = [&](const Vec3& c, const Vec3& s) {
                RenderBox& r = PushBox(out.boxes, Mat34(), c, s, fc, fl);
                r.emissive = 90;
                r.pixelDensity = 0.0f;
            };
            edge(Vec3((x0 + x1) * 0.5f, y, z0 + t * 0.5f), Vec3(x1 - x0, 0.02f, t));
            edge(Vec3((x0 + x1) * 0.5f, y, z1 - t * 0.5f), Vec3(x1 - x0, 0.02f, t));
            edge(Vec3(x0 + t * 0.5f, y, (z0 + z1) * 0.5f), Vec3(t, 0.02f, z1 - z0 - 2 * t));
            edge(Vec3(x1 - t * 0.5f, y, (z0 + z1) * 0.5f), Vec3(t, 0.02f, z1 - z0 - 2 * t));
        }
    }
}

void HomeSystem::DrawHud(const GameContext& ctx, UiDrawList& ui)
{
    UiPainter p;
    p.Begin(&ui, ctx.screenW, ctx.screenH);
    const float cx = p.Width() * 0.5f, cy = p.Height() * 0.5f;
    if (m_sleepT >= 0.0f)
    {
        float a = m_sleepT < SLEEP_DARK ? SmoothStep(0.0f, SLEEP_DARK, m_sleepT)
                                        : m_sleepT < SLEEP_HOLD ? 1.0f : 1.0f - SmoothStep(SLEEP_HOLD, SLEEP_END, m_sleepT);
        p.Rect(p.FullRect(), UiColor::Rgb(0x120C22, static_cast<uint32_t>(a * 255.0f)));
        if (a > 0.5f)
        {
            const float k = (a - 0.5f) * 2.0f;
            for (int i = 0; i < 3; ++i)
            {
                const float ph = m_sleepT * 1.5f + i * 0.7f;
                p.Text(cx - 20.0f + i * 18.0f, cy - 8.0f - i * 10.0f - 4.0f * std::sin(ph), "Z", 1.0f + i * 0.5f,
                       UiColor::Alpha(UiTheme::lavender, k), 1);
            }
        }
        return;
    }
    if (ctx.ui && ctx.ui->IsOpen()) return;

    std::string title, hint;
    uint32_t hintColor = UiColor::Rgb(0xE8D5B0);
    if (m_sitUid)
    {
        title = "Resting";
        hint = "Move or jump to get up";
    }
    else if (m_ghostVisible && m_ghost.def)
    {
        title = m_ghost.def->name;
        if (m_ghostValid) hint = "RMB: Place  |  R / Wheel: Rotate";
        else
        {
            hint = m_ghostWhy;
            hintColor = UiTheme::coral;
        }
    }
    else if (const FurnitureDef* hd = nullptr; HoldingFurniture(ctx, &hd) && !m_ghostWhy.empty())
    {
        title = hd->name;
        hint = m_ghostWhy;
        hintColor = UiTheme::coral;
    }
    else if (m_hoverUid)
    {
        for (const Piece& q : m_pieces)
            if (q.uid == m_hoverUid)
            {
                title = q.def->name;
                const char* a = ActionLabel(*q.def, q.on);
                hint = std::string(a ? a : "") + (a ? "  |  " : "") + "Hold LMB: Pick up";
                break;
            }
    }
    else if (m_house.valid && ctx.player && ctx.player->HasTarget() && ctx.dimension == Dimension::Surface)
    {
        int mx, my, mz;
        m_house.W(5, 1, -1, mx, my, mz);
        const Player& pl = *ctx.player;
        if (pl.TargetX() == mx && pl.TargetY() == my && pl.TargetZ() == mz && ctx.world->GetBlock(mx, my, mz) == BlockId::Mailbox)
        {
            title = "Mailbox";
            hint = m_level >= MAX_HOME_LEVEL ? "RMB: Home" : "RMB: Home upgrades";
        }
    }
    if (title.empty()) return;
    const float w = std::max(p.TextW(title), p.TextW(hint, 0.75f)) + 18.0f;
    const UiRect r{std::floor(cx - w * 0.5f), std::floor(cy + 20.0f), std::floor(w), hint.empty() ? 16.0f : 27.0f};
    p.Plate(r, 5.0f);
    p.Text(cx, r.y + 4.0f, title, 1.0f, UiTheme::textLight, 1, UiTheme::textShadow);
    if (!hint.empty()) p.Text(cx, r.y + 16.0f, hint, 0.75f, hintColor, 1);
    if (m_pickUid && m_pickTimer > 0.05f)
        p.Bar({std::floor(cx - 24.0f), r.Bottom() + 4.0f, 48.0f, 6.0f}, m_pickTimer / PICKUP_TIME, UiTheme::butter, UiTheme::gold);
}

// =============================================================================================
// Save / load
// =============================================================================================
void HomeSystem::Save(SaveWriter& w) const
{
    w.U32(SAVE_FORMAT);
    w.I32(m_level);
    w.I32(m_builtLevel);
    w.Bool(m_starterPending);
    w.U32(m_nextUid);
    w.Bool(m_house.valid);
    if (m_house.valid)
    {
        for (int v : {m_house.ox, m_house.oy, m_house.oz, m_house.ax, m_house.az, m_house.bx, m_house.bz}) w.I32(v);
        for (BlockId b : {m_house.wall, m_house.corner, m_house.beam, m_house.floor, m_house.foundation, m_house.roof, m_house.eave})
            w.U8(static_cast<uint8_t>(b));
    }
    w.I32(static_cast<int32_t>(m_pieces.size()));
    for (const Piece& p : m_pieces)
    {
        w.Str(p.def->key);
        w.U8(static_cast<uint8_t>(p.dim));
        for (int v : {p.x0, p.z0, p.x1, p.z1, p.y}) w.I32(v);
        w.U8(p.rot);
        w.F32(p.pos.x), w.F32(p.pos.y), w.F32(p.pos.z);
        w.Bool(p.on);
        w.U32(p.uid);
        w.U32(p.parent);
    }
}

void HomeSystem::Load(SaveReader& r, GameContext& ctx)
{
    (void)ctx;
    m_pieces.clear();
    m_sitUid = m_pickUid = 0;
    m_sleepT = -1.0f;
    const uint32_t fmt = r.U32();
    if (fmt != SAVE_FORMAT) return;
    m_level = std::clamp(r.I32(), 0, MAX_HOME_LEVEL);
    m_builtLevel = std::clamp(r.I32(), 0, MAX_HOME_LEVEL);
    m_starterPending = r.Bool();
    m_nextUid = std::max(1u, r.U32());
    m_house = HouseFrame();
    if (r.Bool())
    {
        int* v[7] = {&m_house.ox, &m_house.oy, &m_house.oz, &m_house.ax, &m_house.az, &m_house.bx, &m_house.bz};
        for (int* x : v) *x = r.I32();
        BlockId* b[7] = {&m_house.wall, &m_house.corner, &m_house.beam, &m_house.floor, &m_house.foundation, &m_house.roof, &m_house.eave};
        for (BlockId* x : b) *x = static_cast<BlockId>(r.U8());
        m_house.valid = r.Ok();
    }
    const int n = r.I32();
    for (int i = 0; i < n && r.Ok(); ++i)
    {
        Piece p;
        const std::string key = r.Str();
        p.dim = static_cast<Dimension>(r.U8());
        int* v[5] = {&p.x0, &p.z0, &p.x1, &p.z1, &p.y};
        for (int* x : v) *x = r.I32();
        p.rot = static_cast<uint8_t>(r.U8() & 3);
        p.pos.x = r.F32(), p.pos.y = r.F32(), p.pos.z = r.F32();
        p.on = r.Bool();
        p.uid = r.U32();
        p.parent = r.U32();
        p.def = FindKey(key);
        if (!p.def || !r.Ok()) continue;
        m_nextUid = std::max(m_nextUid, p.uid + 1);
        m_pieces.push_back(std::move(p));
    }
}
