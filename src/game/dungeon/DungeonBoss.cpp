#include "game/dungeon/DungeonBoss.h"

#include <algorithm>
#include <cmath>

#include "audio/SoundCue.h"
#include "game/Game.h"
#include "game/Particles.h"
#include "game/Player.h"
#include "game/dungeon/DungeonSystem.h"

using namespace dungeon;

namespace
{
using A = Attack;
const BossDef kBosses[] = {
    {BossId::Caves, "boss.caves", "caves", "Grumblestone", "the Burrowing Mole-King", 160.0f, 12.0f, 1.4f, 2.4f, false, Fx::Rock,
     Fx::Rock, 0xFFB060, "cave_bat", 3.4f,
     {{A::Charge, A::Volley, A::Slam, A::None, A::None},
      {A::Charge, A::Volley, A::Slam, A::Burrow, A::Summon},
      {A::Charge, A::Burrow, A::Slam, A::Erupt, A::Volley}}},
    {BossId::Crystal, "boss.crystal", "crystal", "The Prism Warden", "Keeper of the Singing Light", 240.0f, 14.0f, 1.3f, 3.1f,
     false, Fx::Prism, Fx::Crystal, 0x7FE8FF, "crystal_slime", 3.0f,
     {{A::Volley, A::Erupt, A::None, A::None, A::None},
      {A::Volley, A::Erupt, A::Beam, A::Summon, A::None},
      {A::Beam, A::Volley, A::Erupt, A::Slam, A::None}}},
    {BossId::Jungle, "boss.jungle", "jungle", "The Overgrown Colossus", "Old Guardian of the Roots", 320.0f, 16.0f, 1.6f, 4.6f,
     false, Fx::Seed, Fx::Thorn, 0x7CFF8A, "jungle_slime", 2.3f,
     {{A::Slam, A::Volley, A::None, A::None, A::None},
      {A::Slam, A::Volley, A::Erupt, A::Summon, A::None},
      {A::Slam, A::Erupt, A::Charge, A::Volley, A::None}}},
    {BossId::Magma, "boss.magma", "magma", "The Cinder Wyrm", "Coil of the Deep Fire", 420.0f, 19.0f, 1.1f, 1.6f, false,
     Fx::Fire, Fx::Fire, 0xFF7A2A, "magma_slime", 4.6f,
     {{A::Burrow, A::Volley, A::None, A::None, A::None},
      {A::Burrow, A::Volley, A::Charge, A::Erupt, A::None},
      {A::Burrow, A::Charge, A::Erupt, A::Volley, A::Slam}}},
    {BossId::Dream, "boss.dream", "dream", "The Lullaby Moth Queen", "She Who Hums the Stars to Sleep", 520.0f, 21.0f, 1.3f,
     1.6f, true, Fx::Moon, Fx::Star, 0xC8A0FF, "dream_wisp", 4.5f,
     {{A::Volley, A::Dive, A::None, A::None, A::None},
      {A::Volley, A::Dive, A::Gust, A::Summon, A::None},
      {A::Dive, A::Erupt, A::Gust, A::Volley, A::None}}},
    {BossId::Sky, "boss.sky", "sky", "The Tempest Roc", "Wings of the Thousand Storms", 300.0f, 15.0f, 1.4f, 1.6f, true,
     Fx::Feather, Fx::Lightning, 0xBFE8FF, "sky_wisp", 6.0f,
     {{A::Dive, A::Gust, A::None, A::None, A::None},
      {A::Dive, A::Gust, A::Volley, A::Erupt, A::None},
      {A::Dive, A::Erupt, A::Volley, A::Gust, A::None}}},
};

float Approach(float v, float target, float step) { return v < target ? std::min(target, v + step) : std::max(target, v - step); }
float WrapAngle(float a)
{
    while (a > PI) a -= 2.0f * PI;
    while (a < -PI) a += 2.0f * PI;
    return a;
}
uint32_t MixRgb(uint32_t a, uint32_t b, float t)
{
    t = Saturate(t);
    auto ch = [&](int s) {
        const float x = static_cast<float>((a >> s) & 255u), y = static_cast<float>((b >> s) & 255u);
        return static_cast<uint32_t>(x + (y - x) * t + 0.5f) << s;
    };
    return ch(16) | ch(8) | ch(0);
}
Vec3 RotY(const Vec3& v, float a)
{
    const float c = std::cos(a), s = std::sin(a);
    return Vec3(c * v.x + s * v.z, v.y, -s * v.x + c * v.z);
}

// Box painter with the boss's hit flash applied to every part.
struct Painter
{
    std::vector<RenderBox>& out;
    float flash;
    RenderBox& Box(const Mat34& m, const Vec3& c, const Vec3& s, uint32_t rgb, uint8_t flags = BOX_NONE)
    {
        return PushBox(out, m, c, s, Col(rgb), flags, flash);
    }
    RenderBox& Glow(const Mat34& m, const Vec3& c, const Vec3& s, uint32_t rgb, float em, float alpha = 1.0f)
    {
        RenderBox& b = PushGlow(out, m, c, s, rgb, em, alpha);
        b.flash = flash;
        return b;
    }
};
} // namespace

const BossDef& dungeon::GetBossDef(BossId id)
{
    const int i = std::clamp(static_cast<int>(id), 0, static_cast<int>(BossId::Count) - 1);
    return kBosses[i];
}

BossId dungeon::BossForDimension(Dimension d)
{
    switch (d)
    {
    case Dimension::Crystal: return BossId::Crystal;
    case Dimension::LostJungle: return BossId::Jungle;
    case Dimension::Magma: return BossId::Magma;
    case Dimension::Dream: return BossId::Dream;
    case Dimension::Sky: return BossId::Sky;
    default: return BossId::Caves;
    }
}

bool dungeon::BossFromTag(const std::string& tag, BossId& out)
{
    for (const BossDef& d : kBosses)
        if (tag == d.tag || tag == d.key)
        {
            out = d.id;
            return true;
        }
    return false;
}

// =============================================================================================
BossEntity::BossEntity(DungeonSystem* sys, BossId id, const Arena& arena) : m_sys(sys), m_def(&GetBossDef(id)), m_arena(arena)
{
    kind = EntityKind::Boss;
    species = m_def->tag;
    persistent = true;
    despawnDistance = 1e9f;
    maxHealth = health = m_def->hp;
    radius = m_def->radius;
    height = m_def->height;
    m_rng ^= (static_cast<uint32_t>(id) + 1u) * 0x9E3779B1u;
    // intro poses: burrowers come up out of the floor, fliers come down from the ceiling
    m_sink = (id == BossId::Caves || id == BossId::Magma) ? 1.0f : 0.0f;
    m_hover = Flies() ? std::max(2.0f, arena.topY - arena.floorY - height - 0.6f) : BaseHover();
    m_hoverTarget = BaseHover();
    for (Vec3& s : m_seg) s = Vec3(arena.center.x, arena.floorY - 2.5f, arena.center.z);
    Enter(St::Intro, 2.8f);
}

std::string BossEntity::DisplayName() const { return m_def->name; }

float BossEntity::Rand()
{
    m_rng ^= m_rng << 13, m_rng ^= m_rng >> 17, m_rng ^= m_rng << 5;
    return static_cast<float>(m_rng & 0xFFFFFFu) / 16777216.0f;
}

void BossEntity::Enter(St s, float dur)
{
    m_state = s;
    m_t = 0.0f;
    m_dur = dur;
    m_did = false;
}

float BossEntity::BaseHover() const
{
    if (Flies()) return std::min(3.3f, m_arena.topY - m_arena.floorY - height - 1.0f) + 0.35f * std::sin(m_time * 1.3f);
    if (m_def->id == BossId::Crystal) return 0.8f + 0.15f * std::sin(m_time * 1.6f);
    return 0.0f;
}

Vec3 BossEntity::Mouth() const
{
    Vec3 local;
    switch (m_def->id)
    {
    case BossId::Caves: local = Vec3(0.0f, 1.3f, 2.0f); break;
    case BossId::Crystal: local = Vec3(0.0f, 1.65f, 0.7f); break;
    case BossId::Jungle: local = Vec3(0.0f, 3.9f, 0.9f); break;
    case BossId::Magma: return m_seg[0] + RotY(Vec3(0.0f, 0.0f, 1.2f), yaw);
    case BossId::Dream: local = Vec3(0.0f, 0.8f, 0.9f); break;
    default: local = Vec3(0.0f, 1.2f, 2.0f); break;
    }
    return pos + RotY(local, yaw);
}

bool BossEntity::Invulnerable() const
{
    return m_state == St::Intro || m_state == St::Shift || m_state == St::Burrowed || m_state == St::Dying ||
           m_state == St::Dead || m_sink > 0.6f;
}

void BossEntity::ForcePhase(GameContext& ctx, int phase)
{
    (void)ctx;
    m_phase = std::clamp(phase, 1, 3);
    health = maxHealth * (m_phase == 2 ? 0.6f : (m_phase == 3 ? 0.3f : 1.0f));
    m_rage = (m_phase - 1) * 0.5f;
}

void BossEntity::Burst(GameContext& ctx, int type, const Vec3& p, int count, uint32_t rgb, float speed, float size, float life,
                       float up, float spread)
{
    float c[4];
    ParticleColor(rgb, FxGlows(Fx::Crystal) && type == static_cast<int>(ParticleType::Glow) ? 1.6f : 1.0f, 1.0f, c);
    ctx.particles->SpawnBurst(static_cast<ParticleType>(type), p, count, c, speed, size, life, up, spread);
}

void BossEntity::Shoot(const Vec3& from, const Vec3& vel, Fx style, float r, float damage, float gravity, float life,
                       float homing, bool sprouts)
{
    Projectile* p = m_sys->SpawnProjectile();
    if (!p) return;
    p->pos = from;
    p->vel = vel;
    p->style = style;
    p->radius = r;
    p->damage = damage;
    p->gravity = gravity;
    p->life = life;
    p->homing = homing;
    p->sprouts = sprouts;
    p->knock = style == Fx::Gust ? 13.0f : 6.0f;
}

