// Bug catching: small animated box-model bugs that live around the player (butterflies, dragonflies, beetles,
// fireflies at night ...), the net swing, and the catch reveal. Also lets the net catch WildlifeSystem's
// butterflies and dragonflies.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>

#include "audio/SoundCue.h"
#include "game/Game.h"
#include "game/GameState.h"
#include "game/GameSystem.h"
#include "game/Particles.h"
#include "game/Player.h"
#include "game/Rig.h"
#include "game/SaveFile.h"
#include "game/Weather.h"
#include "game/catching/CatchCommon.h"
#include "game/catching/CatchTables.h"
#include "game/catching/CatchWorld.h"
#include "game/cozy/ToolsSystem.h"
#include "game/wildlife/WildAnimal.h"
#include "ui/Widgets.h"
#include "world/World.h"

using namespace Catch;

namespace
{
constexpr float NET_REACH = 3.7f;
constexpr float NET_SWING = 0.3f;   // seconds
constexpr float NET_IMPACT = 0.15f; // when the catch test happens
constexpr float NET_COOLDOWN = 0.5f;

enum class BSt : uint8_t { Move, Hover, Perch, Flee, Leave };

bool IsFlier(BugMove m) { return m == BugMove::Flutter || m == BugMove::Dart || m == BugMove::Buzz || m == BugMove::Drift; }

float FleeRadius(const BugDef& d)
{
    switch (d.move)
    {
    case BugMove::Flutter: return 4.2f;
    case BugMove::Buzz: return d.art == BugArt::Bee ? 3.2f : 4.0f;
    case BugMove::Dart: return 5.0f;
    case BugMove::Skate: return 3.0f;
    case BugMove::Crawl: return d.art == BugArt::Mantis ? 2.6f : 2.0f;
    case BugMove::Hop: return 3.2f;
    case BugMove::Drift: return 2.6f;
    case BugMove::Hang: return 0.0f;
    }
    return 3.0f;
}

float FleeSpeed(const BugDef& d)
{
    switch (d.move)
    {
    case BugMove::Flutter: return 3.2f;
    case BugMove::Buzz: return 4.6f;
    case BugMove::Dart: return 8.0f;
    case BugMove::Skate: return 2.4f;
    case BugMove::Crawl: return 1.7f;
    case BugMove::Hop: return 4.0f;
    case BugMove::Drift: return 1.8f;
    case BugMove::Hang: return 0.0f;
    }
    return 2.0f;
}

float CruiseSpeed(const BugDef& d)
{
    switch (d.move)
    {
    case BugMove::Flutter: return 1.15f;
    case BugMove::Buzz: return d.art == BugArt::Bee ? 1.9f : 2.3f;
    case BugMove::Dart: return 6.0f;
    case BugMove::Skate: return 0.55f;
    case BugMove::Crawl: return d.art == BugArt::Snail ? 0.12f : d.art == BugArt::Mantis ? 0.22f : 0.42f;
    case BugMove::Hop: return 3.0f;
    case BugMove::Drift: return d.art == BugArt::Firefly ? 0.5f : 0.7f;
    case BugMove::Hang: return 0.0f;
    }
    return 1.0f;
}

float WingRate(const BugDef& d)
{
    switch (d.art)
    {
    case BugArt::Butterfly: return 12.0f;
    case BugArt::Moth: return 15.0f;
    case BugArt::Dragonfly: return 52.0f;
    case BugArt::Damselfly: return 46.0f;
    case BugArt::Bee: return 60.0f;
    case BugArt::Cicada: return 64.0f;
    case BugArt::Firefly: return 34.0f;
    default: return 8.0f;
    }
}

bool BugSuits(const GameContext& ctx, const BugDef& d)
{
    const Calendar& cal = *ctx.calendar;
    if (d.seasons && !(d.seasons & SeasonBit(cal.season))) return false;
    const float hour = cal.HourF();
    const bool night = hour >= 19.0f || hour < 5.5f;
    const bool day = hour >= 6.0f && hour < 18.5f;
    if (d.time == DayPart::Day && !day) return false;
    if (d.time == DayPart::Night && !night) return false;
    const float rain = ctx.weather ? ctx.weather->Rain() : 0.0f;
    if (d.weather == BugWeather::Dry && rain > 0.3f) return false;
    if (d.weather == BugWeather::Wet && rain < 0.15f && !(hour > 5.0f && hour < 8.0f)) return false;
    return true;
}

float RarityMod(int r)
{
    static const float m[5] = {1.0f, 0.8f, 0.5f, 0.3f, 0.15f};
    return m[std::min(r, 4)];
}

// ---------------------------------------------------------------------------------------------
// The bug entity
// ---------------------------------------------------------------------------------------------
class BugEntity : public Entity
{
public:
    const BugDef* def = nullptr;
    int index = 0;
    BSt st = BSt::Move;
    Vec3 target, home;
    float timer = 0.0f, phase = 0.0f, probeT = 0.0f, suitT = 3.0f, reactT = 0.0f, reactDelay = 0.3f;
    float groundY = 0.0f, ceilY = 100.0f, leaveT = 0.0f, glowT = 0.0f, dim = 1.0f;
    float hopT = -1.0f;
    Vec3 hopA, hopB;
    bool hasGround = true, onWater = false, landTarget = false;
    bool pinned = false; // debug demo: never scared, never leaves
    Rng rng;
    float pitch = 0.0f;
    Vec3 leaveDir;

    void Setup(const BugDef* d, int idx, uint32_t seed)
    {
        def = d;
        index = idx;
        rng = Rng(seed);
        kind = EntityKind::Bug;
        species = d->key;
        radius = 0.16f * d->size + 0.08f;
        height = 0.26f * d->size + 0.1f;
        health = maxHealth = 1.0f;
        despawnDistance = 48.0f;
        phase = rng.Range(0.0f, 6.28f);
        glowT = rng.Range(0.0f, 20.0f);
        probeT = rng.F() * 0.2f;
        suitT = rng.Range(2.0f, 5.0f);
        reactDelay = rng.Range(0.12f, 0.38f);
        yaw = rng.Range(0.0f, 6.283f);
        home = pos;
        target = pos;
        st = BSt::Move;
        timer = rng.Range(0.1f, 1.5f);
    }

    std::string DisplayName() const override { return def ? def->name : species; }
    bool Interact(GameContext&) override { return false; }
    void OnHit(GameContext& ctx, const DamageInfo&) override
    {
        (void)ctx;
        if (st != BSt::Flee) StartFlee(ctx.player->Position());
    }

