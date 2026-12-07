// Traps at "trap:<kind>:<n>" anchors: rising spike waves, wall dart shooters, flame vents, a spinning blade and a
// rolling boulder. Every trap telegraphs before it hurts (rumble, glint, glowing eyes, sputter, rocking).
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

namespace
{
constexpr float SPIKE_PERIOD = 3.4f, SPIKE_WARN = 1.4f, SPIKE_UP = 2.2f, SPIKE_DOWN = 3.1f;
constexpr float FLAME_PERIOD = 4.4f, FLAME_SPUTTER = 0.8f, FLAME_END = 2.0f;
constexpr float DART_PERIOD = 2.6f, DART_WARN = 1.9f;
constexpr float BOULDER_WAIT = 2.2f, BOULDER_SPEED = 6.5f, BOULDER_R = 1.25f;

float Wrap(float t, float period)
{
    float r = std::fmod(t, period);
    return r < 0.0f ? r + period : r;
}

// Spike height 0..1 at local cycle time (>0 while telegraphing: the tips peek out).
float SpikeHeight(float ph)
{
    if (ph < SPIKE_WARN) return 0.0f;
    if (ph < SPIKE_UP) return 0.07f;
    if (ph < SPIKE_UP + 0.18f) return 0.07f + 0.93f * (ph - SPIKE_UP) / 0.18f;
    if (ph < SPIKE_DOWN) return 1.0f;
    return Saturate(1.0f - (ph - SPIKE_DOWN) / (SPIKE_PERIOD - SPIKE_DOWN));
}

float FlamePhase(const Trap& t, const TrapTile& tile) { return Wrap(t.t - tile.delay - static_cast<float>(tile.arm) * (FLAME_PERIOD * 0.5f), FLAME_PERIOD); }

bool PlayerNearRoom(const Vec3& p, const Room& r, float pad)
{
    return p.x > static_cast<float>(r.minX) - pad && p.x < static_cast<float>(r.maxX + 1) + pad && p.z > static_cast<float>(r.minZ) - pad &&
           p.z < static_cast<float>(r.maxZ + 1) + pad && std::fabs(p.y - static_cast<float>(r.fy)) < 8.0f;
}
} // namespace

void DungeonSystem::BuildTrap(const Site& s, const Room& r, const std::string& kind, int n, Trap& t) const
{
    (void)s;
    t.room = r.index;
    t.n = n;
    t.center = Vec3(r.cx + 0.5f, static_cast<float>(r.fy), r.cz + 0.5f);
    const int hx = std::min(r.cx - r.minX, r.maxX - r.cx), hz = std::min(r.cz - r.minZ, r.maxZ - r.cz);
    const float fy = static_cast<float>(r.fy);

    if (kind == "darts" || kind == "gusts")
    {
        t.kind = TrapKind::Darts;
        t.style = kind == "gusts" ? Fx::Gust : Fx::Dart;
        int i = 0;
        for (int k = -1; k <= 1; k += 2)
        {
            Shooter a; // on the -Z wall, firing +Z
            a.pos = Vec3(r.cx + 3 * k + 0.5f, fy + 0.95f, static_cast<float>(r.minZ) + 0.08f);
            a.dir = Vec3(0, 0, 1);
            a.delay = 0.45f * static_cast<float>(i++);
            t.shooters.push_back(a);
            Shooter b; // on the -X wall, firing +X
            b.pos = Vec3(static_cast<float>(r.minX) + 0.08f, fy + 0.95f, r.cz + 3 * k + 0.5f);
            b.dir = Vec3(1, 0, 0);
            b.delay = 0.45f * static_cast<float>(i++);
            t.shooters.push_back(b);
        }
    }
    else if (kind == "flames" || kind == "lava")
    {
        t.kind = TrapKind::Flames;
        t.style = Fx::Fire;
        for (int k = -hx + 1; k <= hx - 1; k += 2)
        {
            TrapTile v;
            v.pos = Vec3(r.cx + k + 0.5f, fy, r.cz + 0.5f);
            v.arm = 0;
            v.delay = 0.06f * static_cast<float>(std::abs(k));
            t.tiles.push_back(v);
        }
        for (int k = -hz + 1; k <= hz - 1; k += 2)
        {
            if (k == 0 || std::abs(k) == 1) continue; // the centre vent belongs to the X arms
            TrapTile v;
            v.pos = Vec3(r.cx + 0.5f, fy, r.cz + k + 0.5f);
            v.arm = 1;
            v.delay = 0.06f * static_cast<float>(std::abs(k));
            t.tiles.push_back(v);
        }
    }
    else if (kind == "gravity")
    {
        t.kind = TrapKind::Blade;
        t.style = Fx::Moon;
        t.bladeLen = static_cast<float>(std::min(hx, hz)) - 0.4f;
    }
    else if (kind == "flood")
    {
        t.kind = TrapKind::Boulder;
        t.style = Fx::Rock;
        t.axis = (r.maxX - r.minX) >= (r.maxZ - r.minZ) ? 0 : 1;
        const float y = fy + BOULDER_R;
        if (t.axis == 0)
            t.a = Vec3(static_cast<float>(r.minX) + BOULDER_R + 0.1f, y, r.cz + 0.5f), t.b = Vec3(static_cast<float>(r.maxX + 1) - BOULDER_R - 0.1f, y, r.cz + 0.5f);
        else
            t.a = Vec3(r.cx + 0.5f, y, static_cast<float>(r.minZ) + BOULDER_R + 0.1f), t.b = Vec3(r.cx + 0.5f, y, static_cast<float>(r.maxZ + 1) - BOULDER_R - 0.1f);
        t.wait = BOULDER_WAIT;
    }
    else
    {
        // spikes / shards / vines / illusions: the 3-wide walkway cross, rising in waves from the centre
        t.kind = TrapKind::Spikes;
        t.style = kind == "shards" ? Fx::Crystal : kind == "vines" ? Fx::Thorn : kind == "illusions" ? Fx::Star : Fx::Steel;
        for (int z = r.minZ; z <= r.maxZ; ++z)
            for (int x = r.minX; x <= r.maxX; ++x)
            {
                const int dx = x - r.cx, dz = z - r.cz;
                if (std::abs(dx) > 1 && std::abs(dz) > 1) continue;
                if (x == r.minX || x == r.maxX || z == r.minZ || z == r.maxZ) continue; // a safe border at the doorways
                TrapTile v;
                v.pos = Vec3(x + 0.5f, fy, z + 0.5f);
                v.delay = 0.16f * static_cast<float>(std::abs(dx) + std::abs(dz));
                t.tiles.push_back(v);
            }
    }
}