void BossEntity::Impact(GameContext& ctx, float waveR, float dmgK, float shake)
{
    const Vec3 at(pos.x, m_arena.floorY, pos.z);
    if (waveR > 0.0f) m_sys->SpawnShockwave(at, 8.5f + m_phase, waveR, Dmg(dmgK), m_def->erupt);
    const float d = Length(ctx.player->Position() - at);
    ctx.game->AddShake(shake * Saturate(1.2f - d / 30.0f));
    Burst(ctx, static_cast<int>(ParticleType::Smoke), at + Vec3(0, 0.3f, 0), 18, 0x8A7E70, 4.0f, 0.5f, 1.2f, 0.8f, radius);
    Burst(ctx, static_cast<int>(ParticleType::Debris), at + Vec3(0, 0.3f, 0), 16, 0x6A5E52, 5.0f, 0.15f, 1.0f, 3.0f, radius);
    PostSound("mob.golem.attack", at, 1.0f, 0.55f);
}

Attack BossEntity::PickAttack()
{
    Attack pool[5];
    int n = 0;
    for (Attack a : m_def->phases[m_phase - 1])
        if (a != Attack::None) pool[n++] = a;
    if (n == 0) return Attack::Volley;
    Attack a = pool[static_cast<int>(Rand() * n) % n];
    if (a == m_lastAtk && n > 1) a = pool[static_cast<int>(Rand() * n) % n];
    return a;
}

void BossEntity::BeginAttack(GameContext& ctx)
{
    m_atk = PickAttack();
    m_lastAtk = m_atk;
    m_fired = 0;
    float dur = 0.8f;
    switch (m_atk)
    {
    case Attack::Charge: dur = 0.95f; break;
    case Attack::Slam: dur = 0.75f; break;
    case Attack::Volley: dur = 0.65f; break;
    case Attack::Erupt: dur = 0.55f; break;
    case Attack::Burrow: dur = 0.9f; break;
    case Attack::Beam: dur = 1.1f; break;
    case Attack::Gust: dur = 0.85f; break;
    case Attack::Summon: dur = 0.9f; break;
    case Attack::Dive: dur = 1.0f; break;
    default: break;
    }
    dur *= 1.0f - 0.1f * static_cast<float>(m_phase - 1);
    Enter(St::Windup, dur);
    const Vec3 pp = ctx.player->Position();
    Vec3 to = pp - pos;
    to.y = 0.0f;
    m_dir = Length(to) > 0.1f ? Normalize(to) : RotY(Vec3(0, 0, 1), yaw);
    if (m_atk == Attack::Beam)
    {
        if (SweepBeam* b = m_sys->SpawnBeam())
        {
            b->origin = Vec3(pos.x, m_arena.floorY, pos.z);
            b->angle = std::atan2(m_dir.x, m_dir.z) - 1.2f;
            b->speed = 1.0f + 0.25f * m_phase;
            b->warn = dur;
            b->life = 2.6f;
            b->len = 15.0f;
            b->y = 0.45f;
            b->count = m_phase >= 3 ? 2 : 1;
            b->style = Fx::Prism;
        }
    }
    const bool big = m_atk == Attack::Charge || m_atk == Attack::Slam || m_atk == Attack::Dive || m_atk == Attack::Burrow;
    PostSound(big ? "boss.roar" : "mob.attack", pos, big ? 0.55f : 0.8f, big ? 1.35f : 0.7f);
}

void BossEntity::StartAct(GameContext& ctx)
{
    const Vec3 pp = ctx.player->Position();
    switch (m_atk)
    {
    case Attack::Charge:
        m_charging = true;
        Enter(St::Act, 1.5f);
        PostSound("boss.roar", pos, 0.8f, 1.2f);
        break;
    case Attack::Slam:
        m_from = pos;
        Enter(St::Act, (Flies() || m_def->id == BossId::Crystal) ? 0.4f : 0.6f);
        break;
    case Attack::Volley:
        switch (m_def->proj)
        {
        case Fx::Prism: m_shots = 3 + 2 * m_phase; break;
        case Fx::Feather: m_shots = 5 + 2 * m_phase; break;
        case Fx::Fire: m_shots = 3 + 2 * m_phase; break;
        default: m_shots = 3 + m_phase; break;
        }
        m_fired = 0;
        Enter(St::Act, 0.12f * static_cast<float>(m_shots) + 0.3f);
        break;
    case Attack::Erupt:
    {
        const int n = 3 + m_phase;
        for (int k = 0; k < n; ++k)
        {
            Vec3 at = pp;
            if (k > 0)
            {
                const float a = Rand() * 2.0f * PI, r = 1.6f + Rand() * 3.2f;
                at += Vec3(std::cos(a) * r, 0.0f, std::sin(a) * r);
            }
            at = m_arena.Clamp(at, 0.8f);
            at.y = m_arena.floorY;
            m_sys->SpawnEruption(at, 1.3f, 1.15f - 0.1f * m_phase + 0.08f * k, Dmg(0.8f), m_def->erupt);
        }
        Enter(St::Act, 0.5f);
        break;
    }
    case Attack::Burrow:
        m_sink = 1.0f;
        Enter(St::Burrowed, 1.3f);
        break;
    case Attack::Beam: Enter(St::Act, 2.6f); break;
    case Attack::Gust:
    {
        const int n = 5 + (m_phase >= 3 ? 2 : 0);
        const Vec3 from = Center();
        Vec3 aim = pp + Vec3(0, 0.9f, 0) - from;
        aim = Normalize(aim);
        for (int k = 0; k < n; ++k)
        {
            const float off = (static_cast<float>(k) - (n - 1) * 0.5f) * 0.22f;
            const Vec3 d = RotY(aim, off);
            Shoot(from + d * 1.2f, d * 10.5f, Fx::Gust, 0.9f, Dmg(0.3f), 0.0f, 2.2f);
        }
        PostSound("world.trap", from, 1.0f, 0.5f);
        Burst(ctx, static_cast<int>(ParticleType::Mist), from, 14, 0xE8F0FF, 4.0f, 0.6f, 0.9f, 0.0f, 1.0f);
        Enter(St::Act, 0.5f);
        break;
    }
    case Attack::Summon:
        if (m_sys->SpawnMinions(ctx, pos, 2 + (m_phase >= 3 ? 1 : 0)) == 0)
        {
            m_atk = Attack::Erupt; // no CombatSystem: the boss calls up the ground instead
            StartAct(ctx);
            return;
        }
        PostSound("boss.roar", pos, 0.7f, 1.5f);
        Enter(St::Act, 0.6f);
        break;
    case Attack::Dive:
        m_from = pos;
        Enter(St::Act, 1.6f);
        PostSound("boss.roar", pos, 0.7f, 1.6f);
        break;
    default: Enter(St::Recover, 0.5f); break;
    }
}

void BossEntity::FireVolley(GameContext& ctx, int i, const Vec3& pp)
{
    const Vec3 from = Mouth();
    const Vec3 aim = pp + Vec3(0.0f, 0.9f, 0.0f);
    switch (m_def->proj)
    {
    case Fx::Rock:
    case Fx::Seed:
    {
        // lobbed: aimed at (and around) where the player stands
        Vec3 target = pp;
        if (i > 0) target += Vec3(Rand() * 4.0f - 2.0f, 0.0f, Rand() * 4.0f - 2.0f);
        target = m_arena.Clamp(target, 0.6f);
        target.y = m_arena.floorY + 0.3f;
        const float T = 0.85f + 0.12f * static_cast<float>(i % 3), g = 15.0f;
        Vec3 v = (target - from) / T;
        v.y += 0.5f * g * T;
        const bool seed = m_def->proj == Fx::Seed;
        Shoot(from, v, m_def->proj, seed ? 0.35f : 0.42f, Dmg(seed ? 0.45f : 0.6f), g, 3.0f, 0.0f, seed);
        break;
    }
    case Fx::Moon:
    {
        const float a = static_cast<float>(i) * 2.0f * PI / static_cast<float>(std::max(1, m_shots)) + m_time;
        const Vec3 at = Center() + Vec3(std::cos(a) * 1.5f, 0.4f * std::sin(a * 2.0f), std::sin(a) * 1.5f);
        Shoot(at, Normalize(aim - at) * 4.5f, Fx::Moon, 0.45f, Dmg(0.45f), 0.0f, 5.5f, 1.6f);
        break;
    }
    default:
    {
        // fans / streams aimed at the player
        const float spread = m_def->proj == Fx::Feather ? 0.15f : 0.12f;
        const float off = (static_cast<float>(i) - (m_shots - 1) * 0.5f) * spread;
        const Vec3 d = RotY(Normalize(aim - from), off);
        const float speed = m_def->proj == Fx::Feather ? 16.0f : (m_def->proj == Fx::Prism ? 13.0f : 11.0f);
        const float r = m_def->proj == Fx::Fire ? 0.42f : (m_def->proj == Fx::Feather ? 0.26f : 0.3f);
        Shoot(from, d * speed, m_def->proj, r, Dmg(m_def->proj == Fx::Feather ? 0.4f : 0.5f), m_def->proj == Fx::Fire ? 2.0f : 0.0f, 3.0f);
        break;
    }
    }
    if (i == 0 || m_def->proj == Fx::Fire || m_def->proj == Fx::Rock || m_def->proj == Fx::Seed)
        PostSound(m_def->proj == Fx::Fire ? "world.lava.sizzle" : "combat.bow", from, 0.7f, 0.7f + 0.1f * static_cast<float>(i % 4));
    (void)ctx;
}

void BossEntity::UpdateMove(float dt, const Vec3& pp)
{
    Vec3 to = pp - pos;
    to.y = 0.0f;
    const float dist = Length(to);
    const Vec3 dir = dist > 0.01f ? to / dist : Vec3(0, 0, 1);
    const float spd = m_def->speed * (1.0f + 0.15f * static_cast<float>(m_phase - 1));
    switch (m_def->id)
    {
    case BossId::Crystal:
    {
        // keep a respectful distance and drift sideways
        const Vec3 tangent(-dir.z, 0.0f, dir.x);
        const Vec3 v = dir * Clamp(dist - 6.0f, -1.0f, 1.0f) * spd + tangent * (spd * 0.6f * (std::sin(m_time * 0.5f) > 0 ? 1.0f : -1.0f));
        pos += v * dt;
        m_walk += dt;
        break;
    }
    case BossId::Magma:
    {
        const Vec3 d = RotY(dir, 0.9f * std::sin(m_time * 1.3f));
        if (dist > 2.5f) pos += d * spd * dt;
        m_walk += dt * spd;
        break;
    }
    case BossId::Dream:
    case BossId::Sky:
    {
        m_orbit += dt * (0.45f + 0.12f * m_phase);
        const Vec3 want = pp + Vec3(std::cos(m_orbit), 0.0f, std::sin(m_orbit)) * 6.5f;
        Vec3 d = want - pos;
        d.y = 0.0f;
        const float l = Length(d);
        if (l > 0.01f) pos += d * (std::min(l, spd * dt) / l);
        break;
    }
    default:
        if (dist > 3.0f)
        {
            pos += dir * spd * dt;
            m_walk += dt * spd * 1.3f;
        }
        break;
    }
}

