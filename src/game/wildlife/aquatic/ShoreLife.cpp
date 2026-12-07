// Sea turtles (paddling, surfacing to breathe, nesting on summer nights) and beach crabs (sideways scuttle,
// claw snaps, burrowing when the player comes close).
#include <cstdlib>

#include "audio/SoundCue.h"
#include "game/EntityPhysics.h"
#include "game/Particles.h"
#include "game/Rig.h"
#include "game/wildlife/aquatic/AquaticEntities.h"

using namespace aqua;

namespace
{
void SandPuff(GameContext& ctx, const Vec3& p, int count, float speed)
{
    const float sand[4] = {0.8f, 0.66f, 0.42f, 1.0f};
    ctx.particles->SpawnBurst(ParticleType::Debris, p, count, sand, speed, 0.07f, 0.6f, 1.4f, 0.25f);
}

bool NestEnvForced()
{
    static const bool forced = std::getenv("VOXEL_AQUA_NEST") != nullptr;
    return forced;
}

// ---------------------------------------------------------------------------------------------
class Turtle : public AquaEntity
{
public:
    enum class State : uint8_t { Swim, Surface, ToShore, Crawl, Dig, Return };
    Rng rng;
    State st = State::Swim;
    float heading = 0.0f, targetHeading = 0.0f, headingTimer = 4.0f, speed = 1.0f, phase = 0.0f, pitch = 0.0f;
    float surfaceY = 62.0f, floorY = 40.0f, probeTimer = 0.0f;
    float breath = 50.0f, surfaceTimer = 0.0f, nestCooldown = 0.0f, nestCheck = 4.0f;
    float digTimer = 0.0f, digFx = 0.0f, stuckTimer = 0.0f, headLift = 0.0f;
    bool puffed = false;
    int lostWater = 0;
    Vec3 shoreWater, nestPos; // water entry (surface point) and the nest spot on the sand

    Turtle()
    {
        species = "turtle";
        kind = EntityKind::Animal;
        aqua = AquaType::Turtle;
        radius = 0.5f;
        height = 0.55f;
        despawnDistance = 110.0f;
    }
    std::string DisplayName() const override { return "Sea Turtle"; }

    bool Interact(GameContext& ctx) override { return AquaFeed(ctx, *this); }

    bool onLandFlag = false; // out of the water (crawling to / from the nest)

    // Looks for a beach within reach: a ray of water that ends in sand. Sets shoreWater / nestPos.
    bool FindNest(const World& w)
    {
        const int wy = FloorToInt(surfaceY - 0.5f);
        float bestD = 1e9f;
        for (int a = 0; a < 16; ++a)
        {
            float ang = (static_cast<float>(a) + rng.F()) * (2.0f * PI / 16.0f);
            float dx = std::sin(ang), dz = std::cos(ang);
            for (int k = 2; k <= 24; ++k)
            {
                int x = FloorToInt(pos.x + dx * k), z = FloorToInt(pos.z + dz * k);
                if (w.GetBlock(x, wy, z) == BlockId::Water) continue;
                int gy = LandHeight(w, x, z, wy);
                if (gy < 0 || w.GetBlock(x, gy, z) != BlockId::Sand) break;
                int nx = FloorToInt(pos.x + dx * (k + 3)), nz = FloorToInt(pos.z + dz * (k + 3));
                int ny = LandHeight(w, nx, nz, wy);
                if (ny < 0 || w.GetBlock(nx, ny, nz) != BlockId::Sand) break;
                if (static_cast<float>(k) < bestD)
                {
                    bestD = static_cast<float>(k);
                    shoreWater = Vec3(pos.x + dx * (k - 1) , surfaceY, pos.z + dz * (k - 1));
                    nestPos = Vec3(nx + 0.5f, static_cast<float>(ny + 1), nz + 0.5f);
                }
                break;
            }
        }
        return bestD < 1e8f;
    }
    static int LandHeight(const World& w, int x, int z, int wy)
    {
        for (int y = wy + 2; y >= wy - 2; --y)
            if (IsSolidBlockAt(w, x, y, z) && w.GetBlock(x, y + 1, z) == BlockId::Air) return y;
        return -1;
    }

