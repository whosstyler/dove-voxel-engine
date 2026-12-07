// Koi (graceful pond fish that gather at the surface for snacks), glowing jellyfish, and the shared bits of
// the aquatic entities (cozy hits, feeding).
#include "audio/SoundCue.h"
#include "game/Particles.h"
#include "game/Rig.h"
#include "game/wildlife/aquatic/AquaticEntities.h"

using namespace aqua;

// ---- shared ----
void AquaEntity::OnHit(GameContext& ctx, const DamageInfo& dmg)
{
    (void)ctx;
    (void)dmg;
    hitFlash = 1.0f;
    startle = 3.0f; // cozy: they bolt, they don't get hurt
}

ItemId AquaSnackId()
{
    static ItemId id = ITEM_NONE;
    if (id == ITEM_NONE) id = Items::Find("food.fish_snack");
    return id;
}

bool AquaHoldingSnack(const GameContext& ctx)
{
    if (!ctx.inventory) return false;
    const ItemStack& s = ctx.inventory->Selected();
    return !s.Empty() && s.id == AquaSnackId();
}

bool AquaFeed(GameContext& ctx, AquaEntity& e)
{
    if (!AquaHoldingSnack(ctx)) return false;
    ctx.inventory->ConsumeSelected(1);
    ++e.fedCount;
    const float pink[4] = {1.0f, 0.45f, 0.62f, 1.0f};
    ctx.particles->SpawnBurst(ParticleType::Heart, e.Center() + Vec3(0, 0.5f, 0), 3, pink, 0.6f, 0.22f, 1.5f, 0.8f, 0.2f);
    std::string cue = "animal." + e.species + ".happy";
    PostSound(cue.c_str(), e.Center());
    ctx.Post(GameEventType::AnimalFed, e.species, e.id);
    if (e.fedCount == 3) ctx.Post(GameEventType::AnimalBefriended, e.species, e.id);
    return true;
}

AquaEntity* AsAqua(Entity& e) { return dynamic_cast<AquaEntity*>(&e); }

namespace
{
// Where koi should gather: the water surface cell nearest the player (shared by all koi, refreshed 2x/s).
struct GatherPoint
{
    float t = -10.0f;
    bool ok = false;
    Vec3 p;
};
GatherPoint g_gather;

bool FindGatherPoint(const GameContext& ctx, Vec3& out)
{
    if (ctx.time - g_gather.t > 0.5f || ctx.time < g_gather.t)
    {
        g_gather.t = ctx.time;
        g_gather.ok = false;
        const World& w = *ctx.world;
        const Vec3 pp = ctx.player->Position();
        const int px = FloorToInt(pp.x), pz = FloorToInt(pp.z), py = FloorToInt(pp.y);
        float best = 1e9f;
        for (int dz = -5; dz <= 5; ++dz)
            for (int dx = -5; dx <= 5; ++dx)
            {
                const float d2 = static_cast<float>(dx * dx + dz * dz);
                if (d2 >= best) continue;
                for (int y = py + 1; y >= py - 3; --y)
                {
                    BlockId b = w.GetBlock(px + dx, y, pz + dz);
                    if (b == BlockId::Water)
                    {
                        if (!OpenWater(w, px + dx, y, pz + dz) || w.GetBlock(px + dx, y + 1, pz + dz) == BlockId::Water) break;
                        best = d2;
                        g_gather.ok = true;
                        float sy = static_cast<float>(y) + WaterSurfaceHeight(w.GetMeta(px + dx, y, pz + dz));
                        g_gather.p = Vec3(px + dx + 0.5f, sy, pz + dz + 0.5f);
                        break;
                    }
                    if (b != BlockId::Air && GetBlockInfo(b).render != RenderType::Cross && GetBlockInfo(b).render != RenderType::Flat) break;
                }
            }
    }
    out = g_gather.p;
    return g_gather.ok;
}

// ---------------------------------------------------------------------------------------------
class Koi : public AquaEntity
{
public:
    Rng rng;
    Vec3 home, target;
    float heading = 0.0f, speed = 0.5f, phase = 0.0f, retarget = 0.0f, probe = 0.0f, mouth = 0.0f;
    float surfaceY = 62.0f, floorY = 60.0f, blocked = 0.0f, ripple = 0.0f, gatherTimer = 0.0f;
    int variant = 0, lostWater = 0;
    bool gathering = false;