void BossEntity::UpdateAct(GameContext& ctx, float dt, const Vec3& pp)
{
    switch (m_atk)
    {
    case Attack::Charge:
        pos += m_dir * (13.0f + m_phase) * dt;
        m_walk += dt * 20.0f;
        if (Rand() < 0.5f)
            Burst(ctx, static_cast<int>(ParticleType::Smoke), Vec3(pos.x, m_arena.floorY + 0.2f, pos.z), 2, 0x8A7E70, 1.0f, 0.4f, 0.8f, 0.5f, 0.6f);
        if (m_t >= m_dur)
        {
            m_charging = false;
            Enter(St::Recover, 0.8f);
        }
        break;
    case Attack::Slam:
        if (Flies() || m_def->id == BossId::Crystal) m_hover = Approach(m_hover, 0.0f, dt * 14.0f);
        else m_lift = std::sin(PI * Saturate(m_t / m_dur)) * 2.4f;
        if (m_t >= m_dur)
        {
            m_lift = 0.0f;
            Impact(ctx, 13.0f, 0.8f, 0.8f);
            Enter(St::Recover, 1.0f);
        }
        break;
    case Attack::Volley:
    {
        const bool fan = m_def->proj == Fx::Prism || m_def->proj == Fx::Feather;
        const int due = fan ? m_shots : std::min(m_shots, static_cast<int>(m_t / 0.12f) + 1);
        while (m_fired < due) FireVolley(ctx, m_fired++, pp);
        if (m_t >= m_dur) Enter(St::Recover, 0.6f);
        break;
    }
    case Attack::Burrow:
        if (m_state == St::Burrowed)
        {
            // tunnel towards the player, leaving a trail of churned earth
            Vec3 to = pp - pos;
            to.y = 0.0f;
            const float l = Length(to);
            if (l > 0.3f) pos += to * (std::min(l, 8.5f * dt) / l);
            m_fxT += dt;
            if (m_fxT > 0.06f)
            {
                m_fxT = 0.0f;
                const bool fire = m_def->id == BossId::Magma;
                Burst(ctx, static_cast<int>(fire ? ParticleType::Ember : ParticleType::Debris), Vec3(pos.x, m_arena.floorY + 0.1f, pos.z), 3,
                      fire ? 0xFF8A3A : 0x6A5040, 2.5f, 0.12f, 0.7f, 3.0f, 0.5f);
            }
            if (m_t >= m_dur)
            {
                m_target = m_arena.Clamp(pp, radius + 0.4f);
                pos.x = m_target.x, pos.z = m_target.z;
                m_sys->SpawnEruption(Vec3(pos.x, m_arena.floorY, pos.z), 2.1f, 0.9f, Dmg(1.0f), m_def->erupt);
                m_state = St::Act;
                m_t = 0.0f;
                m_dur = 1.3f;
                m_did = false;
            }
        }
        else
        {
            if (m_t > 0.9f)
            {
                m_sink = Approach(m_sink, 0.0f, dt * 3.5f);
                if (!m_did)
                {
                    m_did = true;
                    m_roar = 1.0f;
                    Impact(ctx, 0.0f, 0.0f, 0.6f);
                }
            }
            if (m_t >= m_dur) Enter(St::Recover, 0.9f);
        }
        break;
    case Attack::Dive:
    {
        Vec3 d = m_target - pos;
        d.y = 0.0f;
        const float l = Length(d), step = 24.0f * dt;
        m_hoverTarget = 0.3f;
        if (l > step) pos += d * (step / l);
        if (l <= step || m_t >= m_dur)
        {
            pos.x = m_target.x, pos.z = m_target.z;
            Impact(ctx, 5.5f, 0.6f, 0.6f);
            Enter(St::Recover, 1.5f);
        }
        break;
    }
    case Attack::Beam:
        yaw += (1.0f + 0.25f * m_phase) * dt; // turn with the beam
        if (m_t >= m_dur) Enter(St::Recover, 0.7f);
        break;
    default:
        if (m_t >= m_dur) Enter(St::Recover, 0.6f);
        break;
    }
}

void BossEntity::UpdateSegments()
{
    m_seg[0] = Vec3(pos.x, pos.y + 0.75f, pos.z);
    for (int i = 1; i < SEGS; ++i)
    {
        Vec3 d = m_seg[i - 1] - m_seg[i];
        const float l = Length(d);
        const float spacing = 1.0f;
        if (l > spacing) m_seg[i] += d * ((l - spacing) / l);
        const float hug = m_arena.floorY + 0.55f + 0.22f * std::sin(m_time * 3.0f - i * 0.7f);
        if (i >= 2 && m_seg[i].y > hug) m_seg[i].y = Lerp(m_seg[i].y, hug, 0.15f);
    }
}

