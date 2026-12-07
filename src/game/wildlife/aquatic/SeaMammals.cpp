// Dolphin pods that porpoise and leap, and the rare distant whales that spout and breach.
#include "audio/SoundCue.h"
#include "game/Game.h"
#include "game/Particles.h"
#include "game/Rig.h"
#include "game/wildlife/aquatic/AquaticEntities.h"

using namespace aqua;

namespace
{
constexpr float GRAVITY = 22.0f;

// True when the water along `heading` stays open (and deep enough) at the swimming depth.
bool PathClear(const World& w, const Vec3& from, float heading, float dist, float surfaceY, float deep)
{
    int y = FloorToInt(surfaceY - 1.2f);
    for (float d = 3.0f; d <= dist + 0.01f; d += 3.0f)
    {
        int x = FloorToInt(from.x + std::sin(heading) * d), z = FloorToInt(from.z + std::cos(heading) * d);
        if (!OpenWater(w, x, y, z) || !OpenWater(w, x, y - static_cast<int>(deep), z)) return false;
    }
    return true;
}

void SprayBurst(GameContext& ctx, const Vec3& p, int count, float speed, float size, float up)
{
    const float white[4] = {1.0f, 1.0f, 1.0f, 0.65f};
    ctx.particles->SpawnBurst(ParticleType::Spray, p, count, white, speed, size, 1.2f, up, 0.3f);
}

// ---------------------------------------------------------------------------------------------
class Dolphin : public AquaEntity
{
public:
    enum class State : uint8_t { Cruise, Leap };
    Rng rng;
    uint32_t leaderId = 0;
    int podIndex = 0;
    bool leader = true;
    State state = State::Cruise;
    float heading = 0.0f, targetHeading = 0.0f, headingTimer = 0.0f, speed = 4.0f;
    float phase = 0.0f, leapTimer = 8.0f, leapDelay = 0.0f;
    bool pendingLeap = false, above = false, prevLeaderLeaping = false;
    float surfaceY = 62.0f, floorY = 40.0f, depth = 8.0f, probeTimer = 0.0f, pitch = 0.0f;
    int lostWater = 0;
    Vec3 leaderPos;
    float leaderHeading = 0.0f, leaderSpeed = 4.0f, leaderTimer = 0.0f;

    Dolphin()
    {
        species = "dolphin";
        kind = EntityKind::Animal;
        aqua = AquaType::Dolphin;
        radius = 0.7f;
        height = 0.8f;
        despawnDistance = 150.0f;
    }
    std::string DisplayName() const override { return "Dolphin"; }

    void StartLeap(GameContext& ctx)
    {
        state = State::Leap;
        above = false;
        const float by = pos.y + 0.4f;
        if (by > surfaceY - 1.2f) pos.y = surfaceY - 1.6f;
        vel = Vec3(std::sin(heading), 0.0f, std::cos(heading)) * 5.6f + Vec3(0.0f, 12.0f, 0.0f);
        if (rng.Chance(0.6f)) PostSound("animal.dolphin.call", pos, 1.0f, rng.Range(0.9f, 1.2f));
        (void)ctx;
    }

    void Splash(GameContext& ctx, float strength)
    {
        Vec3 p(pos.x, surfaceY, pos.z);
        ctx.particles->SpawnSplash(p, strength);
        SprayBurst(ctx, p + Vec3(0, 0.3f, 0), 6 + static_cast<int>(strength * 8.0f), 1.6f, 0.42f, 1.8f);
    }