    void Update(GameContext& ctx, float dt) override;
    void Draw(const GameContext& ctx, RenderList& out) const override;
    float GlowAmount() const;
    bool Glows() const { return def && def->glow; }

private:
    void ProbeGround(GameContext& ctx);
    void PickTarget(GameContext& ctx);
    void StartFlee(const Vec3& from);
    void Steer(const Vec3& tgt, float speed, float resp, float dt);
    bool AheadOk(GameContext& ctx, float x, float z) const;
};

void BugEntity::ProbeGround(GameContext& ctx)
{
    const World& w = *ctx.world;
    const int x = FloorToInt(pos.x), z = FloorToInt(pos.z);
    if (def->move == BugMove::Hang)
    {
        hasGround = true;
        return;
    }
    float fy = 0.0f;
    bool water = false;
    if (FloorInColumn(w, x, z, FloorToInt(pos.y) + 2, FloorToInt(pos.y) - 9, fy, water))
    {
        hasGround = true;
        groundY = fy;
        onWater = water;
        ceilY = CeilingAbove(w, x, z, fy, 7);
    }
    else
        hasGround = false;
}

bool BugEntity::AheadOk(GameContext& ctx, float x, float z) const
{
    float fy = 0.0f;
    bool water = false;
    if (!FloorInColumn(*ctx.world, FloorToInt(x), FloorToInt(z), FloorToInt(groundY) + 2, FloorToInt(groundY) - 2, fy, water)) return false;
    if (def->move == BugMove::Skate) return water;
    return !water && std::fabs(fy - groundY) < 1.05f;
}

void BugEntity::StartFlee(const Vec3& from)
{
    if (def->move == BugMove::Hang) return;
    st = BSt::Flee;
    timer = rng.Range(1.8f, 3.0f);
    hopT = -1.0f;
    Vec3 away = pos - from;
    away.y = 0.0f;
    away = Normalize(away);
    if (Length(away) < 0.1f) away = Vec3(std::cos(yaw), 0.0f, std::sin(yaw));
    leaveDir = away;
    home = pos;
}

void BugEntity::Steer(const Vec3& tgt, float speed, float resp, float dt)
{
    const Vec3 to = tgt - pos;
    const float L = Length(to);
    const Vec3 desired = L > 0.01f ? to * (std::min(speed, L * 2.5f) / L) : Vec3();
    vel += (desired - vel) * std::min(1.0f, resp * dt);
}

void BugEntity::PickTarget(GameContext& ctx)
{
    const BugDef& d = *def;
    const World& w = *ctx.world;
    const float R = d.move == BugMove::Dart ? 7.0f : d.move == BugMove::Buzz ? 5.5f : d.move == BugMove::Drift ? 4.0f : 4.5f;
    for (int tries = 0; tries < 4; ++tries)
    {
        const float a = rng.Range(0.0f, 6.283f), r = rng.Range(0.3f, 1.0f) * R;
        Vec3 t(home.x + std::cos(a) * r, pos.y, home.z + std::sin(a) * r);
        if (IsFlier(d.move))
        {
            float fy = groundY;
            bool water = false;
            if (!FloorInColumn(w, FloorToInt(t.x), FloorToInt(t.z), FloorToInt(pos.y) + 3, FloorToInt(pos.y) - 9, fy, water))
            {
                if (!hasGround) continue;
                fy = groundY;
            }
            float lo = 0.8f, hi = 2.0f;
            switch (d.art)
            {
            case BugArt::Dragonfly:
            case BugArt::Damselfly: lo = 0.8f, hi = 2.0f; break;
            case BugArt::Cicada: lo = 1.6f, hi = 3.6f; break;
            case BugArt::Bee: lo = 0.7f, hi = 1.5f; break;
            case BugArt::Firefly: lo = 0.5f, hi = 2.4f; break;
            case BugArt::Moth: lo = 0.8f, hi = (d.move == BugMove::Drift ? 3.0f : 2.2f); break;
            default: lo = 0.7f, hi = 2.3f; break;
            }
            float y = fy + rng.Range(lo, hi);
            const float cl = CeilingAbove(w, FloorToInt(t.x), FloorToInt(t.z), fy, 8) - 0.4f;
            y = std::min(y, std::max(fy + 0.4f, cl));
            landTarget = false;
            if (d.move == BugMove::Flutter && !water && rng.F() < 0.32f && d.art != BugArt::Moth)
            {
                y = fy + 0.06f;
                landTarget = true;
            }
            t.y = y;
            target = t;
            return;
        }
        // ground crawlers / skaters: stay on their surface
        if (AheadOk(ctx, t.x, t.z))
        {
            target = t;
            return;
        }
    }
    // nowhere to go: rest a while
    st = BSt::Hover;
    timer = rng.Range(1.0f, 3.0f);
    target = pos;
}

float BugEntity::GlowAmount() const
{
    if (!def->glow) return 0.0f;
    float g = 1.0f;
    switch (def->art)
    {
    case BugArt::Firefly:
    {
        // blink: a short bright flash, a pause, repeat
        const float t = std::fmod(glowT * 0.55f + static_cast<float>(index) * 0.37f, 1.0f);
        g = 0.12f + 0.88f * SmoothStep(0.0f, 0.18f, t) * (1.0f - SmoothStep(0.5f, 0.72f, t));
        break;
    }
    case BugArt::Glowworm: g = 0.65f + 0.35f * std::sin(glowT * 1.6f); break;
    default: g = 0.75f + 0.25f * std::sin(glowT * 2.4f + static_cast<float>(index)); break;
    }
    return g * dim;
}

// VOXEL_STATS: running cost of the bug entities (update + draw), printed from BugSystem::Update.
static double g_bugCostMs = 0.0;
static double NowMs()
{
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

void BugEntity::Update(GameContext& ctx, float dt)
{
    struct CostTimer
    {
        double t0 = NowMs();
        ~CostTimer() { g_bugCostMs += NowMs() - t0; }
    } costTimer;
    dt = std::min(dt, 0.1f);
    const BugDef& d = *def;
    glowT += dt;
    const bool flier = IsFlier(d.move);
    const bool resting = st == BSt::Perch || (!flier && st == BSt::Hover);
    phase += dt * (flier && !resting ? WingRate(d) : 2.0f);

    probeT -= dt;
    if (probeT <= 0.0f)
    {
        probeT = 0.22f + rng.F() * 0.1f;
        ProbeGround(ctx);
    }

    // ---- the player: scared by running, calmed by sneaking ----
    const Vec3 pp = ctx.player->Position();
    const Vec3 pc = pp + Vec3(0.0f, 0.9f, 0.0f);
    const Vec3 dv = Center() - pc;
    const float dist = Length(dv);
    const Vec3 pv = ctx.player->Velocity();
    const float pspeed = std::sqrt(pv.x * pv.x + pv.z * pv.z);
    float stealth = 1.0f;
    if (ctx.player->IsSprinting()) stealth = 1.7f;
    else if (ctx.input && ctx.input->keyDown[0x10]) stealth = 0.45f;
    else if (pspeed < 0.3f) stealth = 0.75f;
    float scare = FleeRadius(d) * stealth * (st == BSt::Perch ? 0.75f : 1.0f);
    if (d.move == BugMove::Hang)
    {
        // glowworms just dim when someone walks by
        dim += ((dist < 2.2f ? 0.18f : 1.0f) - dim) * std::min(1.0f, dt * 3.0f);
    }
    else if (!pinned && st != BSt::Flee && st != BSt::Leave && dist < scare)
    {
        reactT += dt;
        if (reactT >= reactDelay) StartFlee(pp);
    }
    else
        reactT = std::max(0.0f, reactT - dt * 2.0f);

    // ---- leave when the conditions stop suiting it ----
    suitT -= dt;
    if (suitT <= 0.0f)
    {
        suitT = rng.Range(2.5f, 4.0f);
        if (!pinned && st != BSt::Leave && !BugSuits(ctx, d) && rng.F() < 0.6f)
        {
            st = BSt::Leave;
            leaveT = 0.0f;
            const float a = rng.Range(0.0f, 6.283f);
            leaveDir = Vec3(std::cos(a), 0.0f, std::sin(a));
        }
    }

    const World& w = *ctx.world;
    Vec3 prev = pos;

    // =========================== movement ===========================
    if (d.move == BugMove::Hang)
    {
        vel = Vec3();
        // sways gently on its thread
    }
    else if (flier)
    {
        switch (st)
        {
        case BSt::Move:
        {
            const float sp = CruiseSpeed(d) * (d.move == BugMove::Flutter ? (0.8f + 0.4f * std::sin(phase * 0.5f)) : 1.0f);
            Steer(target, sp, d.move == BugMove::Dart ? 5.0f : 2.8f, dt);
            if (d.move == BugMove::Flutter || d.move == BugMove::Drift)
                vel.y += std::sin(phase * (d.move == BugMove::Flutter ? 0.5f : 0.35f)) * (d.move == BugMove::Flutter ? 1.3f : 0.3f) * dt;
            if (Length(target - pos) < (landTarget ? 0.18f : 0.4f))
            {
                if (landTarget)
                {
                    st = BSt::Perch;
                    timer = rng.Range(2.0f, 6.0f);
                }
                else if (d.move == BugMove::Dart || d.move == BugMove::Buzz || d.move == BugMove::Drift)
                {
                    st = BSt::Hover;
                    timer = d.move == BugMove::Dart ? rng.Range(0.7f, 2.4f) : rng.Range(0.3f, 1.4f);
                }
                else
                    PickTarget(ctx);
            }
            break;
        }
        case BSt::Hover:
        {
            const Vec3 jit(std::sin(glowT * 7.0f + index) * 0.08f, std::sin(glowT * 5.3f) * 0.06f, std::cos(glowT * 6.1f + index) * 0.08f);
            Steer(target + jit, 1.0f, 6.0f, dt);
            timer -= dt;
            if (timer <= 0.0f)
            {
                st = BSt::Move;
                PickTarget(ctx);
            }
            break;
        }
        case BSt::Perch:
            vel = vel * std::max(0.0f, 1.0f - dt * 8.0f);
            Steer(target, 0.3f, 6.0f, dt);
            timer -= dt;
            if (timer <= 0.0f)
            {
                st = BSt::Move;
                landTarget = false;
                PickTarget(ctx);
                const float col[4] = {1, 1, 0.9f, 0.5f};
                ctx.particles->SpawnBurst(ParticleType::Pollen, pos, 2, col, 0.3f, 0.05f, 0.7f, 0.2f, 0.1f);
            }
            break;
        case BSt::Flee:
        {
            Vec3 tgt = pos + leaveDir * 6.0f + Vec3(0.0f, 1.0f, 0.0f);
            if (d.move == BugMove::Drift) tgt.y = pos.y + 1.2f;
            Steer(tgt, FleeSpeed(d), 6.0f, dt);
            vel.x += std::sin(glowT * 17.0f) * 1.2f * dt;
            timer -= dt;
            if (timer <= 0.0f)
            {
                st = BSt::Move;
                home = pos;
                PickTarget(ctx);
            }
            break;
        }
        case BSt::Leave:
        {
            leaveT += dt;
            Steer(pos + leaveDir * 8.0f + Vec3(0.0f, 1.4f, 0.0f), CruiseSpeed(d) * 1.4f + 0.6f, 2.0f, dt);
            if (leaveT > 7.0f) alive = false;
            break;
        }
        }
        pos += vel * dt;
        // stay clear of the ground and the ceiling
        if (hasGround && st != BSt::Perch && !(st == BSt::Move && landTarget))
        {
            const float lo = groundY + (d.move == BugMove::Dart ? 0.5f : 0.3f);
            if (pos.y < lo) pos.y += (lo - pos.y) * std::min(1.0f, dt * 6.0f), vel.y = std::max(vel.y, 0.0f);
        }
        if (hasGround && pos.y > ceilY - 0.25f) pos.y += (ceilY - 0.25f - pos.y) * std::min(1.0f, dt * 6.0f);
    }
    else if (d.move == BugMove::Hop)
    {
        if (hopT >= 0.0f)
        {
            const float dur = st == BSt::Flee ? 0.26f : 0.36f;
            hopT += dt / dur;
            const float u = Saturate(hopT);
            pos = Lerp(hopA, hopB, u);
            pos.y += 0.55f * 4.0f * u * (1.0f - u) * (st == BSt::Flee ? 1.3f : 1.0f);
            pitch = -0.7f * std::sin(u * 3.14159f);
            if (hopT >= 1.0f)
            {
                hopT = -1.0f;
                pos = hopB;
                groundY = hopB.y;
                pitch = 0.0f;
                timer = st == BSt::Flee ? rng.Range(0.05f, 0.2f) : rng.Range(0.8f, 2.8f);
                if (st == BSt::Flee) timer = 0.05f;
            }
        }
        else
        {
            timer -= dt;
            if (timer <= 0.0f)
            {
                if (st == BSt::Leave)
                {
                    leaveT += 1.0f;
                    if (leaveT > 8.0f) alive = false;
                }
                if (st == BSt::Flee && rng.F() < 0.2f) { st = BSt::Hover; }
                // choose a hop
                Vec3 dir;
                float len;
                if (st == BSt::Flee || st == BSt::Leave)
                    dir = Normalize(leaveDir + Vec3(rng.Range(-0.4f, 0.4f), 0.0f, rng.Range(-0.4f, 0.4f))), len = rng.Range(1.6f, 2.6f);
                else
                {
                    const float a = rng.Range(0.0f, 6.283f);
                    dir = Vec3(std::cos(a), 0.0f, std::sin(a));
                    len = rng.Range(0.6f, 1.4f);
                }
                const Vec3 dest = pos + dir * len;
                float fy = 0.0f;
                bool water = false;
                if (hasGround && FloorInColumn(w, FloorToInt(dest.x), FloorToInt(dest.z), FloorToInt(groundY) + 2, FloorToInt(groundY) - 2, fy, water) &&
                    !water && std::fabs(fy - groundY) < 1.05f)
                {
                    hopA = pos;
                    hopB = Vec3(dest.x, fy, dest.z);
                    hopT = 0.0f;
                    yaw = std::atan2(dir.x, dir.z);
                }
                else
                    timer = 0.3f;
            }
        }
        if (st == BSt::Flee && hopT < 0.0f)
        {
            // keep fleeing for a bit, then calm down
            leaveT += dt;
            if (leaveT > 2.5f) st = BSt::Move, leaveT = 0.0f, timer = 1.0f;
        }
        if (st == BSt::Flee && hopT >= 0.0f) leaveT = 0.0f;
        if (st == BSt::Move || st == BSt::Hover || st == BSt::Perch) st = BSt::Perch;
    }
    else // Crawl, Skate
    {
        switch (st)
        {
        case BSt::Move:
        {
            const Vec3 to = target - pos;
            const float L = std::sqrt(to.x * to.x + to.z * to.z);
            if (L < 0.12f)
            {
                st = BSt::Hover;
                timer = rng.Range(0.8f, 4.0f);
                vel = Vec3();
            }
            else
            {
                const float sp = CruiseSpeed(d);
                const Vec3 dir(to.x / L, 0.0f, to.z / L);
                vel += (dir * sp - vel) * std::min(1.0f, dt * 5.0f);
                if (probeT > 0.2f && !AheadOk(ctx, pos.x + dir.x * 0.6f, pos.z + dir.z * 0.6f))
                {
                    st = BSt::Hover;
                    timer = 0.3f;
                    vel = Vec3();
                }
            }
            break;
        }
        case BSt::Hover:
            vel = vel * std::max(0.0f, 1.0f - dt * 8.0f);
            timer -= dt;
            if (timer <= 0.0f)
            {
                st = BSt::Move;
                PickTarget(ctx);
            }
            break;
        case BSt::Flee:
        {
            const Vec3 dir = leaveDir;
            vel += (dir * FleeSpeed(d) - vel) * std::min(1.0f, dt * 8.0f);
            if (probeT > 0.2f && !AheadOk(ctx, pos.x + dir.x * 0.7f, pos.z + dir.z * 0.7f))
                leaveDir = Normalize(Vec3(-dir.z, 0.0f, dir.x));
            timer -= dt;
            if (timer <= 0.0f)
            {
                st = BSt::Hover;
                timer = 1.0f;
                home = pos;
            }
            break;
        }
        case BSt::Leave:
            leaveT += dt;
            vel = vel * std::max(0.0f, 1.0f - dt * 5.0f);
            if (leaveT > 5.0f) alive = false;
            break;
        case BSt::Perch: st = BSt::Hover; break;
        }
        pos += vel * dt;
        if (hasGround)
        {
            if (std::fabs(groundY - pos.y) > 1.5f) pos.y = groundY;
            pos.y += (groundY + 0.01f - pos.y) * std::min(1.0f, dt * 10.0f);
        }
        if (d.move == BugMove::Skate && onWater)
        {
            // little water-strider ripples
            if (Length(vel) > 0.2f && rng.F() < dt * 3.0f)
            {
                const float col[4] = {1, 1, 1, 0.5f};
                ctx.particles->SpawnBurst(ParticleType::Spray, pos, 1, col, 0.05f, 0.1f, 0.5f, 0.0f, 0.02f);
            }
        }
    }

    // ---- facing ----
    const Vec3 mv = pos - prev;
    if (hopT < 0.0f && (mv.x * mv.x + mv.z * mv.z) > 1e-6f)
    {
        float want = std::atan2(mv.x, mv.z), dyaw = want - yaw;
        while (dyaw > PI) dyaw -= 2.0f * PI;
        while (dyaw < -PI) dyaw += 2.0f * PI;
        yaw += dyaw * std::min(1.0f, dt * (d.move == BugMove::Crawl ? 4.0f : 8.0f));
    }
    if (hopT < 0.0f) pitch += (0.0f - pitch) * std::min(1.0f, dt * 10.0f);
}

// ---------------------------------------------------------------------------------------------
// Models
// ---------------------------------------------------------------------------------------------
struct BugPainter
{
    std::vector<RenderBox>& out;
    float u;
    float glow; // 0..1 for glowing bugs

    RenderBox& Box(const Mat34& m, const Vec3& c, const Vec3& s, uint32_t col, float emit = 0.0f)
    {
        RenderBox& b = PushBox(out, m, c * u, s * u, col, BOX_NO_SHADOW | (emit > 0.0f ? BOX_EMISSIVE : BOX_NONE));
        b.emissive = static_cast<uint8_t>(std::min(255.0f, emit * 255.0f));
        b.pixelDensity = 12.0f;
        return b;
    }
};

void DrawFlutter(BugPainter& P, const BugDef& d, const Mat34& root, float flap, float glow)
{
    const bool moth = d.art == BugArt::Moth;
    const uint32_t dark = RGBA8(42, 32, 24);
    const uint32_t c1 = d.c1, c2 = d.c2, c3 = d.c3, mid = ShadeColor(c1, 0.92f);
    const float gl = d.glow ? 0.35f * glow : 0.0f;
    P.Box(root, {0, 0, 0}, {1.4f, 1.4f, 6.6f}, moth ? RGBA8(120, 100, 86) : dark);
    P.Box(root, {0, 0.1f, 4.0f}, {1.8f, 1.8f, 1.8f}, dark);
    P.Box(root, {-0.8f, 1.0f, 5.5f}, {0.3f, 0.3f, 2.6f}, dark);
    P.Box(root, {0.8f, 1.0f, 5.5f}, {0.3f, 0.3f, 2.6f}, dark);
    const bool tails = d.size >= 1.1f;
    for (int s = -1; s <= 1; s += 2)
    {
        const float fs = static_cast<float>(s);
        const Mat34 h = root * Mat34::Translate(Vec3(fs * 0.7f * P.u, 0.5f * P.u, 0.6f * P.u)) * Mat34::RotateZ(fs * flap);
        P.Box(h, {fs * 3.7f, 0, 1.9f}, {moth ? 7.2f : 6.8f, 0.5f, moth ? 5.0f : 5.6f}, c1, gl);
        P.Box(h, {fs * 1.7f, 0.12f, 1.5f}, {3.2f, 0.5f, 3.8f}, c2, gl);
        P.Box(h, {fs * 6.9f, 0, 1.9f}, {0.7f, 0.55f, moth ? 4.8f : 5.4f}, c3, gl * 0.5f);
        P.Box(h, {fs * 3.0f, -0.05f, -2.5f}, {5.2f, 0.4f, 4.0f}, mid, gl);
        P.Box(h, {fs * 4.0f, 0.18f, -2.7f}, {1.5f, 0.45f, 1.5f}, c3, gl * 0.5f);
        P.Box(h, {fs * 4.2f, 0.18f, 3.2f}, {1.1f, 0.5f, 1.1f}, moth ? c3 : RGBA8(255, 255, 255), gl);
        if (tails) P.Box(h, {fs * 2.9f, -0.05f, -5.0f}, {1.0f, 0.35f, 2.8f}, c3, gl);
    }
}

void DrawDragonfly(BugPainter& P, const BugDef& d, const Mat34& root, float fl, bool damsel, bool resting)
{
    const uint32_t c1 = d.c1, c2 = d.c2;
    const float L = damsel ? 11.0f : 9.0f, th = damsel ? 0.8f : 1.2f;
    P.Box(root, {0, 0, 2.2f}, {1.8f, 1.8f, 3.0f}, ShadeColor(c1, 1.1f));
    P.Box(root, {0, 0.05f, 4.4f}, {2.2f, 2.0f, 1.6f}, c2);
    P.Box(root, {-0.9f, 0.3f, 4.9f}, {0.9f, 1.4f, 0.9f}, ShadeColor(c2, 1.25f));
    P.Box(root, {0.9f, 0.3f, 4.9f}, {0.9f, 1.4f, 0.9f}, ShadeColor(c2, 1.25f));
    for (int i = 0; i < 5; ++i)
    {
        const float z = 0.4f - (static_cast<float>(i) + 0.5f) * (L / 5.0f);
        P.Box(root, {0, 0, z}, {th, th, L / 5.0f + 0.15f}, (i % 2) ? c2 : c1);
    }
    const uint32_t wing = RGBA8(220, 238, 255, 150);
    for (int s = -1; s <= 1; s += 2)
    {
        const float fs = static_cast<float>(s);
        for (int pr = 0; pr < 2; ++pr)
        {
            const float z = pr == 0 ? 2.9f : 1.2f;
            const float ang = resting ? 0.15f : std::sin(fl * (pr ? 1.0f : -1.0f)) * 0.45f;
            const Mat34 h = root * Mat34::Translate(Vec3(fs * 0.8f * P.u, 0.8f * P.u, z * P.u)) * Mat34::RotateZ(fs * ang);
            const float wl = damsel ? 4.6f : 6.6f;
            P.Box(h, {fs * wl * 0.5f, 0, pr ? -0.4f : 0.2f}, {wl, 0.15f, damsel ? 1.5f : 2.2f}, wing);
            P.Box(h, {fs * (wl - 0.4f), 0.06f, pr ? -0.4f : 0.2f}, {0.5f, 0.18f, 0.6f}, c2);
        }
    }
}

void DrawBeetle(BugPainter& P, const BugDef& d, const Mat34& root, float walk, bool moving, float glow)
{
    const uint32_t c1 = d.c1, c2 = d.c2, c3 = d.c3, dark = RGBA8(38, 28, 22);
    const bool stag = d.art == BugArt::Stag, scarab = d.art == BugArt::Scarab;
    const float gl = d.glow ? glow : 0.0f;
    const float h = 1.4f;
    // legs
    for (int s = -1; s <= 1; s += 2)
        for (int i = 0; i < 3; ++i)
        {
            const float fs = static_cast<float>(s);
            const float sw = moving ? std::sin(walk * 1.0f + static_cast<float>(i) * 2.1f + (s > 0 ? 3.14f : 0.0f)) * 0.5f : 0.0f;
            const Mat34 hp = root * Mat34::Translate(Vec3(fs * 2.0f * P.u, 0.7f * P.u, (1.6f - static_cast<float>(i) * 2.0f) * P.u)) * Mat34::RotateY(sw);
            P.Box(hp, {fs * 1.1f, -0.1f, 0}, {2.4f, 0.55f, 0.55f}, dark);
            P.Box(hp, {fs * 2.2f, -0.55f, 0}, {0.55f, 1.2f, 0.55f}, dark);
        }
    // shell (two elytra with a seam)
    for (int s = -1; s <= 1; s += 2)
    {
        const float fs = static_cast<float>(s);
        P.Box(root, {fs * 1.05f, h + 0.7f, -0.9f}, {2.0f, 2.2f, 6.0f}, c1, gl * 0.2f);
        P.Box(root, {fs * 1.15f, h + 1.0f, -0.5f}, {1.2f, 1.9f, 4.0f}, ShadeColor(c2, 1.15f), gl * 0.3f);
        P.Box(root, {fs * 2.05f, h + 0.4f, -0.9f}, {0.4f, 1.6f, 5.6f}, scarab ? c3 : ShadeColor(c1, 0.8f));
    }
    P.Box(root, {0, h + 0.7f, -0.9f}, {0.35f, 2.3f, 6.1f}, gl > 0.0f ? c3 : ShadeColor(c1, 0.5f), gl * 0.9f);
    if (gl > 0.0f)
        for (int i = 0; i < 3; ++i) P.Box(root, {0, h + 1.9f, -2.5f + static_cast<float>(i) * 1.8f}, {2.6f, 0.3f, 0.5f}, c3, gl);
    // pronotum + head
    P.Box(root, {0, h + 0.5f, 3.0f}, {3.4f, 1.9f, 2.2f}, ShadeColor(c1, 0.85f), gl * 0.2f);
    P.Box(root, {0, h + 0.1f, 4.6f}, {2.2f, 1.2f, 1.6f}, dark);
    if (stag)
    {
        const bool horn = d.size > 1.1f;
        if (horn)
        {
            P.Box(root, {0, h + 0.8f, 5.6f}, {0.8f, 0.9f, 2.6f}, c3);
            P.Box(root, {0, h + 1.6f, 6.5f}, {0.7f, 0.9f, 1.2f}, c3);
        }
        else
            for (int s = -1; s <= 1; s += 2)
            {
                const float fs = static_cast<float>(s);
                const Mat34 m = root * Mat34::Translate(Vec3(fs * 0.7f * P.u, (h + 0.1f) * P.u, 5.2f * P.u)) * Mat34::RotateY(-fs * 0.45f);
                P.Box(m, {0, 0, 1.4f}, {0.55f, 0.6f, 3.0f}, c3);
                P.Box(m, {-fs * 0.4f, 0, 3.0f}, {0.5f, 0.6f, 1.0f}, c3);
            }
    }
    else
    {
        P.Box(root, {-0.6f, h + 0.5f, 5.8f}, {0.25f, 0.25f, 1.6f}, dark);
        P.Box(root, {0.6f, h + 0.5f, 5.8f}, {0.25f, 0.25f, 1.6f}, dark);
    }
}

void DrawLadybug(BugPainter& P, const BugDef& d, const Mat34& root, float walk, bool moving)
{
    const uint32_t dark = RGBA8(30, 24, 20);
    for (int s = -1; s <= 1; s += 2)
        for (int i = 0; i < 3; ++i)
        {
            const float fs = static_cast<float>(s);
            const float sw = moving ? std::sin(walk + static_cast<float>(i) * 2.1f + (s > 0 ? 3.14f : 0.0f)) * 0.5f : 0.0f;
            const Mat34 hp = root * Mat34::Translate(Vec3(fs * 1.7f * P.u, 0.5f * P.u, (1.4f - static_cast<float>(i) * 1.5f) * P.u)) * Mat34::RotateY(sw);
            P.Box(hp, {fs * 0.9f, -0.2f, 0}, {1.8f, 0.45f, 0.45f}, dark);
        }
    P.Box(root, {0, 1.5f, -0.2f}, {4.6f, 2.8f, 4.8f}, d.c1);
    P.Box(root, {0, 2.6f, -0.4f}, {3.6f, 1.2f, 3.6f}, ShadeColor(d.c1, 1.18f));
    P.Box(root, {0, 1.6f, -0.2f}, {0.3f, 3.0f, 5.0f}, dark);
    const float sp[6][2] = {{-1.3f, 1.0f}, {1.3f, 1.0f}, {-1.5f, -1.0f}, {1.5f, -1.0f}, {-0.7f, -2.0f}, {0.7f, -2.0f}};
    for (int i = 0; i < 6; ++i) P.Box(root, {sp[i][0], 3.1f - std::fabs(sp[i][0]) * 0.3f, sp[i][1]}, {1.0f, 0.3f, 1.0f}, dark);
    P.Box(root, {0, 1.4f, 2.7f}, {3.0f, 2.0f, 1.6f}, dark);
    P.Box(root, {-0.8f, 1.8f, 3.5f}, {0.7f, 0.6f, 0.4f}, RGBA8(250, 250, 250));
    P.Box(root, {0.8f, 1.8f, 3.5f}, {0.7f, 0.6f, 0.4f}, RGBA8(250, 250, 250));
}

void DrawHopper(BugPainter& P, const BugDef& d, const Mat34& root, float hopU, bool cricket, bool flea)
{
    const uint32_t c1 = d.c1, c2 = d.c2, dark = RGBA8(40, 30, 22);
    const float crouch = hopU < 0.0f ? 1.0f : 0.0f;
    const float len = flea ? 4.0f : 7.5f;
    const float h = crouch > 0.5f ? 1.5f : 2.0f;
    P.Box(root, {0, h, 0}, {2.0f, 2.0f, len}, c1);
    P.Box(root, {0, h + 1.0f, -0.4f}, {1.8f, 0.5f, len * 0.8f}, c2);
    P.Box(root, {0, h + 0.3f, len * 0.5f + 0.6f}, {1.9f, 2.2f, 1.8f}, ShadeColor(c1, 1.1f));
    P.Box(root, {-1.0f, h + 0.7f, len * 0.5f + 1.1f}, {0.5f, 0.7f, 0.7f}, RGBA8(20, 16, 20));
    P.Box(root, {1.0f, h + 0.7f, len * 0.5f + 1.1f}, {0.5f, 0.7f, 0.7f}, RGBA8(20, 16, 20));
    const float al = cricket ? 6.0f : 3.5f;
    P.Box(root, {-0.4f, h + 1.4f, len * 0.5f + 2.4f}, {0.22f, 0.22f, al}, dark);
    P.Box(root, {0.4f, h + 1.4f, len * 0.5f + 2.4f}, {0.22f, 0.22f, al}, dark);
    for (int s = -1; s <= 1; s += 2)
    {
        const float fs = static_cast<float>(s);
        // hind leg: thigh up and back, shank down
        const float ext = hopU >= 0.0f ? 0.7f : 0.0f; // stretched in flight
        const Mat34 th = root * Mat34::Translate(Vec3(fs * 1.2f * P.u, h * P.u, -len * 0.35f * P.u)) * Mat34::RotateX(0.5f - ext);
        P.Box(th, {0, 0, -1.6f}, {0.8f, 0.9f, 3.4f}, ShadeColor(c1, 0.9f));
        const Mat34 sh = th * Mat34::Translate(Vec3(0, 0, -3.2f * P.u)) * Mat34::RotateX(-1.5f + ext * 1.6f);
        P.Box(sh, {0, 0, 1.8f}, {0.5f, 0.5f, 3.8f}, dark);
        P.Box(root, {fs * 1.1f, h - 1.0f, len * 0.3f}, {0.35f, 1.6f, 0.35f}, dark);
        P.Box(root, {fs * 1.1f, h - 1.0f, -len * 0.05f}, {0.35f, 1.6f, 0.35f}, dark);
    }
}

void DrawMantis(BugPainter& P, const BugDef& d, const Mat34& root, float sway)
{
    const uint32_t c1 = d.c1, c2 = d.c2, c3 = d.c3, dark = RGBA8(30, 40, 24);
    P.Box(root, {0, 3.0f, -2.0f}, {1.9f, 1.9f, 6.2f}, c1);
    P.Box(root, {0, 3.9f, -2.2f}, {2.5f, 0.5f, 5.4f}, c2);
    const Mat34 th = root * Mat34::Translate(Vec3(0, 3.4f * P.u, 0.8f * P.u)) * Mat34::RotateX(-0.85f + std::sin(sway * 0.6f) * 0.05f);
    P.Box(th, {0, 0, 1.6f}, {1.3f, 1.3f, 4.6f}, ShadeColor(c1, 1.1f));
    const Mat34 hd = th * Mat34::Translate(Vec3(0, 0, 4.0f * P.u)) * Mat34::RotateX(0.7f + std::sin(sway * 0.4f) * 0.1f);
    P.Box(hd, {0, 0, 0.7f}, {2.4f, 1.4f, 1.6f}, ShadeColor(c1, 1.15f));
    P.Box(hd, {-1.1f, 0.3f, 1.2f}, {0.8f, 0.9f, 0.8f}, RGBA8(30, 24, 20));
    P.Box(hd, {1.1f, 0.3f, 1.2f}, {0.8f, 0.9f, 0.8f}, RGBA8(30, 24, 20));
    for (int s = -1; s <= 1; s += 2)
    {
        const float fs = static_cast<float>(s);
        const Mat34 arm = th * Mat34::Translate(Vec3(fs * 0.9f * P.u, -0.3f * P.u, 3.0f * P.u)) * Mat34::RotateX(0.9f + std::sin(sway * 0.5f + fs) * 0.08f);
        P.Box(arm, {0, 0, 1.4f}, {0.7f, 0.7f, 3.2f}, c3);
        const Mat34 fa = arm * Mat34::Translate(Vec3(0, 0, 3.0f * P.u)) * Mat34::RotateX(-1.8f);
        P.Box(fa, {0, 0, 1.2f}, {0.6f, 0.6f, 2.8f}, ShadeColor(c3, 1.1f));
        P.Box(root, {fs * 1.1f, 1.4f, -0.5f}, {0.4f, 2.8f, 0.4f}, dark);
        P.Box(root, {fs * 1.1f, 1.4f, -3.5f}, {0.4f, 2.8f, 0.4f}, dark);
    }
}

void DrawFirefly(BugPainter& P, const BugDef& d, const Mat34& root, float flap, float glow)
{
    const uint32_t dark = RGBA8(36, 30, 24);
    P.Box(root, {0, 0, 1.0f}, {1.8f, 1.6f, 3.4f}, dark);
    P.Box(root, {0, 0.1f, 3.2f}, {1.5f, 1.4f, 1.3f}, dark);
    P.Box(root, {0, 0.1f, 3.9f}, {1.2f, 0.9f, 0.4f}, RGBA8(210, 100, 80));
    P.Box(root, {0, -0.1f, -1.5f}, {2.2f, 1.8f, 3.0f}, glow > 0.05f ? d.c2 : ShadeColor(d.c2, 0.45f), glow);
    P.Box(root, {0, 0.7f, 0.9f}, {2.4f, 0.4f, 4.0f}, ShadeColor(dark, 1.2f));
    for (int s = -1; s <= 1; s += 2)
    {
        const float fs = static_cast<float>(s);
        const Mat34 h = root * Mat34::Translate(Vec3(fs * 0.8f * P.u, 0.9f * P.u, 0.5f * P.u)) * Mat34::RotateZ(fs * (0.5f + std::sin(flap) * 0.6f));
        P.Box(h, {fs * 2.0f, 0, -0.5f}, {4.0f, 0.18f, 2.2f}, RGBA8(200, 210, 220, 140));
    }
}

void DrawCicada(BugPainter& P, const BugDef& d, const Mat34& root, float buzz)
{
    P.Box(root, {0, 0, 0}, {3.0f, 3.0f, 7.0f}, d.c1);
    P.Box(root, {0, -0.2f, -1.0f}, {2.6f, 2.4f, 4.0f}, d.c2);
    P.Box(root, {0, 0.2f, 4.2f}, {4.2f, 2.0f, 2.0f}, ShadeColor(d.c1, 1.15f));
    P.Box(root, {-1.9f, 0.3f, 4.6f}, {0.9f, 1.2f, 1.0f}, RGBA8(220, 70, 60));
    P.Box(root, {1.9f, 0.3f, 4.6f}, {0.9f, 1.2f, 1.0f}, RGBA8(220, 70, 60));
    for (int s = -1; s <= 1; s += 2)
    {
        const float fs = static_cast<float>(s);
        const Mat34 h = root * Mat34::Translate(Vec3(fs * 1.4f * P.u, 1.2f * P.u, 2.0f * P.u)) * Mat34::RotateZ(fs * (0.45f + std::sin(buzz) * 0.15f)) * Mat34::RotateY(-fs * 0.18f);
        P.Box(h, {fs * 1.2f, 0, -4.0f}, {2.8f, 0.2f, 9.0f}, RGBA8(210, 235, 225, 150));
        P.Box(h, {fs * 0.1f, 0.05f, -4.0f}, {0.5f, 0.25f, 9.0f}, d.c2);
    }
}

void DrawBee(BugPainter& P, const BugDef& d, const Mat34& root, float buzz)
{
    P.Box(root, {0, 0, 2.2f}, {2.6f, 2.6f, 2.0f}, RGBA8(70, 52, 30));
    P.Box(root, {0, 0.1f, 3.9f}, {2.0f, 2.0f, 1.4f}, RGBA8(30, 24, 20));
    for (int i = 0; i < 3; ++i) P.Box(root, {0, -0.1f, 0.7f - static_cast<float>(i) * 1.5f}, {2.9f - i * 0.4f, 2.7f - i * 0.4f, 1.55f}, (i % 2 == 0) ? d.c1 : d.c2);
    P.Box(root, {0, -0.2f, -4.0f}, {0.5f, 0.5f, 0.9f}, RGBA8(30, 24, 20));
    for (int s = -1; s <= 1; s += 2)
    {
        const float fs = static_cast<float>(s);
        const Mat34 h = root * Mat34::Translate(Vec3(fs * 0.8f * P.u, 1.4f * P.u, 1.8f * P.u)) * Mat34::RotateZ(fs * (0.6f + std::sin(buzz) * 0.45f));
        P.Box(h, {fs * 2.0f, 0, -0.8f}, {4.2f, 0.15f, 2.6f}, RGBA8(230, 242, 255, 140));
    }
}

void DrawSnail(BugPainter& P, const BugDef& d, const Mat34& root, float t)
{
    const float st = std::sin(t * 1.2f) * 0.3f;
    P.Box(root, {0, 0.6f, 0}, {2.6f, 1.2f, 9.0f + st}, d.c2);
    P.Box(root, {0, 1.4f, 4.3f}, {2.0f, 1.8f, 2.0f}, ShadeColor(d.c2, 1.05f));
    P.Box(root, {-0.6f, 3.0f, 5.0f}, {0.3f, 2.0f, 0.3f}, ShadeColor(d.c2, 0.8f));
    P.Box(root, {0.6f, 3.0f, 5.0f}, {0.3f, 2.0f, 0.3f}, ShadeColor(d.c2, 0.8f));
    P.Box(root, {-0.6f, 4.2f, 5.0f}, {0.6f, 0.6f, 0.6f}, RGBA8(20, 16, 20));
    P.Box(root, {0.6f, 4.2f, 5.0f}, {0.6f, 0.6f, 0.6f}, RGBA8(20, 16, 20));
    P.Box(root, {0, 3.0f, -1.2f}, {4.8f, 4.0f, 4.8f}, d.c1);
    P.Box(root, {0, 3.4f, -1.0f}, {5.2f, 2.2f, 3.6f}, ShadeColor(d.c1, 0.78f));
    P.Box(root, {0, 4.0f, -1.2f}, {3.2f, 3.4f, 3.2f}, ShadeColor(d.c1, 1.15f));
    P.Box(root, {0, 4.9f, -1.2f}, {1.6f, 2.0f, 1.6f}, ShadeColor(d.c1, 0.85f));
}

void DrawSkater(BugPainter& P, const BugDef& d, const Mat34& root, float t, bool moving)
{
    P.Box(root, {0, 0.5f, 0}, {1.0f, 0.8f, 5.0f}, d.c1);
    P.Box(root, {0, 0.6f, 3.0f}, {1.2f, 0.9f, 1.2f}, ShadeColor(d.c1, 1.2f));
    for (int s = -1; s <= 1; s += 2)
    {
        const float fs = static_cast<float>(s);
        const float sw = moving ? std::sin(t * 0.8f + fs) * 0.5f : 0.0f;
        const Vec3 pts[3][2] = {{{fs * 0.4f, 0.6f, 2.0f}, {fs * 5.0f, 0.1f, 4.8f + sw}},
                                {{fs * 0.5f, 0.5f, 0.0f}, {fs * 6.4f, 0.1f, 0.5f - sw}},
                                {{fs * 0.4f, 0.5f, -1.5f}, {fs * 5.2f, 0.1f, -4.8f + sw}}};
        for (int i = 0; i < 3; ++i)
        {
            const Vec3 a = root.Point(pts[i][0] * P.u);
            const Vec3 b = root.Point(pts[i][1] * P.u);
            const Vec3 m = (a + b) * 0.5f + Vec3(0, 0.9f * P.u, 0);
            PushSegment(P.out, a, m, 0.014f, d.c2, BOX_NO_SHADOW);
            PushSegment(P.out, m, b, 0.012f, d.c2, BOX_NO_SHADOW);
        }
    }
}

void DrawGlowworm(BugPainter& P, const BugDef& d, const Mat34& root, float t, float glow, const Vec3& anchor, const Vec3& pos)
{
    for (int i = 0; i < 6; ++i)
    {
        const float y = -static_cast<float>(i) * 1.7f;
        const float sw = std::sin(t * 1.4f + static_cast<float>(i) * 0.7f) * 0.35f * static_cast<float>(i);
        const bool tail = i >= 4;
        P.Box(root, {sw, y, 0}, {1.9f - i * 0.1f, 1.9f, 1.9f - i * 0.1f}, tail ? d.c3 : d.c1, tail ? glow : glow * 0.25f);
    }
    P.Box(root, {0, 1.4f, 0}, {1.5f, 1.4f, 1.5f}, ShadeColor(d.c1, 1.2f));
    // the silk thread from the ceiling
    PushSegment(P.out, pos + Vec3(0, 1.4f * P.u, 0), Vec3(pos.x, anchor.y, pos.z), 0.008f, RGBA8(210, 240, 255, 150), BOX_NO_SHADOW | BOX_UNLIT);
}

void BugEntity::Draw(const GameContext& ctx, RenderList& out) const
{
    if (!def) return;
    struct CostTimer
    {
        double t0 = NowMs();
        ~CostTimer() { g_bugCostMs += NowMs() - t0; }
    } costTimer;
    const BugDef& d = *def;
    const float grow = EaseOutCubic(age / 0.5f);
    const float u = 0.04f * d.size * grow;
    if (u < 0.002f) return;
    (void)ctx;
    BugPainter P{out.boxes, u, GlowAmount()};
    const bool resting = st == BSt::Perch || (!IsFlier(d.move) && st == BSt::Hover);
    const bool moving = Length(vel) > 0.05f;
    const Mat34 root = Mat34::Translate(pos) * Mat34::RotateY(yaw) * Mat34::RotateX(pitch);
    switch (d.art)
    {
    case BugArt::Butterfly:
    case BugArt::Moth:
    {
        const float flap = resting ? 1.15f + 0.1f * std::sin(phase * 0.5f) : 0.2f + 0.75f * (0.5f + 0.5f * std::sin(phase));
        DrawFlutter(P, d, root, flap, P.glow);
        break;
    }
    case BugArt::Dragonfly: DrawDragonfly(P, d, root, phase, false, resting); break;
    case BugArt::Damselfly: DrawDragonfly(P, d, root, phase, true, resting); break;
    case BugArt::Beetle:
    case BugArt::Stag:
    case BugArt::Scarab: DrawBeetle(P, d, root, phase * 2.5f, moving, P.glow); break;
    case BugArt::Ladybug: DrawLadybug(P, d, root, phase * 3.0f, moving); break;
    case BugArt::Grasshopper: DrawHopper(P, d, root, hopT, false, false); break;
    case BugArt::Cricket: DrawHopper(P, d, root, hopT, true, false); break;
    case BugArt::Flea: DrawHopper(P, d, root, hopT, false, true); break;
    case BugArt::Mantis: DrawMantis(P, d, root, glowT * 2.0f); break;
    case BugArt::Firefly: DrawFirefly(P, d, root, phase, P.glow); break;
    case BugArt::Cicada: DrawCicada(P, d, root, phase); break;
    case BugArt::Bee: DrawBee(P, d, root, phase); break;
    case BugArt::Snail: DrawSnail(P, d, root, glowT); break;
    case BugArt::Skater: DrawSkater(P, d, root, phase * 2.0f, moving); break;
    case BugArt::Glowworm: DrawGlowworm(P, d, root, glowT, P.glow, Vec3(home.x, ceilY, home.z), pos); break;
    }
}

// ---------------------------------------------------------------------------------------------
// The system
// ---------------------------------------------------------------------------------------------
class BugSystem : public GameSystem
{
public:
    const char* Name() const override { return "BugSystem"; }
    void RegisterContent() override { RegisterBugItems(); }
    void OnDimensionChanged(GameContext&) override
    {
        m_swingT = -1.0f;
        m_spawnT = 0.5f;
    }
    void Update(GameContext& ctx, float dt) override;
    bool OnUse(GameContext& ctx, UseAction& use) override;
    void CollectRender(const GameContext& ctx, RenderList& out) override;
    void DrawHud(const GameContext& ctx, UiDrawList& ui) override;
    void Save(SaveWriter& w) const override;
    void Load(SaveReader& r, GameContext& ctx) override;

private:
    Rng m_rng{0xB06B06u};
    float m_spawnT = 1.0f;
    int m_frame = 0;
    float m_swingT = -1.0f, m_cool = 0.0f;
    bool m_swingHit = false;
    bool m_holdingNet = false;
    int m_netTier = 0;
    float m_nearBugT = 0.0f;
    bool m_nearBug = false;
    float m_twinkleT = 0.0f;
    float m_hintT = 0.0f;
    std::string m_hint;
    bool m_demoDone = false;
    std::map<std::string, int> m_counts;
    int m_serial = 1;

    void TrySpawn(GameContext& ctx);
    BugEntity* SpawnAt(GameContext& ctx, int idx, const Vec3& pos);
    void DoSwing(GameContext& ctx);
    bool CatchEntity(GameContext& ctx, Entity& e);
    void RunDemo(GameContext& ctx);
    static ItemId WildItem(const Entity& e);
};

BugEntity* BugSystem::SpawnAt(GameContext& ctx, int idx, const Vec3& p)
{
    auto e = std::make_unique<BugEntity>();
    int n = 0;
    const BugDef* t = BugTable(n);
    e->pos = p;
    e->Setup(&t[idx], idx, static_cast<uint32_t>(m_serial++) * 7919u + static_cast<uint32_t>(ctx.time * 100.0f));
    e->home = p;
    e->target = p;
    if (t[idx].move == BugMove::Hang)
    {
        e->ceilY = p.y + 1.15f;
    }
    BugEntity* raw = e.get();
    ctx.entities->Add(std::move(e));
    return raw;
}

void BugSystem::TrySpawn(GameContext& ctx)
{
    const World& w = *ctx.world;
    const Vec3 pp = ctx.player->Position();
    std::vector<Entity*> nearby;
    ctx.entities->Query(pp, 34.0f, nearby, KindBit(EntityKind::Bug));
    int count = 0;
    int perDef[BUG_MAX] = {};
    for (Entity* e : nearby)
        if (auto* b = dynamic_cast<BugEntity*>(e))
        {
            ++count;
            if (b->index < BUG_MAX) ++perDef[b->index];
        }
    const int cap = ctx.calendar->IsNight() ? 15 : 12;
    if (count >= cap) return;

    const float yaw = ctx.player->Yaw();
    for (int tries = 0; tries < 5; ++tries)
    {
        const float ang = m_rng.F() < 0.75f ? yaw + m_rng.Range(-1.4f, 1.4f) : m_rng.Range(0.0f, 6.283f);
        const float dist = m_rng.Range(6.5f, 24.0f);
        const int x = FloorToInt(pp.x + std::sin(ang) * dist), z = FloorToInt(pp.z + std::cos(ang) * dist);
        float fy = 0.0f;
        bool water = false;
        if (!FloorInColumn(w, x, z, FloorToInt(pp.y) + 5, FloorToInt(pp.y) - 9, fy, water)) continue;
        const uint32_t hab = HabitatMask(ctx.dimension, w.GetRegion(x, FloorToInt(fy), z));
        float ceil = CeilingAbove(w, x, z, fy, 6);
        const bool hasCeiling = ceil < fy + 5.9f;

        int n = 0;
        const BugDef* t = BugTable(n);
        float wt[BUG_MAX] = {};
        float total = 0.0f;
        for (int i = 0; i < n && i < BUG_MAX; ++i)
        {
            const BugDef& d = t[i];
            if (!(d.hab & hab)) continue;
            if (!BugSuits(ctx, d)) continue;
            const int maxPer = d.art == BugArt::Firefly ? 7 : d.art == BugArt::Glowworm ? 4 : 3;
            if (perDef[i] >= maxPer) continue;
            const bool aquatic = d.move == BugMove::Skate || d.move == BugMove::Dart;
            float f = d.weight * RarityMod(d.rarity);
            if (water)
            {
                if (!aquatic) continue;
            }
            else
            {
                if (d.move == BugMove::Skate) continue;
                if (d.move == BugMove::Dart && !(hab & (H_RIVER | H_LAKE | H_SWAMP))) f *= 0.3f;
            }
            if (d.move == BugMove::Hang && !hasCeiling) continue;
            // underground and tight spaces: no big fliers
            if (hasCeiling && ceil < fy + 3.0f && IsFlier(d.move) && d.move != BugMove::Drift) f *= 0.4f;
            wt[i] = f;
            total += f;
        }
        if (total <= 0.0f) continue;
        float r = m_rng.F() * total;
        int pick = -1;
        for (int i = 0; i < n && i < BUG_MAX; ++i)
        {
            r -= wt[i];
            if (r <= 0.0f && wt[i] > 0.0f)
            {
                pick = i;
                break;
            }
        }
        if (pick < 0) continue;
        const BugDef& d = t[pick];
        Vec3 p(static_cast<float>(x) + m_rng.Range(0.2f, 0.8f), fy, static_cast<float>(z) + m_rng.Range(0.2f, 0.8f));
        switch (d.move)
        {
        case BugMove::Hang: p.y = ceil - 1.15f; break;
        case BugMove::Crawl:
        case BugMove::Hop: p.y = fy + 0.02f; break;
        case BugMove::Skate: p.y = fy + 0.01f; break;
        default: p.y = std::min(fy + m_rng.Range(0.8f, 2.0f), std::max(fy + 0.5f, ceil - 0.5f)); break;
        }
        BugEntity* e = SpawnAt(ctx, pick, p);
        e->groundY = fy;
        e->ceilY = ceil;
        e->onWater = water;
        return;
    }
}

ItemId BugSystem::WildItem(const Entity& e)
{
    const std::string& s = e.species;
    const char* key = nullptr;
    if (s == "butterfly.monarch") key = "bug.monarch";
    else if (s == "butterfly.white") key = "bug.cabbage_white";
    else if (s == "butterfly.blue") key = "bug.azure_blue";
    else if (s == "butterfly.pink") key = "bug.sakura_swallowtail";
    else if (s == "butterfly.yellow") key = "bug.sulphur";
    else if (s == "butterfly.morpho") key = "bug.morpho";
    else if (s == "dragonfly")
    {
        const auto* wa = dynamic_cast<const wildlife::WildAnimal*>(&e);
        const int v = wa ? wa->variant : 0;
        key = v == 1 ? "bug.red_darter" : v == 2 ? "bug.jade_damselfly" : "bug.emperor_dragonfly";
    }
    return key ? Items::Find(key) : ITEM_NONE;
}

bool BugSystem::CatchEntity(GameContext& ctx, Entity& e)
{
    ItemId item = ITEM_NONE;
    Vec3 where = e.Center();
    uint32_t tint = 0xFFFFFFFFu;
    if (auto* b = dynamic_cast<BugEntity*>(&e))
    {
        item = b->def->item;
        tint = b->def->c1;
    }
    else
        item = WildItem(e);
    if (item == ITEM_NONE) return false;
    const ItemDef& idef = Items::Get(item);
    if (ctx.inventory->RoomFor(item) <= 0)
    {
        ctx.Toast("Your bag is full!", 0xFF7A8AF0u);
        PostUiSound("ui.error", 0.6f);
        return true; // it stays, the net is just not usable
    }
    const bool isNew = !ctx.collections->IsDiscovered(idef.key);
    ctx.game->GiveItem(item, 1, false);
    e.alive = false;
    const int cnt = ++m_counts[idef.key];
    ctx.Post(GameEventType::BugCaught, idef.key, 0, item, 1);
    CatchCard card;
    card.item = item;
    card.isNew = isNew;
    card.count = cnt;
    PushCatchCard(card);
    PostSound("bug.catch", where, 0.9f, 1.0f);
    PostUiSound(isNew ? "ui.quest" : "item.pickup", 0.7f);
    const float col[4] = {static_cast<float>(tint & 255u) / 255.0f, static_cast<float>((tint >> 8) & 255u) / 255.0f,
                          static_cast<float>((tint >> 16) & 255u) / 255.0f, 0.9f};
    ctx.particles->SpawnBurst(ParticleType::Sparkle, where, isNew || idef.rarity >= 3 ? 16 : 7, col, 1.6f, 0.14f, 0.8f, 0.6f, 0.2f);
    const float puff[4] = {1.0f, 1.0f, 1.0f, 0.55f};
    ctx.particles->SpawnBurst(ParticleType::Pollen, where, 6, puff, 0.9f, 0.08f, 0.8f, 0.3f, 0.2f);
    return true;
}

void BugSystem::DoSwing(GameContext& ctx)
{
    const Vec3 eye = ctx.game->EyePosition();
    const Vec3 look = ctx.player->LookDir();
    std::vector<Entity*> nearby;
    ctx.entities->Query(eye, NET_REACH + 1.0f, nearby, KindBit(EntityKind::Bug));
    Entity* best = nullptr;
    float bestScore = -1e9f;
    for (Entity* e : nearby)
    {
        if (!e->alive) continue;
        const Vec3 v = e->Center() - eye;
        const float d = Length(v);
        if (d > NET_REACH + e->radius || d < 0.05f) continue;
        const float c = Dot(v / d, look);
        const float thr = 0.78f + 0.16f * Saturate((d - 0.8f) / 2.9f) - 0.02f * static_cast<float>(m_netTier);
        if (c < thr) continue;
        // only things the net can actually take
        if (!dynamic_cast<BugEntity*>(e) && WildItem(*e) == ITEM_NONE) continue;
        const float score = c * 2.0f - d * 0.12f;
        if (score > bestScore) bestScore = score, best = e;
    }
    if (best)
        CatchEntity(ctx, *best);
    else
    {
        PostSound("bug.swish", eye + look * 1.5f, 0.6f, 1.0f);
        // a bug that was only just out of reach is startled
        for (Entity* e : nearby)
            if (auto* b = dynamic_cast<BugEntity*>(e))
                if (Length(b->Center() - eye) < NET_REACH + 1.2f) b->OnHit(ctx, DamageInfo{});
    }
}

bool BugSystem::OnUse(GameContext& ctx, UseAction& use)
{
    if (use.item == ITEM_NONE) return false;
    const ItemDef& def = Items::Get(use.item);
    if (def.tool != ToolType::BugNet) return false;
    if (use.entity && use.entity->kind == EntityKind::Npc) return false;
    if (!use.pressed) return true;
    if (m_swingT >= 0.0f || m_cool > 0.0f) return true;
    if (def.energy > 0.0f)
    {
        if (ctx.stats->energy < def.energy)
        {
            m_hint = "Too tired to swing the net...";
            m_hintT = 2.0f;
            PostUiSound("ui.error", 0.5f);
            return true;
        }
        ctx.stats->energy -= def.energy;
    }
    m_swingT = 0.0f;
    m_swingHit = false;
    m_cool = NET_COOLDOWN;
    m_netTier = def.toolTier;
    if (auto* tools = dynamic_cast<ToolsSystem*>(ctx.game->FindSystem("ToolsSystem")))
        tools->PlaySwing(Cozy::SwingKind::Chop, NET_SWING);
    PostSound("bug.swish", ctx.game->EyePosition() + ctx.player->LookDir(), 0.6f, 0.95f + 0.2f * m_rng.F());
    return true;
}

void BugSystem::RunDemo(GameContext& ctx)
{
    static const char* e = std::getenv("VOXEL_CATCH_DEMO");
    if (!e) return;
    const bool bugs = !std::strcmp(e, "bugs"), net = !std::strcmp(e, "net");
    if (!bugs && !net) return;
    Inventory& inv = *ctx.inventory;
    if (m_frame == 20)
        for (int i = 0; i < Inventory::HOTBAR; ++i)
            if (!inv.Slot(i).Empty() && Items::Get(inv.Slot(i).id).tool == (net ? ToolType::BugNet : ToolType::BugNet)) inv.Select(i);
    if (net && m_frame > 55 && m_demoDone) m_swingT = 0.12f; // freeze the swoosh for the screenshot
    if (m_demoDone || m_frame < 40) return;
    m_demoDone = true;
    static const char* keys[] = {"bug.monarch", "bug.cabbage_white", "bug.azure_blue", "bug.honey_bee", "bug.emperor_dragonfly",
                                 "bug.ladybug",  "bug.grasshopper",   "bug.firefly",    "bug.firefly",   "bug.firefly",
                                 "bug.luna_moth", "bug.stag_beetle",  "bug.cicada",     "bug.sakura_swallowtail", "bug.jade_damselfly"};
    int n = 0;
    const BugDef* t = BugTable(n);
    const Vec3 eye = ctx.game->EyePosition();
    const float yaw = ctx.player->Yaw();
    int made = 0;
    for (const char* k : keys)
    {
        int idx = -1;
        for (int i = 0; i < n; ++i)
            if (!std::strcmp(t[i].key, k)) idx = i;
        if (idx < 0) continue;
        for (int tries = 0; tries < 6; ++tries)
        {
            const float a = yaw + m_rng.Range(-0.4f, 0.4f), dist = m_rng.Range(2.2f, 5.5f);
            const int x = FloorToInt(eye.x + std::sin(a) * dist), z = FloorToInt(eye.z + std::cos(a) * dist);
            float fy = 0;
            bool water = false;
            if (!FloorInColumn(*ctx.world, x, z, FloorToInt(eye.y) + 6, FloorToInt(eye.y) - 40, fy, water) || water) continue;
            const BugDef& d = t[idx];
            Vec3 p(static_cast<float>(x) + 0.5f, fy + 0.02f, static_cast<float>(z) + 0.5f);
            if (IsFlier(d.move)) p.y = fy + m_rng.Range(0.9f, 2.0f);
            BugEntity* b = SpawnAt(ctx, idx, p);
            b->age = 0.6f;
            b->pinned = true;
            b->groundY = fy;
            if (d.glow) b->glowT = 0.2f + 0.37f * static_cast<float>(made);
            ++made;
            break;
        }
    }
    std::printf("CATCH_DEMO: spawned %d bugs\n", made);
}

void BugSystem::Update(GameContext& ctx, float dt)
{
    ++m_frame;
    static const bool stats = std::getenv("VOXEL_STATS") != nullptr;
    if (stats && m_frame % 120 == 0)
    {
        std::printf("Bugs: %.3f ms/frame (entities update+draw)\n", g_bugCostMs / 120.0);
        g_bugCostMs = 0.0;
    }
    m_hintT -= dt;
    if (!ctx.player || !ctx.world || !ctx.input) return;
    m_cool = std::max(0.0f, m_cool - dt);
    const ItemStack& sel = ctx.inventory->Selected();
    m_holdingNet = !sel.Empty() && Items::Get(sel.id).tool == ToolType::BugNet;

    m_spawnT -= dt;
    if (m_spawnT <= 0.0f)
    {
        m_spawnT = m_rng.Range(0.35f, 0.7f);
        TrySpawn(ctx);
    }

    // ---- the net ----
    static const bool freezeSwing = [] {
        const char* e = std::getenv("VOXEL_CATCH_DEMO");
        return e && !std::strcmp(e, "net");
    }();
    if (m_swingT >= 0.0f && !(freezeSwing && m_frame > 55))
    {
        m_swingT += dt;
        if (!m_swingHit && m_swingT >= NET_IMPACT)
        {
            m_swingHit = true;
            DoSwing(ctx);
        }
        if (m_swingT >= NET_SWING) m_swingT = -1.0f;
    }
    if (!m_holdingNet) m_swingT = std::min(m_swingT, -1.0f);

    // ---- with the net in hand, bugs nearby twinkle so they are easy to spot ----
    m_twinkleT -= dt;
    m_nearBugT -= dt;
    if (m_holdingNet && (m_twinkleT <= 0.0f || m_nearBugT <= 0.0f))
    {
        std::vector<Entity*> nearby;
        ctx.entities->Query(ctx.player->Position(), 7.0f, nearby, KindBit(EntityKind::Bug));
        m_nearBug = false;
        const Vec3 eye = ctx.game->EyePosition();
        for (Entity* e : nearby)
        {
            if (!dynamic_cast<BugEntity*>(e) && WildItem(*e) == ITEM_NONE) continue;
            if (Length(e->Center() - eye) < NET_REACH) m_nearBug = true;
            if (m_twinkleT <= 0.0f && m_rng.F() < 0.45f)
            {
                const float col[4] = {1.0f, 0.95f, 0.6f, 0.9f};
                ctx.particles->SpawnBurst(ParticleType::Sparkle, e->Center() + Vec3(0, 0.12f, 0), 1, col, 0.1f, 0.12f, 0.6f, 0.2f, 0.05f);
            }
        }
        m_nearBugT = 0.3f;
        if (m_twinkleT <= 0.0f) m_twinkleT = 0.8f;
    }
    if (!m_holdingNet) m_nearBug = false;
    RunDemo(ctx);
}

void BugSystem::CollectRender(const GameContext& ctx, RenderList& out)
{
    if (!ctx.player || !ctx.entities) return;
    // glow of the nearest fireflies / glowworms / glowing moths
    {
        std::vector<Entity*> nearby;
        const Vec3 pp = ctx.player->Position();
        ctx.entities->Query(pp, 20.0f, nearby, KindBit(EntityKind::Bug));
        struct Cand { const BugEntity* b; float d; };
        Cand best[4] = {};
        int nb = 0;
        for (Entity* e : nearby)
        {
            const auto* b = dynamic_cast<const BugEntity*>(e);
            if (!b || !b->Glows()) continue;
            const float d = Length(b->pos - pp);
            if (nb < 4) best[nb++] = {b, d};
            else
            {
                int worst = 0;
                for (int i = 1; i < 4; ++i)
                    if (best[i].d > best[worst].d) worst = i;
                if (d < best[worst].d) best[worst] = {b, d};
            }
        }
        for (int i = 0; i < nb; ++i)
        {
            const BugEntity* b = best[i].b;
            const float g = b->GlowAmount() * EaseOutCubic(b->age / 0.5f);
            if (g < 0.05f) continue;
            PointLight pl;
            pl.pos[0] = b->pos.x, pl.pos[1] = b->pos.y + 0.05f, pl.pos[2] = b->pos.z;
            pl.radius = b->def->art == BugArt::Firefly ? 3.4f : 3.0f;
            const uint32_t c = b->def->art == BugArt::Firefly ? b->def->c2 : b->def->c3;
            pl.color[0] = static_cast<float>(c & 255u) / 255.0f * g * 0.9f;
            pl.color[1] = static_cast<float>((c >> 8) & 255u) / 255.0f * g * 0.9f;
            pl.color[2] = static_cast<float>((c >> 16) & 255u) / 255.0f * g * 0.9f;
            out.lights.push_back(pl);
        }
    }

    // the net swoosh, in view space
    if (m_swingT >= 0.0f && m_holdingNet)
    {
        const float u = Saturate(m_swingT / NET_SWING);
        const int N = 10;
        Vec3 prev;
        for (int i = 0; i < N; ++i)
        {
            const float e = EaseInOut(Saturate(u * 1.15f - static_cast<float>(i) * 0.035f));
            if (u * 1.15f - static_cast<float>(i) * 0.035f < 0.0f) continue;
            const Vec3 p(0.62f - 1.3f * e, -0.42f + 0.62f * std::sin(e * 3.14159f) + 0.1f * e, 0.95f);
            if (i > 0 && Length(p - prev) > 0.002f)
            {
                const float k = 1.0f - static_cast<float>(i) / static_cast<float>(N);
                const int a = static_cast<int>(210.0f * k * k * (1.0f - SmoothStep(0.6f, 1.0f, u)));
                if (a > 4) PushSegment(out.boxes, prev, p, 0.012f + 0.05f * k, RGBA8(255, 255, 255, std::min(a, 255)), BOX_VIEW_SPACE | BOX_UNLIT | BOX_NO_SHADOW);
            }
            prev = p;
        }
    }
}

void BugSystem::DrawHud(const GameContext& ctx, UiDrawList& ui)
{
    using namespace UiTheme;
    if (!m_holdingNet || (m_hintT <= 0.0f && !m_nearBug)) return;
    UiPainter p;
    p.Begin(&ui, ctx.screenW, ctx.screenH);
    const std::string s = m_hintT > 0.0f ? m_hint : "Click to swing the net";
    const float a = m_hintT > 0.0f ? Saturate(m_hintT / 0.4f) : 0.65f + 0.35f * std::sin(ctx.time * 3.0f);
    const float w = p.TextW(s, 1.0f) + 22.0f;
    const UiRect r{std::floor(p.Width() * 0.5f - w * 0.5f), std::floor(p.Height() * 0.66f), w, 18.0f};
    p.Shadow(r, 8, 5, UiColor::Alpha(shadow, a), 2);
    p.Rect(r, UiColor::Alpha(plate, a), 8, UiColor::Alpha(plateLine, a), 1, UiColor::Alpha(plateBottom, a));
    p.TextIn(r, s, 1.0f, UiColor::Alpha(textLight, a), 1, UiColor::Alpha(textShadow, a));
}

void BugSystem::Save(SaveWriter& w) const
{
    w.U32(1);
    w.U32(static_cast<uint32_t>(m_counts.size()));
    for (const auto& kv : m_counts)
    {
        w.Str(kv.first);
        w.I32(kv.second);
    }
}

void BugSystem::Load(SaveReader& r, GameContext&)
{
    m_counts.clear();
    if (r.U32() != 1) return;
    const uint32_t n = r.U32();
    for (uint32_t i = 0; i < n && i < 4096 && r.Ok(); ++i)
    {
        const std::string k = r.Str();
        const int c = r.I32();
        if (!r.Ok()) break;
        m_counts[k] = c;
    }
}

REGISTER_GAME_SYSTEM(BugSystem, SYS_ORDER_BUGS);
} // namespace
