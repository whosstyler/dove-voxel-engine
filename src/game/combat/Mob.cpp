// Hostile mobs: species table and the shared state machine (see Mob.h).
#include "game/combat/Mob.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

#include "audio/SoundCue.h"
#include "game/EntityPhysics.h"
#include "game/Game.h"
#include "game/GameState.h"
#include "game/Player.h"
#include "game/combat/CombatSystem.h"

namespace Combat
{
namespace
{
constexpr uint32_t A(uint32_t r, uint32_t g, uint32_t b, uint32_t a = 255) { return RGBA8(r, g, b, a); }

// key, name, model, body, attack, radius, height, scale, hp, damage, speed, aggro, range,
// telegraph, attackTime, recover, cooldown, area, hover, knockback, poise, element, palette, glow, fx, drops, split
const MobDef kMobs[] = {
    // ---- surface nights ----
    {"slime", "Slime", MobModel::Slime, MobBody::Hopper, MobAttack::Hop, 0.42f, 0.7f, 1.0f, 12, 6, 2.4f, 12, 4.5f,
     0.75f, 0.6f, 0.9f, 1.3f, 1.35f, 0, 5, 0.0f, 0,
     {A(122, 214, 110), A(184, 242, 156), A(62, 146, 74), A(255, 150, 170), A(32, 44, 36)}, 0, 0x9CFF88,
     {{"loot.slime_gel", 1.0f, 1, 2}, {}}, nullptr},
    {"wisp", "Will-o'-Wisp", MobModel::Wisp, MobBody::Floater, MobAttack::Shoot, 0.3f, 0.6f, 1.0f, 9, 5, 2.2f, 15, 10,
     0.9f, 0.3f, 1.2f, 2.4f, 0.3f, 1.8f, 4, 0.0f, 4,
     {A(214, 252, 255), A(110, 214, 244, 120), A(92, 182, 232), A(24, 44, 70), A(170, 240, 255)}, 0x5CC8FF, 0x8CE4FF,
     {{"loot.wisp_light", 1.0f, 1, 1}, {}}, nullptr},
    {"night_spider", "Night Spider", MobModel::Spider, MobBody::Walker, MobAttack::Lunge, 0.5f, 0.55f, 1.0f, 15, 7, 3.2f, 14,
     5.0f, 0.7f, 0.4f, 1.0f, 1.6f, 5.0f, 0, 6, 0.0f, 0,
     {A(72, 54, 100), A(156, 96, 188), A(54, 42, 74), A(255, 92, 112), A(240, 232, 222)}, 0, 0xFF6C88,
     {{"loot.spider_silk", 1.0f, 1, 2}, {"material.string", 0.5f, 1, 2}}, nullptr},
    // ---- caves ----
    {"cave_bat", "Cave Bat", MobModel::Bat, MobBody::Flyer, MobAttack::Dive, 0.3f, 0.45f, 1.0f, 8, 5, 4.2f, 14, 6.5f,
     0.65f, 0.75f, 0.8f, 1.6f, 1.0f, 2.6f, 4, 0.0f, 0,
     {A(112, 90, 98), A(152, 112, 122), A(232, 152, 162), A(255, 214, 120), A(62, 48, 56)}, 0, 0xFFC888,
     {{"loot.bat_wing", 1.0f, 1, 1}, {}}, nullptr},
    {"rock_crab", "Rock Crab", MobModel::Crab, MobBody::Walker, MobAttack::Lunge, 0.5f, 0.55f, 1.0f, 22, 8, 2.4f, 10, 3.6f,
     0.8f, 0.35f, 1.1f, 1.6f, 3.4f, 0, 6, 0.3f, 0,
     {A(140, 136, 130), A(98, 94, 90), A(112, 162, 82), A(226, 124, 92), A(22, 22, 24)}, 0, 0xFFB478,
     {{"loot.crab_shell", 1.0f, 1, 1}, {"ore.copper", 0.4f, 1, 2}}, nullptr},
    {"mushroom_walker", "Mushroom Walker", MobModel::Mushroom, MobBody::Walker, MobAttack::Pulse, 0.42f, 0.95f, 1.0f, 18, 6,
     1.8f, 10, 2.4f, 0.95f, 0.3f, 1.2f, 2.0f, 2.6f, 0, 5, 0.3f, 0,
     {A(188, 94, 204), A(172, 255, 236), A(242, 228, 204), A(204, 182, 150), A(44, 32, 44)}, 0x9C6CFF, 0xC88CFF,
     {{"loot.glow_cap", 1.0f, 1, 1}, {"block.brown_mushroom", 0.4f, 1, 2}}, nullptr},
    // ---- crystal caverns ----
    {"crystal_golem", "Crystal Golem", MobModel::Golem, MobBody::Walker, MobAttack::Slam, 0.7f, 1.9f, 1.0f, 34, 12, 1.7f,
     12, 2.9f, 1.05f, 0.4f, 1.4f, 2.2f, 3.2f, 0, 9, 1.0f, 3,
     {A(96, 102, 142), A(132, 138, 178), A(112, 222, 255), A(60, 62, 92), A(210, 255, 255)}, 0x5CD0FF, 0x78E4FF,
     {{"loot.golem_core", 1.0f, 1, 1}, {"gem.crystal", 0.5f, 1, 2}}, nullptr},
    {"prism_wisp", "Prism Wisp", MobModel::Prism, MobBody::Floater, MobAttack::Beam, 0.32f, 0.65f, 1.0f, 12, 8, 2.2f, 16, 11,
     1.1f, 0.35f, 1.4f, 2.8f, 0.45f, 2.2f, 5, 0.0f, 3,
     {A(236, 228, 255), A(184, 144, 255), A(122, 242, 255), A(255, 184, 240), A(40, 30, 70)}, 0xC0A0FF, 0xD8B8FF,
     {{"loot.prism_dust", 1.0f, 1, 2}, {}}, nullptr},
    // ---- lost jungle ----
    {"vine_snapper", "Vine Snapper", MobModel::Snapper, MobBody::Rooted, MobAttack::Lunge, 0.45f, 1.2f, 1.0f, 20, 9, 0, 7,
     3.6f, 0.7f, 0.3f, 1.0f, 1.4f, 3.6f, 0, 6, 1.0f, 0,
     {A(78, 148, 70), A(112, 192, 92), A(126, 186, 84), A(242, 112, 142), A(252, 248, 232)}, 0, 0xA8FF84,
     {{"loot.snapper_fang", 1.0f, 1, 1}, {"material.fibre", 0.6f, 1, 3}}, nullptr},
    {"ancient_guardian", "Ancient Guardian", MobModel::Guardian, MobBody::Walker, MobAttack::Slam, 0.75f, 2.2f, 1.0f, 44,
     13, 1.5f, 12, 3.3f, 1.15f, 0.4f, 1.6f, 2.4f, 3.6f, 0, 10, 1.0f, 0,
     {A(122, 130, 112), A(92, 162, 92), A(96, 236, 166), A(72, 78, 68), A(224, 192, 104)}, 0x5CFFB0, 0x84FFC4,
     {{"loot.ancient_moss", 1.0f, 1, 1}, {"gem.jade", 0.3f, 1, 1}}, nullptr},
    // ---- magma depths ----
    {"magma_slime", "Magma Slime", MobModel::Slime, MobBody::Hopper, MobAttack::Hop, 0.55f, 0.9f, 1.3f, 22, 9, 2.4f, 12, 5,
     0.8f, 0.6f, 1.0f, 1.4f, 1.7f, 0, 6, 0.3f, 1,
     {A(92, 42, 36), A(255, 132, 42), A(255, 222, 124), A(255, 164, 92), A(32, 12, 12)}, 0xFF7030, 0xFF8C48,
     {{"loot.magma_gel", 1.0f, 1, 1}, {}}, "magma_slimelet"},
    {"magma_slimelet", "Magma Slimelet", MobModel::Slime, MobBody::Hopper, MobAttack::Hop, 0.3f, 0.5f, 0.65f, 7, 5, 2.8f, 14,
     4, 0.6f, 0.5f, 0.8f, 1.2f, 1.0f, 0, 4, 0.0f, 1,
     {A(92, 42, 36), A(255, 132, 42), A(255, 222, 124), A(255, 164, 92), A(32, 12, 12)}, 0xFF7030, 0xFF8C48,
     {{"loot.magma_gel", 0.4f, 1, 1}, {}}, nullptr},
    {"ember_imp", "Ember Imp", MobModel::Imp, MobBody::Floater, MobAttack::Shoot, 0.35f, 0.8f, 1.0f, 14, 9, 2.6f, 15, 10,
     0.85f, 0.3f, 1.1f, 2.2f, 0.4f, 1.5f, 5, 0.0f, 1,
     {A(204, 62, 52), A(252, 152, 92), A(62, 32, 32), A(255, 194, 64), A(255, 244, 168)}, 0xFF8040, 0xFF9C48,
     {{"loot.ember_core", 1.0f, 1, 1}, {"ore.coal", 0.5f, 1, 2}}, nullptr},
    // ---- dream realm ----
    {"shade", "Shade", MobModel::Shade, MobBody::Walker, MobAttack::Blink, 0.4f, 1.4f, 1.0f, 22, 11, 2.6f, 14, 9, 1.15f,
     0.3f, 1.2f, 2.4f, 1.9f, 0, 6, 0.4f, 4,
     {A(64, 46, 102), A(38, 28, 64), A(226, 176, 255), A(132, 102, 204, 150), A(184, 164, 236)}, 0xA070FF, 0xB88CFF,
     {{"loot.shade_veil", 1.0f, 1, 1}, {}}, nullptr},
    {"star_jelly", "Star Jelly", MobModel::Jelly, MobBody::Floater, MobAttack::Pulse, 0.45f, 0.9f, 1.0f, 18, 9, 1.5f, 10,
     2.6f, 0.95f, 0.3f, 1.2f, 2.0f, 2.7f, 1.4f, 6, 0.3f, 4,
     {A(252, 184, 216, 210), A(255, 238, 172), A(224, 164, 232), A(255, 250, 204), A(84, 42, 84)}, 0xFFB8DC, 0xFFD0F0,
     {{"loot.star_jelly", 1.0f, 1, 1}, {}}, nullptr},
    // ---- sky islands ----
    {"storm_hawk", "Storm Hawk", MobModel::Hawk, MobBody::Flyer, MobAttack::Dive, 0.45f, 0.6f, 1.0f, 18, 10, 5.0f, 18, 8.5f,
     0.8f, 0.85f, 1.0f, 2.0f, 1.2f, 4.0f, 7, 0.0f, 0,
     {A(90, 112, 152), A(232, 238, 248), A(252, 202, 82), A(182, 232, 255), A(52, 62, 88)}, 0, 0xA8E4FF,
     {{"loot.storm_feather", 1.0f, 1, 1}, {"material.feather", 0.6f, 1, 2}}, nullptr},
    {"cloud_puff", "Cloud Puff", MobModel::Cloud, MobBody::Floater, MobAttack::Pulse, 0.5f, 0.8f, 1.0f, 16, 4, 1.8f, 12, 2.6f,
     0.9f, 0.3f, 1.1f, 2.0f, 2.8f, 1.2f, 15, 0.0f, 0,
     {A(250, 252, 255), A(208, 218, 238), A(255, 192, 208), A(62, 62, 92), A(255, 255, 255)}, 0, 0xD4ECFF,
     {{"loot.cloud_fluff", 1.0f, 1, 1}, {}}, nullptr},
};
constexpr int kMobCount = static_cast<int>(sizeof(kMobs) / sizeof(kMobs[0]));

float HorizLen(const Vec3& v) { return std::sqrt(v.x * v.x + v.z * v.z); }
float AngleDiff(float a, float b)
{
    float d = a - b;
    while (d > PI) d -= 2.0f * PI;
    while (d < -PI) d += 2.0f * PI;
    return d;
}
} // namespace

const MobDef* FindMob(const std::string& key)
{
    for (const MobDef& d : kMobs)
        if (key == d.key) return &d;
    return nullptr;
}
int MobCount() { return kMobCount; }
const MobDef& MobAt(int i) { return kMobs[std::clamp(i, 0, kMobCount - 1)]; }

std::vector<Mob*>& Mob::Registry()
{
    static std::vector<Mob*> r;
    return r;
}

Mob::Mob()
{
    kind = EntityKind::Mob;
    Registry().push_back(this);
}

Mob::~Mob()
{
    auto& r = Registry();
    r.erase(std::remove(r.begin(), r.end(), this), r.end());
}

void Mob::Setup(const MobDef* d, float lvl, CombatSystem* s, uint32_t sd)
{
    def = d;
    sys = s;
    level = std::max(1.0f, lvl);
    seed = sd;
    m_rng = sd * 2654435761u + 7u;
    species = d->key;
    radius = d->radius;
    height = d->height;
    maxHealth = health = std::round(d->hp * (1.0f + 0.5f * (level - 1.0f)));
    damage = d->damage * (1.0f + 0.3f * (level - 1.0f));
    despawnDistance = 80.0f;
    home = pos;
    wanderTo = pos;
    attackCd = 0.8f + Rnd();
    anim = Rnd() * 10.0f;
}

float Mob::Rnd()
{
    m_rng = m_rng * 1664525u + 1013904223u;
    return static_cast<float>((m_rng >> 8) & 0xFFFFFF) / 16777216.0f;
}

std::string Mob::DisplayName() const { return def ? def->name : species; }

float Mob::TelegraphProgress() const
{
    if (state != MobState::Telegraph || !def) return 0.0f;
    return Saturate(stateTime / std::max(0.05f, def->telegraph));
}

void Mob::StartFlee()
{
    if (state == MobState::Death || state == MobState::Flee || pinned) return;
    state = MobState::Flee;
    stateTime = 0.0f;
}

void Mob::PinState(GameContext& ctx, MobState s)
{
    pinned = true;
    persistent = true;
    fade = 1.0f;
    vel = Vec3();
    if (s == MobState::Telegraph)
    {
        BeginTelegraph(ctx);
        if (def->attack == MobAttack::Blink)
        {
            // Show the reappearance swipe ring (the second half of the wind-up) at the mob itself.
            blinked = true;
            target = pos;
        }
        stateTime = def->telegraph * 0.72f;
    }
    else if (s == MobState::Attack)
    {
        BeginTelegraph(ctx);
        state = MobState::Attack;
        stateTime = def->attackTime * 0.35f;
    }
    else
    {
        state = s;
        stateTime = s == MobState::Death ? 0.25f : 0.0f;
    }
    pinnedT = stateTime;
}

void Mob::FaceTowards(const Vec3& p, float dt, float rate)
{
    const Vec3 d = p - pos;
    if (HorizLen(d) < 0.05f) return;
    const float want = std::atan2(d.x, d.z);
    yaw += AngleDiff(want, yaw) * std::min(1.0f, dt * rate);
}

void Mob::Update(GameContext& ctx, float dt)
{
    anim += dt;
    blinkTimer -= dt;
    if (blinkTimer <= 0.0f)
    {
        blink = 1.0f;
        blinkTimer = 2.2f + Rnd() * 3.5f;
    }
    blink = std::max(0.0f, blink - dt * 7.0f);
    hpBarTimer = std::max(0.0f, hpBarTimer - dt);
    squash = std::max(0.0f, squash - dt * 4.0f);
    if (pinned)
    {
        fade = 1.0f;
        stateTime = pinnedT;
        if (state == MobState::Chase || state == MobState::Wander)
        {
            moveAmt = 1.0f;
            walkPhase += dt * 7.0f;
        }
        if (state == MobState::Hurt) hitFlash = std::max(hitFlash, 0.35f + 0.35f * std::sin(anim * 9.0f));
        return;
    }
    if (hitStop > 0.0f)
    {
        hitStop -= dt;
        return;
    }
    stateTime += dt;
    attackCd -= dt;
    Think(ctx, dt);
    if (pos.y < 1.0f) alive = false; // fell off a sky island / out of the world
}

void Mob::Move(GameContext& ctx, float dt, const Vec3& desired, float rate)
{
    const World& w = *ctx.world;
    const float sp = HorizLen(desired);
    switch (def->body)
    {
    case MobBody::Rooted:
        vel = Vec3();
        moveAmt = 0.0f;
        return;
    case MobBody::Walker:
    {
        const float k = 1.0f - std::exp(-rate * dt);
        vel.x += (desired.x - vel.x) * k;
        vel.z += (desired.z - vel.z) * k;
        MoveResult r = MoveBody(w, pos, vel, radius, height, dt, MoveMode::Walk, true);
        onGround = r.onGround;
        if (r.hitWall && r.onGround && sp > 0.2f) vel.y = 7.6f;
        if (r.inWater) vel.y = std::max(vel.y, 2.0f);
        break;
    }
    case MobBody::Hopper:
    {
        const bool wasGround = onGround;
        if (onGround)
        {
            const float f = std::exp(-12.0f * dt);
            vel.x *= f, vel.z *= f;
            hopTimer -= dt;
            if (sp > 0.1f && hopTimer <= 0.0f)
            {
                const Vec3 dir = desired / sp;
                vel.x = dir.x * def->speed * 1.25f;
                vel.z = dir.z * def->speed * 1.25f;
                vel.y = 6.4f;
                hopTimer = 0.55f + 0.35f * Rnd();
            }
        }
        MoveResult r = MoveBody(w, pos, vel, radius, height, dt, MoveMode::Walk, true);
        onGround = r.onGround;
        if (onGround && !wasGround) squash = std::max(squash, 0.6f);
        if (r.inWater) vel.y = std::max(vel.y, 2.5f);
        break;
    }
    case MobBody::Flyer:
    case MobBody::Floater:
    {
        const float ground = FindGroundBelow(w, pos.x, pos.y + 0.5f, pos.z, 24);
        const float bob = std::sin(anim * (def->body == MobBody::Flyer ? 2.2f : 1.6f) + static_cast<float>(seed % 7)) * 0.25f;
        float wantY = (ground > -1e8f ? ground : pos.y) + def->hover + bob;
        // Keep near the player's height when chasing (bats over a pit, imps on a ledge).
        if (aggro && ctx.player) wantY = std::max(wantY, std::min(ctx.player->Position().y + def->hover * 0.7f, wantY + 3.0f));
        const float vy = Clamp((wantY - pos.y) * 2.5f, -4.0f, 4.0f);
        const float k = 1.0f - std::exp(-rate * dt);
        vel.x += (desired.x - vel.x) * k;
        vel.z += (desired.z - vel.z) * k;
        vel.y += (vy - vel.y) * (1.0f - std::exp(-4.0f * dt));
        MoveResult r = MoveBody(w, pos, vel, radius, height, dt, MoveMode::Fly, false);
        onGround = r.onGround;
        if (r.hitWall) vel.y += 3.0f * dt * 10.0f;
        break;
    }
    }
    const float hs = HorizLen(vel);
    moveAmt += ((hs > 0.35f ? 1.0f : 0.0f) - moveAmt) * std::min(1.0f, dt * 6.0f);
    walkPhase += dt * (2.0f + hs * 3.2f) * (moveAmt > 0.05f ? 1.0f : 0.3f);
}

void Mob::Think(GameContext& ctx, float dt)
{
    const Vec3 pp = ctx.player->Position();
    const Vec3 to = pp - pos;
    const float dh = HorizLen(to);
    const float dy = pp.y - pos.y;
    const bool playerOk = ctx.stats && !ctx.stats->fainted && (!ctx.ui || !ctx.ui->IsOpen() || aggro);
    const Vec3 eye = ctx.player->Position() + Vec3(0.0f, 1.5f, 0.0f);

    switch (state)
    {
    case MobState::Spawn:
        fade = Saturate(stateTime / 0.6f);
        Move(ctx, dt, Vec3(), 6.0f);
        if (stateTime >= 0.6f)
        {
            state = MobState::Idle;
            stateTime = 0.0f;
        }
        break;

    case MobState::Idle:
    case MobState::Wander:
    {
        fade = std::min(1.0f, fade + dt * 2.0f);
        if (playerOk && dh < def->aggro && std::fabs(dy) < 10.0f && HasLineOfSight(*ctx.world, Center(), eye))
        {
            aggro = true;
            state = MobState::Chase;
            stateTime = 0.0f;
            attackCd = std::max(attackCd, 0.5f);
            PostSound((std::string("mob.") + def->key + ".alert").c_str(), Center(), 0.6f, 1.0f / std::max(0.6f, def->scale));
            break;
        }
        wanderTimer -= dt;
        if (wanderTimer <= 0.0f)
        {
            const float a = Rnd() * 2.0f * PI, r = 2.0f + Rnd() * 5.0f;
            wanderTo = home + Vec3(std::sin(a) * r, 0.0f, std::cos(a) * r);
            wanderTimer = 3.0f + Rnd() * 4.0f;
            state = Rnd() < 0.35f ? MobState::Idle : MobState::Wander;
        }
        Vec3 desired;
        if (state == MobState::Wander)
        {
            Vec3 d = wanderTo - pos;
            d.y = 0.0f;
            if (HorizLen(d) > 0.6f)
            {
                desired = Normalize(d) * def->speed * 0.45f;
                FaceTowards(wanderTo, dt, 4.0f);
            }
        }
        Move(ctx, dt, desired, 6.0f);
        break;
    }

    case MobState::Chase:
    {
        fade = std::min(1.0f, fade + dt * 2.0f);
        if (!playerOk || dh > def->aggro * 2.0f || std::fabs(dy) > 16.0f)
        {
            lostTimer += dt;
            if (lostTimer > 3.0f)
            {
                aggro = false;
                lostTimer = 0.0f;
                home = pos;
                state = MobState::Wander;
                stateTime = 0.0f;
                break;
            }
        }
        else
            lostTimer = 0.0f;
        FaceTowards(pp, dt, 7.0f);
        const bool ranged = def->attack == MobAttack::Shoot || def->attack == MobAttack::Beam || def->attack == MobAttack::Blink;
        const float prefer = ranged ? def->range * 0.65f : def->range * 0.5f;
        Vec3 desired;
        if (dh > 0.01f)
        {
            const Vec3 dir(to.x / dh, 0.0f, to.z / dh);
            if (dh > prefer) desired = dir * def->speed;
            else if (ranged && dh < prefer * 0.6f) desired = dir * -def->speed * 0.6f;
            else
            {
                // Circle a little while waiting for the next attack (feels alive, never stacks on the player).
                const float side = (seed & 1) ? 1.0f : -1.0f;
                desired = Vec3(-dir.z * side, 0.0f, dir.x * side) * def->speed * 0.35f;
            }
        }
        if (playerOk && attackCd <= 0.0f && dh < def->range && std::fabs(dy) < (def->body == MobBody::Flyer || def->body == MobBody::Floater ? 7.0f : 3.0f) &&
            HasLineOfSight(*ctx.world, Center(), eye))
        {
            BeginTelegraph(ctx);
            break;
        }
        Move(ctx, dt, desired, 6.0f);
        break;
    }

    case MobState::Telegraph:
    {
        yaw += AngleDiff(lockedYaw, yaw) * std::min(1.0f, dt * 10.0f);
        if (def->attack == MobAttack::Blink)
        {
            // First half: fade out; then reappear beside the player and wind up the swipe.
            const float half = def->telegraph * 0.42f;
            if (!blinked)
            {
                fade = 1.0f - Saturate(stateTime / half);
                if (stateTime >= half)
                {
                    blinked = true;
                    const float a = ctx.player->Yaw() + (Rnd() < 0.5f ? 1.0f : -1.0f) * (1.2f + Rnd() * 0.9f);
                    Vec3 p = pp + Vec3(std::sin(a) * 2.2f, 0.0f, std::cos(a) * 2.2f);
                    const float g = FindGroundBelow(*ctx.world, p.x, pp.y + 2.0f, p.z, 6);
                    if (g > -1e8f && !BodyCollides(*ctx.world, Vec3(p.x, g, p.z), radius, height)) p.y = g;
                    else p = pos; // nowhere to land: swipe from where it stands
                    pos = p;
                    vel = Vec3();
                    target = pos;
                    const Vec3 d = pp - pos;
                    lockedYaw = yaw = std::atan2(d.x, d.z);
                    if (sys) sys->Poof(ctx, *this);
                }
            }
            else
                fade = Saturate((stateTime - half) / 0.2f);
        }
        if (def->body == MobBody::Walker || def->body == MobBody::Hopper || def->body == MobBody::Rooted)
            Move(ctx, dt, Vec3(), 8.0f);
        else
            Move(ctx, dt, Vec3(), 3.0f);
        if (stateTime >= def->telegraph) BeginAttack(ctx);
        break;
    }

    case MobState::Attack:
        UpdateAttack(ctx, dt);
        if (state == MobState::Attack && stateTime >= def->attackTime)
        {
            state = MobState::Recover;
            stateTime = 0.0f;
            attackCd = def->cooldown * (0.8f + 0.4f * Rnd());
            fade = 1.0f;
        }
        break;

    case MobState::Recover:
        fade = std::min(1.0f, fade + dt * 3.0f);
        Move(ctx, dt, Vec3(), def->body == MobBody::Flyer ? 2.0f : 5.0f);
        if (stateTime >= def->recover)
        {
            state = MobState::Chase;
            stateTime = 0.0f;
        }
        break;

    case MobState::Hurt:
        fade = std::min(1.0f, fade + dt * 3.0f);
        Move(ctx, dt, Vec3(), 2.5f);
        if (stateTime >= 0.32f)
        {
            state = MobState::Chase;
            stateTime = 0.0f;
        }
        break;

    case MobState::Flee:
    {
        Vec3 away = pos - pp;
        away.y = 0.0f;
        away = HorizLen(away) > 0.01f ? Normalize(away) : Vec3(std::sin(yaw), 0.0f, std::cos(yaw));
        FaceTowards(pos + away, dt, 6.0f);
        Move(ctx, dt, away * def->speed * 1.2f, 5.0f);
        fade = 1.0f - Saturate((stateTime - 1.5f) / 1.2f);
        if (fade <= 0.0f)
        {
            if (sys) sys->Poof(ctx, *this);
            alive = false;
        }
        break;
    }

    case MobState::Death:
        Move(ctx, dt, Vec3(), 4.0f);
        if (stateTime >= 0.55f)
        {
            if (sys) sys->Poof(ctx, *this);
            alive = false;
        }
        break;
    }
}

void Mob::BeginTelegraph(GameContext& ctx)
{
    state = MobState::Telegraph;
    stateTime = 0.0f;
    hitPlayer = false;
    blinked = false;
    const Vec3 pp = ctx.player->Position();
    const Vec3 pc = pp + Vec3(0.0f, 0.9f, 0.0f);
    Vec3 d = pp - pos;
    d.y = 0.0f;
    aimDir = HorizLen(d) > 0.01f ? Normalize(d) : Vec3(std::sin(yaw), 0.0f, std::cos(yaw));
    lockedYaw = std::atan2(aimDir.x, aimDir.z);
    attackStart = pos;
    switch (def->attack)
    {
    case MobAttack::Hop:
    {
        // Land on the ground under the player (a jumping / flying player must not drag the decal into the air).
        target = pp;
        int y = FloorToInt(pp.y + 0.2f);
        for (int i = 0; i < 8 && !IsSolidBlockAt(*ctx.world, FloorToInt(pp.x), y - 1, FloorToInt(pp.z)); ++i) --y;
        target.y = IsSolidBlockAt(*ctx.world, FloorToInt(pp.x), y - 1, FloorToInt(pp.z)) ? static_cast<float>(y) : std::min(pp.y, pos.y);
        break;
    }
    case MobAttack::Lunge: target = pos + aimDir * def->area; break;
    case MobAttack::Dive:
    case MobAttack::Beam:
    case MobAttack::Shoot:
        target = pc;
        aimDir = Normalize(pc - Center());
        break;
    default: target = pos; break;
    }
    PostSound("mob.telegraph", Center(), 0.55f, 1.15f / std::max(0.6f, def->scale));
}

void Mob::BeginAttack(GameContext& ctx)
{
    state = MobState::Attack;
    stateTime = 0.0f;
    hitPlayer = false;
    fade = 1.0f;
    attackStart = pos;
    const Vec3 c = Center();
    switch (def->attack)
    {
    case MobAttack::Hop:
    {
        const float T = def->attackTime * 0.8f;
        const Vec3 d = target - pos;
        vel = Vec3(d.x / T, std::max(4.0f, d.y / T + 0.5f * 28.0f * T), d.z / T);
        onGround = false;
        break;
    }
    case MobAttack::Shoot:
    {
        const Vec3 from = c + Vec3(std::sin(yaw) * 0.4f, 0.15f, std::cos(yaw) * 0.4f);
        const float speed = def->model == MobModel::Imp ? 10.5f : 8.5f;
        if (sys)
            sys->SpawnShot(from, Normalize(target - from) * speed, damage, def->fx, def->model == MobModel::Imp ? 1 : 0,
                           def->model == MobModel::Imp ? 0.32f : 0.26f);
        break;
    }
    case MobAttack::Beam:
        if (sys) sys->SpawnBeam(ctx, c, c + aimDir * (def->range * 1.35f), damage, def->fx, def->attackTime, def->knockback);
        break;
    default: break;
    }
    PostSound((std::string("mob.") + def->key + ".attack").c_str(), c, 0.8f, 1.0f / std::max(0.6f, def->scale));
}

void Mob::TryHurtPlayer(GameContext& ctx, float scale)
{
    if (hitPlayer) return;
    hitPlayer = true;
    ctx.game->HurtPlayer(damage * scale, Center(), def->knockback);
}

void Mob::UpdateAttack(GameContext& ctx, float dt)
{
    const Vec3 pp = ctx.player->Position();
    const Vec3 pc = pp + Vec3(0.0f, 0.9f, 0.0f);
    switch (def->attack)
    {
    case MobAttack::Hop:
    {
        MoveResult r = MoveBody(*ctx.world, pos, vel, radius, height, dt, MoveMode::Walk, false);
        onGround = r.onGround;
        if (onGround && stateTime > 0.12f && !hitPlayer)
        {
            squash = 1.0f;
            vel.x *= 0.2f, vel.z *= 0.2f;
            const Vec3 d = pp - pos;
            if (HorizLen(d) < def->area + 0.35f && std::fabs(d.y) < 1.6f) TryHurtPlayer(ctx);
            hitPlayer = true;
            if (sys) sys->Dust(ctx, pos, 0.8f * def->scale, def->element == 1 ? 0xFF8A48u : 0xB8D8A0u);
            if (HorizLen(d) < 8.0f) ctx.game->AddShake(0.06f * def->scale);
            stateTime = std::max(stateTime, def->attackTime - 0.12f);
        }
        break;
    }
    case MobAttack::Lunge:
    {
        const float p = Saturate(stateTime / def->attackTime);
        if (def->body == MobBody::Rooted)
        {
            // The head snaps out along the lane and back.
            const float reach = def->area * std::sin(std::min(1.0f, p * 1.6f) * PI * 0.5f);
            const Vec3 rel = pp - attackStart;
            const float along = rel.x * aimDir.x + rel.z * aimDir.z;
            const float side = std::fabs(rel.x * aimDir.z - rel.z * aimDir.x);
            if (along > 0.0f && along < reach + 0.4f && side < 0.75f && std::fabs(rel.y) < 2.0f) TryHurtPlayer(ctx);
        }
        else
        {
            const float speed = def->area / def->attackTime;
            vel.x = aimDir.x * speed;
            vel.z = aimDir.z * speed;
            MoveResult r = MoveBody(*ctx.world, pos, vel, radius, height, dt, MoveMode::Walk, true);
            onGround = r.onGround;
            walkPhase += dt * 18.0f;
            moveAmt = 1.0f;
            if (Length(Center() - pc) < radius + 0.75f) TryHurtPlayer(ctx);
            if (r.hitWall) stateTime = def->attackTime; // bonk
        }
        break;
    }
    case MobAttack::Slam:
    case MobAttack::Pulse:
    case MobAttack::Blink:
    {
        Move(ctx, dt, Vec3(), 8.0f);
        if (stateTime >= 0.08f && !hitPlayer)
        {
            const Vec3 d = pp - pos;
            const float reach = def->area + 0.3f;
            if (HorizLen(d) < reach && d.y > -1.5f && d.y < 2.5f) TryHurtPlayer(ctx);
            hitPlayer = true;
            if (sys)
            {
                sys->ImpactFx(ctx, pos + Vec3(0.0f, 0.2f, 0.0f), def->fx, def->attack == MobAttack::Slam ? 0.4f : 0.15f);
                sys->Dust(ctx, pos, def->attack == MobAttack::Slam ? 1.6f : 1.0f,
                          def->attack == MobAttack::Slam ? 0xB4AA9Cu : def->fx);
            }
            const float dist = HorizLen(d);
            if (def->attack == MobAttack::Slam && dist < 12.0f) ctx.game->AddShake(0.35f * (1.0f - dist / 12.0f));
        }
        break;
    }
    case MobAttack::Dive:
    {
        const float T = def->attackTime;
        const Vec3 end = target + aimDir * 3.0f;
        const Vec3 start = attackStart + Vec3(0.0f, height * 0.5f, 0.0f);
        const float s = Saturate(stateTime / T);
        const float s2 = Saturate((stateTime + dt) / T);
        Vec3 want = Lerp(start, end, s2) - Vec3(0.0f, height * 0.5f, 0.0f);
        Vec3 cur = Lerp(start, end, s) - Vec3(0.0f, height * 0.5f, 0.0f);
        vel = (want - cur) / std::max(1e-4f, dt);
        MoveResult r = MoveBody(*ctx.world, pos, vel, radius, height, dt, MoveMode::Fly, false);
        if (Length(Center() - pc) < radius + 0.7f) TryHurtPlayer(ctx);
        if (r.hitWall || r.onGround) stateTime = std::max(stateTime, T * 0.95f);
        walkPhase += dt * 30.0f;
        break;
    }
    case MobAttack::Shoot:
    case MobAttack::Beam:
        Move(ctx, dt, Vec3(), 3.0f);
        break;
    }
}

void Mob::OnHit(GameContext& ctx, const DamageInfo& dmg)
{
    if (state == MobState::Death || !def) return;
    float amount = dmg.amount;
    if (dmg.element != 0 && dmg.element == def->element) amount *= 0.5f; // a fire imp shrugs off fire
    health -= amount;
    hitFlash = 1.0f;
    hpBarTimer = 4.5f;
    calmTimer = 0.0f;
    if (dmg.fromPlayer) hitStop = 0.065f;
    if (sys) sys->OnMobHit(ctx, *this, amount);
    if (def->body != MobBody::Rooted && !pinned)
    {
        Vec3 away = pos - dmg.from;
        away.y = 0.0f;
        away = Normalize(away);
        const float kb = dmg.knockback * (1.0f - 0.75f * def->poise);
        vel += away * kb + Vec3(0.0f, kb * (def->body == MobBody::Walker || def->body == MobBody::Hopper ? 0.35f : 0.1f), 0.0f);
    }
    aggro = true;
    if (health <= 0.0f)
    {
        if (pinned)
        {
            health = maxHealth;
            return;
        }
        Die(ctx, dmg.fromPlayer);
        return;
    }
    PostSound((std::string("mob.") + def->key + ".hurt").c_str(), Center(), 0.8f, 1.0f / std::max(0.6f, def->scale));
    if (pinned) return;
    const bool interruptible = state == MobState::Idle || state == MobState::Wander || state == MobState::Chase ||
                               state == MobState::Recover || state == MobState::Spawn ||
                               (state == MobState::Telegraph && def->poise < 0.5f);
    if (interruptible)
    {
        if (state == MobState::Telegraph) attackCd = 0.9f; // a well-timed hit cancels a small mob's wind-up
        state = MobState::Hurt;
        stateTime = 0.0f;
        fade = 1.0f;
    }
}

void Mob::Die(GameContext& ctx, bool byPlayer)
{
    state = MobState::Death;
    stateTime = 0.0f;
    fade = 1.0f;
    vel.y = std::max(vel.y, 2.5f);
    PostSound((std::string("mob.") + def->key + ".die").c_str(), Center(), 0.9f, 1.0f / std::max(0.6f, def->scale));
    if (sys) sys->OnMobDeath(ctx, *this, byPlayer);
}

void Mob::Draw(const GameContext& ctx, RenderList& out) const
{
    if (!def) return;
    const Vec3 eye = ctx.game ? ctx.game->EyePosition() : pos;
    const Vec3 d = pos - eye;
    const float d2 = Dot(d, d);
    const int lod = d2 > 60.0f * 60.0f ? 2 : d2 > 28.0f * 28.0f ? 1 : 0;
    DrawMobModel(*this, out.boxes, lod);
    if (def->glow && fade > 0.05f)
    {
        PointLight l;
        const Vec3 c = Center();
        l.pos[0] = c.x, l.pos[1] = c.y, l.pos[2] = c.z;
        const float tele = TelegraphProgress();
        const float k = (0.9f + 0.1f * std::sin(anim * 3.0f) + tele * 1.2f) * fade * (state == MobState::Death ? 1.0f - Saturate(stateTime / 0.55f) : 1.0f);
        l.radius = 4.5f + 2.5f * def->scale + tele * 2.0f;
        const float r = static_cast<float>((def->glow >> 16) & 255) / 255.0f, g = static_cast<float>((def->glow >> 8) & 255) / 255.0f,
                    b = static_cast<float>(def->glow & 255) / 255.0f;
        l.color[0] = r * r * 1.6f * k, l.color[1] = g * g * 1.6f * k, l.color[2] = b * b * 1.6f * k;
        l.flicker = def->element == 1 ? 0.3f : 0.0f;
        out.lights.push_back(l);
    }
}
} // namespace Combat