    Koi()
    {
        species = "koi";
        kind = EntityKind::Animal;
        aqua = AquaType::Koi;
        radius = 0.5f;
        height = 0.5f;
        despawnDistance = 90.0f;
    }
    std::string DisplayName() const override { return "Koi"; }
    bool Interact(GameContext& ctx) override { return AquaFeed(ctx, *this); }

    void PickTarget(const World& w)
    {
        target = home;
        for (int i = 0; i < 6; ++i)
        {
            float a = rng.Range(0.0f, 2.0f * PI), r = rng.Range(1.5f, 6.0f);
            float ty = surfaceY - rng.Range(0.35f, 1.6f);
            ty = Clamp(ty, floorY + 0.3f, std::max(floorY + 0.3f, surfaceY - 0.35f));
            Vec3 t(home.x + std::sin(a) * r, ty, home.z + std::cos(a) * r);
            if (OpenWater(w, t) && OpenWater(w, Lerp(pos, t, 0.5f)))
            {
                target = t;
                break;
            }
        }
        retarget = rng.Range(4.0f, 9.0f);
    }

    void Update(GameContext& ctx, float dt) override
    {
        const World& w = *ctx.world;
        startle = std::max(0.0f, startle - dt);
        phase += dt * (2.0f + speed * 3.5f);
        yaw = heading;

        probe -= dt;
        if (probe <= 0.0f)
        {
            probe = 0.5f;
            WaterColumn c = ProbeColumn(w, FloorToInt(pos.x), FloorToInt(pos.y + 0.15f), FloorToInt(pos.z));
            if (c.ok)
            {
                surfaceY = c.surfaceY, floorY = c.FloorY();
                lostWater = 0;
            }
            else if (++lostWater > 6)
            {
                alive = false;
                return;
            }
        }

        // Gather at the nearest surface point while the player holds a snack nearby.
        gathering = false;
        if (AquaHoldingSnack(ctx) && !ctx.player->IsInWater() && HorizDist(pos, ctx.player->Position()) < 14.0f)
        {
            Vec3 gp;
            if (FindGatherPoint(ctx, gp) && HorizDist(gp, pos) < 16.0f && std::fabs(gp.y - pos.y) < 5.0f)
            {
                float k = Hash01(id * 2654435761u);
                float a = k * 2.0f * PI;
                target = Vec3(gp.x + std::sin(a) * 0.45f, gp.y - 0.3f, gp.z + std::cos(a) * 0.45f);
                gathering = true;
            }
        }
        if (!gathering)
        {
            retarget -= dt;
            if (retarget <= 0.0f || HorizDist(pos, target) < 0.6f) PickTarget(w);
        }

        Vec3 to = target - pos;
        float dist = Length(to);
        float desired = YawOf(to);
        float spd;
        if (gathering) spd = dist < 0.5f ? 0.0f : Clamp(dist * 1.2f, 0.4f, 1.9f);
        else spd = 0.55f + 0.25f * std::sin(phase * 0.15f + id);
        if (startle > 0.0f) spd = 2.4f;
        speed += (spd - speed) * std::min(1.0f, dt * 3.0f);
        if (dist > 0.4f) heading = TurnToward(heading, desired, (gathering || startle > 0.0f ? 3.2f : 1.3f) * dt);

        float vy = Clamp((target.y - 0.12f - pos.y) * 1.5f, -0.8f, 0.8f);
        vel = Vec3(std::sin(heading), 0.0f, std::cos(heading)) * speed + Vec3(0, vy, 0);
        Vec3 next = pos + vel * dt;
        if (OpenWater(w, FloorToInt(next.x), FloorToInt(next.y + 0.2f), FloorToInt(next.z)))
        {
            pos = next;
            blocked = 0.0f;
        }
        else
        {
            heading += 1.7f * dt * 4.0f;
            retarget = 0.0f;
            blocked += dt;
            if (blocked > 2.5f && OpenWater(w, home))
            {
                pos = home - Vec3(0, 0.12f, 0);
                blocked = 0.0f;
            }
        }
        pos.y = Clamp(pos.y, floorY + 0.02f, std::max(floorY + 0.02f, surfaceY - 0.3f));

        // At the surface with the snack in sight: gulp and ripple.
        const bool atSurface = gathering && dist < 0.9f && pos.y > surfaceY - 0.55f;
        mouth += ((atSurface ? 0.5f + 0.5f * std::sin(phase * 2.5f) : 0.0f) - mouth) * std::min(1.0f, dt * 8.0f);
        ripple -= dt;
        if (atSurface && ripple <= 0.0f)
        {
            ripple = 0.7f;
            const float drop[4] = {0.8f, 0.9f, 1.0f, 0.7f};
            ctx.particles->SpawnBurst(ParticleType::Droplet, Vec3(pos.x, surfaceY + 0.02f, pos.z), 2, drop, 0.8f, 0.05f, 0.5f, 1.2f, 0.1f);
        }
    }