    void Update(GameContext& ctx, float dt) override
    {
        const World& w = *ctx.world;
        startle = std::max(0.0f, startle - dt);
        phase += dt * (3.0f + speed * 0.9f);

        probeTimer -= dt;
        if (probeTimer <= 0.0f)
        {
            probeTimer = 0.4f;
            WaterColumn c = ProbeColumn(w, FloorToInt(pos.x), FloorToInt(surfaceY - 1.0f), FloorToInt(pos.z));
            if (c.ok)
            {
                surfaceY = c.surfaceY, floorY = c.FloorY(), depth = static_cast<float>(c.depth);
                lostWater = 0;
            }
            else if (++lostWater > 8)
            {
                alive = false;
                return;
            }
        }

        if (!leader)
        {
            leaderTimer -= dt;
            if (leaderTimer <= 0.0f)
            {
                leaderTimer = 0.25f;
                Dolphin* l = dynamic_cast<Dolphin*>(ctx.entities->Get(leaderId));
                if (!l || !l->alive) leader = true;
                else
                {
                    leaderPos = l->pos, leaderHeading = l->heading, leaderSpeed = l->speed;
                    bool leaping = l->state == State::Leap;
                    if (leaping && !prevLeaderLeaping)
                    {
                        pendingLeap = true;
                        leapDelay = 0.22f * static_cast<float>(podIndex) + rng.Range(0.0f, 0.2f);
                    }
                    prevLeaderLeaping = leaping;
                }
            }
        }

        if (state == State::Leap)
        {
            vel.y -= GRAVITY * dt;
            pos += vel * dt;
            const float by = pos.y + 0.4f;
            if (!above && by > surfaceY + 0.05f)
            {
                above = true;
                Splash(ctx, 0.55f);
            }
            else if (above && by < surfaceY - 0.05f && vel.y < 0.0f)
            {
                Splash(ctx, 0.9f);
                state = State::Cruise;
                above = false;
                vel.y = -2.0f;
            }
            else if (!above && vel.y < 0.0f && by < surfaceY - 0.3f)
                state = State::Cruise; // never made it out
            float hs = HorizLen(vel);
            pitch = Clamp(-std::atan2(vel.y, std::max(hs, 0.5f)), -1.3f, 1.3f);
            yaw = heading;
            return;
        }

        // ---- cruising ----
        const float turnRate = leader ? 1.1f : 2.0f;
        if (leader)
        {
            headingTimer -= dt;
            const bool clear = PathClear(w, pos, heading, 9.0f, surfaceY, 2.0f);
            if (headingTimer <= 0.0f || !clear)
            {
                headingTimer = rng.Range(5.0f, 11.0f);
                targetHeading = heading + rng.Range(-1.1f, 1.1f);
                if (!clear)
                {
                    static const float OFF[] = {0.7f, -0.7f, 1.4f, -1.4f, 2.2f, -2.2f, 3.0f};
                    for (float off : OFF)
                        if (PathClear(w, pos, heading + off, 9.0f, surfaceY, 2.0f))
                        {
                            targetHeading = heading + off;
                            break;
                        }
                    headingTimer = 2.5f;
                }
            }
            speed += ((startle > 0.0f ? 7.0f : 4.2f) - speed) * std::min(1.0f, dt * 1.5f);
        }
        else
        {
            const float side = (podIndex & 1) ? 1.0f : -1.0f;
            const float row = static_cast<float>((podIndex + 1) / 2);
            const float c = std::cos(leaderHeading), s = std::sin(leaderHeading);
            const Vec3 off(side * 2.0f, 0.0f, -2.4f * row);
            Vec3 target = leaderPos + Vec3(c * off.x + s * off.z, 0.0f, -s * off.x + c * off.z);
            Vec3 to = target - pos;
            float dist = HorizLen(to);
            targetHeading = dist > 1.5f ? YawOf(to) : leaderHeading;
            speed = Clamp(leaderSpeed + Clamp((dist - 1.0f) * 1.0f, -2.0f, 4.0f), 2.0f, 9.0f);
            if (!PathClear(w, pos, heading, 4.0f, surfaceY, 1.0f)) targetHeading = heading + 1.2f;
            if (pendingLeap)
            {
                leapDelay -= dt;
                if (leapDelay <= 0.0f)
                {
                    pendingLeap = false;
                    if (depth >= 4.0f && PathClear(w, pos, heading, 8.0f, surfaceY, 2.0f)) StartLeap(ctx);
                }
            }
        }
        heading = TurnToward(heading, targetHeading, turnRate * dt);
        yaw = heading;

        if (leader)
        {
            leapTimer -= dt;
            if (leapTimer <= 0.0f)
            {
                leapTimer = rng.Range(9.0f, 20.0f);
                if (depth >= 4.0f && PathClear(w, pos, heading, 10.0f, surfaceY, 2.0f)) StartLeap(ctx);
            }
        }
        if (state == State::Leap) return;

        float ty = surfaceY - 0.85f + 0.55f * std::sin(phase * 0.3f);
        if (depth < 3.0f) ty = surfaceY - 1.0f;
        ty = std::max(ty, floorY + 0.9f);
        float vy = Clamp((ty - 0.4f - pos.y) * 2.5f, -2.5f, 2.5f);
        vel = Vec3(std::sin(heading), 0.0f, std::cos(heading)) * speed + Vec3(0.0f, vy, 0.0f);
        Vec3 next = pos + vel * dt;
        if (OpenWater(w, FloorToInt(next.x), FloorToInt(next.y + 0.4f), FloorToInt(next.z))) pos = next;
        else
        {
            targetHeading = heading + 1.6f;
            headingTimer = 2.0f;
        }
        pitch += (-std::atan2(vy, std::max(speed, 1.0f)) * 0.8f - pitch) * std::min(1.0f, dt * 5.0f);
    }