void BossEntity::Update(GameContext& ctx, float dt)
{
    m_time += dt;
    m_t += dt;
    const Vec3 pp = ctx.player->Position();
    m_rage = Approach(m_rage, (m_phase - 1) * 0.5f, dt * 0.5f);
    m_flap += dt * (Flies() ? 7.0f + 3.0f * m_rage + (m_state == St::Windup ? 4.0f : 0.0f) : 0.0f);
    m_roar = std::max(0.0f, m_roar - dt * 1.1f);
    m_clink = std::max(0.0f, m_clink - dt);
    m_contactCd = std::max(0.0f, m_contactCd - dt);
    m_stun = std::max(0.0f, m_stun - dt);
    Vec3 to = pp - pos;
    to.y = 0.0f;
    const float wantYaw = Length(to) > 0.05f ? std::atan2(to.x, to.z) : yaw;
    bool track = true;
    float poseTarget = 0.0f;
    m_hoverTarget = BaseHover();

    switch (m_state)
    {
    case St::Intro:
        m_sink = Approach(m_sink, m_t > 0.3f ? 0.0f : 1.0f, dt * 0.75f);
        if (m_sink > 0.05f && m_sink < 0.98f && Rand() < 0.5f)
            Burst(ctx, static_cast<int>(ParticleType::Debris), Vec3(pos.x, m_arena.floorY + 0.2f, pos.z), 3, 0x6A5040, 4.0f, 0.14f, 0.9f,
                  3.0f, radius);
        if (m_t > 1.1f && !m_did)
        {
            m_did = true;
            m_roar = 1.3f;
            PostSound("boss.roar", pos, 1.0f, m_def->id == BossId::Dream ? 1.5f : (m_def->id == BossId::Jungle ? 0.7f : 1.0f));
            ctx.game->AddShake(0.8f);
            Burst(ctx, static_cast<int>(ParticleType::Glow), Center(), 30, m_def->glow, 5.0f, 0.15f, 1.2f, 1.0f, 1.0f);
        }
        if (m_t >= m_dur) Enter(St::Move, 1.0f);
        break;
    case St::Move:
        UpdateMove(dt, pp);
        if (m_t >= m_dur) BeginAttack(ctx);
        break;
    case St::Windup:
        poseTarget = 1.0f;
        switch (m_atk)
        {
        case Attack::Charge:
            if (m_t < m_dur - 0.25f) m_dir = Length(to) > 0.1f ? Normalize(to) : m_dir;
            else track = false;
            if (Rand() < 0.3f)
                Burst(ctx, static_cast<int>(ParticleType::Smoke), Vec3(pos.x, m_arena.floorY + 0.2f, pos.z) - m_dir * radius, 1, 0x8A7E70,
                      1.0f, 0.35f, 0.6f, 0.6f, 0.3f);
            break;
        case Attack::Burrow:
            m_sink = Approach(m_sink, 1.0f, dt / std::max(0.2f, m_dur));
            if (Rand() < 0.6f)
                Burst(ctx, static_cast<int>(ParticleType::Debris), Vec3(pos.x, m_arena.floorY + 0.2f, pos.z), 3, 0x6A5040, 4.0f, 0.14f,
                      0.8f, 3.0f, radius);
            break;
        case Attack::Dive:
            m_hoverTarget = std::max(BaseHover(), m_arena.topY - m_arena.floorY - height - 0.8f);
            if (m_t > m_dur - 0.3f && !m_did)
            {
                m_did = true;
                m_target = m_arena.Clamp(pp, radius + 0.4f);
                const float travel = Length(Vec3(m_target.x - pos.x, 0.0f, m_target.z - pos.z)) / 24.0f;
                m_sys->SpawnEruption(Vec3(m_target.x, m_arena.floorY, m_target.z), 1.8f, 0.3f + travel, Dmg(0.9f), m_def->erupt);
            }
            if (m_did) track = false;
            break;
        case Attack::Slam:
            if (Flies() || m_def->id == BossId::Crystal) m_hoverTarget = BaseHover() + 1.0f;
            break;
        case Attack::Volley:
            if (Rand() < 0.5f) Burst(ctx, static_cast<int>(ParticleType::Glow), Mouth(), 1, m_def->glow, 0.5f, 0.12f, 0.4f, 0.0f, 0.3f);
            break;
        default: break;
        }
        if (m_t >= m_dur) StartAct(ctx);
        break;
    case St::Act:
    case St::Burrowed:
        poseTarget = 1.0f;
        track = m_atk != Attack::Charge && m_atk != Attack::Dive && m_atk != Attack::Beam && m_state != St::Burrowed;
        UpdateAct(ctx, dt, pp);
        break;
    case St::Recover:
        if (m_stun > 0.0f) track = false;
        if (m_atk == Attack::Dive || (m_atk == Attack::Slam && (Flies() || m_def->id == BossId::Crystal))) m_hoverTarget = 0.35f;
        m_lift = Approach(m_lift, 0.0f, dt * 4.0f);
        if (m_t >= m_dur) Enter(St::Move, 1.6f - 0.25f * static_cast<float>(m_phase - 1) + Rand() * 0.6f);
        break;
    case St::Shift:
        m_roar = 1.0f;
        if (!m_did && m_t > 0.35f)
        {
            m_did = true;
            PostSound("boss.roar", pos, 1.0f, 0.8f);
            m_sys->SpawnShockwave(Vec3(pos.x, m_arena.floorY, pos.z), 11.0f, 10.0f, 0.0f, m_def->erupt);
            Burst(ctx, static_cast<int>(ParticleType::Glow), Center(), 40, m_def->glow, 6.0f, 0.16f, 1.3f, 1.5f, 1.2f);
            Burst(ctx, static_cast<int>(ParticleType::Sparkle), Center(), 24, 0xFFFFFF, 5.0f, 0.1f, 1.0f, 2.0f, 1.0f);
        }
        if (m_t >= m_dur) Enter(St::Move, 0.8f);
        break;
    case St::Dying:
        track = false;
        if (Flies()) m_hoverTarget = 0.0f;
        if (m_def->id == BossId::Caves || m_def->id == BossId::Magma) m_sink = Approach(m_sink, m_t > 1.8f ? 0.7f : 0.0f, dt * 0.5f);
        hitFlash = 0.35f + 0.35f * std::sin(m_t * 22.0f);
        m_fxT += dt;
        if (m_fxT > 0.2f)
        {
            m_fxT = 0.0f;
            const Vec3 at = Center() + Vec3(Rand() - 0.5f, Rand() - 0.5f, Rand() - 0.5f) * (radius * 2.0f);
            Burst(ctx, static_cast<int>(ParticleType::Glow), at, 10, m_def->glow, 3.0f, 0.14f, 0.9f, 1.0f, 0.3f);
            Burst(ctx, static_cast<int>(ParticleType::Sparkle), at, 6, 0xFFF4D0, 3.0f, 0.1f, 0.8f, 1.5f, 0.3f);
            PostSound("combat.hit", at, 0.4f, 0.6f + Rand() * 0.3f);
        }
        if (m_t >= m_dur)
        {
            Enter(St::Dead, 0.0f);
            Burst(ctx, static_cast<int>(ParticleType::Glow), Center(), 60, m_def->glow, 7.0f, 0.18f, 1.6f, 2.0f, 1.0f);
            Burst(ctx, static_cast<int>(ParticleType::Sparkle), Center(), 50, 0xFFE08A, 6.0f, 0.12f, 1.8f, 3.0f, 1.0f);
            Burst(ctx, static_cast<int>(ParticleType::Heart), Center(), 12, 0xFF8AB0, 3.0f, 0.2f, 2.0f, 2.0f, 0.6f);
            PostSound("boss.die", pos, 1.0f);
            ctx.game->AddShake(0.9f);
        }
        break;
    case St::Dead: return;
    }

    m_pose = Approach(m_pose, poseTarget, dt * 4.0f);
    if (track) yaw += Clamp(WrapAngle(wantYaw - yaw), -3.0f * dt, 3.0f * dt);
    m_hover = Approach(m_hover, m_hoverTarget, dt * (m_state == St::Intro ? 1.6f : 3.0f));

    // stay inside the arena; a charge that meets the wall ends in a daze (and a few falling rocks)
    if (m_state != St::Dying)
    {
        // bodies don't overlap: outside a charge the boss stops at the player's side instead of walking through
        if (!m_charging && m_state != St::Burrowed && m_sink < 0.4f)
        {
            Vec3 away = pos - pp;
            away.y = 0.0f;
            const float d = Length(away), minD = radius + 0.35f; // still inside the contact reach below
            if (d < minD && pp.y < pos.y + height && pp.y + 1.8f > pos.y)
                pos = pos + (d > 0.01f ? away / d : Vec3(-std::sin(yaw), 0.0f, -std::cos(yaw))) * (minD - d);
        }
        const Vec3 c = m_arena.Clamp(pos, radius + 0.4f);
        const bool hitWall = std::fabs(c.x - pos.x) + std::fabs(c.z - pos.z) > 0.001f;
        pos.x = c.x, pos.z = c.z;
        if (hitWall && m_state == St::Act && m_atk == Attack::Charge)
        {
            m_charging = false;
            Impact(ctx, 0.0f, 0.0f, 0.8f);
            m_stun = 1.8f;
            Enter(St::Recover, 1.8f);
            for (int k = 0; k < 2 + m_phase; ++k)
            {
                Vec3 at(Lerp(m_arena.minX, m_arena.maxX, Rand()), m_arena.floorY, Lerp(m_arena.minZ, m_arena.maxZ, Rand()));
                if (k == 0) at = Vec3(pp.x, m_arena.floorY, pp.z);
                m_sys->SpawnEruption(m_arena.Clamp(at, 1.0f), 1.2f, 1.0f + 0.2f * k, Dmg(0.6f), Fx::Rock);
            }
        }
    }
    pos.y = m_arena.floorY + m_hover + m_lift - m_sink * (height + 0.8f);
    if (m_def->id == BossId::Magma) UpdateSegments();

    // touching the boss hurts
    const bool harmless = m_state == St::Intro || m_state == St::Shift || m_state == St::Dying || m_state == St::Burrowed || m_sink > 0.4f;
    if (!harmless && m_contactCd <= 0.0f)
    {
        bool touch = false;
        Vec3 d = pp - pos;
        d.y = 0.0f;
        if (Length(d) < radius + 0.45f && pp.y < pos.y + height && pp.y + 1.8f > pos.y) touch = true;
        if (m_def->id == BossId::Magma)
            for (int i = 2; i < SEGS && !touch; ++i)
            {
                Vec3 sd = pp + Vec3(0, 0.9f, 0) - m_seg[i];
                const float vy = sd.y;
                sd.y = 0.0f;
                touch = Length(sd) < 0.8f && std::fabs(vy) < 1.3f;
            }
        if (touch)
        {
            ctx.game->HurtPlayer(Dmg(m_charging ? 1.0f : 0.6f), pos, m_charging ? 12.0f : 7.0f);
            m_contactCd = 0.8f;
        }
    }

    // ambient signature effects
    m_fxT += dt;
    if (m_state != St::Dying && m_fxT > 0.09f)
    {
        m_fxT = 0.0f;
        switch (m_def->id)
        {
        case BossId::Magma:
            Burst(ctx, static_cast<int>(ParticleType::Ember), m_seg[static_cast<int>(Rand() * (SEGS - 1))] + Vec3(0, 0.5f, 0), 1, 0xFF8A3A,
                  1.0f, 0.08f, 1.2f, 1.5f, 0.4f);
            break;
        case BossId::Dream:
            Burst(ctx, static_cast<int>(ParticleType::Sparkle), Center() + Vec3(Rand() * 4.0f - 2.0f, 0.0f, Rand() * 2.0f - 1.0f), 1,
                  m_phase >= 3 ? 0x9AB8FF : 0xFFE6F4, 0.3f, 0.08f, 1.5f, -0.4f, 0.2f);
            break;
        case BossId::Crystal:
            if (Rand() < 0.5f)
                Burst(ctx, static_cast<int>(ParticleType::Sparkle), Center() + Vec3(Rand() * 3.0f - 1.5f, Rand(), Rand() * 3.0f - 1.5f), 1,
                      0x9AF0FF, 0.3f, 0.07f, 1.0f, 0.3f, 0.1f);
            break;
        case BossId::Sky:
            if (m_phase >= 2 && Rand() < 0.4f)
                Burst(ctx, static_cast<int>(ParticleType::Mist), Center() + Vec3(Rand() * 4.0f - 2.0f, Rand(), Rand() * 4.0f - 2.0f), 1,
                      0x8A96AA, 0.5f, 0.7f, 1.4f, 0.0f, 0.3f);
            break;
        default:
            if (m_state == St::Move && m_def->id == BossId::Caves && Rand() < 0.35f)
                Burst(ctx, static_cast<int>(ParticleType::Smoke), Vec3(pos.x, m_arena.floorY + 0.1f, pos.z), 1, 0x8A7E70, 0.6f, 0.35f, 0.7f,
                      0.3f, radius);
            break;
        }
    }
}

void BossEntity::OnHit(GameContext& ctx, const DamageInfo& dmg)
{
    if (IsDying()) return;
    if (Invulnerable())
    {
        m_clink = 0.25f;
        Burst(ctx, static_cast<int>(ParticleType::HitSpark), Center(), 6, 0xE0E8FF, 4.0f, 0.06f, 0.25f, 0.5f, 0.3f);
        PostSound("combat.hit", Center(), 0.5f, 1.8f);
        return;
    }
    float amount = dmg.amount;
    if (m_stun > 0.0f) amount *= 1.5f; // dazed: hits land harder
    health -= amount;
    hitFlash = 1.0f;
    Burst(ctx, static_cast<int>(ParticleType::HitSpark), dmg.fromPlayer ? Center() + Normalize(dmg.from - Center()) * radius : Center(),
          8, m_def->glow, 5.0f, 0.07f, 0.3f, 0.5f, 0.3f);
    if (Rand() < 0.3f) PostSound("mob.hurt", Center(), 0.7f, 0.5f);
    const float frac = health / maxHealth;
    if (health <= 0.0f)
    {
        health = 0.0f;
        Enter(St::Dying, 3.2f);
        m_charging = false;
        m_lift = 0.0f;
        m_sys->ClearFx();
        PostSound("boss.roar", pos, 1.0f, 0.6f);
        ctx.game->AddShake(1.0f);
        return;
    }
    const int want = frac <= 0.33f ? 3 : (frac <= 0.66f ? 2 : 1);
    if (want > m_phase)
    {
        m_phase = want;
        health = std::max(health, maxHealth * (m_phase == 2 ? 0.6f : 0.28f)); // a phase never skips the next one
        m_charging = false;
        m_lift = 0.0f;
        m_stun = 0.0f;
        if (m_sink > 0.0f && m_def->id != BossId::Caves && m_def->id != BossId::Magma) m_sink = 0.0f;
        Enter(St::Shift, 2.2f);
        m_sys->OnBossPhase(ctx, m_phase);
    }
}