    void Draw(const GameContext& ctx, RenderList& out) const override
    {
        static const uint32_t BODY[5] = {RGBA8(242, 240, 232), RGBA8(238, 188, 64), RGBA8(240, 238, 230),
                                         RGBA8(240, 122, 44), RGBA8(224, 230, 238)};
        static const uint32_t PATCH[5] = {RGBA8(232, 72, 40), RGBA8(255, 224, 120), RGBA8(226, 64, 36),
                                          RGBA8(250, 176, 96), RGBA8(196, 208, 230)};
        const uint32_t body = BODY[variant % 5], patch = PATCH[variant % 5];
        const uint32_t fin = ShadeColor(body, 1.0f);
        const float f = hitFlash;
        const Vec3 c = pos + Vec3(0, 0.12f, 0);
        const float dist = Length(c - ctx.player->EyePosition());
        auto box = [&](const Mat34& m, const Vec3& p, const Vec3& s, uint32_t col) {
            RenderBox& b = PushBox(out.boxes, m, p, s, col, BOX_NO_SHADOW, f);
            b.pixelDensity = 18.0f;
        };
        Mat34 root = Mat34::Translate(c) * Mat34::RotateY(heading) * Mat34::RotateX(-std::atan2(vel.y, std::max(speed, 0.3f)) * 0.5f);
        Mat34 m1 = root * Mat34::Translate(Vec3(0, 0, -0.12f)) * Mat34::RotateY(std::sin(phase) * 0.12f);
        if (dist > 28.0f)
        {
            box(root, Vec3(0, 0, 0.1f), Vec3(0.28f, 0.22f, 0.7f), body);
            box(root, Vec3(0, 0.1f, 0.06f), Vec3(0.18f, 0.04f, 0.3f), patch);
            box(m1, Vec3(0, 0, -0.35f), Vec3(0.1f, 0.14f, 0.4f), fin);
            return;
        }
        box(root, Vec3(0, 0, 0.08f), Vec3(0.3f, 0.24f, 0.4f), body);
        box(root, Vec3(0, 0, 0.34f), Vec3(0.22f, 0.2f, 0.24f), body);
        box(root, Vec3(0, -0.07f - 0.035f * mouth, 0.43f), Vec3(0.15f, 0.04f, 0.1f), ShadeColor(body, 0.85f));
        box(root, Vec3(0, 0.12f, 0.12f), Vec3(0.2f, 0.04f, 0.2f), patch);
        if (variant == 2) box(root, Vec3(0.08f, 0.125f, -0.05f), Vec3(0.1f, 0.04f, 0.12f), RGBA8(28, 28, 34));
        box(root, Vec3(-0.06f, 0.125f, 0.3f), Vec3(0.08f, 0.04f, 0.1f), patch);
        box(m1, Vec3(0, 0, -0.14f), Vec3(0.24f, 0.2f, 0.3f), body);
        box(m1, Vec3(0.02f, 0.11f, -0.12f), Vec3(0.14f, 0.03f, 0.16f), patch);
        Mat34 m2 = m1 * Mat34::Translate(Vec3(0, 0, -0.28f)) * Mat34::RotateY(std::sin(phase - 0.9f) * 0.3f);
        box(m2, Vec3(0, 0, -0.08f), Vec3(0.12f, 0.14f, 0.2f), body);
        Mat34 m3 = m2 * Mat34::Translate(Vec3(0, 0, -0.18f)) * Mat34::RotateY(std::sin(phase - 1.5f) * 0.4f);
        box(m3, Vec3(0, 0, -0.1f), Vec3(0.03f, 0.22f, 0.24f), fin);
        box(m3, Vec3(0, 0.02f, -0.2f), Vec3(0.025f, 0.16f, 0.12f), ShadeColor(fin, 0.95f));
        box(root, Vec3(0, 0.14f, -0.02f), Vec3(0.02f, 0.1f, 0.22f), fin);
        for (int side = -1; side <= 1; side += 2)
        {
            RenderBox& e = PushBox(out.boxes, root, Vec3(side * 0.11f, 0.05f, 0.38f), Vec3(0.04f, 0.045f, 0.04f),
                                   RGBA8(12, 12, 16), BOX_NO_SHADOW, f);
            e.pixelDensity = 0.0f;
            Mat34 pf = root * Mat34::Translate(Vec3(side * 0.14f, -0.06f, 0.2f)) * Mat34::RotateY(side * (0.6f + std::sin(phase * 0.7f) * 0.3f));
            box(pf, Vec3(side * 0.08f, 0, -0.04f), Vec3(0.16f, 0.02f, 0.1f), fin);
        }
    }
};

// ---------------------------------------------------------------------------------------------
class Jellyfish : public AquaEntity
{
public:
    Rng rng;
    float size = 1.0f, phase = 0.0f, heading = 0.0f, targetHeading = 0.0f, headingTimer = 3.0f;
    float surfaceY = 62.0f, floorY = 40.0f, probe = 0.0f, drift = 0.0f;
    int hue = 0, lostWater = 0;