    void Draw(const GameContext& ctx, RenderList& out) const override
    {
        const Vec3 c = pos + Vec3(0, 0.4f, 0);
        const uint32_t BACK = RGBA8(96, 122, 148), DARK = RGBA8(70, 92, 116), LIGHT = RGBA8(222, 230, 238),
                       BEAK = RGBA8(150, 165, 178);
        Mat34 root = Mat34::Translate(c) * Mat34::RotateY(heading) * Mat34::RotateX(pitch);
        const float f = hitFlash;
        const float dist = Length(c - ctx.player->EyePosition());
        auto box = [&](const Mat34& m, const Vec3& p, const Vec3& s, uint32_t col) {
            RenderBox& b = PushBox(out.boxes, m, p, s, col, BOX_NONE, f);
            b.pixelDensity = 10.0f;
        };
        if (dist > 70.0f)
        {
            box(root, Vec3(0, 0, 0.1f), Vec3(0.6f, 0.6f, 1.4f), BACK);
            Mat34 tail = root * Mat34::Translate(Vec3(0, 0, -0.9f)) * Mat34::RotateX(std::sin(phase) * 0.4f);
            box(tail, Vec3(0, 0, -0.4f), Vec3(0.9f, 0.1f, 0.5f), DARK);
            return;
        }
        box(root, Vec3(0, 0.1f, 0), Vec3(0.6f, 0.42f, 1.1f), BACK);
        box(root, Vec3(0, -0.18f, 0), Vec3(0.54f, 0.24f, 1.08f), LIGHT);
        box(root, Vec3(0, 0.04f, 0.72f), Vec3(0.5f, 0.46f, 0.5f), BACK);
        box(root, Vec3(0, -0.06f, 1.1f), Vec3(0.17f, 0.15f, 0.36f), BEAK);
        box(root, Vec3(0, -0.12f, 0.72f), Vec3(0.44f, 0.16f, 0.46f), LIGHT);
        for (int side = -1; side <= 1; side += 2)
        {
            RenderBox& e = PushBox(out.boxes, root, Vec3(side * 0.26f, 0.1f, 0.8f), Vec3(0.05f, 0.07f, 0.07f),
                                   RGBA8(14, 14, 20), BOX_NO_SHADOW, f);
            e.pixelDensity = 0.0f;
            Mat34 fin = root * Mat34::Translate(Vec3(side * 0.3f, -0.2f, 0.3f)) *
                        Mat34::RotateZ(side * (0.6f + std::sin(phase * 0.5f) * 0.1f)) * Mat34::RotateY(side * -0.3f);
            box(fin, Vec3(side * 0.18f, 0, 0), Vec3(0.36f, 0.06f, 0.22f), DARK);
        }
        Mat34 rear = root * Mat34::Translate(Vec3(0, 0, -0.55f)) * Mat34::RotateX(std::sin(phase) * 0.16f);
        box(rear, Vec3(0, 0.04f, -0.45f), Vec3(0.42f, 0.42f, 0.9f), BACK);
        box(rear, Vec3(0, -0.14f, -0.45f), Vec3(0.38f, 0.18f, 0.88f), LIGHT);
        Mat34 tail = rear * Mat34::Translate(Vec3(0, 0, -0.9f)) * Mat34::RotateX(std::sin(phase + 0.7f) * 0.4f);
        box(tail, Vec3(0, 0, -0.2f), Vec3(0.2f, 0.22f, 0.45f), BACK);
        Mat34 fluke = tail * Mat34::Translate(Vec3(0, 0, -0.45f)) * Mat34::RotateX(std::sin(phase + 1.2f) * 0.25f);
        box(fluke, Vec3(0, 0, -0.12f), Vec3(1.0f, 0.07f, 0.34f), DARK);
        Mat34 dorsal = root * Mat34::Translate(Vec3(0, 0.31f, -0.05f)) * Mat34::RotateX(0.35f);
        box(dorsal, Vec3(0, 0.14f, -0.1f), Vec3(0.07f, 0.3f, 0.3f), DARK);
    }
};

// ---------------------------------------------------------------------------------------------
class Whale : public AquaEntity
{
public:
    enum class State : uint8_t { Cruise, Spout, Breach };
    Rng rng;
    State state = State::Cruise;
    float heading = 0.0f, targetHeading = 0.0f, headingTimer = 4.0f, speed = 2.2f, phase = 0.0f;
    float surfaceY = 62.0f, floorY = 30.0f, depth = 20.0f, probeTimer = 0.0f;
    float eventTimer = 12.0f, songTimer = 20.0f, spoutTimer = 0.0f, spoutBurst = 0.0f, pitch = 0.0f;
    bool above = false;
    int lostWater = 0;