// =============================================================================================
// Models
// =============================================================================================
void BossEntity::Draw(const GameContext& ctx, RenderList& out) const
{
    (void)ctx;
    if (m_state == St::Dead) return;
    const float t = m_time;
    switch (m_def->id)
    {
    case BossId::Caves: DrawMole(out, t); break;
    case BossId::Crystal: DrawWarden(out, t); break;
    case BossId::Jungle: DrawColossus(out, t); break;
    case BossId::Magma: DrawWyrm(out, t); break;
    case BossId::Dream: DrawMoth(out, t); break;
    default: DrawRoc(out, t); break;
    }
    DrawTelegraphs(out, t);
}

void BossEntity::DrawTelegraphs(RenderList& out, float t) const
{
    const float fy = m_arena.floorY + 0.04f;
    // the charge lane: a flashing strip on the floor from the boss to the wall
    if (m_state == St::Windup && m_atk == Attack::Charge)
    {
        const float k = Saturate(m_t / m_dur);
        float len = 0.0f;
        Vec3 p(pos.x, fy, pos.z);
        while (len < 30.0f && m_arena.Inside(Vec3(p.x, m_arena.floorY, p.z), 0.2f)) p += m_dir * 0.5f, len += 0.5f;
        const Vec3 mid = Vec3(pos.x, fy, pos.z) + m_dir * (len * 0.5f);
        const float flash = 0.5f + 0.5f * std::sin(t * (10.0f + 20.0f * k));
        const Mat34 m = Mat34::Translate(mid) * Mat34::RotateY(std::atan2(m_dir.x, m_dir.z));
        RenderBox& b = PushGlow(out.boxes, m, Vec3(), Vec3(radius * 1.6f, 0.04f, len), 0xFF5A3A, 0.3f + 0.5f * flash * k, 0.18f + 0.25f * k);
        b.pixelDensity = 2.0f;
        for (int e = -1; e <= 1; e += 2)
            PushGlow(out.boxes, m, Vec3(e * radius * 0.8f, 0.01f, 0.0f), Vec3(0.08f, 0.05f, len), 0xFF8A5A, 0.8f * k, 0.8f);
    }
    // a churning mound follows a burrowed boss
    if (m_state == St::Burrowed || (m_atk == Attack::Burrow && m_state == St::Act && m_sink > 0.5f))
    {
        const bool fire = m_def->id == BossId::Magma;
        for (int k = 0; k < 7; ++k)
        {
            const float a = k * 0.9f + t * 3.0f;
            const float r = 0.4f + 0.45f * static_cast<float>(k % 3);
            const Mat34 m = Mat34::Translate(Vec3(pos.x + std::cos(a) * r, fy + 0.15f + 0.1f * std::sin(t * 9.0f + k), pos.z + std::sin(a) * r)) *
                            Mat34::RotateY(a) * Mat34::RotateX(0.4f * k);
            if (fire) PushGlow(out.boxes, m, Vec3(), Vec3(0.35f, 0.3f, 0.35f), k % 2 ? 0xFF7A2A : 0x3A2A28, k % 2 ? 0.7f : 0.0f);
            else PushBox(out.boxes, m, Vec3(), Vec3(0.4f, 0.32f, 0.4f), Col(k % 2 ? 0x6A5040 : 0x54402F));
        }
    }
    // dazed: little stars circling the head
    if (m_stun > 0.0f && m_state == St::Recover)
        for (int k = 0; k < 4; ++k)
        {
            const float a = t * 4.0f + k * (PI * 0.5f);
            const Vec3 c = pos + Vec3(std::cos(a) * 0.8f, height + 0.4f + 0.1f * std::sin(t * 6.0f + k), std::sin(a) * 0.8f);
            PushGlow(out.boxes, Mat34::Translate(c) * Mat34::RotateY(t * 5.0f) * Mat34::RotateZ(PI * 0.25f), Vec3(), Vec3(0.16f, 0.16f, 0.05f),
                     0xFFE65A, 0.9f);
        }
    // invulnerable flicker
    if (m_clink > 0.0f)
        PushGlow(out.boxes, Mat34::Translate(Center()), Vec3(), Vec3(radius * 2.2f, height * 1.05f, radius * 2.2f), 0xE0E8FF, 0.4f, 0.12f * m_clink * 4.0f)
            .pixelDensity = 0.0f;
}

void BossEntity::DrawMole(RenderList& out, float t) const
{
    Painter P{out.boxes, hitFlash};
    const bool charge = m_atk == Attack::Charge && (m_state == St::Windup || m_state == St::Act);
    const float lean = charge ? 0.28f * m_pose : 0.0f;
    const float bob = 0.05f * std::sin(m_walk * 2.0f);
    const float s = 1.0f + 0.06f * static_cast<float>(m_phase - 1);
    const float die = m_state == St::Dying ? Saturate(m_t / m_dur) : 0.0f;
    const Mat34 root = Mat34::Translate(pos + Vec3(0, bob, 0)) * Mat34::RotateY(yaw) * Mat34::RotateZ(0.5f * die) *
                       Mat34::Scale(Vec3(s, s, s)) * Mat34::RotateX(lean);
    const uint32_t fur = MixRgb(0x5E463A, 0x6A3A30, m_rage), furDark = 0x47342B, furLight = 0x8E6E5A, pink = 0xE68CA0;
    P.Box(root, {0, 1.05f, 0}, {2.2f, 1.7f, 2.5f}, fur);
    P.Box(root, {0, 1.92f, -0.25f}, {1.7f, 0.3f, 1.7f}, furDark);
    P.Box(root, {0, 0.88f, 1.22f}, {1.5f, 1.1f, 0.12f}, furLight);
    if (m_phase >= 2) // bristling back fur
        for (int k = -1; k <= 1; ++k) P.Box(root * Mat34::Translate({0.5f * k, 2.05f, -0.6f}) * Mat34::RotateX(-0.5f), {0, 0.1f, 0}, {0.18f, 0.35f, 0.18f}, furDark);

    const float nod = -0.2f * m_roar + 0.3f * lean + 0.05f * std::sin(t * 1.7f);
    const Mat34 head = root * Mat34::Translate({0, 1.3f, 1.3f}) * Mat34::RotateX(nod);
    P.Box(head, {0, 0, 0.1f}, {1.4f, 1.1f, 1.0f}, MixRgb(0x6A4C40, 0x744036, m_rage));
    P.Box(head, {0, -0.15f, 0.72f}, {0.72f, 0.55f, 0.5f}, pink);
    for (int k = 0; k < 8; ++k) // the star nose
    {
        const float a = k * (PI * 0.25f);
        const float wig = 0.06f * std::sin(t * 7.0f + k * 1.3f);
        P.Box(head * Mat34::Translate({std::cos(a) * 0.22f, -0.15f + std::sin(a) * 0.22f, 1.0f}) * Mat34::RotateZ(a), {0, 0, 0.08f + wig},
              {0.11f, 0.11f, 0.26f}, 0xF4A6B5);
    }
    for (int e = -1; e <= 1; e += 2)
    {
        if (m_phase >= 3) P.Glow(head, {e * 0.38f, 0.2f, 0.61f}, {0.15f, 0.12f, 0.06f}, 0xFF4A3A, 0.95f);
        else P.Box(head, {e * 0.38f, 0.2f, 0.61f}, {0.13f, 0.13f, 0.06f}, 0x151010);
    }
    if (m_roar > 0.1f) P.Box(head, {0, -0.47f, 0.62f}, {0.5f, 0.22f * std::min(1.0f, m_roar), 0.08f}, 0x401818);
    // crown with a ruby and a little miner's lantern
    P.Box(head, {0, 0.66f, 0.1f}, {1.0f, 0.22f, 0.86f}, 0xE8B83A);
    for (int a = -1; a <= 1; a += 2)
        for (int b = -1; b <= 1; b += 2) P.Box(head, {a * 0.38f, 0.88f, 0.1f + b * 0.33f}, {0.16f, 0.3f, 0.16f}, 0xF2C85B);
    P.Glow(head, {0, 0.68f, 0.55f}, {0.2f, 0.16f, 0.06f}, 0xFF3050, 0.4f + 0.5f * m_rage);
    P.Box(head, {0.48f, 0.82f, 0.1f}, {0.24f, 0.08f, 0.24f}, 0x3A3A40);
    P.Glow(head, {0.48f, 0.98f, 0.1f}, {0.18f, 0.24f, 0.18f}, 0xFFD070, 0.9f);
    PushLight(out, head.Point({0.48f, 1.05f, 0.4f}), 8.0f, LightRgb(0xFFC060, 1.8f), 0.12f);

    // digging arms with big pale paws and ivory claws
    for (int side = -1; side <= 1; side += 2)
    {
        float swing;
        const bool windup = m_state == St::Windup || m_state == St::Act;
        if (windup && m_atk == Attack::Slam) swing = -2.5f * m_pose;
        else if (m_state == St::Burrowed || (windup && m_atk == Attack::Burrow)) swing = -1.0f + 0.9f * std::sin(t * 18.0f + side);
        else if (windup && m_atk == Attack::Volley) swing = side == 1 ? (m_state == St::Act ? -1.8f : 1.2f * m_pose) : -0.4f;
        else if (charge) swing = -1.4f;
        else if (m_state == St::Intro || m_state == St::Shift) swing = -2.2f + 0.3f * std::sin(t * 10.0f + side);
        else swing = 0.45f * std::sin(m_walk * 2.0f + side * 1.5f) - 0.6f;
        const Mat34 sh = root * Mat34::Translate({side * 1.05f, 1.15f, 0.85f}) * Mat34::RotateX(swing) * Mat34::RotateZ(side * 0.25f);
        P.Box(sh, {0, -0.4f, 0}, {0.6f, 0.9f, 0.6f}, fur);
        const Mat34 paw = sh * Mat34::Translate({0, -0.9f, 0.1f});
        P.Box(paw, {0, 0, 0.1f}, {0.95f, 0.26f, 0.8f}, 0xE8B0A0);
        for (int c = 0; c < 4; ++c)
        {
            const Vec3 cp(-0.33f + c * 0.22f, -0.02f, 0.66f), cs(0.12f, 0.12f, 0.52f);
            if (m_phase >= 3) P.Glow(paw, cp, cs, 0xFF9A40, 0.6f);
            else P.Box(paw, cp, cs, 0xF4EAD0);
        }
    }
    for (int side = -1; side <= 1; side += 2)
        P.Box(root, {side * 0.75f, 0.3f + 0.1f * std::max(0.0f, std::sin(m_walk * 2.0f + side)), -0.85f}, {0.6f, 0.6f, 0.8f}, furDark);
    P.Box(root * Mat34::Translate({0, 0.55f, -1.3f}) * Mat34::RotateY(0.3f * std::sin(t * 3.0f)), {0, 0, -0.2f}, {0.2f, 0.2f, 0.45f}, pink);
}