    void Update(GameContext& ctx, float dt) override
    {
        const World& w = *ctx.world;
        startle = std::max(0.0f, startle - dt);
        nestCooldown = std::max(0.0f, nestCooldown - dt);
        const bool landState = st == State::Crawl || st == State::Dig || onLandFlag;
        phase += dt * (landState ? 3.0f : 2.2f + speed * 1.2f);
        yaw = heading;

        if (!landState)
        {
            probeTimer -= dt;
            if (probeTimer <= 0.0f)
            {
                probeTimer = 0.4f;
                WaterColumn c = ProbeColumn(w, FloorToInt(pos.x), FloorToInt(surfaceY - 0.7f), FloorToInt(pos.z));
                if (c.ok)
                {
                    surfaceY = c.surfaceY, floorY = c.FloorY();
                    lostWater = 0;
                }
                else if (++lostWater > 10)
                {
                    alive = false;
                    return;
                }
            }
        }

        auto clearAhead = [&](float h, float d) {
            int y = FloorToInt(pos.y + 0.3f);
            for (float s = 1.2f; s <= d + 0.01f; s += 1.2f)
                if (!OpenWater(w, FloorToInt(pos.x + std::sin(h) * s), y, FloorToInt(pos.z + std::cos(h) * s))) return false;
            return true;
        };
        auto steerWander = [&](float dtl) {
            headingTimer -= dtl;
            bool clear = clearAhead(heading, 3.6f);
            if (headingTimer <= 0.0f || !clear)
            {
                headingTimer = rng.Range(6.0f, 14.0f);
                targetHeading = heading + rng.Range(-1.2f, 1.2f);
                if (!clear)
                {
                    static const float OFF[] = {0.6f, -0.6f, 1.2f, -1.2f, 1.9f, -1.9f, 2.6f, -2.6f, 3.1f};
                    for (float off : OFF)
                        if (clearAhead(heading + off, 3.6f))
                        {
                            targetHeading = heading + off;
                            break;
                        }
                    headingTimer = 2.0f;
                }
            }
            heading = TurnToward(heading, targetHeading, 0.9f * dtl);
        };
        auto swimStep = [&](float targetY, float spd) {
            speed += (spd - speed) * std::min(1.0f, dt * 1.5f);
            float vy = Clamp((targetY - pos.y) * 1.5f, -1.0f, 1.0f);
            vel = Vec3(std::sin(heading), 0.0f, std::cos(heading)) * speed + Vec3(0, vy, 0);
            Vec3 next = pos + vel * dt;
            if (OpenWater(w, FloorToInt(next.x), FloorToInt(next.y + 0.3f), FloorToInt(next.z))) pos = next;
            else
            {
                targetHeading = heading + 1.5f;
                headingTimer = 1.5f;
            }
            pitch += (-std::atan2(vy, 1.0f) * 0.6f - pitch) * std::min(1.0f, dt * 4.0f);
        };

        switch (st)
        {
        case State::Swim:
        {
            steerWander(dt);
            float ty = surfaceY - 2.5f + std::sin(phase * 0.2f) * 0.8f;
            ty = Clamp(ty, floorY + 0.1f, std::max(floorY + 0.1f, surfaceY - 0.9f));
            swimStep(ty, startle > 0.0f ? 2.2f : 1.0f);
            headLift += (0.0f - headLift) * std::min(1.0f, dt * 3.0f);
            breath -= dt;
            if (breath <= 0.0f)
            {
                st = State::Surface;
                surfaceTimer = 3.5f;
                puffed = false;
            }
            // Summer nights: females come ashore on the beach to lay eggs.
            nestCheck -= dt;
            if (nestCheck <= 0.0f)
            {
                nestCheck = 5.0f;
                const bool nestTime = NestEnvForced() || (ctx.calendar && ctx.calendar->season == Season::Summer && ctx.calendar->IsNight());
                if (nestTime && nestCooldown <= 0.0f && ctx.dimension == Dimension::Surface && FindNest(w))
                {
                    st = State::ToShore;
                    stuckTimer = 0.0f;
                }
            }
            break;
        }
        case State::Surface:
        {
            steerWander(dt);
            swimStep(surfaceY - 0.42f, 0.5f);
            headLift += (0.5f - headLift) * std::min(1.0f, dt * 4.0f);
            surfaceTimer -= dt;
            if (!puffed && std::fabs(pos.y - (surfaceY - 0.42f)) < 0.2f)
            {
                puffed = true;
                const float white[4] = {1, 1, 1, 0.5f};
                ctx.particles->SpawnBurst(ParticleType::Spray, pos + Vec3(0, 0.4f, 0) + Vec3(std::sin(heading), 0, std::cos(heading)) * 0.5f,
                                          3, white, 0.5f, 0.2f, 0.9f, 0.8f, 0.1f);
            }
            if (surfaceTimer <= 0.0f)
            {
                st = State::Swim;
                breath = rng.Range(45.0f, 80.0f);
            }
            break;
        }
        case State::ToShore:
        {
            Vec3 to = shoreWater - pos;
            to.y = 0.0f;
            float d = Length(to);
            heading = TurnToward(heading, YawOf(to), 1.5f * dt);
            speed += (1.3f - speed) * std::min(1.0f, dt);
            float ty = surfaceY - 0.42f;
            vel = Vec3(std::sin(heading), 0.0f, std::cos(heading)) * speed + Vec3(0, Clamp((ty - pos.y) * 1.5f, -1.0f, 1.0f), 0);
            pos += vel * dt;
            pitch += (0.0f - pitch) * std::min(1.0f, dt * 4.0f);
            stuckTimer += dt;
            if (d < 0.8f)
            {
                st = State::Crawl;
                onLandFlag = true;
                stuckTimer = 0.0f;
            }
            else if (stuckTimer > 40.0f || !OpenWater(w, FloorToInt(pos.x), FloorToInt(surfaceY - 0.7f), FloorToInt(pos.z)))
            {
                st = State::Swim;
                nestCooldown = 60.0f;
                onLandFlag = false;
            }
            break;
        }
        case State::Crawl:
        case State::Return:
        {
            const bool returning = st == State::Return;
            Vec3 target = returning ? shoreWater : nestPos;
            Vec3 to = target - pos;
            to.y = 0.0f;
            float d = Length(to);
            heading = TurnToward(heading, YawOf(to), 2.0f * dt);
            speed = 0.6f;
            Vec3 step = Vec3(std::sin(heading), 0.0f, std::cos(heading)) * (speed * dt);
            Vec3 np = pos + step;
            float g = FindGroundBelow(w, np.x, pos.y + 1.5f, np.z, 4);
            const bool inWaterCell = OpenWater(w, FloorToInt(np.x), FloorToInt(pos.y + 0.2f), FloorToInt(np.z));
            if (returning && inWaterCell)
            {
                // Back in the sea.
                pos = Vec3(np.x, surfaceY - 0.42f, np.z);
                onLandFlag = false;
                st = State::Swim;
                targetHeading = heading;
                headingTimer = 6.0f;
                breath = rng.Range(30.0f, 60.0f);
                break;
            }
            if (g < -1e8f || std::fabs(g - pos.y) > 1.6f)
            {
                // Blocked: give up and slip back into the water.
                if (!returning)
                {
                    st = State::Return;
                    stuckTimer = 0.0f;
                }
                else
                {
                    pos = Vec3(shoreWater.x, surfaceY - 0.42f, shoreWater.z);
                    onLandFlag = false;
                    st = State::Swim;
                }
                break;
            }
            pos = Vec3(np.x, g, np.z);
            pitch += (0.0f - pitch) * std::min(1.0f, dt * 4.0f);
            stuckTimer += dt;
            if (!returning && d < 0.35f)
            {
                st = State::Dig;
                digTimer = 8.0f;
                digFx = 0.0f;
            }
            else if (stuckTimer > 45.0f)
            {
                st = State::Return;
                stuckTimer = 0.0f;
            }
            break;
        }
        case State::Dig:
        {
            digTimer -= dt;
            digFx -= dt;
            if (digFx <= 0.0f)
            {
                digFx = 0.28f;
                Vec3 behind = pos - Vec3(std::sin(heading), 0.0f, std::cos(heading)) * 0.5f + Vec3(0, 0.15f, 0);
                SandPuff(ctx, behind, 4, 1.6f);
            }
            if (digTimer <= 0.0f)
            {
                const float spark[4] = {1.0f, 0.95f, 0.7f, 1.0f};
                ctx.particles->SpawnBurst(ParticleType::Sparkle, pos + Vec3(0, 0.5f, 0), 6, spark, 0.8f, 0.14f, 1.2f, 0.6f, 0.4f);
                nestCooldown = 300.0f;
                st = State::Return;
                stuckTimer = 0.0f;
            }
            break;
        }
        }
    }