    Whale()
    {
        species = "whale";
        kind = EntityKind::Animal;
        aqua = AquaType::Whale;
        radius = 5.5f;
        height = 3.5f;
        persistent = true; // lives outside the active radius; despawns itself
        despawnDistance = 1000.0f;
    }
    std::string DisplayName() const override { return "Whale"; }
    Vec3 BodyCentre() const { return pos + Vec3(0, 1.8f, 0); }

    void Splash(GameContext& ctx, float strength)
    {
        Vec3 fwd(std::sin(heading), 0.0f, std::cos(heading));
        for (int i = -1; i <= 1; ++i)
        {
            Vec3 p = Vec3(pos.x, surfaceY, pos.z) + fwd * (i * 3.2f);
            ctx.particles->SpawnSplash(p, strength);
            SprayBurst(ctx, p + Vec3(0, 0.4f, 0), 10, 3.0f, 0.9f, 3.0f);
        }
        Vec3 pp = ctx.player->Position();
        float d = Length(pp - pos);
        if (d < 40.0f && ctx.game) ctx.game->AddShake(0.12f * (1.0f - d / 40.0f));
    }

    void Update(GameContext& ctx, float dt) override
    {
        const World& w = *ctx.world;
        startle = std::max(0.0f, startle - dt);
        phase += dt * (1.1f + speed * 0.4f);

        const Vec3 pp = ctx.player->Position();
        const float dist = HorizDist(pos, pp);
        if (dist > 240.0f || age > 420.0f)
        {
            alive = false;
            return;
        }

        probeTimer -= dt;
        if (probeTimer <= 0.0f)
        {
            probeTimer = 0.5f;
            WaterColumn c = ProbeColumn(w, FloorToInt(pos.x), FloorToInt(surfaceY - 1.0f), FloorToInt(pos.z));
            if (c.ok)
            {
                surfaceY = c.surfaceY, floorY = c.FloorY(), depth = static_cast<float>(c.depth);
                lostWater = 0;
            }
            else if (!w.IsBlockLoaded(FloorToInt(pos.x), FloorToInt(pos.z))) lostWater = 0; // out of the loaded world: keep going
            else if (++lostWater > 6)
            {
                alive = false;
                return;
            }
        }

        songTimer -= dt;
        if (songTimer <= 0.0f)
        {
            songTimer = rng.Range(35.0f, 80.0f);
            PostSound("animal.whale.call", BodyCentre(), 2.5f, rng.Range(0.6f, 0.85f));
        }

        const Vec3 fwd(std::sin(heading), 0.0f, std::cos(heading));
        yaw = heading;
        if (state == State::Breach)
        {
            vel.y -= GRAVITY * dt;
            pos += vel * dt;
            const float by = pos.y + 1.8f;
            if (!above && by > surfaceY + 0.2f)
            {
                above = true;
                Splash(ctx, 0.9f);
            }
            else if (above && by < surfaceY - 0.2f && vel.y < 0.0f)
            {
                Splash(ctx, 1.0f);
                state = State::Cruise;
                above = false;
                vel.y = -2.0f;
                eventTimer = rng.Range(25.0f, 50.0f);
            }
            else if (!above && vel.y < 0.0f && by < surfaceY - 0.5f)
                state = State::Cruise;
            pitch = Clamp(-std::atan2(vel.y, std::max(HorizLen(vel), 1.0f)), -1.2f, 1.2f);
            return;
        }

        // Heading: gentle meanders, turn away from shallows.
        headingTimer -= dt;
        auto clear = [&](float h, float d) {
            int y = FloorToInt(surfaceY - 6.0f);
            for (float s = 8.0f; s <= d + 0.01f; s += 8.0f)
            {
                int x = FloorToInt(pos.x + std::sin(h) * s), z = FloorToInt(pos.z + std::cos(h) * s);
                if (!w.IsBlockLoaded(x, z)) return true;
                if (!OpenWater(w, x, y, z) || !OpenWater(w, x, y - 3, z)) return false;
            }
            return true;
        };
        if (headingTimer <= 0.0f || !clear(heading, 24.0f))
        {
            headingTimer = rng.Range(8.0f, 18.0f);
            targetHeading = heading + rng.Range(-0.6f, 0.6f);
            if (!clear(targetHeading, 24.0f))
            {
                static const float OFF[] = {0.8f, -0.8f, 1.6f, -1.6f, 2.4f, -2.4f, 3.1f};
                for (float off : OFF)
                    if (clear(heading + off, 24.0f))
                    {
                        targetHeading = heading + off;
                        break;
                    }
                headingTimer = 4.0f;
            }
        }
        heading = TurnToward(heading, targetHeading, 0.25f * dt);

        eventTimer -= dt;
        if (state == State::Cruise && eventTimer <= 0.0f)
        {
            if (rng.Chance(0.3f) && depth >= 14.0f && clear(heading, 16.0f))
            {
                state = State::Breach;
                above = false;
                pos.y = std::min(pos.y, surfaceY - 4.2f - 1.8f);
                vel = fwd * 4.0f + Vec3(0.0f, 18.0f, 0.0f);
                PostSound("animal.whale.call", BodyCentre(), 2.5f, 0.7f);
                return;
            }
            state = State::Spout;
            spoutTimer = 4.5f;
            spoutBurst = 1.0f;
        }

        float targetCentre;
        float targetSpeed = startle > 0.0f ? 4.0f : 2.2f;
        if (state == State::Spout)
        {
            targetCentre = surfaceY - 1.2f;
            targetSpeed = 1.0f;
            spoutTimer -= dt;
            spoutBurst -= dt;
            if (spoutBurst <= 0.0f && spoutTimer > 0.4f && std::fabs(BodyCentre().y - targetCentre) < 0.6f)
            {
                spoutBurst = 0.22f;
                const float white[4] = {1.0f, 1.0f, 1.0f, 0.55f};
                Vec3 hole = BodyCentre() + fwd * 2.4f + Vec3(0, 1.6f, 0);
                ctx.particles->SpawnBurst(ParticleType::Spray, hole, 5, white, 0.9f, 0.6f, 1.7f, 7.5f, 0.15f);
            }
            if (spoutTimer <= 0.0f)
            {
                state = State::Cruise;
                eventTimer = rng.Range(20.0f, 45.0f);
            }
        }
        else
            targetCentre = std::max(surfaceY - 3.4f + std::sin(phase * 0.4f) * 0.8f, floorY + 2.4f);
        speed += (targetSpeed - speed) * std::min(1.0f, dt);
        float vy = Clamp((targetCentre - BodyCentre().y) * 0.8f, -2.0f, 2.0f);
        vel = fwd * speed + Vec3(0.0f, vy, 0.0f);
        Vec3 next = pos + vel * dt;
        if (!w.IsBlockLoaded(FloorToInt(next.x), FloorToInt(next.z)) ||
            OpenWater(w, FloorToInt(next.x), FloorToInt(next.y + 1.8f), FloorToInt(next.z)))
            pos = next;
        else
        {
            targetHeading = heading + 1.8f;
            headingTimer = 4.0f;
        }
        pitch += (-std::atan2(vy, std::max(speed, 1.0f)) * 0.7f - pitch) * std::min(1.0f, dt * 2.0f);
    }