void DungeonSystem::UpdateTrap(GameContext& ctx, Site& s, Trap& t, float dt)
{
    if (t.room < 0 || t.room >= static_cast<int>(s.rooms.size())) return;
    const Room& r = s.rooms[static_cast<size_t>(t.room)];
    t.awake = PlayerNearRoom(m_playerPos, r, 6.0f);
    if (!t.awake) return;
    const float t0 = t.t;
    t.t += dt;
    t.soundCd -= dt;
    const Vec3 p = m_playerPos;
    const float dmgK = ThemeFor(ctx.dimension).damage;

    switch (t.kind)
    {
    case TrapKind::Spikes:
    {
        // the centre tile leads every wave: rumble when it starts to telegraph, clank when it rises
        const float a = Wrap(t0, SPIKE_PERIOD), b = Wrap(t.t, SPIKE_PERIOD);
        if (a < SPIKE_WARN && b >= SPIKE_WARN) PostSound("world.trap", t.center, 0.45f, 0.55f);
        if (a < SPIKE_UP && b >= SPIKE_UP) PostSound("world.trap", t.center, 0.7f, 1.15f);
        int glints = 0;
        for (TrapTile& tile : t.tiles)
        {
            const float ph = Wrap(t.t - tile.delay, SPIKE_PERIOD);
            tile.h = SpikeHeight(ph);
            if (ph >= SPIKE_WARN && ph < SPIKE_UP && glints < 2 && Rand01() < 0.04f)
            {
                ++glints;
                float c[4];
                ParticleColor(t.style == Fx::Steel ? 0xFFF4D0 : FxColor(t.style), 1.8f, 1.0f, c);
                ctx.particles->SpawnBurst(ParticleType::Sparkle, tile.pos + Vec3(0, 0.15f, 0), 1, c, 0.3f, 0.08f, 0.4f, 0.5f, 0.3f);
                float d[4];
                ParticleColor(0x8A7E70, 1.0f, 0.7f, d);
                ctx.particles->SpawnBurst(ParticleType::Debris, tile.pos + Vec3(0, 0.05f, 0), 2, d, 0.8f, 0.05f, 0.4f, 1.2f, 0.4f);
            }
            if (tile.h > 0.6f && std::fabs(p.x - tile.pos.x) < 0.8f && std::fabs(p.z - tile.pos.z) < 0.8f && p.y < tile.pos.y + 0.9f &&
                p.y > tile.pos.y - 0.5f)
                HurtPlayer(ctx, 7.0f * dmgK, tile.pos - Vec3(0, 0.5f, 0), 5.0f);
        }
        break;
    }
    case TrapKind::Flames:
    {
        for (int arm = 0; arm < 2; ++arm)
        {
            const float a = Wrap(t0 - static_cast<float>(arm) * (FLAME_PERIOD * 0.5f), FLAME_PERIOD);
            const float b = Wrap(t.t - static_cast<float>(arm) * (FLAME_PERIOD * 0.5f), FLAME_PERIOD);
            if (a < FLAME_SPUTTER && b >= FLAME_SPUTTER) PostSound("mob.attack", t.center, 0.5f, 0.6f);
        }
        for (TrapTile& tile : t.tiles)
        {
            const float ph = FlamePhase(t, tile);
            const bool sputter = ph < FLAME_SPUTTER, burn = ph >= FLAME_SPUTTER && ph < FLAME_END;
            tile.h = burn ? Saturate((ph - FLAME_SPUTTER) / 0.15f) * Saturate((FLAME_END - ph) / 0.2f) : 0.0f;
            if (ctx.particles && (sputter || burn) && Rand01() < (burn ? 0.35f : 0.12f))
            {
                float c[4];
                ParticleColor(sputter ? 0x6A5E58 : 0xFF9A3A, sputter ? 0.8f : 1.8f, 0.9f, c);
                ctx.particles->SpawnBurst(sputter ? ParticleType::Smoke : ParticleType::Ember, tile.pos + Vec3(0, burn ? 1.2f : 0.15f, 0), 1, c,
                                          burn ? 1.6f : 0.5f, sputter ? 0.18f : 0.07f, 0.7f, 1.5f, 0.2f);
            }
            if (tile.h > 0.4f && std::fabs(p.x - tile.pos.x) < 0.75f && std::fabs(p.z - tile.pos.z) < 0.75f && p.y < tile.pos.y + 2.0f &&
                p.y > tile.pos.y - 0.5f)
                HurtPlayer(ctx, 6.0f * dmgK, tile.pos - Vec3(0, 0.5f, 0), 4.0f);
        }
        break;
    }
    case TrapKind::Darts:
    {
        for (Shooter& sh : t.shooters)
        {
            const float local = t.t - sh.delay;
            const float cycle = std::floor(local / DART_PERIOD);
            const float ph = local - cycle * DART_PERIOD;
            sh.warn = ph > DART_WARN ? (ph - DART_WARN) / (DART_PERIOD - DART_WARN) : 0.0f;
            if (local >= 0.0f && cycle != sh.lastCycle)
            {
                if (sh.lastCycle >= 0.0f)
                    if (Projectile* pr = SpawnProjectile())
                    {
                        pr->pos = sh.pos + sh.dir * 0.3f;
                        pr->vel = sh.dir * (t.style == Fx::Gust ? 9.0f : 15.0f);
                        pr->style = t.style;
                        pr->radius = t.style == Fx::Gust ? 0.45f : 0.16f;
                        pr->damage = (t.style == Fx::Gust ? 2.0f : 6.0f) * dmgK;
                        pr->knock = t.style == Fx::Gust ? 12.0f : 4.0f;
                        pr->life = 2.0f;
                        PostSound("combat.bow", sh.pos, 0.5f, t.style == Fx::Gust ? 0.6f : 1.3f);
                    }
                sh.lastCycle = cycle;
            }
        }
        break;
    }
    case TrapKind::Blade:
    {
        t.bladeAngle += 1.5f * dt;
        if (t.soundCd <= 0.0f)
        {
            PostSound("combat.bow", t.center, 0.35f, 0.5f);
            t.soundCd = PI / 1.5f;
        }
        const Vec3 c = t.center;
        for (int k = 0; k < 2; ++k)
        {
            const float a = t.bladeAngle + PI * static_cast<float>(k);
            const Vec3 dir(std::sin(a), 0.0f, std::cos(a));
            const Vec3 rel = p - c;
            const float along = rel.x * dir.x + rel.z * dir.z;
            if (along < 0.3f || along > t.bladeLen + 0.3f) continue;
            const float perp = std::fabs(rel.x * dir.z - rel.z * dir.x);
            if (perp < 0.5f && p.y < c.y + 0.75f && p.y > c.y - 0.5f) HurtPlayer(ctx, 9.0f * dmgK, c, 7.0f);
        }
        break;
    }
    case TrapKind::Boulder:
    {
        const Vec3 pos = Lerp(t.a, t.b, t.u);
        if (t.wait > 0.0f)
        {
            const float w0 = t.wait;
            t.wait -= dt;
            if (w0 > 0.8f && t.wait <= 0.8f) PostSound("world.trap", pos, 0.7f, 0.5f);
            if (t.wait < 0.8f && Rand01() < 0.3f) Dust(ctx, pos - Vec3(0, BOULDER_R - 0.1f, 0), 1, 0x9A8E7E, 0.6f);
            if (t.wait <= 0.0f) PostSound("tool.treefall", pos, 0.6f, 0.5f);
            break;
        }
        const float len = std::max(1.0f, Length(t.b - t.a));
        t.u += t.dir * BOULDER_SPEED * dt / len;
        t.roll += BOULDER_SPEED * dt / BOULDER_R * t.dir;
        if (Rand01() < 0.4f) Dust(ctx, pos - Vec3(0, BOULDER_R - 0.1f, 0), 1, 0x9A8E7E, 0.5f);
        if (t.u >= 1.0f || t.u <= 0.0f)
        {
            t.u = Saturate(t.u);
            t.dir = -t.dir;
            t.wait = BOULDER_WAIT;
            const Vec3 at = Lerp(t.a, t.b, t.u);
            Dust(ctx, at, 12, 0x9A8E7E, 1.2f);
            PostSound("mob.golem.attack", at, 0.8f, 0.6f);
            const float d = Length(at - p);
            if (d < 20.0f) ctx.game->AddShake(0.35f * (1.0f - d / 20.0f));
        }
        const float dx = p.x - pos.x, dz = p.z - pos.z;
        if (dx * dx + dz * dz < (BOULDER_R + 0.3f) * (BOULDER_R + 0.3f) && p.y < pos.y + BOULDER_R && p.y > pos.y - BOULDER_R - 0.5f)
            HurtPlayer(ctx, 12.0f * dmgK, pos - Vec3(0, 0.6f, 0), 10.0f);
        break;
    }
    }
}