void BossEntity::DrawWarden(RenderList& out, float t) const
{
    Painter P{out.boxes, hitFlash};
    const float die = m_state == St::Dying ? Saturate(m_t / m_dur) : 0.0f;
    const Mat34 root = Mat34::Translate(pos + Vec3(0, 0.08f * std::sin(t * 1.6f), 0)) * Mat34::RotateY(yaw) * Mat34::RotateZ(0.4f * die);
    const uint32_t stone = 0xE6ECF4, stoneDark = 0xB4C0D4, cyan = 0x6FE3FF, violet = 0xB98CFF, pink = 0xFF8CD8;
    const uint32_t accent = m_phase == 1 ? cyan : (m_phase == 2 ? violet : pink);
    const float spin = t * (0.7f + m_rage);
    const float pulse = 0.7f + 0.3f * std::sin(t * 4.0f);
    const Mat34 cone = root * Mat34::RotateY(PI * 0.25f + spin * 0.3f);
    P.Glow(cone, {0, 0.22f, 0}, {0.35f, 0.5f, 0.35f}, accent, 0.55f);
    P.Box(cone, {0, 0.72f, 0}, {0.75f, 0.55f, 0.75f}, stoneDark);
    P.Box(cone, {0, 1.08f, 0}, {1.05f, 0.3f, 1.05f}, stone);
    P.Box(root, {0, 1.65f, 0}, {1.5f, 0.95f, 1.0f}, stone);
    for (int a = -1; a <= 1; a += 2)
        for (int b = -1; b <= 1; b += 2) P.Glow(root, {a * 0.72f, 1.65f, b * 0.47f}, {0.1f, 0.97f, 0.1f}, accent, 0.35f);
    const Mat34 core = root * Mat34::Translate({0, 1.65f, 0.55f}) * Mat34::RotateZ(PI * 0.25f + spin);
    P.Glow(core, {}, {0.42f, 0.42f, 0.42f}, m_phase >= 3 ? 0xFFF4FF : violet, pulse);
    if (m_phase >= 3) // cracks of light across the chest
        for (int k = 0; k < 3; ++k) P.Glow(root * Mat34::RotateZ(0.6f * k - 0.6f), {0.3f * (k - 1), 1.65f, 0.51f}, {0.06f, 0.7f, 0.03f}, 0xFFF4FF, 0.8f);
    for (int side = -1; side <= 1; side += 2)
    {
        const Mat34 pd = root * Mat34::Translate({side * 1.0f, 2.1f, 0}) * Mat34::RotateZ(-side * 0.35f);
        P.Glow(pd, {}, {0.75f, 0.45f, 0.85f}, accent, 0.25f);
        P.Glow(pd, {side * 0.1f, 0.45f, 0}, {0.18f, 0.6f, 0.18f}, accent, 0.6f);
    }
    const Mat34 head = root * Mat34::Translate({0, 2.45f, 0.05f}) * Mat34::RotateX(-0.2f * m_roar);
    P.Box(head, {}, {0.7f, 0.65f, 0.7f}, stone);
    P.Glow(head, {0, 0.05f, 0.36f}, {0.52f, 0.1f, 0.04f}, accent, 0.95f);
    P.Glow(head, {0, -0.1f, 0.36f}, {0.1f, 0.26f, 0.04f}, accent, 0.95f);
    for (int k = -1; k <= 1; ++k)
        P.Glow(head * Mat34::Translate({k * 0.22f, 0.32f, 0}) * Mat34::RotateZ(-k * 0.5f), {0, 0.22f, 0}, {0.12f, 0.5f - 0.1f * std::abs(k), 0.12f},
               accent, 0.7f);
    const bool raise = m_state == St::Windup || m_state == St::Act;
    for (int side = -1; side <= 1; side += 2)
    {
        const float r = raise ? m_pose : 0.0f;
        const Vec3 hp(side * (1.35f + 0.2f * r), 1.25f + 0.15f * std::sin(t * 2.0f + side) + 1.1f * r, 0.3f + 0.3f * r);
        const Mat34 hand = root * Mat34::Translate(hp) * Mat34::RotateY(PI * 0.25f) * Mat34::RotateX(0.3f * side);
        P.Box(hand, {}, {0.45f, 0.55f, 0.45f}, stone);
        P.Glow(hand, {0, -0.36f, 0}, {0.22f, 0.22f, 0.22f}, accent, 0.6f);
    }
    const int n = 6 + 2 * (m_phase - 1);
    const float gather = m_state == St::Intro ? 1.0f + 3.0f * (1.0f - Saturate(m_t / 2.2f)) : (m_state == St::Dying ? 1.0f + 2.0f * die : 1.0f);
    for (int k = 0; k < n; ++k)
    {
        const float a = t * (1.1f + 0.8f * m_rage) + k * 2.0f * PI / n;
        const float r = (1.9f + 0.2f * std::sin(t + k)) * gather;
        const Vec3 sp = pos + Vec3(std::cos(a) * r, 1.7f + 0.45f * std::sin(t * 2.0f + k * 1.3f), std::sin(a) * r);
        const uint32_t c = (k % 3 == 0) ? cyan : ((k % 3 == 1 || m_phase == 1) ? violet : pink);
        P.Glow(Mat34::Translate(sp) * Mat34::RotateY(-a) * Mat34::RotateZ(0.4f * std::sin(t + k)), {}, {0.16f, 0.48f, 0.16f}, c, 0.8f);
    }
    PushLight(out, root.Point({0, 1.7f, 0.6f}), 10.0f, LightRgb(accent, 2.4f * pulse));
}

void BossEntity::DrawColossus(RenderList& out, float t) const
{
    Painter P{out.boxes, hitFlash};
    const float die = m_state == St::Dying ? Saturate(m_t / m_dur) : 0.0f;
    const float crouch = m_state == St::Intro ? 1.0f - SmoothStep(0.2f, 2.2f, m_t) : 0.25f * die;
    const float stomp = m_state == St::Move ? 0.05f * std::fabs(std::sin(m_walk)) : 0.0f;
    const Mat34 root = Mat34::Translate(pos + Vec3(0, stomp, 0)) * Mat34::RotateY(yaw) * Mat34::RotateX(0.3f * die);
    const uint32_t stone = 0x8A9080, stoneDark = 0x6E7466, moss = 0x4F8A3C, leaves = 0x3F7A34, vine = 0x4E8C3A;
    const uint32_t eye = m_phase >= 3 ? 0xFF8A3A : 0x7CFF8A;
    const float eyeOn = m_state == St::Intro ? Saturate((m_t - 0.6f) / 0.5f) : (1.0f - die);
    const bool act = m_state == St::Windup || m_state == St::Act;
    for (int side = -1; side <= 1; side += 2)
    {
        const float swing = m_state == St::Move ? 0.35f * std::sin(m_walk + (side > 0 ? 0.0f : PI)) : 0.0f;
        const Mat34 leg = root * Mat34::Translate({side * 0.65f, 1.55f - crouch * 0.5f, 0}) * Mat34::RotateX(swing - crouch * 0.6f);
        P.Box(leg, {0, -0.75f, 0}, {0.85f, 1.5f, 0.85f}, stone);
        P.Box(leg, {0, -1.45f, 0.12f}, {1.0f, 0.3f, 1.2f}, stoneDark);
        P.Box(leg, {0, -0.05f, 0}, {0.9f, 0.14f, 0.9f}, moss);
    }
    const float bodyLean = (act && m_atk == Attack::Slam) ? 0.25f * m_pose : 0.0f;
    const Mat34 body = root * Mat34::Translate({0, 1.65f - crouch * 0.7f, 0}) * Mat34::RotateX(bodyLean + crouch * 0.4f);
    P.Box(body, {}, {1.6f, 0.5f, 1.0f}, stoneDark);
    P.Box(body, {0, 1.05f, 0}, {2.6f, 1.7f, 1.5f}, stone);
    P.Box(body, {0, 1.05f, -0.7f}, {2.2f, 1.4f, 0.2f}, stoneDark);
    // the chest rune
    const float rp = (0.6f + 0.4f * std::sin(t * 2.0f)) * eyeOn;
    P.Glow(body, {0, 1.15f, 0.76f}, {0.14f, 0.6f, 0.04f}, eye, rp);
    P.Glow(body, {0, 1.15f, 0.76f}, {0.6f, 0.14f, 0.04f}, eye, rp);
    for (int k = 0; k < 4; ++k)
    {
        const float a = k * (PI * 0.5f) + PI * 0.25f;
        P.Glow(body, {std::cos(a) * 0.36f, 1.15f + std::sin(a) * 0.36f, 0.76f}, {0.1f, 0.1f, 0.04f}, eye, rp);
    }
    // mossy shoulders, bushes and flowers (more bloom when angry)
    for (int side = -1; side <= 1; side += 2)
    {
        P.Box(body, {side * 0.95f, 1.95f, 0}, {1.05f, 0.3f, 1.45f}, moss);
        P.Box(body, {side * 1.0f, 2.3f, -0.2f}, {0.65f, 0.5f, 0.65f}, leaves, BOX_WAVING);
        P.Box(body, {side * 0.7f, 2.2f, 0.35f}, {0.45f, 0.35f, 0.45f}, 0x5EA548, BOX_WAVING);
        const int flowers = 2 + 2 * m_phase;
        for (int k = 0; k < flowers; ++k)
        {
            const float fx = side * (0.55f + 0.18f * static_cast<float>(k % 3)), fz = -0.55f + 0.24f * static_cast<float>(k);
            const uint32_t pc = (k % 3 == 0) ? 0xF4A6B5 : (k % 3 == 1 ? 0xFBE29A : 0xC9B6F0);
            P.Box(body, {fx, 2.16f + 0.06f * static_cast<float>(k % 2), fz}, {0.2f, 0.12f, 0.2f}, pc);
            P.Box(body, {fx, 2.22f + 0.06f * static_cast<float>(k % 2), fz}, {0.08f, 0.06f, 0.08f}, 0xFFE070);
        }
    }
    const Mat34 head = body * Mat34::Translate({0, 2.15f, 0.45f}) * Mat34::RotateX(-0.25f * m_roar);
    P.Box(head, {}, {1.0f, 0.85f, 0.9f}, MixRgb(0x7A8070, 0x8A7060, m_rage * 0.5f));
    P.Box(head, {0, 0.27f, 0.42f}, {1.1f, 0.2f, 0.3f}, stoneDark);
    for (int e = -1; e <= 1; e += 2) P.Glow(head, {e * 0.24f, 0.02f, 0.46f}, {0.22f, 0.12f, 0.04f}, eye, eyeOn);
    if (m_roar > 0.1f) P.Box(head, {0, -0.25f, 0.46f}, {0.5f, 0.16f * std::min(1.0f, m_roar), 0.04f}, 0x1A2018);
    for (int k = -1; k <= 1; ++k)
        P.Box(head * Mat34::Translate({k * 0.3f, 0.5f, -0.05f}) * Mat34::RotateZ(-k * 0.4f), {0, 0.12f, 0}, {0.45f, 0.35f, 0.5f}, 0x5EA548, BOX_WAVING);
    for (int side = -1; side <= 1; side += 2)
    {
        float sw;
        if (act && m_atk == Attack::Slam) sw = m_state == St::Act ? Lerp(-2.8f, 0.3f, Saturate(m_t / m_dur)) : -2.8f * m_pose;
        else if (act && m_atk == Attack::Volley) sw = side > 0 ? (m_state == St::Act ? -2.0f : -0.8f * m_pose) : 0.1f;
        else if (act && (m_atk == Attack::Erupt || m_atk == Attack::Summon)) sw = -1.2f * m_pose;
        else if (act && m_atk == Attack::Charge) sw = -1.3f;
        else if (m_state == St::Shift) sw = -2.6f + 0.2f * std::sin(t * 8.0f);
        else sw = (m_state == St::Move ? 0.35f * std::sin(m_walk + (side > 0 ? PI : 0.0f)) : 0.05f * std::sin(t)) + crouch * 0.8f;
        const Mat34 arm = body * Mat34::Translate({side * 1.6f, 1.75f, 0}) * Mat34::RotateX(sw) * Mat34::RotateZ(side * 0.12f);
        P.Box(arm, {0, -0.65f, 0}, {0.78f, 1.3f, 0.78f}, stone);
        const Mat34 fore = arm * Mat34::Translate({0, -1.3f, 0}) * Mat34::RotateX(-0.35f);
        P.Box(fore, {0, -0.5f, 0}, {0.72f, 1.0f, 0.72f}, stoneDark);
        P.Box(fore, {0, -1.25f, 0.05f}, {1.1f, 0.95f, 1.1f}, stone);
        P.Box(fore, {0, -0.85f, 0.05f}, {1.15f, 0.12f, 1.15f}, moss);
        P.Box(arm, {side * 0.42f, -0.95f, 0.2f}, {0.07f, 1.1f, 0.07f}, vine, BOX_WAVING);
        P.Box(arm, {-side * 0.2f, -0.8f, -0.42f}, {0.07f, 0.9f, 0.07f}, vine, BOX_WAVING);
        if (m_phase >= 3)
            for (int k = 0; k < 3; ++k)
                P.Box(fore * Mat34::Translate({side * 0.36f, -0.2f - 0.3f * k, 0}) * Mat34::RotateZ(side * 0.9f), {0, 0.12f, 0}, {0.1f, 0.3f, 0.1f}, 0x5A2A1A);
    }
    if (eyeOn > 0.0f) PushLight(out, body.Point({0, 1.2f, 1.4f}), 9.0f, LightRgb(eye, 1.8f * eyeOn));
}

