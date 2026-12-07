#include "game/world/RiftSystem.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "audio/SoundCue.h"
#include "game/Game.h"
#include "game/Particles.h"
#include "game/Player.h"
#include "game/Rig.h"
#include "ui/UiDraw.h"
#include "world/Block.h"
#include "world/World.h"

REGISTER_GAME_SYSTEM(RiftSystem, SYS_ORDER_DUNGEON + 20);

namespace
{
constexpr float SCAN_RADIUS = 160.0f;   // structures within this square around the player are tracked
constexpr float SCAN_INTERVAL = 2.0f;   // seconds between rescans (FindStructures is cached per cell)
constexpr float SCAN_MOVE = 32.0f;      // ... or as soon as the player moved this far
constexpr float DRAW_DIST = 112.0f;     // portals further away are not drawn
constexpr float FX_DIST = 48.0f;        // particles only near the player
constexpr float LIGHT_DIST = 72.0f;     // landmark anchor lights
constexpr float BEAM_RADIUS = 1.25f;
constexpr float BEAM_HEIGHT = 12.0f;
constexpr float BANNER_TIME = 5.0f;
constexpr float BANNER_MAX_WAIT = 6.0f; // longest the banner waits for the world to load
constexpr int BANNER_PENDING_OK = 24;   // chunk jobs still pending that count as "loaded enough"
constexpr float DREAM_VOID_Y = 22.0f;   // below every Dream island: wake up on one
constexpr float SKY_FALL_Y = 112.0f;    // below the sky islands, inside the cloud sea: drop to the Surface
constexpr float LAVA_DAMAGE = 3.0f;
constexpr float LAVA_INTERVAL = 0.6f;

// The glow of a passage, by where it leads (linear RGB).
Vec3 LayerColor(Dimension d)
{
    switch (d)
    {
    case Dimension::Surface: return Vec3(1.0f, 0.86f, 0.55f);    // sunlight
    case Dimension::Crystal: return Vec3(0.35f, 0.85f, 1.0f);
    case Dimension::LostJungle: return Vec3(0.35f, 1.0f, 0.55f);
    case Dimension::Magma: return Vec3(1.0f, 0.45f, 0.15f);
    case Dimension::Dream: return Vec3(0.72f, 0.5f, 1.0f);
    case Dimension::Sky: return Vec3(0.7f, 0.9f, 1.0f);
    default: return Vec3(1.0f, 1.0f, 1.0f);
    }
}

const char* LayerSubtitle(Dimension d)
{
    switch (d)
    {
    case Dimension::Surface: return "Home, under the open sky";
    case Dimension::Crystal: return "Layer I  -  where the stone remembers starlight";
    case Dimension::LostJungle: return "Layer II  -  an old city sleeps beneath the roots";
    case Dimension::Magma: return "Layer III  -  the world's warm heart. Mind the lava!";
    case Dimension::Dream: return "The bottom of the world... or the top of the sky?";
    case Dimension::Sky: return "Islands adrift above a sea of clouds";
    default: return "";
    }
}

// sRGB RGBA8 from a linear-ish colour (boxes take sRGB; good enough for saturated glows).
uint32_t BoxColor(const Vec3& c, float a)
{
    return PackColor(c.x, c.y, c.z, a);
}

// UI colour 0xAABBGGRR from 0xRRGGBB and an alpha.
uint32_t UiColor(uint32_t rgb, float a)
{
    const uint32_t r = (rgb >> 16) & 255u, g = (rgb >> 8) & 255u, b = rgb & 255u;
    return RGBA8(r, g, b, static_cast<uint32_t>(Saturate(a) * 255.0f + 0.5f));
}
} // namespace

float RiftSystem::Rand01()
{
    m_rng ^= m_rng << 13, m_rng ^= m_rng >> 17, m_rng ^= m_rng << 5;
    return static_cast<float>(m_rng & 0xFFFFFFu) / 16777216.0f;
}