    void Draw(const GameContext& ctx, RenderList& out) const override
    {
        const bool land = st == State::Crawl || st == State::Dig || onLandFlag;
        const Vec3 c = pos + Vec3(0, 0.27f, 0);
        const uint32_t SHELL = RGBA8(86, 108, 62), SHELL_L = RGBA8(122, 142, 84), SCUTE = RGBA8(64, 84, 50),
                       RIM = RGBA8(150, 132, 84), CREAM = RGBA8(226, 212, 164), SKIN = RGBA8(122, 152, 98),
                       SKIN_D = RGBA8(96, 122, 78);
        float bob = land ? std::sin(phase * 2.0f) * 0.02f : 0.0f;
        float roll = st == State::Dig ? std::sin(phase * 3.0f) * 0.06f : 0.0f;
        Mat34 root = Mat34::Translate(c + Vec3(0, bob, 0)) * Mat34::RotateY(heading) * Mat34::RotateX(pitch) * Mat34::RotateZ(roll);
        const float f = hitFlash;
        const float dist = Length(c - ctx.player->EyePosition());
        auto box = [&](const Mat34& m, const Vec3& p, const Vec3& s, uint32_t col) {
            RenderBox& b = PushBox(out.boxes, m, p, s, col, BOX_NONE, f);
            b.pixelDensity = 12.0f;
        };
        box(root, Vec3(0, 0.04f, -0.02f), Vec3(0.86f, 0.26f, 1.05f), SHELL);
        box(root, Vec3(0, 0.2f, 0.0f), Vec3(0.68f, 0.14f, 0.86f), SHELL_L);
        if (dist > 45.0f) return;
        box(root, Vec3(0, -0.07f, 0.0f), Vec3(0.92f, 0.08f, 1.1f), RIM);
        box(root, Vec3(0, -0.12f, 0.0f), Vec3(0.7f, 0.06f, 0.9f), CREAM);
        box(root, Vec3(0, 0.28f, 0.0f), Vec3(0.34f, 0.04f, 0.36f), SCUTE);
        for (int sx = -1; sx <= 1; sx += 2)
            for (int sz = -1; sz <= 1; sz += 2)
                box(root, Vec3(sx * 0.22f, 0.275f, sz * 0.28f), Vec3(0.2f, 0.04f, 0.22f), SCUTE);
        // head on a neck that lifts out of the water to breathe
        Mat34 neck = root * Mat34::Translate(Vec3(0, 0.02f, 0.5f)) * Mat34::RotateX(-headLift);
        box(neck, Vec3(0, 0, 0.12f), Vec3(0.2f, 0.18f, 0.26f), SKIN_D);
        box(neck, Vec3(0, 0.02f, 0.34f), Vec3(0.28f, 0.24f, 0.28f), SKIN);
        box(neck, Vec3(0, -0.05f, 0.5f), Vec3(0.16f, 0.08f, 0.1f), SKIN_D);
        for (int side = -1; side <= 1; side += 2)
        {
            RenderBox& e = PushBox(out.boxes, neck, Vec3(side * 0.12f, 0.07f, 0.4f), Vec3(0.05f, 0.06f, 0.05f),
                                   RGBA8(12, 12, 16), BOX_NO_SHADOW, f);
            e.pixelDensity = 0.0f;
            // front flippers paddle (or scoop sand), rear flippers trail
            float sw = std::sin(phase + (land ? (side > 0 ? 0.0f : PI) : 0.0f));
            float flap = land ? sw * 0.5f : sw * 0.55f;
            Mat34 fl = root * Mat34::Translate(Vec3(side * 0.45f, -0.02f, 0.3f)) * Mat34::RotateY(side * (-0.55f - (land ? sw * 0.5f : 0.0f))) *
                       Mat34::RotateZ(side * (-0.15f + flap));
            box(fl, Vec3(side * 0.34f, 0, -0.04f), Vec3(0.68f, 0.07f, 0.26f), SKIN);
            Mat34 rf = root * Mat34::Translate(Vec3(side * 0.38f, -0.02f, -0.45f)) * Mat34::RotateY(side * 0.7f) *
                       Mat34::RotateZ(side * std::sin(phase + PI) * 0.3f);
            box(rf, Vec3(side * 0.15f, 0, 0), Vec3(0.3f, 0.06f, 0.2f), SKIN_D);
        }
        box(root, Vec3(0, -0.02f, -0.58f), Vec3(0.08f, 0.06f, 0.14f), SKIN_D);
    }
};

// ---------------------------------------------------------------------------------------------
class Crab : public AquaEntity
{
public:
    enum class State : uint8_t { Idle, Scuttle, Hiding, Hidden, Emerging };
    Rng rng;
    State st = State::Idle;
    float timer = 1.0f, dir = 1.0f, clawT = 2.0f, snap = 0.0f, phase = 0.0f, hide = 0.0f, away = 0.0f, heading = 0.0f;
    float wetTimer = 0.0f;
    bool moving = false;

