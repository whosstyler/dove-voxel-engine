// Pooled hostile effects (projectiles, telegraphed eruptions, shockwave rings, sweeping beams) shared by the
// bosses, the arena hazards and the traps, plus the per-layer themes and small helpers.
#include <algorithm>
#include <cmath>

#include "audio/SoundCue.h"
#include "game/Game.h"
#include "game/GameState.h"
#include "game/Particles.h"
#include "game/Player.h"
#include "game/dungeon/DungeonSystem.h"
#include "world/World.h"

using namespace dungeon;

namespace dungeon
{
const LayerTheme& ThemeFor(Dimension d)
{
    //                         key        glow      metal     hazard          spikes       dmg    level tier
    static const LayerTheme themes[] = {
        {"caves", 0xFFB060, 0x8D8F96, Fx::Rock, Fx::Steel, 1.0f, 1.0f, 1},
        {"crystal", 0x6FE3FF, 0xA9B8D6, Fx::Crystal, Fx::Crystal, 1.25f, 1.6f, 2},
        {"jungle", 0x7CFF8A, 0x7E8A5E, Fx::Thorn, Fx::Thorn, 1.5f, 2.2f, 3},
        {"magma", 0xFF7A2A, 0x5E4E4A, Fx::Fire, Fx::Rock, 1.8f, 3.0f, 5},
        {"dream", 0xC8A0FF, 0xD8C8F0, Fx::Star, Fx::Crystal, 2.1f, 3.6f, 6},
        {"sky", 0xBFE8FF, 0xE8E0C8, Fx::Lightning, Fx::Steel, 1.3f, 2.0f, 3},
    };
    int i = static_cast<int>(d);
    if (i < 0 || i > 5) i = 0;
    return themes[i];
}

uint32_t FxColor(Fx f)
{
    switch (f)
    {
    case Fx::Rock: return 0x8A7E70;
    case Fx::Crystal: return 0x7FE8FF;
    case Fx::Thorn: return 0x5FA040;
    case Fx::Fire: return 0xFF8A2A;
    case Fx::Star: return 0xFFE7A0;
    case Fx::Lightning: return 0xCFEFFF;
    case Fx::Dart: return 0x6A5A48;
    case Fx::Seed: return 0x9A7A30;
    case Fx::Feather: return 0xF0E8D8;
    case Fx::Moon: return 0xD8D0FF;
    case Fx::Gust: return 0xDDF2FF;
    case Fx::Prism: return 0xFF9AF0;
    case Fx::Steel: return 0xB8BCC8;
    }
    return 0xFFFFFF;
}

bool FxGlows(Fx f)
{
    return f == Fx::Crystal || f == Fx::Fire || f == Fx::Star || f == Fx::Lightning || f == Fx::Moon || f == Fx::Prism;
}

void ParticleColor(uint32_t rgb, float k, float a, float out[4])
{
    auto c = [](uint32_t v) { const float f = static_cast<float>(v & 255u) / 255.0f; return f * f; };
    out[0] = c(rgb >> 16) * k;
    out[1] = c(rgb >> 8) * k;
    out[2] = c(rgb) * k;
    out[3] = a;
}
} // namespace dungeon