void RiftSystem::OnDimensionChanged(GameContext& ctx)
{
    (void)ctx;
    // The World was replaced: everything cached belongs to the old one.
    m_portals.clear();
    m_lights.clear();
    m_scanned = false;
    m_ascend = 0.0f;
    m_armed = false;
    m_rescueCooldown = 1.0f;
}

void RiftSystem::Rescan(const GameContext& ctx)
{
    const Vec3 p = ctx.player->Position();
    m_scanCenter = p;
    m_scanTimer = SCAN_INTERVAL;
    m_scanned = true;
    m_found.clear();
    ctx.world->FindStructures(FloorToInt(p.x - SCAN_RADIUS), FloorToInt(p.z - SCAN_RADIUS), FloorToInt(p.x + SCAN_RADIUS),
                              FloorToInt(p.z + SCAN_RADIUS), m_found);
    m_portals.clear();
    m_lights.clear();
    const bool layerLights = ctx.dimension != Dimension::Surface; // Surface landmarks light themselves
    for (const StructureInfo& s : m_found)
        for (const StructureAnchor& a : s.anchors)
        {
            const Vec3 pos(a.x + 0.5f, static_cast<float>(a.y), a.z + 0.5f);
            const bool rift = a.name == "rift", ascend = a.name == "ascend";
            if (rift || ascend)
            {
                Portal portal;
                portal.pos = pos;
                portal.ascend = ascend;
                portal.target = ascend ? DimensionAbove(ctx.dimension) : DimensionBelow(ctx.dimension);
                portal.phase = static_cast<float>((s.id ^ (ascend ? 0x5A5Au : 0u)) % 1000u) * 0.0123f;
                if (portal.target != ctx.dimension) m_portals.push_back(portal);
            }
            else if (layerLights && a.name.compare(0, 6, "light:") == 0)
                m_lights.push_back({pos + Vec3(0.0f, 0.5f, 0.0f), static_cast<uint32_t>(a.param) & 0xFFFFFFu});
        }
}

void RiftSystem::Update(GameContext& ctx, float dt)
{
    if (!ctx.player || !ctx.world) return;
    const Vec3 p = ctx.player->Position();

    // Arrival banner (also on a game started or loaded in another layer; not for a plain new game at home).
    const int dim = static_cast<int>(ctx.dimension);
    if (dim != m_bannerDim)
    {
        if (m_bannerDim >= 0 || ctx.dimension != Dimension::Surface) m_bannerAge = 0.0f, m_bannerWait = 0.0f;
        m_bannerDim = dim;
        m_scanned = false;
    }
    // hold the banner back while the new layer streams in, so it plays over the revealed world
    if (m_bannerWait < BANNER_MAX_WAIT && ctx.world->PendingWork() > BANNER_PENDING_OK) m_bannerWait += dt;
    else m_bannerAge += dt;

    m_scanTimer -= dt;
    const float mdx = p.x - m_scanCenter.x, mdz = p.z - m_scanCenter.z;
    if (!m_scanned || m_scanTimer <= 0.0f || mdx * mdx + mdz * mdz > SCAN_MOVE * SCAN_MOVE) Rescan(ctx);

    // ---- ascend beams ----
    const Portal* beam = nullptr;
    for (const Portal& portal : m_portals)
    {
        if (!portal.ascend) continue;
        const float dx = p.x - portal.pos.x, dz = p.z - portal.pos.z, dy = p.y - portal.pos.y;
        if (dx * dx + dz * dz < BEAM_RADIUS * BEAM_RADIUS && dy > -0.75f && dy < BEAM_HEIGHT)
        {
            beam = &portal;
            break;
        }
    }
    if (!beam) m_armed = true; // arriving inside a beam must not bounce the player straight back
    if (beam && m_armed)
    {
        if (m_ascend == 0.0f) PostSound("world.rift.ascend", beam->pos);
        m_ascend += dt;
        // the beam lifts you gently while it charges
        if (ctx.player->Velocity().y < 1.5f) ctx.player->ApplyImpulse(Vec3(0.0f, 14.0f * dt, 0.0f));
        if (m_ascend >= ASCEND_TIME)
        {
            const Dimension target = beam->target;
            m_ascend = 0.0f;
            m_armed = false;
            ctx.game->TravelTo(target, false);
            return; // the world was replaced: nothing below may touch the old one
        }
    }
    else
        m_ascend = std::max(0.0f, m_ascend - dt * 2.0f);

    UpdateHazards(ctx, dt);

    m_fxTimer += dt;
    if (m_fxTimer >= 0.05f)
    {
        m_fxTimer = std::fmod(m_fxTimer, 0.05f);
        SpawnPortalFx(ctx);
    }
}