    Crab()
    {
        species = "crab";
        kind = EntityKind::Animal;
        aqua = AquaType::Crab;
        radius = 0.3f;
        height = 0.32f;
        despawnDistance = 80.0f;
    }
    std::string DisplayName() const override { return "Beach Crab"; }

    void OnHit(GameContext& ctx, const DamageInfo& dmg) override
    {
        AquaEntity::OnHit(ctx, dmg);
        if (st == State::Idle || st == State::Scuttle) st = State::Hiding;
    }

    void Update(GameContext& ctx, float dt) override
    {
        const World& w = *ctx.world;
        startle = std::max(0.0f, startle - dt);
        const Vec3 pp = ctx.player->Position();
        const float d = HorizDist(pos, pp);
        yaw = heading;

        clawT -= dt;
        snap = std::max(0.0f, snap - dt * 3.5f);
        if (clawT <= 0.0f)
        {
            clawT = rng.Range(1.5f, 5.0f);
            snap = 1.0f;
            if (st == State::Idle && d < 18.0f && rng.Chance(0.25f)) PostSound("animal.crab.call", pos, 0.4f, rng.Range(1.0f, 1.4f));
        }

        // Crabs only live on the sand: wet feet for long = gone.
        if (OpenWater(w, FloorToInt(pos.x), FloorToInt(pos.y + 0.1f), FloorToInt(pos.z))) wetTimer += dt;
        else wetTimer = 0.0f;
        if (wetTimer > 3.0f)
        {
            alive = false;
            return;
        }

        moving = false;
        switch (st)
        {
        case State::Idle:
        case State::Scuttle:
        {
            if (d < 4.5f || startle > 0.0f)
            {
                st = State::Hiding;
                SandPuff(ctx, pos + Vec3(0, 0.1f, 0), 5, 1.2f);
                break;
            }
            timer -= dt;
            Vec3 v;
            if (st == State::Idle)
            {
                if (timer <= 0.0f)
                {
                    st = State::Scuttle;
                    dir = rng.Chance(0.5f) ? 1.0f : -1.0f;
                    timer = rng.Range(0.6f, 2.2f);
                    if (rng.Chance(0.4f)) heading += rng.Range(-0.6f, 0.6f);
                }
            }
            else
            {
                const Vec3 side(std::cos(heading), 0.0f, -std::sin(heading));
                // Don't scuttle into the sea or off a ledge.
                Vec3 ahead = pos + side * (dir * 0.7f);
                bool bad = OpenWater(w, FloorToInt(ahead.x), FloorToInt(ahead.y + 0.1f), FloorToInt(ahead.z)) ||
                           OpenWater(w, FloorToInt(ahead.x), FloorToInt(ahead.y - 0.6f), FloorToInt(ahead.z)) ||
                           FindGroundBelow(w, ahead.x, pos.y + 0.6f, ahead.z, 2) < pos.y - 1.1f;
                if (bad) dir = -dir;
                v = side * (dir * 1.6f);
                moving = true;
                if (timer <= 0.0f)
                {
                    st = State::Idle;
                    timer = rng.Range(1.0f, 3.5f);
                }
            }
            Vec3 vv(v.x, vel.y, v.z);
            MoveBody(w, pos, vv, 0.22f, 0.3f, dt, MoveMode::Walk, true);
            vel = vv;
            break;
        }
        case State::Hiding:
            hide += dt * 2.5f;
            if (hide >= 1.0f)
            {
                hide = 1.0f;
                st = State::Hidden;
                away = 0.0f;
            }
            break;
        case State::Hidden:
            away = d > 7.0f ? away + dt : 0.0f;
            if (away > 2.0f && startle <= 0.0f)
            {
                st = State::Emerging;
                SandPuff(ctx, pos + Vec3(0, 0.1f, 0), 3, 0.8f);
            }
            break;
        case State::Emerging:
            hide -= dt * 2.5f;
            if (hide <= 0.0f)
            {
                hide = 0.0f;
                st = State::Idle;
                timer = rng.Range(0.5f, 2.0f);
            }
            break;
        }
        if (moving) phase += dt * 16.0f;
    }