namespace
{
bool SolidAt(const World& w, const Vec3& p)
{
    return GetBlockInfo(w.GetBlock(FloorToInt(p.x), FloorToInt(p.y), FloorToInt(p.z))).solid;
}

// Distance from point p to the player's AABB (feet f, half width 0.3, height 1.8).
float DistToPlayer(const Vec3& f, const Vec3& p)
{
    const float dx = std::max({f.x - 0.3f - p.x, 0.0f, p.x - (f.x + 0.3f)});
    const float dy = std::max({f.y - p.y, 0.0f, p.y - (f.y + 1.8f)});
    const float dz = std::max({f.z - 0.3f - p.z, 0.0f, p.z - (f.z + 0.3f)});
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// Distance in XZ from p to the segment a..b.
float SegDistXZ(const Vec3& p, const Vec3& a, const Vec3& b)
{
    const float abx = b.x - a.x, abz = b.z - a.z;
    const float len2 = abx * abx + abz * abz;
    float t = len2 > 1e-6f ? ((p.x - a.x) * abx + (p.z - a.z) * abz) / len2 : 0.0f;
    t = Saturate(t);
    const float dx = a.x + abx * t - p.x, dz = a.z + abz * t - p.z;
    return std::sqrt(dx * dx + dz * dz);
}

ParticleType BurstType(Fx f)
{
    switch (f)
    {
    case Fx::Fire: return ParticleType::Ember;
    case Fx::Crystal:
    case Fx::Prism:
    case Fx::Star:
    case Fx::Moon: return ParticleType::Sparkle;
    case Fx::Lightning: return ParticleType::Glow;
    case Fx::Thorn:
    case Fx::Seed: return ParticleType::Petal;
    case Fx::Gust:
    case Fx::Feather: return ParticleType::Mist;
    default: return ParticleType::Debris;
    }
}
} // namespace

// =============================================================================================
// Helpers
// =============================================================================================
void DungeonSystem::HurtPlayer(GameContext& ctx, float damage, const Vec3& from, float knock)
{
    if (!ctx.game || !ctx.stats || ctx.stats->fainted || ctx.stats->invuln > 0.0f || damage <= 0.0f) return;
    ctx.game->HurtPlayer(damage, from, knock);
}

void DungeonSystem::Dust(GameContext& ctx, const Vec3& p, int count, uint32_t rgb, float spread)
{
    if (!ctx.particles || Length(p - m_playerPos) > 64.0f) return;
    float c[4];
    ParticleColor(rgb, 1.0f, 0.85f, c);
    ctx.particles->SpawnBurst(ParticleType::Smoke, p, count, c, 1.2f, 0.28f, 1.4f, 0.6f, spread);
}

// =============================================================================================
// Pools
// =============================================================================================
Projectile* DungeonSystem::SpawnProjectile()
{
    Projectile* oldest = nullptr;
    for (Projectile& p : m_proj)
    {
        if (!p.alive)
        {
            p = Projectile{};
            p.alive = true;
            return &p;
        }
        if (!oldest || p.life < oldest->life) oldest = &p;
    }
    if (oldest)
    {
        *oldest = Projectile{};
        oldest->alive = true;
    }
    return oldest;
}

Eruption* DungeonSystem::SpawnEruption(const Vec3& pos, float radius, float warn, float damage, Fx style)
{
    for (Eruption& e : m_erupt)
        if (!e.alive)
        {
            e = Eruption{};
            e.alive = true;
            e.pos = pos;
            e.radius = radius;
            e.warn = e.warnMax = std::max(0.2f, warn);
            e.damage = damage;
            e.style = style;
            return &e;
        }
    return nullptr;
}

Shockwave* DungeonSystem::SpawnShockwave(const Vec3& c, float speed, float maxR, float damage, Fx style)
{
    for (Shockwave& w : m_waves)
        if (!w.alive)
        {
            w = Shockwave{};
            w.alive = true;
            w.c = c;
            w.r = 0.6f;
            w.speed = speed;
            w.maxR = maxR;
            w.damage = damage;
            w.style = style;
            return &w;
        }
    return nullptr;
}

SweepBeam* DungeonSystem::SpawnBeam()
{
    for (SweepBeam& b : m_beams)
        if (!b.alive)
        {
            b = SweepBeam{};
            b.alive = true;
            return &b;
        }
    return nullptr;
}

void DungeonSystem::ClearFx()
{
    for (Projectile& p : m_proj) p.alive = false;
    for (Eruption& e : m_erupt) e.alive = false;
    for (Shockwave& w : m_waves) w.alive = false;
    for (SweepBeam& b : m_beams) b.alive = false;
    m_hazardCd = 0.0f;
}

// =============================================================================================
// Simulation
// =============================================================================================
void DungeonSystem::UpdateFx(GameContext& ctx, float dt)
{
    const World& w = *ctx.world;
    const Vec3 pf = m_playerPos;
    m_hazardCd = std::max(0.0f, m_hazardCd - dt);

    for (Projectile& p : m_proj)
    {
        if (!p.alive) continue;
        p.life -= dt;
        p.spin += dt;
        if (p.homing > 0.0f)
        {
            const float spd = Length(p.vel);
            const Vec3 want = Normalize(pf + Vec3(0.0f, 1.0f, 0.0f) - p.pos);
            p.vel = Normalize(Lerp(Normalize(p.vel), want, Saturate(p.homing * dt))) * spd;
        }
        p.vel.y -= p.gravity * dt;
        const Vec3 prev = p.pos;
        p.pos += p.vel * dt;
        bool dead = p.life <= 0.0f || Length(p.pos - pf) > 80.0f;
        bool impact = false;
        if (!dead && SolidAt(w, p.pos)) dead = impact = true;
        if (!dead && DistToPlayer(pf, p.pos) < p.radius)
        {
            HurtPlayer(ctx, p.damage, prev - p.vel * 0.2f, p.knock);
            if (p.style == Fx::Gust && ctx.player) ctx.player->ApplyImpulse(Normalize(Vec3(p.vel.x, 0.0f, p.vel.z)) * 6.0f + Vec3(0, 3.0f, 0));
            dead = impact = true;
        }
        // glowing trails
        if (!dead && ctx.particles && (FxGlows(p.style) || p.style == Fx::Gust) && Rand01() < 0.35f)
        {
            float c[4];
            ParticleColor(FxColor(p.style), FxGlows(p.style) ? 1.6f : 0.9f, 0.9f, c);
            ctx.particles->SpawnBurst(p.style == Fx::Fire ? ParticleType::Ember : (p.style == Fx::Gust ? ParticleType::Mist : ParticleType::Glow),
                                      p.pos, 1, c, 0.4f, p.style == Fx::Gust ? 0.3f : 0.08f, 0.5f, 0.2f, p.radius * 0.5f);
        }
        if (impact && ctx.particles && Length(p.pos - pf) < 48.0f)
        {
            float c[4];
            ParticleColor(FxColor(p.style), FxGlows(p.style) ? 1.5f : 1.0f, 1.0f, c);
            ctx.particles->SpawnBurst(BurstType(p.style), prev, 8, c, 2.5f, 0.1f, 0.6f, 1.0f, 0.15f);
            if (p.style == Fx::Rock || p.style == Fx::Fire || p.style == Fx::Seed)
                PostSound(p.style == Fx::Fire ? "mob.attack" : "combat.hit", prev, 0.35f, p.style == Fx::Fire ? 1.4f : 0.8f);
        }
        if (dead && p.sprouts)
        {
            // seed pods sprout a thorn patch where they land
            Vec3 at = prev;
            int y = FloorToInt(at.y);
            for (int k = 0; k < 6 && y > 0 && !GetBlockInfo(w.GetBlock(FloorToInt(at.x), y - 1, FloorToInt(at.z))).solid; ++k) --y;
            at.y = static_cast<float>(y);
            SpawnEruption(at, 1.3f, 0.9f, p.damage, Fx::Thorn);
        }
        if (dead) p.alive = false;
    }

    for (Eruption& e : m_erupt)
    {
        if (!e.alive) continue;
        if (Length(e.pos - pf) > 96.0f)
        {
            e.alive = false;
            continue;
        }
        if (e.warn > 0.0f)
        {
            e.warn -= dt;
            // the ground rumbles and glows before it bursts
            if (ctx.particles && Rand01() < 0.25f)
            {
                float c[4];
                ParticleColor(FxColor(e.style), FxGlows(e.style) ? 1.3f : 0.8f, 0.8f, c);
                const float a = Rand01() * 2.0f * PI, r = Rand01() * e.radius;
                ctx.particles->SpawnBurst(e.style == Fx::Fire ? ParticleType::Ember : ParticleType::Debris,
                                          e.pos + Vec3(std::cos(a) * r, 0.1f, std::sin(a) * r), 1, c, 1.0f, 0.06f, 0.5f, 1.5f, 0.1f);
            }
            continue;
        }
        if (!e.fired)
        {
            e.fired = true;
            e.active = e.activeMax;
            const float d = Length(e.pos - pf);
            if (ctx.particles && d < 56.0f)
            {
                float c[4];
                ParticleColor(FxColor(e.style), FxGlows(e.style) ? 1.8f : 1.0f, 1.0f, c);
                ctx.particles->SpawnBurst(BurstType(e.style), e.pos + Vec3(0, 0.3f, 0), 14, c, 4.0f, 0.12f, 0.8f, 3.0f, e.radius * 0.5f);
                if (e.style != Fx::Star && e.style != Fx::Lightning)
                {
                    float dust[4];
                    ParticleColor(0x8A7E70, 1.0f, 0.8f, dust);
                    ctx.particles->SpawnBurst(ParticleType::Smoke, e.pos + Vec3(0, 0.2f, 0), 5, dust, 1.5f, 0.35f, 1.0f, 0.8f, e.radius * 0.6f);
                }
            }
            if (d < 40.0f)
            {
                const char* cue = e.style == Fx::Lightning ? "boss.phase" : (e.style == Fx::Fire ? "mob.attack" : "world.trap");
                PostSound(cue, e.pos, e.style == Fx::Lightning ? 0.45f : 0.6f, e.style == Fx::Lightning ? 1.8f : 0.9f + Rand01() * 0.3f);
                if (e.style == Fx::Lightning || e.style == Fx::Star) ctx.game->AddShake(0.15f);
            }
        }
        e.active -= dt;
        if (!e.hit)
        {
            const float dx = pf.x - e.pos.x, dz = pf.z - e.pos.z;
            if (dx * dx + dz * dz < (e.radius + 0.3f) * (e.radius + 0.3f) && pf.y > e.pos.y - 0.6f && pf.y < e.pos.y + 2.6f)
            {
                e.hit = true;
                HurtPlayer(ctx, e.damage, e.pos - Vec3(0, 0.5f, 0), 7.0f);
            }
        }
        if (e.active <= 0.0f) e.alive = false;
    }

    for (Shockwave& s : m_waves)
    {
        if (!s.alive) continue;
        s.r += s.speed * dt;
        if (s.r > s.maxR)
        {
            s.alive = false;
            continue;
        }
        if (!s.hit)
        {
            const float d = std::sqrt((pf.x - s.c.x) * (pf.x - s.c.x) + (pf.z - s.c.z) * (pf.z - s.c.z));
            if (std::fabs(d - s.r) < 0.65f && pf.y < s.c.y + 0.5f) // jump over it
            {
                s.hit = true;
                HurtPlayer(ctx, s.damage, s.c, 8.0f);
            }
        }
        if (ctx.particles && Rand01() < 0.8f)
        {
            float c[4];
            ParticleColor(FxColor(s.style), FxGlows(s.style) ? 1.4f : 0.9f, 0.8f, c);
            const float a = Rand01() * 2.0f * PI;
            ctx.particles->SpawnBurst(BurstType(s.style), s.c + Vec3(std::cos(a) * s.r, 0.15f, std::sin(a) * s.r), 2, c, 1.5f, 0.1f, 0.5f, 2.0f, 0.2f);
        }
    }

    for (SweepBeam& b : m_beams)
    {
        if (!b.alive) continue;
        if (b.warn > 0.0f)
        {
            b.warn -= dt;
            if (b.warn <= 0.0f) PostSound("boss.phase", b.origin, 0.5f, 1.6f);
            continue;
        }
        b.life -= dt;
        b.hitCd -= dt;
        b.angle += b.speed * dt;
        if (b.life <= 0.0f)
        {
            b.alive = false;
            continue;
        }
        for (int k = 0; k < b.count && b.hitCd <= 0.0f; ++k)
        {
            const float a = b.angle + static_cast<float>(k) * (2.0f * PI / static_cast<float>(b.count));
            const Vec3 end = b.origin + Vec3(std::sin(a), 0.0f, std::cos(a)) * b.len;
            if (SegDistXZ(pf, b.origin, end) < 0.55f && pf.y < b.origin.y + 0.6f && pf.y > b.origin.y - 1.0f)
            {
                HurtPlayer(ctx, 9.0f * ThemeFor(ctx.dimension).damage, b.origin, 6.0f);
                b.hitCd = 0.8f;
            }
        }
        if (ctx.particles && Rand01() < 0.6f)
        {
            float c[4];
            ParticleColor(FxColor(b.style), 1.6f, 1.0f, c);
            const float a = b.angle + static_cast<float>(static_cast<int>(Rand01() * static_cast<float>(b.count))) * (2.0f * PI / static_cast<float>(b.count));
            const float r = Rand01() * b.len;
            ctx.particles->SpawnBurst(ParticleType::Sparkle, b.origin + Vec3(std::sin(a) * r, b.y, std::cos(a) * r), 1, c, 0.8f, 0.08f, 0.5f, 0.6f, 0.1f);
        }
    }
}

// =============================================================================================
// Drawing
// =============================================================================================
void DungeonSystem::DrawFx(const GameContext& ctx, RenderList& out) const
{
    (void)ctx;
    int lights = 0;
    auto light = [&](const Vec3& p, float r, uint32_t rgb, float k) {
        if (lights >= 6) return;
        ++lights;
        PushLight(out, p, r, LightRgb(rgb, k), 0.2f);
    };

    for (const Projectile& p : m_proj)
    {
        if (!p.alive || Length(p.pos - m_playerPos) > 64.0f) continue;
        const uint32_t col = FxColor(p.style);
        const float s = p.radius * 2.0f;
        const float yaw = std::atan2(p.vel.x, p.vel.z);
        const float hz = std::sqrt(p.vel.x * p.vel.x + p.vel.z * p.vel.z);
        const float pitch = -std::atan2(p.vel.y, std::max(hz, 1e-4f));
        const Mat34 aim = Mat34::Translate(p.pos) * Mat34::RotateY(yaw) * Mat34::RotateX(pitch);
        const Mat34 tumble = Mat34::Translate(p.pos) * Mat34::RotateY(p.spin * 5.0f) * Mat34::RotateX(p.spin * 3.0f);
        switch (p.style)
        {
        case Fx::Rock:
            PushBox(out.boxes, tumble, Vec3(), Vec3(s, s * 0.85f, s * 0.9f), Col(0x7A6E62));
            PushBox(out.boxes, tumble, Vec3(s * 0.1f, s * 0.12f, 0), Vec3(s * 0.8f, s * 0.8f, s * 1.02f), Col(0x95887A));
            break;
        case Fx::Dart:
            PushBox(out.boxes, aim, Vec3(), Vec3(0.06f, 0.06f, 0.55f), Col(0x6A4A2E));
            PushBox(out.boxes, aim, Vec3(0, 0, 0.3f), Vec3(0.09f, 0.09f, 0.12f), Col(0xC8CCD4));
            PushBox(out.boxes, aim, Vec3(0, 0, -0.24f), Vec3(0.16f, 0.02f, 0.12f), Col(0xD84A3A));
            PushBox(out.boxes, aim, Vec3(0, 0, -0.24f), Vec3(0.02f, 0.16f, 0.12f), Col(0xD84A3A));
            break;
        case Fx::Feather:
            PushBox(out.boxes, aim, Vec3(), Vec3(0.28f, 0.03f, 0.7f), Col(col));
            PushBox(out.boxes, aim, Vec3(0, 0.02f, 0), Vec3(0.04f, 0.03f, 0.74f), Col(0x8AA0B8));
            break;
        case Fx::Seed:
            PushBox(out.boxes, tumble, Vec3(), Vec3(s, s * 1.2f, s), Col(0x8A6A2A));
            PushBox(out.boxes, tumble, Vec3(0, s * 0.65f, 0), Vec3(s * 0.7f, s * 0.2f, s * 0.3f), Col(0x6FBF4A));
            PushGlow(out.boxes, tumble, Vec3(0, 0, s * 0.5f), Vec3(s * 0.3f, s * 0.3f, s * 0.05f), 0xB8FF7A, 0.6f);
            break;
        case Fx::Thorn:
            PushBox(out.boxes, aim, Vec3(), Vec3(s * 0.5f, s * 0.5f, s * 1.6f), Col(0x4E7A2E));
            PushBox(out.boxes, aim, Vec3(0, 0, s * 0.9f), Vec3(s * 0.25f, s * 0.25f, s * 0.5f), Col(0xD8E0A0));
            break;
        case Fx::Steel:
            PushBox(out.boxes, tumble, Vec3(), Vec3(s, s * 0.2f, s * 0.2f), Col(col));
            PushBox(out.boxes, tumble, Vec3(), Vec3(s * 0.2f, s * 0.2f, s), Col(col));
            break;
        case Fx::Gust:
        {
            const Mat34 m = Mat34::Translate(p.pos) * Mat34::RotateY(yaw);
            for (int k = 0; k < 3; ++k)
            {
                const float r = 0.35f + 0.25f * static_cast<float>(k);
                const float a = p.spin * 9.0f + static_cast<float>(k);
                RenderBox& b = PushGlow(out.boxes, m * Mat34::RotateZ(a), Vec3(0, 0, -0.25f * static_cast<float>(k)), Vec3(r * 2.0f, r * 0.25f, 0.06f), col, 0.25f, 0.35f - 0.08f * static_cast<float>(k));
                b.pixelDensity = 0.0f;
            }
            break;
        }
        case Fx::Lightning:
        case Fx::Prism:
        case Fx::Crystal:
            PushGlow(out.boxes, aim * Mat34::RotateZ(p.spin * 6.0f), Vec3(), Vec3(s * 0.55f, s * 0.55f, s * 1.5f), col, 0.95f);
            PushGlow(out.boxes, aim, Vec3(), Vec3(s, s, s * 1.2f), col, 0.5f, 0.3f).pixelDensity = 0.0f;
            light(p.pos, 5.0f, col, 1.4f);
            break;
        case Fx::Fire:
            PushGlow(out.boxes, tumble, Vec3(), Vec3(s * 0.7f, s * 0.7f, s * 0.7f), 0xFFE08A, 1.0f);
            PushGlow(out.boxes, tumble * Mat34::RotateY(0.7f), Vec3(), Vec3(s, s, s), 0xFF7A2A, 0.8f, 0.55f).pixelDensity = 0.0f;
            PushGlow(out.boxes, aim, Vec3(0, 0, -s * 0.8f), Vec3(s * 0.6f, s * 0.6f, s), 0xFF4A1A, 0.6f, 0.35f).pixelDensity = 0.0f;
            light(p.pos, 6.0f, 0xFF8A3A, 1.8f);
            break;
        case Fx::Star:
        case Fx::Moon:
        {
            const Mat34 m = Mat34::Translate(p.pos) * Mat34::RotateY(p.spin * 2.0f) * Mat34::RotateZ(p.spin * 3.0f);
            PushGlow(out.boxes, m, Vec3(), Vec3(s * 0.6f, s * 0.6f, s * 0.6f), col, 1.0f);
            if (p.style == Fx::Star)
            {
                PushGlow(out.boxes, m, Vec3(), Vec3(s * 1.4f, s * 0.18f, s * 0.18f), col, 0.9f);
                PushGlow(out.boxes, m, Vec3(), Vec3(s * 0.18f, s * 1.4f, s * 0.18f), col, 0.9f);
            }
            else
                PushGlow(out.boxes, m, Vec3(), Vec3(s, s, s), col, 0.4f, 0.3f).pixelDensity = 0.0f;
            light(p.pos, 5.0f, col, 1.3f);
            break;
        }
        }
    }

    for (const Eruption& e : m_erupt)
    {
        if (!e.alive || Length(e.pos - m_playerPos) > 64.0f) continue;
        const uint32_t col = FxColor(e.style);
        const Mat34 base = Mat34::Translate(e.pos);
        if (e.warn > 0.0f)
        {
            // telegraph: a ring on the ground that fills in, blinking faster as it nears
            const float k = 1.0f - Saturate(e.warn / e.warnMax);
            const float blink = 0.55f + 0.45f * std::sin(m_time * (8.0f + 16.0f * k));
            const uint32_t warnCol = FxGlows(e.style) ? col : 0xFF9A6A;
            const int seg = 14;
            for (int i = 0; i < seg; ++i)
            {
                const float a = static_cast<float>(i) * (2.0f * PI / static_cast<float>(seg)) + m_time * 0.6f;
                PushGlow(out.boxes, base * Mat34::RotateY(a), Vec3(0, 0.04f, e.radius), Vec3(e.radius * 0.36f, 0.03f, 0.1f), warnCol, 0.7f * blink, 0.85f);
            }
            RenderBox& disc = PushGlow(out.boxes, base * Mat34::RotateY(PI * 0.25f), Vec3(0, 0.03f, 0), Vec3(e.radius * 1.7f * k, 0.02f, e.radius * 1.7f * k),
                                       warnCol, 0.45f * blink, 0.4f);
            disc.pixelDensity = 0.0f;
            if (e.style == Fx::Star || e.style == Fx::Lightning)
            {
                // something is falling from above: a thin guide streak
                RenderBox& g = PushGlow(out.boxes, base, Vec3(0, 6.0f, 0), Vec3(0.08f, 12.0f, 0.08f), col, 0.35f * k, 0.25f * k);
                g.pixelDensity = 0.0f;
            }
            continue;
        }
        const float k = Saturate(e.active / std::max(0.01f, e.activeMax)); // 1 -> 0
        const float rise = std::sin((1.0f - k) * PI * 0.5f + 0.2f) * (k > 0.25f ? 1.0f : k / 0.25f);
        switch (e.style)
        {
        case Fx::Fire:
        {
            PushGlow(out.boxes, base, Vec3(0, 1.3f * rise, 0), Vec3(e.radius * 1.4f, 2.6f * rise, e.radius * 1.4f), 0xFF6A1A, 0.8f, 0.55f).pixelDensity = 0.0f;
            PushGlow(out.boxes, base * Mat34::RotateY(0.8f), Vec3(0, 1.0f * rise, 0), Vec3(e.radius * 0.8f, 2.0f * rise, e.radius * 0.8f), 0xFFD27A, 1.0f, 0.85f);
            light(e.pos + Vec3(0, 1.0f, 0), 7.0f, 0xFF8A3A, 2.2f * rise);
            break;
        }
        case Fx::Star:
        case Fx::Lightning:
        case Fx::Prism:
        case Fx::Moon:
        {
            const float jit = e.style == Fx::Lightning ? 0.25f : 0.0f;
            for (int i = 0; i < 5; ++i)
            {
                const float y = 1.0f + 2.2f * static_cast<float>(i);
                const float ox = jit * std::sin(m_time * 40.0f + static_cast<float>(i) * 2.1f), oz = jit * std::cos(m_time * 37.0f + static_cast<float>(i) * 1.3f);
                PushGlow(out.boxes, base, Vec3(ox, y, oz), Vec3(0.3f * k + 0.1f, 2.3f, 0.3f * k + 0.1f), col, 1.0f, 0.9f * k + 0.1f).pixelDensity = 0.0f;
            }
            PushGlow(out.boxes, base, Vec3(0, 0.05f, 0), Vec3(e.radius * 2.0f * k, 0.05f, e.radius * 2.0f * k), col, 0.9f, 0.6f * k).pixelDensity = 0.0f;
            light(e.pos + Vec3(0, 1.0f, 0), 8.0f, col, 2.5f * k);
            break;
        }
        default:
        {
            // a ring of spikes bursting out of the ground
            const bool glow = FxGlows(e.style);
            const uint32_t tip = e.style == Fx::Thorn ? 0xD8E0A0 : (e.style == Fx::Rock ? 0xA89A88 : col);
            for (int i = 0; i < 7; ++i)
            {
                const float a = static_cast<float>(i) * 2.4f + e.pos.x;
                const float r = i == 0 ? 0.0f : e.radius * 0.55f;
                const float h = (i == 0 ? 1.8f : 1.1f + 0.3f * std::sin(a * 3.0f)) * rise;
                const Mat34 m = base * Mat34::Translate(Vec3(std::cos(a) * r, 0, std::sin(a) * r)) * Mat34::RotateZ(0.25f * std::sin(a)) * Mat34::RotateX(0.25f * std::cos(a));
                if (glow) PushGlow(out.boxes, m, Vec3(0, h * 0.5f, 0), Vec3(0.3f, h, 0.3f), col, 0.8f);
                else PushBox(out.boxes, m, Vec3(0, h * 0.5f, 0), Vec3(0.32f, h, 0.32f), Col(col));
                PushBox(out.boxes, m, Vec3(0, h + 0.1f * rise, 0), Vec3(0.16f, 0.25f * rise, 0.16f), Col(tip));
            }
            if (glow) light(e.pos + Vec3(0, 1.0f, 0), 6.0f, col, 1.6f * k);
            break;
        }
        }
    }

    for (const Shockwave& s : m_waves)
    {
        if (!s.alive) continue;
        const uint32_t col = FxColor(s.style);
        const float fade = 1.0f - Saturate(s.r / s.maxR);
        const int seg = 28;
        const float segLen = 2.0f * PI * s.r / static_cast<float>(seg) * 1.08f;
        for (int i = 0; i < seg; ++i)
        {
            const float a = static_cast<float>(i) * (2.0f * PI / static_cast<float>(seg));
            const Mat34 m = Mat34::Translate(s.c) * Mat34::RotateY(a);
            if (FxGlows(s.style)) PushGlow(out.boxes, m, Vec3(0, 0.22f, s.r), Vec3(segLen, 0.42f, 0.3f), col, 0.8f, 0.4f + 0.5f * fade);
            else
            {
                PushBox(out.boxes, m, Vec3(0, 0.18f, s.r), Vec3(segLen, 0.36f, 0.34f), Col(col));
                PushBox(out.boxes, m, Vec3(0, 0.4f, s.r), Vec3(segLen * 0.6f, 0.14f, 0.2f), Col(0xB8AC9A));
            }
        }
    }

    for (const SweepBeam& b : m_beams)
    {
        if (!b.alive) continue;
        const uint32_t col = FxColor(b.style);
        for (int k = 0; k < b.count; ++k)
        {
            const float a = b.angle + static_cast<float>(k) * (2.0f * PI / static_cast<float>(b.count));
            const Mat34 m = Mat34::Translate(b.origin) * Mat34::RotateY(a);
            if (b.warn > 0.0f)
            {
                const float blink = 0.5f + 0.5f * std::sin(m_time * 18.0f);
                PushGlow(out.boxes, m, Vec3(0, 0.04f, b.len * 0.5f), Vec3(0.12f, 0.03f, b.len), 0xFF6A6A, 0.6f * blink, 0.7f).pixelDensity = 0.0f;
                continue;
            }
            const float pulse = 0.85f + 0.15f * std::sin(m_time * 30.0f + static_cast<float>(k));
            PushGlow(out.boxes, m, Vec3(0, b.y, b.len * 0.5f), Vec3(0.16f, 0.16f, b.len), 0xFFFFFF, 1.0f).pixelDensity = 0.0f;
            PushGlow(out.boxes, m, Vec3(0, b.y, b.len * 0.5f), Vec3(0.42f * pulse, 0.42f * pulse, b.len), col, 0.8f, 0.45f).pixelDensity = 0.0f;
            light(b.origin + Vec3(std::sin(a), 0, std::cos(a)) * (b.len * 0.5f) + Vec3(0, b.y, 0), 9.0f, col, 2.0f);
        }
    }
}