void RiftSystem::UpdateHazards(GameContext& ctx, float dt)
{
    Player& player = *ctx.player;
    const Vec3 p = player.Position();
    m_rescueCooldown = std::max(0.0f, m_rescueCooldown - dt);

    // The Dream void has no bottom you would want to find: wake up on the nearest island instead.
    if (ctx.dimension == Dimension::Dream && p.y < DREAM_VOID_Y && m_rescueCooldown <= 0.0f)
    {
        const Vec3 safe = ctx.world->Generator().FindArrival(FloorToInt(p.x), FloorToInt(p.z), true);
        ctx.game->Teleport(safe, player.Yaw());
        const float c[4] = {0.8f, 0.6f, 1.0f, 1.0f};
        ctx.particles->SpawnBurst(ParticleType::Glow, safe + Vec3(0.0f, 1.0f, 0.0f), 24, c, 2.5f, 0.12f, 1.4f, 1.0f, 0.8f);
        PostSound("world.rift", safe);
        ctx.Toast("...you wake on solid dreams.", 0xFFFFC8E0u);
        m_rescueCooldown = 2.0f;
        return;
    }
    // Off the edge of a sky island: through the clouds, back down to the Surface.
    if (ctx.dimension == Dimension::Sky && p.y < SKY_FALL_Y && !player.IsFlying())
    {
        ctx.game->TravelTo(Dimension::Surface, true);
        return;
    }

    // Lava is a solid, glowing crust here: standing on it burns and bounces you off (cozy, never deadly fast).
    m_lavaTimer = std::max(0.0f, m_lavaTimer - dt);
    const int bx = FloorToInt(p.x), bz = FloorToInt(p.z);
    const bool onLava = ctx.world->GetBlock(bx, FloorToInt(p.y - 0.08f), bz) == BlockId::Lava ||
                        ctx.world->GetBlock(bx, FloorToInt(p.y + 0.1f), bz) == BlockId::Lava;
    if (onLava && m_lavaTimer <= 0.0f)
    {
        m_lavaTimer = LAVA_INTERVAL;
        ctx.game->HurtPlayer(LAVA_DAMAGE, p - Vec3(0.0f, 1.0f, 0.0f), 2.0f);
        if (player.Velocity().y < 4.0f) player.ApplyImpulse(Vec3(0.0f, 7.5f - std::max(0.0f, player.Velocity().y), 0.0f));
        const float ember[4] = {1.0f, 0.55f, 0.15f, 1.0f};
        ctx.particles->SpawnBurst(ParticleType::Ember, p + Vec3(0.0f, 0.2f, 0.0f), 14, ember, 2.5f, 0.07f, 1.0f, 2.0f, 0.4f);
        const float smoke[4] = {0.25f, 0.22f, 0.2f, 0.7f};
        ctx.particles->SpawnBurst(ParticleType::Smoke, p + Vec3(0.0f, 0.3f, 0.0f), 4, smoke, 0.8f, 0.35f, 1.5f, 1.2f, 0.3f);
        PostSound("world.lava.sizzle", p);
    }
}