    void Draw(const GameContext& ctx, RenderList& out) const override
    {
        const Vec3 c = BodyCentre();
        const uint32_t BACK = RGBA8(46, 66, 92), MID = RGBA8(70, 92, 118), LIGHT = RGBA8(196, 210, 222),
                       DARK = RGBA8(26, 36, 52);
        Mat34 root = Mat34::Translate(c) * Mat34::RotateY(heading) * Mat34::RotateX(pitch);
        const float f = hitFlash;
        const float dist = Length(c - ctx.player->EyePosition());
        auto box = [&](const Mat34& m, const Vec3& p, const Vec3& s, uint32_t col) {
            RenderBox& b = PushBox(out.boxes, m, p, s, col, BOX_NONE, f);
            b.pixelDensity = 2.5f;
        };
        const float sway = std::sin(phase) * 0.06f;
        Mat34 tailM = root * Mat34::Translate(Vec3(0, 0, -3.0f)) * Mat34::RotateX(sway);
        Mat34 tail2 = tailM * Mat34::Translate(Vec3(0, 0, -3.0f)) * Mat34::RotateX(std::sin(phase - 0.6f) * 0.14f);
        Mat34 fluke = tail2 * Mat34::Translate(Vec3(0, 0, -3.0f)) * Mat34::RotateX(std::sin(phase - 1.2f) * 0.3f);
        if (dist > 110.0f)
        {
            box(root, Vec3(0, 0, 1.2f), Vec3(3.4f, 3.0f, 8.4f), BACK);
            box(tail2, Vec3(0, 0, -1.2f), Vec3(1.9f, 1.8f, 5.0f), MID);
            box(fluke, Vec3(0, 0, -0.5f), Vec3(6.0f, 0.4f, 1.7f), DARK);
            return;
        }
        // head, torso, belly (pale throat and underside)
        box(root, Vec3(0, 0.2f, 4.2f), Vec3(3.0f, 2.5f, 3.6f), BACK);
        box(root, Vec3(0, -0.95f, 4.1f), Vec3(2.8f, 0.9f, 3.5f), LIGHT);
        box(root, Vec3(0, 0.2f, 1.0f), Vec3(3.5f, 3.2f, 4.4f), BACK);
        box(root, Vec3(0, -1.2f, 1.0f), Vec3(3.3f, 1.2f, 4.3f), LIGHT);
        box(tailM, Vec3(0, 0.1f, 1.4f), Vec3(3.0f, 2.7f, 3.4f), MID);
        box(tailM, Vec3(0, -1.0f, 1.4f), Vec3(2.8f, 0.9f, 3.3f), LIGHT);
        box(tail2, Vec3(0, 0, 1.5f), Vec3(1.9f, 1.8f, 3.2f), MID);
        box(fluke, Vec3(0, 0, -0.5f), Vec3(6.0f, 0.4f, 1.7f), BACK);
        box(fluke, Vec3(0, 0.0f, -1.1f), Vec3(3.4f, 0.36f, 0.5f), BACK);
        box(root, Vec3(0, 1.9f, -0.6f), Vec3(0.35f, 0.5f, 1.0f), DARK);
        for (int side = -1; side <= 1; side += 2)
        {
            box(root, Vec3(side * 1.52f, -0.5f, 4.0f), Vec3(0.08f, 0.14f, 3.0f), DARK); // mouth line
            RenderBox& e = PushBox(out.boxes, root, Vec3(side * 1.52f, 0.0f, 5.0f), Vec3(0.16f, 0.26f, 0.26f),
                                   RGBA8(10, 10, 14), BOX_NO_SHADOW, f);
            e.pixelDensity = 0.0f;
            Mat34 fl = root * Mat34::Translate(Vec3(side * 1.75f, -1.1f, 2.6f)) *
                       Mat34::RotateZ(side * (0.7f + std::sin(phase * 0.8f) * 0.12f)) * Mat34::RotateY(side * -0.25f);
            box(fl, Vec3(side * 1.2f, 0, -0.3f), Vec3(2.6f, 0.3f, 0.95f), MID);
        }
        box(root, Vec3(0.5f, 1.5f, 5.3f), Vec3(0.3f, 0.2f, 0.3f), LIGHT); // barnacles
        box(root, Vec3(-0.6f, 1.45f, 4.6f), Vec3(0.26f, 0.18f, 0.26f), LIGHT);
    }
};
} // namespace