    Jellyfish()
    {
        species = "jellyfish";
        kind = EntityKind::Animal;
        aqua = AquaType::Jellyfish;
        height = 0.1f;
        despawnDistance = 90.0f;
    }
    std::string DisplayName() const override { return "Jellyfish"; }

    static void Palette(int hue, float& r, float& g, float& b)
    {
        static const float P[5][3] = {{1.0f, 0.59f, 0.80f}, {0.47f, 0.90f, 1.0f}, {0.69f, 0.55f, 1.0f},
                                      {1.0f, 0.84f, 0.47f}, {0.51f, 1.0f, 0.67f}};
        r = P[hue % 5][0], g = P[hue % 5][1], b = P[hue % 5][2];
    }

    void Update(GameContext& ctx, float dt) override
    {
        const World& w = *ctx.world;
        startle = std::max(0.0f, startle - dt);
        const float rate = (startle > 0.0f ? 2.6f : 1.0f) * (3.6f / (1.0f + size * 0.4f));
        phase += dt * rate;
        yaw = heading;
        radius = 0.55f * size + 0.3f;

        probe -= dt;
        if (probe <= 0.0f)
        {
            probe = 0.5f;
            WaterColumn c = ProbeColumn(w, FloorToInt(pos.x), FloorToInt(pos.y), FloorToInt(pos.z));
            if (c.ok)
            {
                surfaceY = c.surfaceY, floorY = c.FloorY();
                lostWater = 0;
            }
            else if (++lostWater > 6)
            {
                alive = false;
                return;
            }
        }

        headingTimer -= dt;
        auto clear = [&](float h) {
            for (float s = 1.0f; s <= 2.5f; s += 1.5f)
                if (!OpenWater(w, FloorToInt(pos.x + std::sin(h) * s), FloorToInt(pos.y), FloorToInt(pos.z + std::cos(h) * s))) return false;
            return true;
        };
        if (headingTimer <= 0.0f || !clear(heading))
        {
            headingTimer = rng.Range(4.0f, 9.0f);
            targetHeading = heading + rng.Range(-0.9f, 0.9f);
            if (!clear(heading))
            {
                static const float OFF[] = {1.0f, -1.0f, 2.0f, -2.0f, 3.0f};
                for (float off : OFF)
                    if (clear(heading + off))
                    {
                        targetHeading = heading + off;
                        break;
                    }
                headingTimer = 1.5f;
            }
        }
        heading = TurnToward(heading, targetHeading, 0.7f * dt);

        const float night = NightAmount(ctx);
        const float thrust = std::max(0.0f, std::sin(phase));
        float fwd = 0.1f + 0.55f * thrust;
        float preferred = surfaceY - Lerp(6.0f, 3.0f, night) + std::sin(ctx.time * 0.07f + static_cast<float>(id)) * 2.0f;
        float ty = Clamp(preferred, floorY + 1.4f, std::max(floorY + 1.4f, surfaceY - 1.4f));
        float vy = thrust * 0.45f - 0.12f + Clamp((ty - pos.y) * 0.35f, -0.4f, 0.4f);
        vel = Vec3(std::sin(heading), 0.0f, std::cos(heading)) * fwd + Vec3(0, vy, 0);
        Vec3 next = pos + vel * dt;
        if (OpenWater(w, FloorToInt(next.x), FloorToInt(next.y + 0.8f * size), FloorToInt(next.z)) &&
            OpenWater(w, FloorToInt(next.x), FloorToInt(next.y - 1.0f * size), FloorToInt(next.z)))
            pos = next;
        else
        {
            targetHeading = heading + 1.5f;
            headingTimer = 1.0f;
            pos.y += (ty - pos.y) * std::min(1.0f, dt);
        }
    }