void RiftSystem::SpawnPortalFx(GameContext& ctx)
{
    const Vec3 p = ctx.player->Position();
    for (const Portal& portal : m_portals)
    {
        const Vec3 d = portal.pos - p;
        if (Dot(d, d) > FX_DIST * FX_DIST) continue;
        const Vec3 c = LayerColor(portal.target);
        const float col[4] = {c.x * 1.5f, c.y * 1.5f, c.z * 1.5f, 1.0f};
        const float a = Rand01() * 6.2831853f;
        if (portal.ascend)
        {
            const float r = Rand01() * BEAM_RADIUS;
            const Vec3 at = portal.pos + Vec3(std::cos(a) * r, 0.2f + Rand01() * 2.0f, std::sin(a) * r);
            ctx.particles->SpawnBurst(ParticleType::Sparkle, at, 1, col, 0.3f, 0.08f, 2.2f, 2.6f, 0.1f);
            if (m_ascend > 0.0f) // charging: a rush of light around the player
                ctx.particles->SpawnBurst(ParticleType::Glow, p + Vec3(std::cos(a) * 0.8f, 0.3f, std::sin(a) * 0.8f), 2, col,
                                          0.4f, 0.1f, 1.0f, 4.0f, 0.2f);
        }
        else
        {
            // motes drifting around the rim and sinking into the hole
            const float r = 2.6f + Rand01() * 2.2f;
            const Vec3 at = portal.pos + Vec3(std::cos(a) * r, 0.3f + Rand01() * 1.5f, std::sin(a) * r);
            ctx.particles->SpawnBurst(ParticleType::Glow, at, 1, col, 0.4f, 0.09f, 2.0f, -0.9f, 0.2f);
            if (Rand01() < 0.3f)
                ctx.particles->SpawnBurst(ParticleType::Sparkle, portal.pos + Vec3(0.0f, -2.0f, 0.0f), 1, col, 1.5f, 0.07f, 1.2f, 0.0f, 1.2f);
        }
    }
}

