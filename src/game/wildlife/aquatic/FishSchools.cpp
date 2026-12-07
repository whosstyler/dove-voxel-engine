#include "game/wildlife/aquatic/FishSchools.h"

#include "core/Log.h"
#include "game/Rig.h"

namespace aqua
{
namespace
{
enum FishSp
{
    F_MINNOW,
    F_TROUT,
    F_GOLDFISH,
    F_SARDINE,
    F_CLOWN,
    F_TANG,
    F_TETRA,
    F_BASS,
    F_CAVE,
    F_CRYSTAL,
    F_LUMI,
    F_COUNT
};

struct FishKind
{
    const char* key;
    float len, h, w;                    // body size in blocks (length along +Z)
    uint32_t back, belly, fin, accent;  // sRGB colours
    float speed;                        // cruise speed (blocks/s)
    int minN, maxN;                     // school size
    uint8_t glow;                       // emissive strength (0 = lit normally)
    uint8_t marking;                    // 0 none, 1 lateral stripe, 2 vertical bands, 3 red belly stripe, 4 accent tail
    float lightRadius;                  // >0: the school carries a soft point light
    float lightColor[3];
};

const FishKind KINDS[F_COUNT] = {
    {"fish.minnow", 0.30f, 0.09f, 0.07f, RGBA8(96, 120, 112), RGBA8(225, 232, 226), RGBA8(180, 196, 190),
     RGBA8(214, 232, 240), 1.5f, 10, 18, 0, 1, 0.0f, {0, 0, 0}},
    {"fish.trout", 0.55f, 0.15f, 0.10f, RGBA8(98, 122, 72), RGBA8(228, 208, 172), RGBA8(168, 118, 84),
     RGBA8(232, 126, 120), 1.2f, 5, 9, 0, 1, 0.0f, {0, 0, 0}},
    {"fish.goldfish", 0.38f, 0.20f, 0.14f, RGBA8(242, 140, 40), RGBA8(255, 206, 120), RGBA8(250, 100, 40),
     RGBA8(255, 255, 255), 0.9f, 4, 8, 0, 0, 0.0f, {0, 0, 0}},
    {"fish.sardine", 0.34f, 0.10f, 0.07f, RGBA8(84, 128, 190), RGBA8(232, 240, 248), RGBA8(140, 170, 210),
     RGBA8(150, 190, 230), 2.1f, 14, 20, 0, 1, 0.0f, {0, 0, 0}},
    {"fish.clownfish", 0.24f, 0.12f, 0.09f, RGBA8(246, 124, 28), RGBA8(252, 150, 60), RGBA8(245, 120, 30),
     RGBA8(250, 248, 240), 1.0f, 5, 8, 0, 2, 0.0f, {0, 0, 0}},
    {"fish.tang", 0.34f, 0.22f, 0.08f, RGBA8(36, 104, 224), RGBA8(60, 130, 235), RGBA8(250, 214, 40),
     RGBA8(250, 214, 40), 1.2f, 4, 7, 0, 4, 0.0f, {0, 0, 0}},
    {"fish.tetra", 0.20f, 0.07f, 0.05f, RGBA8(40, 92, 190), RGBA8(170, 200, 240), RGBA8(200, 60, 60),
     RGBA8(230, 48, 60), 1.5f, 10, 18, 70, 3, 0.0f, {0, 0, 0}},
    {"fish.bass", 0.60f, 0.20f, 0.12f, RGBA8(74, 82, 52), RGBA8(176, 166, 104), RGBA8(110, 96, 58),
     RGBA8(50, 56, 38), 1.0f, 3, 6, 0, 1, 0.0f, {0, 0, 0}},
    {"fish.cave", 0.30f, 0.10f, 0.08f, RGBA8(190, 226, 230), RGBA8(235, 250, 250), RGBA8(170, 240, 255),
     RGBA8(200, 255, 255), 0.9f, 5, 9, 120, 0, 5.5f, {0.12f, 0.45f, 0.55f}},
    {"fish.crystal", 0.40f, 0.16f, 0.10f, RGBA8(170, 120, 255), RGBA8(230, 190, 255), RGBA8(255, 170, 255),
     RGBA8(255, 230, 255), 1.1f, 5, 8, 170, 1, 7.0f, {0.40f, 0.20f, 0.85f}},
    {"fish.lumifish", 0.36f, 0.14f, 0.09f, RGBA8(96, 255, 150), RGBA8(200, 255, 120), RGBA8(255, 220, 90),
     RGBA8(255, 240, 140), 1.1f, 6, 10, 150, 1, 6.0f, {0.18f, 0.85f, 0.35f}},
};

// Species for the water at a point (weights are rolled in order).
int PickKind(Region r, Dimension d, Rng& rng)
{
    float x = rng.F();
    if (d == Dimension::Magma) return -1;
    if (d == Dimension::Crystal) return x < 0.8f ? F_CRYSTAL : F_CAVE;
    if (d == Dimension::LostJungle) return x < 0.7f ? F_LUMI : F_TETRA;
    if (d == Dimension::Dream) return F_CRYSTAL;
    switch (r)
    {
    case Region::Ocean: return x < 0.5f ? F_SARDINE : (x < 0.8f ? F_TANG : F_CLOWN);
    case Region::Beach: return x < 0.45f ? F_CLOWN : (x < 0.75f ? F_TANG : F_SARDINE);
    case Region::Jungle:
    case Region::BambooJungle: return x < 0.75f ? F_TETRA : F_MINNOW;
    case Region::Swamp: return x < 0.6f ? F_BASS : F_MINNOW;
    case Region::Caves: return F_CAVE;
    case Region::CrystalCaverns: return x < 0.8f ? F_CRYSTAL : F_CAVE;
    case Region::LostJungle:
    case Region::AncientCity: return x < 0.7f ? F_LUMI : F_TETRA;
    case Region::Desert:
    case Region::Savanna: return x < 0.6f ? F_MINNOW : F_GOLDFISH;
    case Region::Lake: return x < 0.35f ? F_TROUT : (x < 0.7f ? F_MINNOW : (x < 0.85f ? F_GOLDFISH : F_BASS));
    case Region::River: return x < 0.5f ? F_TROUT : F_MINNOW;
    case Region::CherryGrove: return x < 0.35f ? F_GOLDFISH : (x < 0.8f ? F_MINNOW : F_TROUT);
    case Region::MagmaDepths: return -1;
    default: return x < 0.5f ? F_MINNOW : (x < 0.85f ? F_TROUT : F_GOLDFISH);
    }
}

uint32_t Mix(uint32_t a, uint32_t b, float t)
{
    auto ch = [&](int sh) {
        float va = static_cast<float>((a >> sh) & 255u), vb = static_cast<float>((b >> sh) & 255u);
        return static_cast<uint32_t>(va + (vb - va) * t) << sh;
    };
    return ch(0) | ch(8) | ch(16) | 0xFF000000u;
}

// Draw LOD by distance: full model (few blocks), body + tail, a single box.
constexpr float LOD_NEAR2 = 14.0f * 14.0f;
constexpr float LOD_MID2 = 38.0f * 38.0f;
constexpr float DRAW_MAX2 = 85.0f * 85.0f;

void DrawFish(const FishKind& k, const Fish& f, const Vec3& p, float distSq, RenderList& out)
{
    const float L = k.len * f.scale, H = k.h * f.scale, W = k.w * f.scale;
    const float tint = 0.88f + 0.24f * (static_cast<float>(f.tint) / 255.0f);
    const uint8_t flags = static_cast<uint8_t>(BOX_NO_SHADOW | (k.glow ? BOX_EMISSIVE : 0));
    const float pd = 22.0f;
    auto add = [&](const Mat34& m, const Vec3& c, const Vec3& sz, uint32_t col) {
        RenderBox& b = PushBox(out.boxes, m, c, sz, col, flags);
        b.emissive = k.glow;
        b.pixelDensity = pd;
    };
    const uint32_t back = ShadeColor(k.back, tint), belly = ShadeColor(k.belly, tint);
    Mat34 root = Mat34::Translate(p) * Mat34::RotateY(f.yaw) * Mat34::RotateX(f.pitch);
    const float wag = std::sin(f.phase) * 0.45f;

    if (distSq > LOD_MID2)
    {
        add(root, Vec3(0, 0, 0), Vec3(W, H, L), Mix(back, belly, 0.4f));
        return;
    }
    if (distSq > LOD_NEAR2)
    {
        add(root, Vec3(0, 0, L * 0.1f), Vec3(W, H, L * 0.72f), Mix(back, belly, 0.4f));
        Mat34 tail = root * Mat34::Translate(Vec3(0, 0, -L * 0.25f)) * Mat34::RotateY(wag);
        add(tail, Vec3(0, 0, -L * 0.12f), Vec3(W * 0.2f, H * 1.0f, L * 0.3f), k.fin);
        return;
    }
    // ---- full model ----
    root = root * Mat34::RotateY(std::sin(f.phase - 0.6f) * 0.07f);
    add(root, Vec3(0, H * 0.2f, L * 0.12f), Vec3(W, H * 0.6f, L * 0.56f), back);
    add(root, Vec3(0, -H * 0.29f, L * 0.12f), Vec3(W * 0.92f, H * 0.42f, L * 0.56f), belly);
    Mat34 tailRoot = root * Mat34::Translate(Vec3(0, 0, -L * 0.17f)) * Mat34::RotateY(wag);
    add(tailRoot, Vec3(0, 0, -L * 0.14f), Vec3(W * 0.7f, H * 0.55f, L * 0.28f), Mix(back, belly, 0.3f));
    Mat34 tailFin = tailRoot * Mat34::Translate(Vec3(0, 0, -L * 0.28f)) * Mat34::RotateY(wag * 0.8f);
    add(tailFin, Vec3(0, 0, -L * 0.1f), Vec3(W * 0.15f, H * 1.0f, L * 0.22f), k.marking == 4 ? k.accent : k.fin);
    add(root, Vec3(0, H * 0.62f, L * 0.05f), Vec3(W * 0.12f, H * 0.4f, L * 0.26f), k.fin);
    const float flap = std::sin(f.phase * 0.5f) * 0.4f;
    for (int side = -1; side <= 1; side += 2)
    {
        Mat34 pec = root * Mat34::Translate(Vec3(side * W * 0.5f, -H * 0.12f, L * 0.2f)) *
                    Mat34::RotateY(side * (0.35f + flap * 0.6f)) * Mat34::RotateZ(side * -0.25f);
        add(pec, Vec3(side * W * 0.12f, 0, -L * 0.04f), Vec3(W * 0.34f, H * 0.06f, L * 0.13f), k.fin);
        add(root, Vec3(side * W * 0.5f, H * 0.16f, L * 0.34f), Vec3(W * 0.1f, H * 0.2f, L * 0.07f), RGBA8(18, 18, 24));
    }
    switch (k.marking)
    {
    case 1: add(root, Vec3(0, H * 0.02f, L * 0.1f), Vec3(W * 1.04f, H * 0.16f, L * 0.52f), k.accent); break;
    case 2:
        add(root, Vec3(0, 0, L * 0.22f), Vec3(W * 1.06f, H * 1.02f, L * 0.07f), k.accent);
        add(root, Vec3(0, 0, -L * 0.04f), Vec3(W * 1.06f, H * 1.02f, L * 0.06f), k.accent);
        break;
    case 3: add(root, Vec3(0, -H * 0.2f, -L * 0.06f), Vec3(W * 1.04f, H * 0.22f, L * 0.3f), k.accent); break;
    default: break;
    }
}
} // namespace

void FishSchools::Clear()
{
    m_schools.clear();
    m_totalFish = 0;
}

bool FishSchools::TrySpawn(GameContext& ctx, Rng& rng, bool force)
{
    if (m_totalFish >= (force ? 150 : 110) || m_schools.size() >= (force ? 16u : 12u)) return false;
    const World& w = *ctx.world;
    const bool under = IsUndergroundCtx(ctx);
    for (int attempt = 0; attempt < 6; ++attempt)
    {
        WaterSpot sp;
        if (!SampleWater(ctx, rng, force ? 7.0f : 14.0f, force ? 30.0f : 42.0f, under, sp)) continue;
        if (sp.col.depth < 2) continue;
        int kind = PickKind(sp.region, ctx.dimension, rng);
        if (kind < 0) continue;
        const FishKind& k = KINDS[kind];
        float lo = sp.col.FloorY() + 0.6f, hi = sp.col.surfaceY - 0.7f;
        float cy = hi > lo ? rng.Range(lo, hi) : (lo + hi) * 0.5f;
        if (under) cy = Clamp(static_cast<float>(sp.y) + 0.5f, lo, std::max(lo, hi));
        Vec3 c(static_cast<float>(sp.x) + 0.5f, cy, static_cast<float>(sp.z) + 0.5f);
        bool crowded = false;
        for (const School& s : m_schools)
            if (Length(s.centroid - c) < (force ? 7.0f : 12.0f)) crowded = true;
        if (crowded) continue;
        if (OpenRing(w, sp.x, FloorToInt(cy), sp.z, 3) < (force ? 3 : 5)) continue;

        School s;
        s.kind = kind;
        s.home = s.centroid = s.goal = c;
        s.surfaceY = sp.col.surfaceY;
        s.floorY = sp.col.FloorY();
        s.goalTimer = rng.Range(1.0f, 4.0f);
        s.period = 1;
        s.skip = static_cast<int>(m_schools.size()) % 3;
        s.lastT = ctx.time;
        int n = rng.Int(k.minN, k.maxN);
        float heading = rng.Range(0.0f, 2.0f * PI);
        for (int i = 0; i < n; ++i)
        {
            Fish f;
            f.pos = c;
            for (int tries = 0; tries < 4; ++tries)
            {
                Vec3 p = c + Vec3(rng.Range(-2.5f, 2.5f), rng.Range(-0.8f, 0.8f), rng.Range(-2.5f, 2.5f));
                p.y = Clamp(p.y, lo, std::max(lo, hi));
                if (OpenWater(w, p))
                {
                    f.pos = p;
                    break;
                }
            }
            f.vel = Vec3(std::sin(heading), 0.0f, std::cos(heading)) * (k.speed * rng.Range(0.7f, 1.0f));
            f.yaw = heading;
            f.phase = rng.Range(0.0f, 6.28f);
            f.scale = rng.Range(0.85f, 1.2f);
            f.tint = static_cast<uint8_t>(rng.Int(0, 255));
            s.fish.push_back(f);
        }
        if (force) LogInfo("Aquatic: spawned school of %d %s at %.0f %.0f %.0f", n, k.key, c.x, c.y, c.z);
        m_totalFish += n;
        m_schools.push_back(std::move(s));
        return true;
    }
    return false;
}

void FishSchools::PickGoal(School& s, const World& w)
{
    Vec3 c = s.centroid;
    WaterColumn col = ProbeColumn(w, FloorToInt(c.x), FloorToInt(c.y), FloorToInt(c.z));
    if (col.ok)
    {
        s.home = c;
        s.surfaceY = col.surfaceY;
        s.floorY = col.FloorY();
    }
    s.goal = s.home;
    float lo = s.floorY + 0.6f, hi = s.surfaceY - 0.7f;
    for (int tries = 0; tries < 6; ++tries)
    {
        float ang = m_rng.Range(0.0f, 2.0f * PI), r = m_rng.Range(3.0f, 13.0f);
        float gy = hi > lo ? m_rng.Range(lo, hi) : (lo + hi) * 0.5f;
        Vec3 g(s.home.x + std::sin(ang) * r, gy, s.home.z + std::cos(ang) * r);
        Vec3 mid = Lerp(s.home, g, 0.5f);
        if (OpenWater(w, g) && OpenWater(w, mid))
        {
            s.goal = g;
            break;
        }
    }
    s.goalTimer = m_rng.Range(4.0f, 9.0f);
}

void FishSchools::Step(School& s, const World& w, float dt)
{
    const FishKind& k = KINDS[s.kind];
    const int n = static_cast<int>(s.fish.size());
    if (n == 0) return;
    dt = std::min(dt, 0.25f);

    Vec3 c, v;
    for (const Fish& f : s.fish)
    {
        c += f.pos;
        v += f.vel;
    }
    c = c / static_cast<float>(n);
    v = v / static_cast<float>(n);
    s.centroid = c;
    s.goalTimer -= dt;
    if (s.goalTimer <= 0.0f) PickGoal(s, w);

    const bool scared = s.scareTime > 0.0f;
    s.scareTime = std::max(0.0f, s.scareTime - dt);
    const float maxSp = k.speed * (scared ? 2.4f : 1.0f), minSp = k.speed * 0.5f;
    const float sepR2 = (k.len * 2.4f) * (k.len * 2.4f);
    const float t = s.lastT;
    float rad = 0.0f;
    int blocked = 0;
    for (int i = 0; i < n; ++i)
    {
        Fish& f = s.fish[i];
        Vec3 sep;
        for (int j = 0; j < n; ++j)
        {
            if (j == i) continue;
            Vec3 d = f.pos - s.fish[j].pos;
            float d2 = Dot(d, d);
            if (d2 < sepR2 && d2 > 1e-5f) sep += d / d2;
        }
        Vec3 toGoal = s.goal - f.pos;
        float gl = Length(toGoal);
        if (gl > 1e-3f) toGoal = toGoal / gl;
        Vec3 acc = (c - f.pos) * 0.9f + (v - f.vel) * 1.6f + sep * 2.5f + toGoal * 2.0f;
        acc += Vec3(std::sin(t * 0.7f + f.phase * 3.1f), std::sin(t * 0.5f + f.phase * 1.7f) * 0.4f,
                    std::cos(t * 0.6f + f.phase * 2.3f)) * 0.6f;
        if (scared)
        {
            Vec3 away = f.pos - s.scareFrom;
            float ad = Length(away);
            if (ad < 14.0f)
            {
                away = away / std::max(ad, 0.3f);
                acc += away * (18.0f * (1.0f - ad / 14.0f) + 3.0f);
                acc.y += std::sin(f.phase * 5.0f) * 4.0f;
            }
        }
        f.vel += acc * dt;
        float sp = Length(f.vel);
        if (sp > maxSp) f.vel = f.vel * (maxSp / sp);
        else if (sp < minSp)
        {
            if (sp > 1e-3f) f.vel = f.vel * (minSp / sp);
            else f.vel = Vec3(std::sin(f.phase), 0.0f, std::cos(f.phase)) * minSp;
        }
        float hs = HorizLen(f.vel);
        f.vel.y = Clamp(f.vel.y, -0.3f * hs - 0.25f, 0.3f * hs + 0.25f);
        sp = Length(f.vel);

        // Stay inside open water: look ahead along the heading, then check above / below.
        if (!OpenWater(w, f.pos))
        {
            // The water vanished (block placed / drained): return to the school's home.
            f.pos = s.home;
            f.vel = Vec3(0, 0, 0);
            ++blocked;
            continue;
        }
        Vec3 dirN = f.vel / std::max(sp, 1e-3f);
        Vec3 ahead = f.pos + f.vel * dt + dirN * (k.len * 0.8f * f.scale + 0.15f);
        if (!OpenWater(w, ahead))
        {
            Vec3 toHome = s.home - f.pos;
            toHome.y *= 0.5f;
            f.vel = Normalize(toHome) * std::max(sp, minSp);
            ++blocked;
        }
        else
        {
            f.pos += f.vel * dt;
            if (!OpenWater(w, f.pos + Vec3(0, 0.35f, 0)))
            {
                f.vel.y = -std::fabs(f.vel.y) - 0.2f;
                f.pos.y -= 0.03f;
            }
            else if (!OpenWater(w, f.pos - Vec3(0, 0.25f, 0)))
            {
                f.vel.y = std::fabs(f.vel.y) + 0.2f;
                f.pos.y += 0.03f;
            }
        }

        float hs2 = HorizLen(f.vel);
        if (hs2 > 0.05f) f.yaw = TurnToward(f.yaw, std::atan2(f.vel.x, f.vel.z), 7.0f * dt);
        float tp = -std::atan2(f.vel.y, std::max(hs2, 0.05f));
        f.pitch += (tp - f.pitch) * std::min(1.0f, 8.0f * dt);
        f.phase += dt * (5.0f + Length(f.vel) * 4.0f);
        rad = std::max(rad, Length(f.pos - c));
    }
    s.radius = std::max(1.5f, rad);
    if (blocked > n / 3) s.goal = s.home;
}

void FishSchools::Scatter(const Vec3& from, float radius, float seconds)
{
    for (School& s : m_schools)
        if (Length(s.centroid - from) < radius + s.radius)
        {
            s.scareFrom = from;
            s.scareTime = std::max(s.scareTime, seconds);
        }
}

void FishSchools::Update(GameContext& ctx, float dt)
{
    if (m_schools.empty()) return;
    const World& w = *ctx.world;
    const Vec3 pp = ctx.player->Position();
    const bool swimming = ctx.player->IsInWater();
    for (size_t i = 0; i < m_schools.size();)
    {
        School& s = m_schools[i];
        float dist = Length(s.centroid - pp);
        if (dist > 78.0f || s.fish.empty())
        {
            m_totalFish -= static_cast<int>(s.fish.size());
            if (i + 1 < m_schools.size()) s = std::move(m_schools.back());
            m_schools.pop_back();
            continue;
        }
        // A swimmer (or one splashing about) near the school scatters it.
        if (swimming && dist < s.radius + 8.0f)
        {
            s.scareFrom = pp + Vec3(0, 0.8f, 0);
            s.scareTime = std::max(s.scareTime, 1.2f);
        }
        s.period = dist < 30.0f ? 1 : (dist < 60.0f ? 3 : 6);
        s.accum += dt;
        if (++s.skip >= s.period)
        {
            s.skip = 0;
            Step(s, w, s.accum);
            s.accum = 0.0f;
            s.lastT = ctx.time;
        }
        ++i;
    }
}

void FishSchools::Collect(const GameContext& ctx, RenderList& out) const
{
    if (m_schools.empty()) return;
    const ViewCone cone = MakeViewCone(ctx);
    int lights = 0;
    for (const School& s : m_schools)
    {
        if (!cone.Sees(s.centroid, s.radius + 2.0f)) continue;
        float dc = Length(s.centroid - cone.eye);
        if (dc - s.radius > 85.0f) continue;
        const FishKind& k = KINDS[s.kind];
        const float extrap = s.period > 1 ? std::min(ctx.time - s.lastT, 0.2f) : 0.0f;
        for (const Fish& f : s.fish)
        {
            Vec3 p = f.pos + f.vel * extrap;
            Vec3 d = p - cone.eye;
            float d2 = Dot(d, d);
            if (d2 > DRAW_MAX2 || !cone.Sees(p, 0.8f)) continue;
            DrawFish(k, f, p, d2, out);
        }
        if (k.lightRadius > 0.0f && dc < 32.0f && lights < 6 && out.lights.size() < static_cast<size_t>(MAX_POINT_LIGHTS))
        {
            ++lights;
            PointLight pl;
            pl.pos[0] = s.centroid.x, pl.pos[1] = s.centroid.y, pl.pos[2] = s.centroid.z;
            pl.radius = k.lightRadius + s.radius * 0.5f;
            pl.color[0] = k.lightColor[0], pl.color[1] = k.lightColor[1], pl.color[2] = k.lightColor[2];
            pl.flicker = 0.0f;
            out.lights.push_back(pl);
        }
    }
}
} // namespace aqua