void BossEntity::DrawWyrm(RenderList& out, float t) const
{
    Painter P{out.boxes, hitFlash};
    const uint32_t basalt = 0x35292A, basaltDark = 0x231A1B, ember = 0xFFB040;
    const uint32_t lava = m_phase >= 3 ? 0xFFD070 : (m_phase == 2 ? 0xFF9A3A : 0xFF7A2A);
    const float glowK = 0.55f + 0.3f * m_rage + 0.15f * std::sin(t * 5.0f);
    for (int i = SEGS - 1; i >= 1; --i)
    {
        const Vec3 a = m_seg[i], b = m_seg[i - 1];
        if (a.y < m_arena.floorY - 1.4f) continue; // underground
        const Vec3 d = b - a;
        const float yawS = std::atan2(d.x, d.z), pitch = -std::atan2(d.y, std::sqrt(d.x * d.x + d.z * d.z) + 1e-4f);
        const float sz = 1.15f - 0.065f * static_cast<float>(i);
        const Mat34 m = Mat34::Translate(a) * Mat34::RotateY(yawS) * Mat34::RotateX(pitch);
        P.Box(m, {}, {sz, sz * 0.8f, 1.05f}, basalt);
        P.Box(m, {0, sz * 0.43f, 0}, {sz * 0.62f, 0.12f, 0.75f}, basaltDark);
        if (i % 2 == 0) P.Box(m, {0, sz * 0.5f + 0.17f, -0.1f}, {0.14f, 0.36f, 0.5f}, basaltDark);
        P.Glow(m, {0, -sz * 0.38f, 0}, {sz * 0.72f, 0.08f, 0.9f}, lava, glowK);
        for (int side = -1; side <= 1; side += 2) P.Glow(m, {side * sz * 0.5f, 0.02f, 0}, {0.05f, sz * 0.26f, 0.85f}, lava, glowK * 0.8f);
        if (m_phase >= 2 && i % 3 == 1) P.Glow(m, {0, sz * 0.5f + 0.4f, -0.1f}, {0.1f, 0.25f, 0.3f}, ember, 0.9f); // dorsal flames
        if (i == SEGS - 1) P.Glow(m, {0, 0, -0.7f}, {0.3f, 0.3f, 0.5f}, ember, 0.9f);
    }
    if (m_seg[0].y < m_arena.floorY - 1.2f) return;
    const bool act = m_state == St::Windup || m_state == St::Act;
    const float rear = act && m_atk == Attack::Slam ? 0.5f * m_pose : 0.0f;
    const float die = m_state == St::Dying ? Saturate(m_t / m_dur) : 0.0f;
    const Mat34 head = Mat34::Translate(m_seg[0]) * Mat34::RotateY(yaw) * Mat34::RotateZ(0.6f * die) * Mat34::RotateX(-0.25f * m_roar - rear);
    P.Box(head, {0, 0.1f, 0.1f}, {1.25f, 0.85f, 1.3f}, basalt);
    P.Box(head, {0, 0.05f, 0.95f}, {0.9f, 0.5f, 0.7f}, basalt);
    const float open = Saturate(m_roar + (act && m_atk == Attack::Volley ? m_pose : 0.0f));
    const Mat34 jaw = head * Mat34::Translate({0, -0.25f, 0.2f}) * Mat34::RotateX(0.55f * open);
    P.Box(jaw, {0, -0.08f, 0.55f}, {0.95f, 0.22f, 1.1f}, basaltDark);
    P.Glow(jaw, {0, 0.05f, 0.55f}, {0.7f, 0.04f, 0.8f}, lava, glowK * (0.3f + open));
    for (int k = -1; k <= 1; k += 2)
    {
        P.Box(head, {k * 0.32f, -0.22f, 1.2f}, {0.08f, 0.16f, 0.08f}, 0xF0E6D0);
        P.Box(head, {k * 0.15f, -0.22f, 1.25f}, {0.07f, 0.14f, 0.07f}, 0xF0E6D0);
        P.Glow(head, {k * 0.45f, 0.32f, 0.62f}, {0.12f, 0.14f, 0.22f}, m_phase >= 3 ? 0xFFFFC0 : 0xFFE070, 1.0f);
        const Mat34 h = head * Mat34::Translate({k * 0.42f, 0.5f, -0.1f}) * Mat34::RotateX(-0.7f) * Mat34::RotateZ(k * 0.3f);
        P.Box(h, {0, 0.35f, 0}, {0.18f, 0.7f, 0.18f}, 0x1A1414);
        P.Glow(h, {0, 0.75f, 0}, {0.12f, 0.14f, 0.12f}, ember, 0.8f);
    }
    P.Glow(head, {0, 0.54f, 0.1f}, {0.25f, 0.06f, 1.0f}, lava, glowK);
    PushLight(out, m_seg[0] + Vec3(0, 0.6f, 0), 10.0f, LightRgb(0xFF7A2A, 2.6f * glowK), 0.25f);
    PushLight(out, m_seg[SEGS / 2] + Vec3(0, 0.7f, 0), 8.0f, LightRgb(0xFF6020, 1.6f), 0.25f);
}