void RiftSystem::CollectRender(const GameContext& ctx, RenderList& out)
{
    if (!ctx.player) return;
    const Vec3 p = ctx.player->Position();
    const float t = ctx.time;
    constexpr uint8_t GLOW = BOX_EMISSIVE | BOX_NO_SHADOW;
    for (const Portal& portal : m_portals)
    {
        const Vec3 d = portal.pos - p;
        if (Dot(d, d) > DRAW_DIST * DRAW_DIST) continue;
        const Vec3 c = LayerColor(portal.target);
        const float tt = t + portal.phase;
        const float pulse = 0.85f + 0.15f * std::sin(tt * 2.1f);
        if (portal.ascend)
        {
            // a soft outer shell, a bright core, and slowly rising rings of light
            const Mat34 base = Mat34::Translate(portal.pos) * Mat34::RotateY(tt * 0.6f);
            RenderBox& shell = PushBox(out.boxes, base, Vec3(0.0f, BEAM_HEIGHT * 0.5f, 0.0f), Vec3(2.0f, BEAM_HEIGHT, 2.0f),
                                       BoxColor(c, 0.16f), GLOW);
            shell.emissive = 120;
            shell.pixelDensity = 0.0f;
            RenderBox& core = PushBox(out.boxes, base, Vec3(0.0f, BEAM_HEIGHT * 0.5f, 0.0f), Vec3(0.7f, BEAM_HEIGHT, 0.7f),
                                      BoxColor(c * 1.1f, 0.4f * pulse), GLOW);
            core.emissive = 255;
            core.pixelDensity = 0.0f;
            for (int k = 0; k < 3; ++k)
            {
                const float h = std::fmod(tt * 1.6f + k * (BEAM_HEIGHT / 3.0f), BEAM_HEIGHT);
                const float fade = std::sin(h / BEAM_HEIGHT * 3.14159265f);
                const Mat34 ring = Mat34::Translate(portal.pos + Vec3(0.0f, h, 0.0f)) * Mat34::RotateY(-tt * 1.3f + k);
                RenderBox& b = PushBox(out.boxes, ring, Vec3(), Vec3(2.6f, 0.08f, 2.6f), BoxColor(c, 0.35f * fade), GLOW);
                b.emissive = static_cast<uint8_t>(200.0f * fade);
                b.pixelDensity = 0.0f;
            }
            if (out.lights.size() < static_cast<size_t>(MAX_POINT_LIGHTS))
            {
                PointLight l;
                l.pos[0] = portal.pos.x, l.pos[1] = portal.pos.y + 1.5f, l.pos[2] = portal.pos.z;
                l.radius = 11.0f;
                l.color[0] = c.x * 2.6f * pulse, l.color[1] = c.y * 2.6f * pulse, l.color[2] = c.z * 2.6f * pulse;
                out.lights.push_back(l);
            }
        }
        else
        {
            // shards orbiting the rim, tumbling slowly
            for (int k = 0; k < 10; ++k)
            {
                const float a = tt * 0.35f + k * 0.6283185f;
                const float r = 3.4f + 0.3f * std::sin(tt * 0.9f + k * 1.7f);
                const Vec3 at = portal.pos + Vec3(std::cos(a) * r, 0.8f + 0.45f * std::sin(tt * 1.3f + k * 2.3f), std::sin(a) * r);
                const Mat34 m = Mat34::Translate(at) * Mat34::RotateY(-a + tt * 0.7f) * Mat34::RotateX(0.5f + 0.3f * std::sin(tt + k));
                const float s = 0.18f + 0.06f * static_cast<float>(k % 3);
                RenderBox& b = PushBox(out.boxes, m, Vec3(), Vec3(s, s * 2.6f, s), BoxColor(c, 1.0f), GLOW);
                b.emissive = static_cast<uint8_t>(170.0f * pulse);
            }
            // the swirling surface of the passage, a few blocks down the shaft
            for (int k = 0; k < 2; ++k)
            {
                const float spin = (k == 0 ? 0.4f : -0.27f) * tt;
                const Mat34 m = Mat34::Translate(portal.pos + Vec3(0.0f, -2.6f - 1.4f * k, 0.0f)) * Mat34::RotateY(spin);
                RenderBox& b = PushBox(out.boxes, m, Vec3(), Vec3(4.4f - k, 0.06f, 4.4f - k), BoxColor(c * 0.9f, 0.32f), GLOW);
                b.emissive = static_cast<uint8_t>(230.0f * pulse);
                b.pixelDensity = 2.0f;
            }
            if (out.lights.size() + 1 < static_cast<size_t>(MAX_POINT_LIGHTS))
            {
                PointLight l;
                l.pos[0] = portal.pos.x, l.pos[1] = portal.pos.y + 1.0f, l.pos[2] = portal.pos.z;
                l.radius = 15.0f;
                l.color[0] = c.x * 3.0f * pulse, l.color[1] = c.y * 3.0f * pulse, l.color[2] = c.z * 3.0f * pulse;
                l.flicker = 0.1f;
                out.lights.push_back(l);
                l.pos[1] = portal.pos.y - 6.0f; // light the way down
                l.radius = 10.0f;
                l.flicker = 0.0f;
                out.lights.push_back(l);
            }
        }
    }

    // landmark lights of the layers (glowing crystals, braziers, lanterns)
    for (const AnchorLight& al : m_lights)
    {
        if (out.lights.size() >= static_cast<size_t>(MAX_POINT_LIGHTS)) break;
        const Vec3 d = al.pos - p;
        if (Dot(d, d) > LIGHT_DIST * LIGHT_DIST) continue;
        PointLight l;
        l.pos[0] = al.pos.x, l.pos[1] = al.pos.y, l.pos[2] = al.pos.z;
        l.radius = 12.0f;
        const float k = 2.2f / 255.0f;
        l.color[0] = ((al.rgb >> 16) & 255u) * k, l.color[1] = ((al.rgb >> 8) & 255u) * k, l.color[2] = (al.rgb & 255u) * k;
        l.flicker = ctx.dimension == Dimension::Magma ? 0.25f : 0.0f;
        out.lights.push_back(l);
    }
}