    void Draw(const GameContext& ctx, RenderList& out) const override
    {
        float r, g, b;
        Palette(hue, r, g, b);
        const float night = NightAmount(ctx);
        const uint8_t emis = static_cast<uint8_t>(40.0f + 170.0f * night);
        const float dist = Length(pos - ctx.player->EyePosition());
        const float s = size;
        const float contract = 0.5f + 0.5f * std::sin(phase); // 1 = squeezed
        const float bw = 1.0f - 0.16f * contract, bh = 1.0f + 0.22f * contract;
        const uint32_t BELL = PackColor(r, g, b, 0.50f), BELL_D = PackColor(r * 0.85f, g * 0.85f, b * 0.9f, 0.55f),
                       CORE = PackColor(Lerp(r, 1.0f, 0.5f), Lerp(g, 1.0f, 0.5f), Lerp(b, 1.0f, 0.5f), 0.85f),
                       TENT = PackColor(r, g, b, 0.38f);
        const float f = hitFlash;
        auto box = [&](const Mat34& m, const Vec3& p, const Vec3& sz, uint32_t col, uint8_t em) {
            RenderBox& bx = PushBox(out.boxes, m, p, sz, col, static_cast<uint8_t>(BOX_EMISSIVE | BOX_NO_SHADOW), f);
            bx.emissive = em;
            bx.pixelDensity = 14.0f;
        };
        Mat34 root = Mat34::Translate(pos) * Mat34::RotateY(heading) * Mat34::RotateX(0.12f * std::sin(phase * 0.5f)) *
                     Mat34::Scale(Vec3(s, s, s));
        box(root, Vec3(0, 0.34f * bh, 0), Vec3(0.5f * bw, 0.1f * bh, 0.5f * bw), BELL, emis);
        box(root, Vec3(0, 0.22f * bh, 0), Vec3(0.82f * bw, 0.16f * bh, 0.82f * bw), BELL, emis);
        box(root, Vec3(0, 0.09f * bh, 0), Vec3(1.0f * bw, 0.14f * bh, 1.0f * bw), BELL_D, emis);
        box(root, Vec3(0, -0.02f, 0), Vec3(1.06f * bw + 0.1f * contract, 0.05f, 1.06f * bw + 0.1f * contract), BELL, emis);
        box(root, Vec3(0, 0.17f * bh, 0), Vec3(0.32f, 0.12f, 0.32f), CORE, static_cast<uint8_t>(std::min(255, emis + 60)));
        if (dist > 36.0f) return;
        // trailing tentacles and frilly oral arms
        for (int i = 0; i < 8; ++i)
        {
            float a = i * (2.0f * PI / 8.0f) + 0.2f;
            float len = 0.7f + 0.6f * Hash01(id * 31u + i);
            float sw = std::sin(phase * 0.5f - i * 0.9f) * 0.3f + 0.1f * contract;
            Mat34 j = root * Mat34::Translate(Vec3(std::sin(a) * 0.42f * bw, -0.04f, std::cos(a) * 0.42f * bw)) *
                      Mat34::RotateX(sw) * Mat34::RotateZ(std::sin(phase * 0.4f + i) * 0.2f);
            box(j, Vec3(0, -len * 0.5f, 0), Vec3(0.035f, len, 0.035f), TENT, static_cast<uint8_t>(emis * 0.8f));
        }
        for (int i = 0; i < 4; ++i)
        {
            float a = i * (PI * 0.5f) + 0.8f;
            float sw = std::sin(phase * 0.5f - i * 1.3f) * 0.2f;
            Mat34 j = root * Mat34::Translate(Vec3(std::sin(a) * 0.12f, -0.03f, std::cos(a) * 0.12f)) * Mat34::RotateX(sw);
            box(j, Vec3(0, -0.4f, 0), Vec3(0.08f, 0.8f, 0.08f), BELL_D, emis);
        }
        // soft glow at night
        if (night > 0.3f && dist < 24.0f && out.lights.size() < static_cast<size_t>(MAX_POINT_LIGHTS))
        {
            PointLight pl;
            pl.pos[0] = pos.x, pl.pos[1] = pos.y, pl.pos[2] = pos.z;
            pl.radius = 3.5f + 2.5f * s;
            float k = 0.5f * night;
            pl.color[0] = r * k, pl.color[1] = g * k, pl.color[2] = b * k;
            pl.flicker = 0.0f;
            out.lights.push_back(pl);
        }
    }
};
} // namespace