void DungeonSystem::DrawTrap(const GameContext& ctx, const Trap& t, RenderList& out) const
{
    const LayerTheme& th = ThemeFor(ctx.dimension);
    const uint32_t metal = th.metal;
    switch (t.kind)
    {
    case TrapKind::Spikes:
    {
        const bool glow = FxGlows(t.style);
        const uint32_t spike = t.style == Fx::Steel ? metal : FxColor(t.style);
        const uint32_t tip = t.style == Fx::Steel ? 0xE8ECF2 : (t.style == Fx::Thorn ? 0xD8E0A0 : 0xFFFFFF);
        const uint32_t plate = t.style == Fx::Thorn ? 0x4A4030 : 0x45464E;
        for (const TrapTile& tile : t.tiles)
        {
            const Vec3 d = tile.pos - m_playerPos;
            if (d.x * d.x + d.z * d.z > 40.0f * 40.0f) continue;
            const float ph = Wrap(t.t - tile.delay, SPIKE_PERIOD);
            const bool warn = t.awake && ph >= SPIKE_WARN && ph < SPIKE_UP;
            const float jx = warn ? 0.02f * std::sin(m_time * 55.0f + tile.pos.x * 3.0f) : 0.0f;
            const Mat34 m = Mat34::Translate(tile.pos + Vec3(jx, 0, 0));
            PushBox(out.boxes, m, Vec3(0, 0.015f, 0), Vec3(0.9f, 0.03f, 0.9f), Col(plate));
            for (int k = 0; k < 4; ++k) // the holes
                PushBox(out.boxes, m, Vec3(k & 1 ? 0.2f : -0.2f, 0.02f, k & 2 ? 0.2f : -0.2f), Vec3(0.16f, 0.03f, 0.16f), Col(0x16161A));
            if (tile.h <= 0.0f) continue;
            const float h = 0.85f * tile.h;
            for (int k = 0; k < 4; ++k)
            {
                const Vec3 c(k & 1 ? 0.2f : -0.2f, 0.0f, k & 2 ? 0.2f : -0.2f);
                if (glow) PushGlow(out.boxes, m, c + Vec3(0, h * 0.5f, 0), Vec3(0.12f, h, 0.12f), spike, 0.75f);
                else PushBox(out.boxes, m, c + Vec3(0, h * 0.5f, 0), Vec3(0.12f, h, 0.12f), Col(spike));
                PushBox(out.boxes, m, c + Vec3(0, h + 0.04f, 0), Vec3(0.06f, 0.1f, 0.06f), Col(tip));
            }
            if (warn) // the glint
            {
                const float g = 0.5f + 0.5f * std::sin(m_time * 14.0f + tile.pos.z * 2.0f);
                PushGlow(out.boxes, m, Vec3(0, 0.12f, 0), Vec3(0.5f, 0.02f, 0.5f), glow ? spike : 0xFFF0C0, 0.6f * g, 0.5f).pixelDensity = 0.0f;
            }
        }
        break;
    }
    case TrapKind::Flames:
    {
        float bright = 0.0f;
        for (const TrapTile& tile : t.tiles)
        {
            const Mat34 m = Mat34::Translate(tile.pos);
            PushBox(out.boxes, m, Vec3(0, 0.03f, 0), Vec3(0.8f, 0.06f, 0.8f), Col(0x3A3434));
            for (int k = -1; k <= 1; ++k) PushBox(out.boxes, m, Vec3(0.22f * static_cast<float>(k), 0.07f, 0), Vec3(0.08f, 0.03f, 0.7f), Col(metal));
            const float ph = t.awake ? FlamePhase(t, tile) : 10.0f;
            if (ph < FLAME_SPUTTER)
            {
                // sputtering: a glowing grate and a lick of flame
                const float f = 0.5f + 0.5f * std::sin(m_time * 25.0f + tile.pos.x);
                PushGlow(out.boxes, m, Vec3(0, 0.05f, 0), Vec3(0.6f, 0.03f, 0.6f), 0xFF5A1A, 0.6f * f * (ph / FLAME_SPUTTER), 0.9f);
                if (f > 0.6f) PushGlow(out.boxes, m, Vec3(0, 0.2f, 0), Vec3(0.18f, 0.3f, 0.18f), 0xFFB04A, 0.9f, 0.8f);
            }
            if (tile.h > 0.0f)
            {
                const float h = tile.h;
                const float w1 = std::sin(m_time * 17.0f + tile.pos.x * 1.7f), w2 = std::sin(m_time * 13.0f + tile.pos.z * 2.3f);
                PushGlow(out.boxes, m * Mat34::RotateY(m_time * 2.0f), Vec3(0, 0.55f * h, 0), Vec3(0.7f, 1.1f * h, 0.7f), 0xFF5A1A, 0.85f, 0.6f).pixelDensity = 0.0f;
                PushGlow(out.boxes, m * Mat34::RotateY(-m_time * 3.0f), Vec3(0.05f * w1, 1.1f * h, 0.05f * w2), Vec3(0.5f, 1.2f * h, 0.5f), 0xFF9A3A, 0.95f, 0.85f);
                PushGlow(out.boxes, m, Vec3(0.08f * w2, 1.8f * h, 0.08f * w1), Vec3(0.28f, 0.8f * h, 0.28f), 0xFFE08A, 1.0f, 0.9f);
                bright = std::max(bright, h);
            }
        }
        if (bright > 0.0f) PushLight(out, t.center + Vec3(0, 1.5f, 0), 10.0f, LightRgb(0xFF8A3A, 2.4f * bright), 0.4f);
        break;
    }
    case TrapKind::Darts:
    {
        const uint32_t stone = t.style == Fx::Gust ? 0x9AA6B0 : 0x6E665C;
        for (const Shooter& sh : t.shooters)
        {
            const Mat34 m = Mat34::Translate(sh.pos) * Mat34::RotateY(std::atan2(sh.dir.x, sh.dir.z));
            // a carved face on the wall: brow, two eyes, an open mouth
            PushBox(out.boxes, m, Vec3(0, 0.05f, -0.02f), Vec3(0.8f, 0.8f, 0.1f), Col(stone));
            PushBox(out.boxes, m, Vec3(0, 0.33f, 0.03f), Vec3(0.7f, 0.1f, 0.06f), Col(t.style == Fx::Gust ? 0x76828C : 0x4E4840));
            PushBox(out.boxes, m, Vec3(0, -0.12f, 0.03f), Vec3(0.3f, 0.22f, 0.06f), Col(0x141210));
            const float w = sh.warn * sh.warn;
            const uint32_t eye = t.style == Fx::Gust ? 0x9FE8FF : 0xFF4A3A;
            for (int k = -1; k <= 1; k += 2)
                PushGlow(out.boxes, m, Vec3(0.18f * static_cast<float>(k), 0.18f, 0.05f), Vec3(0.12f, 0.1f, 0.04f), eye, 0.15f + 0.85f * w);
            if (w > 0.3f) PushLight(out, sh.pos + sh.dir * 0.6f, 3.5f, LightRgb(eye, 1.5f * w));
        }
        break;
    }
    case TrapKind::Blade:
    {
        const uint32_t glow = FxColor(t.style);
        const Vec3 hub = t.center + Vec3(0, 0.35f, 0);
        PushBox(out.boxes, Mat34::Translate(t.center), Vec3(0, 0.2f, 0), Vec3(0.7f, 0.4f, 0.7f), Col(0x4A4A56));
        PushGlow(out.boxes, Mat34::Translate(hub) * Mat34::RotateY(-m_time * 2.0f), Vec3(0, 0.12f, 0), Vec3(0.34f, 0.2f, 0.34f), glow, 0.9f);
        for (int k = 0; k < 2; ++k)
        {
            const Mat34 m = Mat34::Translate(hub) * Mat34::RotateY(t.bladeAngle + PI * static_cast<float>(k));
            PushBox(out.boxes, m, Vec3(0, 0, t.bladeLen * 0.5f), Vec3(0.12f, 0.12f, t.bladeLen), Col(metal));
            // a crescent edge (leading side) that glows faintly
            PushBox(out.boxes, m, Vec3(0.2f, 0, t.bladeLen * 0.62f), Vec3(0.34f, 0.05f, t.bladeLen * 0.72f), Col(0xD8DCE8));
            PushGlow(out.boxes, m, Vec3(0.39f, 0, t.bladeLen * 0.62f), Vec3(0.05f, 0.06f, t.bladeLen * 0.7f), glow, 0.7f);
        }
        // reach marker on the floor
        const int seg = 20;
        for (int i = 0; i < seg; ++i)
        {
            const float a = static_cast<float>(i) * (2.0f * PI / static_cast<float>(seg));
            PushGlow(out.boxes, Mat34::Translate(t.center) * Mat34::RotateY(a), Vec3(0, 0.02f, t.bladeLen), Vec3(0.5f, 0.02f, 0.08f), glow, 0.35f, 0.5f);
        }
        PushLight(out, hub + Vec3(0, 0.5f, 0), 6.0f, LightRgb(glow, 1.2f));
        break;
    }
    case TrapKind::Boulder:
    {
        Vec3 pos = Lerp(t.a, t.b, t.u);
        const float rock = t.wait > 0.0f && t.wait < 0.8f ? 0.08f * std::sin(m_time * 30.0f) * (1.0f - t.wait / 0.8f) : 0.0f;
        const float ang = t.roll + rock * 3.0f;
        const Mat34 spin = t.axis == 0 ? Mat34::RotateZ(-ang) : Mat34::RotateX(ang);
        const Mat34 m = Mat34::Translate(pos) * spin;
        const float d = BOULDER_R * 2.0f;
        PushBox(out.boxes, m, Vec3(), Vec3(d, d * 0.72f, d * 0.72f), Col(0x7E7468));
        PushBox(out.boxes, m, Vec3(), Vec3(d * 0.72f, d, d * 0.72f), Col(0x8A8073));
        PushBox(out.boxes, m, Vec3(), Vec3(d * 0.72f, d * 0.72f, d), Col(0x746A5E));
        PushBox(out.boxes, m, Vec3(0.2f, d * 0.48f, 0.1f), Vec3(0.7f, 0.1f, 0.6f), Col(0x5E8A3E)); // moss
        PushBox(out.boxes, m, Vec3(-d * 0.48f, -0.2f, 0.3f), Vec3(0.1f, 0.6f, 0.5f), Col(0x5E8A3E));
        // grooves worn into the floor along the run
        const Vec3 mid = (t.a + t.b) * 0.5f;
        const float len = Length(t.b - t.a) + d;
        const Mat34 g = Mat34::Translate(Vec3(mid.x, mid.y - BOULDER_R, mid.z)) * Mat34::RotateY(t.axis == 0 ? PI * 0.5f : 0.0f);
        for (int k = -1; k <= 1; k += 2) PushBox(out.boxes, g, Vec3(0.6f * static_cast<float>(k), 0.01f, 0), Vec3(0.14f, 0.02f, len), Col(0x2A2622));
        break;
    }
    }
}