void BossEntity::DrawMoth(RenderList& out, float t) const
{
    Painter P{out.boxes, hitFlash};
    const float die = m_state == St::Dying ? Saturate(m_t / m_dur) : 0.0f;
    const Mat34 root = Mat34::Translate(pos + Vec3(0, 0.8f, 0)) * Mat34::RotateY(yaw) * Mat34::RotateZ(0.7f * die) * Mat34::RotateX(-0.12f);
    const uint32_t wing = MixRgb(0xF6C6E0, 0x3A3A8C, Saturate(m_rage * 2.0f - 1.0f));
    const uint32_t wing2 = MixRgb(0xBFE0FF, 0x5A4AA8, Saturate(m_rage * 2.0f - 1.0f));
    const uint32_t eye = m_phase >= 3 ? 0xFF6FA8 : 0xFFE58A;
    P.Box(root, {}, {1.0f, 0.95f, 1.1f}, 0xF2E8FF);
    P.Box(root, {0, 0.15f, 0.42f}, {1.25f, 0.42f, 0.5f}, 0xFFFFFF);
    const Mat34 abd = root * Mat34::Translate({0, -0.1f, -0.55f}) * Mat34::RotateX(0.25f + 0.08f * std::sin(t * 2.0f));
    P.Box(abd, {0, 0, -0.75f}, {0.85f, 0.8f, 1.5f}, 0xB9A3E8);
    for (int k = 0; k < 3; ++k) P.Box(abd, {0, 0, -0.35f - 0.4f * k}, {0.88f, 0.83f, 0.12f}, 0x8E78C8);
    const Mat34 head = root * Mat34::Translate({0, 0.05f, 0.75f}) * Mat34::RotateX(-0.2f * m_roar);
    P.Box(head, {}, {0.75f, 0.65f, 0.55f}, 0xE8DEFA);
    for (int e = -1; e <= 1; e += 2)
    {
        P.Glow(head, {e * 0.27f, 0.02f, 0.2f}, {0.26f, 0.3f, 0.22f}, eye, 0.9f);
        const Mat34 ant = head * Mat34::Translate({e * 0.15f, 0.3f, 0.2f}) * Mat34::RotateX(-0.9f) * Mat34::RotateZ(e * 0.35f);
        P.Box(ant, {0, 0.45f, 0}, {0.05f, 0.9f, 0.05f}, 0xD8C8F0);
        for (int b = 0; b < 4; ++b) P.Box(ant, {0, 0.25f + 0.17f * b, 0}, {0.32f - 0.05f * b, 0.03f, 0.06f}, 0xEDE2FF);
    }
    for (int k = -2; k <= 2; ++k) // a crown of tiny stars
        P.Glow(head * Mat34::Translate({k * 0.16f, 0.42f + 0.06f * (2 - std::abs(k)), 0}) * Mat34::RotateZ(PI * 0.25f + t), {}, {0.09f, 0.09f, 0.04f},
               0xFFF0A0, 0.9f);
    const bool act = m_state == St::Windup || m_state == St::Act;
    const float gustPose = act && m_atk == Attack::Gust ? m_pose : 0.0f;
    const float flap = 0.55f * std::sin(m_flap) + 0.15f - 0.6f * gustPose;
    for (int side = -1; side <= 1; side += 2)
    {
        const Mat34 up = root * Mat34::Translate({side * 0.45f, 0.25f, 0.2f}) * Mat34::RotateZ(side * flap) * Mat34::RotateY(-side * 0.15f);
        P.Box(up, {side * 1.3f, 0, -0.1f}, {2.5f, 0.05f, 1.7f}, wing);
        P.Box(up, {side * 1.3f, 0.01f, 0.72f}, {2.5f, 0.06f, 0.22f}, MixRgb(wing, 0x6A4A9A, 0.4f));
        P.Glow(up, {side * 1.55f, 0.04f, -0.1f}, {0.48f, 0.06f, 0.48f}, 0xFFE58A, 0.5f + 0.4f * m_rage);
        P.Box(up, {side * 1.55f, 0.06f, -0.1f}, {0.22f, 0.06f, 0.22f}, 0x7A5ACF);
        for (int k = 0; k < 3; ++k)
            P.Glow(up, {side * (0.7f + 0.75f * k), 0.04f, -0.75f + 0.1f * k}, {0.1f, 0.05f, 0.1f}, 0xFFFFFF, 0.6f + 0.4f * std::sin(t * 3 + k));
        const Mat34 lo = root * Mat34::Translate({side * 0.4f, 0.0f, -0.3f}) * Mat34::RotateZ(side * (0.55f * std::sin(m_flap - 0.5f) + 0.1f)) *
                         Mat34::RotateY(side * 0.35f);
        P.Box(lo, {side * 0.95f, 0, -0.35f}, {1.9f, 0.05f, 1.3f}, wing2);
        P.Glow(lo, {side * 1.1f, 0.04f, -0.45f}, {0.3f, 0.06f, 0.3f}, 0xC8A0FF, 0.6f);
    }
    for (int k = 0; k < 3; ++k)
        for (int side = -1; side <= 1; side += 2) P.Box(root, {side * 0.3f, -0.6f, 0.3f - 0.3f * k}, {0.05f, 0.4f, 0.05f}, 0xC8B8E0);
    PushLight(out, root.Point({0, 0, 0.4f}), 11.0f, LightRgb(m_phase >= 3 ? 0x8A7AFF : 0xE0C0FF, 2.0f));
}

void BossEntity::DrawRoc(RenderList& out, float t) const
{
    Painter P{out.boxes, hitFlash};
    const bool act = m_state == St::Windup || m_state == St::Act;
    const bool diving = m_atk == Attack::Dive && m_state == St::Act;
    const float die = m_state == St::Dying ? Saturate(m_t / m_dur) : 0.0f;
    const Mat34 root = Mat34::Translate(pos + Vec3(0, 0.9f, 0)) * Mat34::RotateY(yaw) * Mat34::RotateZ(0.7f * die) *
                       Mat34::RotateX(diving ? 0.5f : -0.08f);
    const uint32_t slate = MixRgb(0x6F84A6, 0x4A5A7E, m_rage), light = 0xDCE4EE, storm = 0x3E5A8A;
    P.Box(root, {}, {1.3f, 1.1f, 2.2f}, slate);
    P.Box(root, {0, -0.35f, 0.1f}, {1.1f, 0.6f, 1.8f}, light);
    P.Box(root, {0, 0.05f, 1.0f}, {1.35f, 0.8f, 0.4f}, 0xC8D2E0);
    const Mat34 head = root * Mat34::Translate({0, 0.45f, 1.35f}) * Mat34::RotateX(-0.3f * m_roar);
    P.Box(head, {0, 0, 0.1f}, {0.85f, 0.8f, 0.9f}, MixRgb(0x5E7396, 0x3E4A6E, m_rage));
    P.Box(head, {0, -0.05f, 0.7f}, {0.36f, 0.3f, 0.5f}, 0xF0BE46);
    P.Box(head * Mat34::Translate({0, -0.12f, 0.95f}) * Mat34::RotateX(0.6f), {}, {0.24f, 0.2f, 0.2f}, 0xD89A2A);
    for (int e = -1; e <= 1; e += 2)
    {
        P.Glow(head, {e * 0.37f, 0.12f, 0.3f}, {0.08f, 0.14f, 0.14f}, 0xFFF27A, 0.95f);
        P.Box(head, {e * 0.3f, 0.3f, 0.35f}, {0.3f, 0.08f, 0.3f}, 0x2E3E5E);
    }
    for (int k = -1; k <= 1; ++k)
    {
        const Mat34 cr = head * Mat34::Translate({k * 0.18f, 0.35f, -0.2f}) * Mat34::RotateX(-0.6f - 0.1f * std::sin(t * 4 + k)) * Mat34::RotateZ(-k * 0.3f);
        P.Box(cr, {0, 0.35f, 0}, {0.12f, 0.7f, 0.12f}, storm);
        P.Box(cr, {0, 0.75f, 0}, {0.13f, 0.14f, 0.13f}, 0xFFFFFF);
    }
    const float gustPose = act && m_atk == Attack::Gust ? m_pose : 0.0f;
    const float fold = diving ? 0.9f : 0.0f;
    const float flap = 0.6f * std::sin(m_flap) * (1.0f - fold) + 0.1f - 0.7f * gustPose;
    for (int side = -1; side <= 1; side += 2)
    {
        const Mat34 in = root * Mat34::Translate({side * 0.6f, 0.25f, 0.2f}) * Mat34::RotateZ(side * flap) * Mat34::RotateY(side * fold * 0.9f);
        P.Box(in, {side * 1.0f, 0, 0}, {2.0f, 0.14f, 1.3f}, slate);
        P.Box(in, {side * 1.0f, 0.02f, 0.55f}, {2.0f, 0.16f, 0.25f}, MixRgb(slate, 0xFFFFFF, 0.25f));
        const Mat34 outW = in * Mat34::Translate({side * 2.0f, 0, 0}) * Mat34::RotateZ(side * 0.3f * std::sin(m_flap - 0.6f));
        P.Box(outW, {side * 0.9f, 0, -0.05f}, {1.8f, 0.1f, 1.0f}, 0x8FA4C4);
        for (int f = 0; f < 4; ++f)
            P.Box(outW * Mat34::Translate({side * (0.6f + 0.4f * f), 0, -0.55f}) * Mat34::RotateY(side * (0.15f * f)), {0, 0, -0.45f}, {0.3f, 0.06f, 1.0f},
                  f % 2 ? 0x2E3E5E : 0x4A5E86);
        if (m_phase >= 3 && std::sin(t * 23.0f + side * 2.0f) > 0.2f) // crackling lightning along the wing
            P.Glow(outW, {side * 0.7f, 0.08f, 0.1f}, {1.6f, 0.04f, 0.06f}, 0xDFF6FF, 1.0f);
    }
    for (int k = -2; k <= 2; ++k)
        P.Box(root * Mat34::Translate({0, 0.05f, -1.1f}) * Mat34::RotateY(k * 0.22f) * Mat34::RotateX(-0.1f), {0, 0, -0.55f}, {0.3f, 0.06f, 1.2f},
              k % 2 ? storm : 0x5A6E96);
    for (int side = -1; side <= 1; side += 2)
    {
        const float grab = diving ? -0.9f : 0.3f;
        const Mat34 leg = root * Mat34::Translate({side * 0.35f, -0.5f, 0.2f}) * Mat34::RotateX(grab);
        P.Box(leg, {0, -0.25f, 0}, {0.2f, 0.5f, 0.2f}, 0xD8A84A);
        for (int c = -1; c <= 1; ++c) P.Box(leg, {c * 0.1f, -0.52f, 0.1f}, {0.06f, 0.06f, 0.24f}, 0x2A2A30);
    }
    if (m_phase >= 2) // storm clouds circling the roc
        for (int k = 0; k < 4 + m_phase; ++k)
        {
            const float a = t * 0.9f + k * 1.7f;
            RenderBox& c = PushBox(out.boxes, Mat34::Translate(pos + Vec3(std::cos(a) * 2.6f, 1.2f + 0.4f * std::sin(t + k), std::sin(a) * 2.6f)) *
                                                  Mat34::RotateY(a),
                                   {}, {0.9f, 0.45f, 0.6f}, Col(0x7A8698, 150), BOX_NO_SHADOW);
            c.pixelDensity = 3.0f;
        }
    const float zap = m_phase >= 3 ? (std::sin(t * 17.0f) > 0.6f ? 1.0f : 0.3f) : 0.0f;
    PushLight(out, root.Point({0, 0.5f, 1.4f}), 8.0f + 4.0f * zap, LightRgb(0xCFEFFF, 1.2f + 2.0f * zap));
}