void RiftSystem::DrawHud(const GameContext& ctx, UiDrawList& ui)
{
    const float W = static_cast<float>(ctx.screenW), H = static_cast<float>(ctx.screenH);

    // ascend: the screen fills with light, a charge bar under the crosshair
    if (m_ascend > 0.0f)
    {
        const float k = Saturate(m_ascend / ASCEND_TIME);
        const Vec3 c = LayerColor(DimensionAbove(ctx.dimension));
        const uint32_t rgb = (static_cast<uint32_t>(c.x * 255.0f) << 16) | (static_cast<uint32_t>(c.y * 255.0f) << 8) |
                             static_cast<uint32_t>(c.z * 255.0f);
        ui.Rect(0.0f, 0.0f, W, H, UiColor(rgb, k * k * 0.75f));
        const float bw = 220.0f, bh = 10.0f, bx = (W - bw) * 0.5f, by = H * 0.5f + 48.0f;
        ui.Rect(bx - 2.0f, by - 2.0f, bw + 4.0f, bh + 4.0f, UiColor(0x101020, 0.55f), 6.0f);
        ui.Rect(bx, by, bw * k, bh, UiColor(rgb, 0.95f), 5.0f, 0, 0.0f, UiColor(0xFFFFFF, 0.95f));
        ui.Text(W * 0.5f, by + 18.0f, "Ascending...", 2.0f, UiColor(0xFFFFFF, 0.95f), 1);
    }

    // the arrival banner: fade in, hold, fade out
    if (m_bannerAge < BANNER_TIME && m_bannerDim >= 0)
    {
        const float a = Saturate(m_bannerAge / 0.6f) * Saturate((BANNER_TIME - m_bannerAge) / 1.2f);
        const Dimension d = static_cast<Dimension>(m_bannerDim);
        const Vec3 c = LayerColor(d);
        const uint32_t tint = (static_cast<uint32_t>(Lerp(c.x, 1.0f, 0.55f) * 255.0f) << 16) |
                              (static_cast<uint32_t>(Lerp(c.y, 1.0f, 0.55f) * 255.0f) << 8) |
                              static_cast<uint32_t>(Lerp(c.z, 1.0f, 0.55f) * 255.0f);
        const float y = H * 0.2f;
        const char* title = DimensionName(d);
        const float scale = W >= 1200.0f ? 5.0f : 4.0f;
        const float tw = UiDrawList::TextWidth(title, scale);
        const float slide = (1.0f - Saturate(m_bannerAge / 0.6f)) * 12.0f;
        ui.Rect(W * 0.5f - tw * 0.5f - 48.0f, y - 18.0f, tw + 96.0f, 8.0f * scale + 66.0f, UiColor(0x0A0A18, 0.35f * a), 14.0f);
        ui.Text(W * 0.5f, y - slide, title, scale, UiColor(tint, a), 1, UiColor(0x000000, 0.6f * a));
        const float lineW = tw * 0.5f + 24.0f;
        ui.Rect(W * 0.5f - lineW, y + 8.0f * scale + 10.0f, lineW * 2.0f, 2.0f, UiColor(tint, 0.7f * a), 1.0f);
        ui.Text(W * 0.5f, y + 8.0f * scale + 22.0f, LayerSubtitle(d), 2.0f, UiColor(0xF0F0FF, 0.9f * a), 1,
                UiColor(0x000000, 0.5f * a));
    }
}