void SpawnKoi(GameContext& ctx, const Vec3& pos, const Vec3& home, Rng& rng)
{
    auto k = std::make_unique<Koi>();
    k->rng = Rng(rng.Next());
    k->pos = pos;
    k->home = home;
    k->target = pos;
    k->heading = rng.Range(0.0f, 2.0f * PI);
    k->phase = rng.Range(0.0f, 6.0f);
    k->variant = rng.Int(0, 4);
    k->retarget = rng.Range(0.5f, 3.0f);
    k->surfaceY = pos.y + 1.0f;
    k->floorY = pos.y - 0.5f;
    k->yaw = k->heading;
    ctx.entities->Add(std::move(k));
}

void SpawnJellyfish(GameContext& ctx, const Vec3& pos, Rng& rng)
{
    auto j = std::make_unique<Jellyfish>();
    j->rng = Rng(rng.Next());
    j->pos = pos;
    j->heading = j->targetHeading = rng.Range(0.0f, 2.0f * PI);
    j->phase = rng.Range(0.0f, 6.0f);
    j->size = rng.Chance(0.12f) ? rng.Range(1.7f, 2.2f) : rng.Range(0.6f, 1.3f);
    switch (ctx.dimension)
    {
    case Dimension::Crystal: j->hue = rng.Chance(0.5f) ? 2 : 1; break;
    case Dimension::LostJungle: j->hue = rng.Chance(0.5f) ? 4 : 3; break;
    default: j->hue = rng.Int(0, 3); break;
    }
    j->surfaceY = pos.y + 3.0f;
    j->floorY = pos.y - 3.0f;
    j->yaw = j->heading;
    ctx.entities->Add(std::move(j));
}