void SpawnDolphinPod(GameContext& ctx, const Vec3& pos, float surfaceY, int count, Rng& rng)
{
    float heading = rng.Range(0.0f, 2.0f * PI);
    uint32_t leaderId = 0;
    for (int i = 0; i < count; ++i)
    {
        auto d = std::make_unique<Dolphin>();
        d->rng = Rng(rng.Next());
        d->heading = d->targetHeading = heading;
        d->surfaceY = surfaceY;
        d->pos = pos + Vec3(rng.Range(-1.0f, 1.0f) + (i & 1 ? 2.0f : -2.0f) * (i > 0), 0.0f, -2.2f * ((i + 1) / 2));
        d->pos.y = surfaceY - 1.3f;
        d->podIndex = i;
        d->leader = i == 0;
        d->leaderId = leaderId;
        d->leaderPos = pos;
        d->leaderHeading = heading;
        d->headingTimer = rng.Range(3.0f, 8.0f);
        d->leapTimer = rng.Range(3.0f, 12.0f);
        d->phase = rng.Range(0.0f, 6.0f);
        d->yaw = heading;
        Entity* e = ctx.entities->Add(std::move(d));
        if (i == 0 && e) leaderId = e->id;
    }
}

void SpawnWhale(GameContext& ctx, const Vec3& pos, float surfaceY, Rng& rng)
{
    auto wh = std::make_unique<Whale>();
    wh->rng = Rng(rng.Next());
    wh->heading = wh->targetHeading = rng.Range(0.0f, 2.0f * PI);
    wh->surfaceY = surfaceY;
    wh->pos = Vec3(pos.x, surfaceY - 3.4f - 1.8f, pos.z);
    wh->eventTimer = rng.Range(6.0f, 20.0f);
    wh->songTimer = rng.Range(8.0f, 30.0f);
    wh->phase = rng.Range(0.0f, 6.0f);
    wh->yaw = wh->heading;
    ctx.entities->Add(std::move(wh));
}
