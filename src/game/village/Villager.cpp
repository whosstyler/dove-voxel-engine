#include "game/village/Villager.h"

#include <algorithm>
#include <cmath>

#include "audio/SoundCue.h"
#include "game/EntityPhysics.h"
#include "game/GameSystem.h"
#include "game/Player.h"
#include "game/village/VillageSystem.h"
#include "world/World.h"

namespace village
{
namespace
{
constexpr float PI = 3.14159265f;

float WrapAngle(float a)
{
    while (a > PI) a -= 2.0f * PI;
    while (a < -PI) a += 2.0f * PI;
    return a;
}
float TurnToward(float cur, float goal, float maxStep)
{
    const float d = WrapAngle(goal - cur);
    return WrapAngle(cur + std::clamp(d, -maxStep, maxStep));
}
float Damp(float rate, float dt) { return 1.0f - std::exp(-rate * dt); }
float Approach(float v, float goal, float rate, float dt) { return v + (goal - v) * Damp(rate, dt); }
float YawTo(const Vec3& from, const Vec3& to) { return std::atan2(to.x - from.x, to.z - from.z); }

// True when walking onto (x, z) from feet height y would fall far, climb a wall or wade into water.
bool Hazard(const World& w, float x, float y, float z)
{
    const float g = FindGroundBelow(w, x, y + 1.2f, z, 5);
    if (g < y - 2.1f || g > y + 1.15f) return true;
    const int ix = static_cast<int>(std::floor(x)), iz = static_cast<int>(std::floor(z));
    const int iy = static_cast<int>(std::floor(g + 0.05f));
    return IsWaterAt(w, ix, iy, iz) || IsWaterAt(w, ix, iy - 1, iz);
}
} // namespace

Villager::Villager(int npcIndex, const NpcProfile& p)
{
    kind = EntityKind::Npc;
    species = "villager:" + p.first;
    npc = npcIndex;
    name = p.name;
    personality = p.personality;
    look = p.look;
    radius = 0.28f;
    height = 1.38f * p.look.scale;
    persistent = true; // VillageSystem despawns them itself
    health = maxHealth = 1000.0f;
    m_blinkTimer = 1.0f + static_cast<float>(p.seed % 300u) * 0.01f;
}

void Villager::SetRoute(std::vector<Vec3> pts, Act act, const Vec3& actPosIn, float yawIn, bool hasYaw)
{
    route = std::move(pts);
    routeIdx = 0;
    goalAct = act;
    actPos = actPosIn;
    faceYaw = yawIn;
    hasFaceYaw = hasYaw;
    m_bestDist = 1e9f;
    m_progressTimer = 0.0f;
    m_stuckTimer = 0.0f;
    chatPartner = 0;
    if (route.empty()) current = (act == Act::Sit || act == Act::Sleep) ? current : act;
}

void Villager::TalkTo(const Vec3& target, float seconds)
{
    m_talkTarget = target;
    m_talkTimer = std::max(m_talkTimer, seconds);
}

void Villager::Wave(const Vec3& target)
{
    m_talkTarget = target;
    m_waveTimer = 1.8f;
    ShowEmote(Emote::Exclaim, 1.6f);
}

void Villager::ShowEmote(Emote e, float seconds)
{
    emote = e;
    emoteTimer = seconds;
}

void Villager::Celebrate(int reaction)
{
    m_reaction = reaction;
    m_celebrate = reaction >= 1 ? 1.4f : 0.0f;
    if (reaction == 2) happy = 1.0f, ShowEmote(Emote::Heart, 3.0f);
    else if (reaction == 1) happy = 0.8f, ShowEmote(Emote::Music, 2.5f);
    else if (reaction == 0) ShowEmote(Emote::Star, 2.0f);
    else sulk = 1.0f, ShowEmote(Emote::Angry, 2.5f);
}

bool Villager::Interact(GameContext& ctx)
{
    auto* sys = ctx.System<VillageSystem>("VillageSystem");
    return sys && sys->BeginTalk(ctx, npc);
}

void Villager::OnHit(GameContext& ctx, const DamageInfo& dmg)
{
    (void)dmg;
    hitFlash = 1.0f;
    flinch = 1.0f;
    sulk = 1.0f;
    ShowEmote(Emote::Angry, 1.8f);
    PostSound("npc.sad", Center(), 0.8f, 1.1f);
    if (ctx.player) TalkTo(ctx.player->EyePosition(), 0.6f);
}

void Villager::Update(GameContext& ctx, float dt)
{
    if (!ctx.world) return;
    const World& world = *ctx.world;
    if (ctx.player)
    {
        const Vec3 d = pos - ctx.player->Position();
        distToPlayer = Length(d);
    }
    // Far villagers tick at a quarter rate (accumulated dt keeps their speed right).
    m_accum += dt;
    ++m_frame;
    if (distToPlayer > 40.0f && !pinned && (m_frame + npc) % 4 != 0) return;
    dt = std::min(m_accum, 0.25f);
    m_accum = 0.0f;

    if (emoteTimer > 0.0f && (emoteTimer -= dt) <= 0.0f) emote = Emote::None;
    m_talkTimer = std::max(0.0f, m_talkTimer - dt);
    m_waveTimer = std::max(0.0f, m_waveTimer - dt);
    const bool attending = m_talkTimer > 0.0f || m_waveTimer > 0.0f;

    if (pinned)
    {
        vel = Vec3();
        Animate(ctx, dt, 0.0f);
        return;
    }

    const int bx = static_cast<int>(std::floor(pos.x)), bz = static_cast<int>(std::floor(pos.z));
    if (!world.IsBlockLoaded(bx, bz)) return; // never fall through unloaded terrain

    Vec3 desired;
    float speed = 0.0f;
    const bool kinematicGoal = goalAct == Act::Sit || goalAct == Act::Sleep;
    if (Travelling())
    {
        if (sitAmt > 0.02f || lieAmt > 0.02f)
        {
            // Climb out of the seat / bed first (Animate eases the amounts down).
            m_leaving = true;
            current = Act::Idle;
            const float k = Damp(5.0f, dt);
            pos = pos + (standPos - pos) * k;
        }
        else if (!attending)
        {
            if (m_leaving)
            {
                pos = standPos;
                m_leaving = false;
            }
            current = Act::Idle;
            const Vec3 tgt = route[routeIdx];
            Vec3 d = tgt - pos;
            d.y = 0.0f;
            const float dist = Length(d);
            const bool last = routeIdx + 1 == route.size();
            if (dist < (last ? 0.3f : 0.6f))
            {
                ++routeIdx;
                m_bestDist = 1e9f;
                m_progressTimer = 0.0f;
                if (!Travelling())
                {
                    standPos = pos;
                    current = kinematicGoal ? Act::Idle : goalAct;
                }
            }
            else
            {
                Vec3 dir = d * (1.0f / dist);
                if (Hazard(world, pos.x + dir.x * 0.8f, pos.y, pos.z + dir.z * 0.8f))
                {
                    static const float kSteer[] = {0.6f, -0.6f, 1.2f, -1.2f, 1.9f, -1.9f};
                    for (float a : kSteer)
                    {
                        const float c = std::cos(a), s = std::sin(a);
                        const Vec3 nd(dir.x * c + dir.z * s, 0.0f, -dir.x * s + dir.z * c);
                        if (!Hazard(world, pos.x + nd.x * 0.8f, pos.y, pos.z + nd.z * 0.8f))
                        {
                            dir = nd;
                            break;
                        }
                    }
                }
                speed = personality == Personality::Sporty ? 1.85f : personality == Personality::Dreamy ? 1.3f : 1.55f;
                if (indoors) speed *= 0.8f;
                desired = dir * speed;

                // Progress watchdog: skip a waypoint, then teleport (only when the player cannot see it happen).
                if (dist < m_bestDist - 0.25f)
                {
                    m_bestDist = dist;
                    m_progressTimer = 0.0f;
                }
                else
                    m_progressTimer += dt;
                if (m_progressTimer > 3.5f)
                {
                    m_progressTimer = 0.0f;
                    m_bestDist = 1e9f;
                    m_stuckTimer += 3.5f;
                    if (!last) ++routeIdx;
                    if (m_stuckTimer > 7.0f && distToPlayer > 24.0f)
                    {
                        pos = route.back();
                        vel = Vec3();
                        routeIdx = route.size();
                        standPos = pos;
                        current = kinematicGoal ? Act::Idle : goalAct;
                        m_stuckTimer = 0.0f;
                    }
                }
            }
        }
    }
    else
    {
        m_stuckTimer = 0.0f;
        if (kinematicGoal)
        {
            current = goalAct;
            const float k = Damp(6.0f, dt);
            pos = pos + (actPos - pos) * k;
        }
    }

    const bool kinematic = current == Act::Sit || current == Act::Sleep || sitAmt > 0.02f || lieAmt > 0.02f;
    if (kinematic)
        vel = Vec3();
    else
    {
        const float k = Damp(10.0f, dt);
        vel.x += (desired.x - vel.x) * k;
        vel.z += (desired.z - vel.z) * k;
        const MoveResult r = MoveBody(world, pos, vel, radius, height, dt, MoveMode::Walk, true);
        if (r.hitWall && speed > 0.0f)
        {
            m_wallTimer += dt;
            if (m_wallTimer > 0.35f && r.onGround)
            {
                vel.y = 7.4f; // hop over fences / ledges the step-up could not take
                m_wallTimer = 0.0f;
            }
        }
        else
            m_wallTimer = 0.0f;
        if (pos.y < 1.0f && !route.empty()) pos = route.back(); // fell through somewhere: rescue
    }
    Animate(ctx, dt, speed);
}

void Villager::Animate(GameContext& ctx, float dt, float speed)
{
    (void)speed;
    const float hs = std::sqrt(vel.x * vel.x + vel.z * vel.z);
    if (!pinned) moveAmt = Approach(moveAmt, std::clamp(hs / 1.4f, 0.0f, 1.0f), 8.0f, dt);
    walkPhase += (pinned ? moveAmt * 1.5f : hs) * dt * 5.4f;
    if (walkPhase > 1000.0f) walkPhase -= 1000.0f;

    const bool talking = m_talkTimer > 0.0f;
    const bool facing = talking || m_waveTimer > 0.0f;
    talkAmt = Approach(talkAmt, talking || current == Act::Chat ? 1.0f : 0.0f, 8.0f, dt);
    if (talkAmt > 0.05f)
    {
        const float a = std::fabs(std::sin(age * 11.0f)) * (std::sin(age * 3.1f) > -0.5f ? 1.0f : 0.15f);
        mouth = Approach(mouth, a * talkAmt, 20.0f, dt);
    }
    else
        mouth = Approach(mouth, 0.0f, 10.0f, dt);

    // Blinks (closed while asleep).
    m_blinkTimer -= dt;
    if (m_blinkTimer < 0.0f)
    {
        m_blinkTimer = 2.0f + std::fmod(age * 7.31f + static_cast<float>(npc) * 1.7f, 3.5f);
    }
    const float blinkOpen = m_blinkTimer < 0.14f ? std::fabs(m_blinkTimer - 0.07f) / 0.07f : 1.0f;
    blink = current == Act::Sleep ? Approach(blink, 0.0f, 6.0f, dt) : blinkOpen;

    // Pose blends.
    const bool settled = !Travelling();
    sitAmt = Approach(sitAmt, settled && current == Act::Sit ? 1.0f : 0.0f, 5.0f, dt);
    lieAmt = Approach(lieAmt, settled && current == Act::Sleep ? 1.0f : 0.0f, 3.5f, dt);
    workAmt = Approach(workAmt, settled && current == Act::Work && !facing ? 1.0f : 0.0f, 4.0f, dt);
    farmAmt = Approach(farmAmt, settled && current == Act::Farm && !facing ? 1.0f : 0.0f, 4.0f, dt);
    eatAmt = Approach(eatAmt, settled && current == Act::Eat && !facing ? 1.0f : 0.0f, 4.0f, dt);
    waveAmt = Approach(waveAmt, m_waveTimer > 0.2f ? 1.0f : 0.0f, 7.0f, dt);
    umbrellaAmt = Approach(umbrellaAmt, umbrella && !indoors && lieAmt < 0.1f ? 1.0f : 0.0f, 4.0f, dt);
    lanternAmt = Approach(lanternAmt, lantern && !indoors && !umbrella && lieAmt < 0.1f ? 1.0f : 0.0f, 4.0f, dt);
    happy = std::max(0.0f, happy - dt * 0.35f);
    sulk = std::max(0.0f, sulk - dt * 0.4f);
    flinch = std::max(0.0f, flinch - dt * 3.0f);
    if (m_celebrate > 0.0f)
    {
        m_celebrate -= dt;
        hop = std::fabs(std::sin(m_celebrate * 9.0f)) * (m_reaction >= 2 ? 0.2f : 0.1f) * std::min(1.0f, m_celebrate * 2.0f);
    }
    else
        hop = 0.0f;

    // Facing: the player while talking / waving, the chat partner, the walk direction, or the arrival facing.
    float goalYaw = yaw;
    bool turn = false;
    if (facing && lieAmt < 0.5f)
    {
        goalYaw = YawTo(pos, m_talkTarget);
        turn = true;
    }
    else if (current == Act::Chat && chatPartner)
    {
        goalYaw = YawTo(pos, chatTarget);
        turn = true;
    }
    else if (hs > 0.25f)
    {
        goalYaw = std::atan2(vel.x, vel.z);
        turn = true;
    }
    else if (!Travelling() && hasFaceYaw)
    {
        goalYaw = faceYaw;
        turn = true;
    }
    if (turn && !pinned) yaw = TurnToward(yaw, goalYaw, dt * (current == Act::Sleep ? 3.0f : 7.0f));

    // Head: glance around when idle, track the talk target.
    if (facing && ctx.player)
    {
        m_lookGoal = std::clamp(WrapAngle(YawTo(pos, m_talkTarget) - yaw), -0.7f, 0.7f);
    }
    else
    {
        m_lookTimer -= dt;
        if (m_lookTimer < 0.0f)
        {
            const float r = std::fmod(age * 13.7f + static_cast<float>(npc) * 3.3f, 1.0f);
            m_lookTimer = 1.8f + r * 3.5f;
            m_lookGoal = hs > 0.3f || current == Act::Sleep ? 0.0f : (r - 0.5f) * 1.1f;
        }
    }
    lookYaw = Approach(lookYaw, m_lookGoal, 4.0f, dt);
    headTilt = Approach(headTilt, talkAmt > 0.5f ? std::sin(age * 1.7f) * 0.08f : 0.0f, 3.0f, dt);
}

void Villager::Draw(const GameContext& ctx, RenderList& out) const
{
    float d = distToPlayer;
    if (ctx.player)
    {
        const Vec3 e = ctx.player->EyePosition() - pos;
        d = Length(e);
    }
    const int lod = d < 18.0f ? 0 : d < 40.0f ? 1 : 2;
    float night = 0.0f;
    if (lanternAmt > 0.01f) night = lanternAmt;
    DrawVillager(*this, out, lod, emitLight ? night : 0.0f);
}
} // namespace village