    void Draw(const GameContext& ctx, RenderList& out) const override
    {
        const uint32_t BODY = RGBA8(214, 84, 58), TOP = RGBA8(234, 112, 76), LEG = RGBA8(188, 70, 50),
                       CLAW = RGBA8(228, 96, 62), SAND = RGBA8(214, 194, 138);
        const float f = hitFlash;
        auto box = [&](const Mat34& m, const Vec3& p, const Vec3& s, uint32_t col) {
            RenderBox& b = PushBox(out.boxes, m, p, s, col, BOX_NO_SHADOW, f);
            b.pixelDensity = 20.0f;
        };
        if (hide > 0.3f)
        {
            // the little sand mound it dug
            Mat34 mound = Mat34::Translate(pos) * Mat34::RotateY(heading);
            box(mound, Vec3(0, 0.03f * hide, 0), Vec3(0.5f, 0.07f * hide, 0.44f), SAND);
        }
        if (hide >= 0.98f) return;
        const float sink = hide * 0.3f;
        Mat34 root = Mat34::Translate(pos + Vec3(0, -sink, 0)) * Mat34::RotateY(heading);
        const float dist = Length(pos - ctx.player->EyePosition());
        box(root, Vec3(0, 0.14f, 0), Vec3(0.48f, 0.16f, 0.34f), BODY);
        box(root, Vec3(0, 0.23f, -0.01f), Vec3(0.4f, 0.05f, 0.28f), TOP);
        if (dist > 30.0f) return;
        for (int side = -1; side <= 1; side += 2)
        {
            box(root, Vec3(side * 0.1f, 0.28f, 0.14f), Vec3(0.04f, 0.1f, 0.04f), LEG);
            RenderBox& e = PushBox(out.boxes, root, Vec3(side * 0.1f, 0.35f, 0.15f), Vec3(0.07f, 0.07f, 0.07f),
                                   RGBA8(14, 14, 18), BOX_NO_SHADOW, f);
            e.pixelDensity = 0.0f;
            // claw: arm + palm + snapping jaws
            Mat34 arm = root * Mat34::Translate(Vec3(side * 0.24f, 0.16f, 0.12f)) * Mat34::RotateY(side * -0.35f);
            box(arm, Vec3(side * 0.04f, 0, 0.08f), Vec3(0.09f, 0.08f, 0.2f), LEG);
            Mat34 hand = arm * Mat34::Translate(Vec3(side * 0.04f, 0, 0.19f));
            box(hand, Vec3(0, 0, 0.04f), Vec3(0.17f, 0.1f, 0.13f), CLAW);
            float open = snap * 0.5f + 0.08f;
            Mat34 j1 = hand * Mat34::Translate(Vec3(0.04f, 0, 0.1f)) * Mat34::RotateY(open);
            Mat34 j2 = hand * Mat34::Translate(Vec3(-0.04f, 0, 0.1f)) * Mat34::RotateY(-open);
            box(j1, Vec3(0, 0, 0.05f), Vec3(0.05f, 0.06f, 0.12f), CLAW);
            box(j2, Vec3(0, 0, 0.05f), Vec3(0.05f, 0.06f, 0.12f), CLAW);
            // three legs per side, skittering
            for (int i = 0; i < 3; ++i)
            {
                float sw = std::sin(phase + i * 2.1f + (side > 0 ? 0.0f : PI)) * (moving ? 0.35f : 0.0f);
                Mat34 lg = root * Mat34::Translate(Vec3(side * 0.22f, 0.12f, -0.1f + i * 0.09f)) * Mat34::RotateZ(side * (-0.9f + sw));
                box(lg, Vec3(side * 0.1f, 0, 0), Vec3(0.2f, 0.035f, 0.04f), LEG);
            }
        }
    }
};
} // namespace

void SpawnTurtle(GameContext& ctx, const Vec3& pos, float surfaceY, Rng& rng)
{
    auto t = std::make_unique<Turtle>();
    t->rng = Rng(rng.Next());
    t->heading = t->targetHeading = rng.Range(0.0f, 2.0f * PI);
    t->surfaceY = surfaceY;
    t->pos = Vec3(pos.x, std::max(pos.y, surfaceY - 2.5f), pos.z);
    t->breath = rng.Range(15.0f, 60.0f);
    t->phase = rng.Range(0.0f, 6.0f);
    t->yaw = t->heading;
    ctx.entities->Add(std::move(t));
}

void SpawnCrab(GameContext& ctx, const Vec3& pos, Rng& rng)
{
    auto c = std::make_unique<Crab>();
    c->rng = Rng(rng.Next());
    c->heading = rng.Range(0.0f, 2.0f * PI);
    c->pos = pos;
    c->timer = rng.Range(0.5f, 3.0f);
    c->clawT = rng.Range(0.5f, 4.0f);
    c->yaw = c->heading;
    ctx.entities->Add(std::move(c));
}
