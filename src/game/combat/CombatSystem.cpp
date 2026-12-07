// CombatSystem: player sword / bow / dodge, mob spawning, projectiles, combat FX, gear and the debug demos.
#include "game/combat/CombatSystem.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

#include "audio/SoundCue.h"
#include "game/EntityPhysics.h"
#include "game/Game.h"
#include "game/GameState.h"
#include "game/Particles.h"
#include "game/Player.h"
#include "game/Rig.h"
#include "game/SaveFile.h"
#include "game/combat/GearScreen.h"
#include "game/cozy/ItemIcons.h"
#include "game/cozy/ToolsSystem.h"
#include "ui/Widgets.h"

REGISTER_GAME_SYSTEM(CombatSystem, SYS_ORDER_COMBAT);

using namespace Combat;

namespace
{
constexpr int VK_CTRL = 0x11;
constexpr float SWORD_REACH = 3.3f;

float HLen(const Vec3& v) { return std::sqrt(v.x * v.x + v.z * v.z); }

// Smooth ease-out of t in 0..1.
float Ease01(float t)
{
    t = std::clamp(t, 0.0f, 1.0f);
    return 1.0f - (1.0f - t) * (1.0f - t);
}

// sRGB 0xRRGGBB -> linear float colour (scaled).
void LinearColor(uint32_t rgb, float out[4], float scale = 1.0f, float alpha = 1.0f)
{
    const float r = static_cast<float>((rgb >> 16) & 255) / 255.0f, g = static_cast<float>((rgb >> 8) & 255) / 255.0f,
                b = static_cast<float>(rgb & 255) / 255.0f;
    out[0] = std::pow(r, 2.2f) * scale, out[1] = std::pow(g, 2.2f) * scale, out[2] = std::pow(b, 2.2f) * scale;
    out[3] = alpha;
}
// 0xRRGGBB -> RGBA8 box colour.
uint32_t BoxColor(uint32_t rgb, uint32_t a = 255) { return RGBA8((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255, a); }

// A RenderBox from a centre and three full-length edge vectors.
RenderBox AxisBox(const Vec3& c, const Vec3& e0, const Vec3& e1, const Vec3& e2, uint32_t color, uint8_t flags, uint8_t emissive = 0)
{
    RenderBox b;
    b.m[0][0] = e0.x, b.m[1][0] = e0.y, b.m[2][0] = e0.z;
    b.m[0][1] = e1.x, b.m[1][1] = e1.y, b.m[2][1] = e1.z;
    b.m[0][2] = e2.x, b.m[1][2] = e2.y, b.m[2][2] = e2.z;
    b.m[0][3] = c.x, b.m[1][3] = c.y, b.m[2][3] = c.z;
    b.color = color;
    b.flags = flags;
    b.emissive = emissive;
    b.pixelDensity = 0.0f;
    return b;
}
// Box spanning a -> b with a square cross-section of width w.
RenderBox SpanBox(const Vec3& a, const Vec3& b, float w, uint32_t color, uint8_t flags, uint8_t emissive = 0)
{
    const Vec3 d = b - a;
    const float len = std::max(1e-4f, Length(d));
    const Vec3 f = d / len;
    const Vec3 up = std::fabs(f.y) > 0.9f ? Vec3(1, 0, 0) : Vec3(0, 1, 0);
    const Vec3 r = Normalize(Cross(up, f));
    const Vec3 u = Cross(f, r);
    return AxisBox((a + b) * 0.5f, r * w, u * w, d, color, flags, emissive);
}

// Tells ToolsSystem to animate the first-person arm, once it exposes `PlaySwing(SwingKind, float)` (see the
// report); until then this compiles to nothing and the swing arc alone shows the strike.
template <class T> void PlayToolSwing(T* tools, float duration)
{
    if constexpr (requires(T& t) { t.PlaySwing(Cozy::SwingKind::Chop, 0.3f); })
    {
        if (tools) tools->PlaySwing(Cozy::SwingKind::Chop, duration);
    }
    else
    {
        (void)tools;
        (void)duration;
    }
}

struct SpawnRule
{
    const char* key;
    float weight;
    int gmin, gmax;
};
const SpawnRule kSurfaceNight[] = {{"slime", 3.0f, 1, 3}, {"wisp", 1.3f, 1, 1}, {"night_spider", 1.3f, 1, 2}};
const SpawnRule kCaves[] = {{"cave_bat", 2.0f, 1, 3}, {"rock_crab", 1.5f, 1, 1}, {"mushroom_walker", 1.5f, 1, 2}};
const SpawnRule kCrystal[] = {{"crystal_golem", 1.0f, 1, 1}, {"prism_wisp", 1.6f, 1, 2}, {"cave_bat", 0.6f, 1, 2}};
const SpawnRule kJungle[] = {{"vine_snapper", 2.0f, 1, 2}, {"ancient_guardian", 0.8f, 1, 1}, {"mushroom_walker", 0.6f, 1, 1}};
const SpawnRule kMagma[] = {{"magma_slime", 2.0f, 1, 2}, {"ember_imp", 1.6f, 1, 2}};
const SpawnRule kDream[] = {{"shade", 1.5f, 1, 1}, {"star_jelly", 1.6f, 1, 2}};
const SpawnRule kSky[] = {{"storm_hawk", 1.2f, 1, 1}, {"cloud_puff", 2.0f, 1, 2}};

template <size_t N> std::pair<const SpawnRule*, int> Rules(const SpawnRule (&r)[N]) { return {r, static_cast<int>(N)}; }

std::pair<const SpawnRule*, int> RosterFor(Dimension d, bool underground)
{
    switch (d)
    {
    case Dimension::Surface: return underground ? Rules(kCaves) : Rules(kSurfaceNight);
    case Dimension::Crystal: return Rules(kCrystal);
    case Dimension::LostJungle: return Rules(kJungle);
    case Dimension::Magma: return Rules(kMagma);
    case Dimension::Dream: return Rules(kDream);
    case Dimension::Sky: return Rules(kSky);
    default: return Rules(kSurfaceNight);
    }
}

bool IsForest(Region r)
{
    return r == Region::Forest || r == Region::BirchForest || r == Region::AutumnForest || r == Region::Taiga ||
           r == Region::Jungle || r == Region::BambooJungle;
}

bool OpenCell(const World& w, int x, int y, int z)
{
    const BlockId b = w.GetBlock(x, y, z);
    if (b == BlockId::Water || b == BlockId::Lava) return false;
    return !GetBlockInfo(b).solid;
}
bool FloorCell(const World& w, int x, int y, int z)
{
    const BlockInfo& bi = GetBlockInfo(w.GetBlock(x, y, z));
    return bi.solid && bi.render == RenderType::Opaque;
}
} // namespace

// ============================================================================================== setup
void CombatSystem::RegisterContent()
{
    RegisterItems();
    RegisterRecipes();
}

void CombatSystem::Init(GameContext& ctx)
{
    m_query.reserve(64);
    if (const char* demo = std::getenv("VOXEL_COMBAT_DEMO"))
    {
        if (std::strcmp(demo, "telegraph") == 0) m_demo = 2;
        else if (std::strcmp(demo, "swing") == 0) m_demo = 3;
        else if (std::strcmp(demo, "0") != 0) m_demo = 1;
    }
    m_ambient = m_demo == 0 && !(std::getenv("VOXEL_SPAWN") && !std::getenv("VOXEL_SPAWN_KEEP"));
    if (ctx.ui)
    {
        ctx.ui->RegisterScreen("combat.gear", [this]() { return MakeGearScreen(*this, false, std::string()); });
        ctx.ui->RegisterScreen("combat.forge", [this]() { return MakeGearScreen(*this, true, std::string("Blacksmith")); });
    }
}

void CombatSystem::OnDimensionChanged(GameContext& ctx)
{
    (void)ctx;
    for (auto& a : m_arrows) a.active = false;
    for (auto& s : m_shots) s.active = false;
    for (auto& b : m_beams) b.active = false;
    for (auto& n : m_numbers) n.active = false;
    for (auto& f : m_flashes) f.life = 0.0f;
    m_zones.clear();
    m_zoneCells.clear();
    m_zoneIds.clear();
    m_spawnTimer = 4.0f;
    m_drawing = false;
    m_dodgeT = -1.0f;
}

// ============================================================================================== gear
bool CombatSystem::HasCharm(CharmEffect e) const
{
    for (ItemId c : m_charms)
        if (c != ITEM_NONE && GetGear(c).effect == e) return true;
    return false;
}

float CombatSystem::CritChance() const { return 0.08f + (HasCharm(CharmEffect::Prism) ? 0.10f : 0.0f); }

int CombatSystem::Kills(const std::string& species) const
{
    auto it = m_kills.find(species);
    return it == m_kills.end() ? 0 : it->second;
}

bool CombatSystem::Equip(GameContext& ctx, ItemId id)
{
    const GearInfo g = GetGear(id);
    if (g.slot == GearSlot::None || !ctx.inventory || !ctx.inventory->Has(id)) return false;
    ItemId* slot = nullptr;
    if (g.slot == GearSlot::Outfit)
        slot = &m_outfit;
    else
    {
        if (HasCharm(g.effect))
        {
            ctx.Toast("You're already wearing that charm", 0xFF8CB4FFu);
            return false;
        }
        slot = m_charms[0] == ITEM_NONE ? &m_charms[0] : (m_charms[1] == ITEM_NONE ? &m_charms[1] : &m_charms[0]);
    }
    ctx.inventory->Remove(id, 1);
    const ItemId old = *slot;
    *slot = id;
    if (old != ITEM_NONE && ctx.inventory->Add(old, 1) > 0)
    {
        // No room for the old piece: undo.
        *slot = old;
        ctx.inventory->Add(id, 1);
        ctx.Toast("Your bag is full!", 0xFF8080FFu);
        return false;
    }
    PostUiSound("item.equip");
    ctx.Toast(std::string("Equipped ") + Items::Get(id).name, 0xFFB0FFD0u);
    return true;
}

void CombatSystem::Unequip(GameContext& ctx, int slot)
{
    ItemId* s = slot == 0 ? &m_outfit : &m_charms[std::clamp(slot - 1, 0, 1)];
    if (*s == ITEM_NONE || !ctx.inventory) return;
    if (ctx.inventory->Add(*s, 1) > 0)
    {
        ctx.Toast("Your bag is full!", 0xFF8080FFu);
        return;
    }
    *s = ITEM_NONE;
    PostUiSound("item.equip", 0.6f);
}

void CombatSystem::OpenGear(GameContext& ctx, bool forge)
{
    if (!ctx.ui) return;
    ctx.ui->Open(MakeGearScreen(*this, forge, forge ? std::string("Blacksmith") : std::string()), ctx);
}

float CombatSystem::PlayerDefense(const GameContext& ctx) const
{
    (void)ctx;
    float d = m_outfit != ITEM_NONE ? GetGear(m_outfit).defense : 0.0f;
    if (HasCharm(CharmEffect::Guard)) d += 0.08f;
    return Clamp(d, 0.0f, 0.8f);
}

float CombatSystem::PlayerAttackDamage(const GameContext& ctx) const
{
    float dmg = 1.0f;
    if (ctx.inventory)
    {
        const ItemStack& st = ctx.inventory->Selected();
        if (!st.Empty()) dmg = std::max(1.0f, Items::Get(st.id).damage);
    }
    if (HasCharm(CharmEffect::Ember)) dmg *= 1.15f;
    return dmg;
}

void CombatSystem::GetTalkOptions(GameContext& ctx, const NpcInfo& npc, std::vector<NpcTalkOption>& out)
{
    (void)ctx;
    if (npc.role != "shop:blacksmith") return;
    NpcTalkOption o;
    o.label = "Ask about armour";
    o.priority = 5;
    const std::string smith = npc.name;
    o.onPick = [this, smith](GameContext& c) {
        if (c.ui) c.ui->Open(MakeGearScreen(*this, true, smith), c);
    };
    out.push_back(std::move(o));
}

// ============================================================================================== use
bool CombatSystem::OnUse(GameContext& ctx, UseAction& use)
{
    const ItemDef& def = Items::Get(use.item);
    if (def.tool == ToolType::Sword)
    {
        if (use.button != 0) return false; // RMB still talks / interacts
        if (m_swingFrozen) return true;
        if (m_swingT < 0.0f) StartSwing(ctx);
        else if (m_swingT > m_swingDur * 0.4f) m_swingQueued = true;
        return true;
    }
    if (def.tool == ToolType::Bow)
    {
        if (use.button != 0) return false;
        if (use.pressed && !m_drawing)
        {
            const ItemId arrow = Items::Find("ammo.arrow");
            if (arrow == ITEM_NONE || !ctx.inventory->Has(arrow))
            {
                if (m_noArrowToast <= 0.0f)
                {
                    ctx.Toast("No arrows! Craft some by hand: stick, stone and fibre", 0xFF8CB4FFu);
                    m_noArrowToast = 3.0f;
                }
                return true;
            }
            m_drawing = true;
            m_draw = 0.0f;
            PostSound("combat.bow", ctx.player->Position(), 0.35f, 0.6f, false);
        }
        return true;
    }
    const GearInfo g = GetGear(use.item);
    if (g.slot != GearSlot::None)
    {
        if (use.button == 1 && use.pressed && !use.entity) Equip(ctx, use.item);
        return use.button == 1 && !use.entity;
    }
    return false;
}

// ============================================================================================== sword
void CombatSystem::StartSwing(GameContext& ctx)
{
    const ItemDef& def = Items::Get(ctx.inventory->Selected().id);
    m_combo = m_comboTimer < 0.5f && m_lastHeld == ctx.inventory->Selected().id ? m_combo : 0;
    m_swingDur = std::max(0.3f, def.useCooldown * 0.9f) * (m_combo == 2 ? 1.35f : 1.0f);
    m_swingT = 0.0f;
    m_swingHitDone = false;
    m_swingQueued = false;
    PostSound("combat.swing", ctx.player->Position(), 0.7f, m_combo == 2 ? 0.8f : 1.0f + 0.1f * static_cast<float>(m_combo), false);
    PlayToolSwing(ctx.System<ToolsSystem>("ToolsSystem"), m_swingDur);
    if (m_combo == 2 && ctx.player->OnGround())
    {
        const Vec3 f = ctx.player->LookDir();
        ctx.player->ApplyImpulse(Normalize(Vec3(f.x, 0.0f, f.z)) * 2.5f);
    }
}

void CombatSystem::UpdateSword(GameContext& ctx, float dt)
{
    if (m_swingFrozen) return;
    if (m_swingT < 0.0f)
    {
        m_comboTimer += dt;
        return;
    }
    if (m_hitStop > 0.0f) return;
    m_swingT += dt;
    if (!m_swingHitDone && m_swingT >= m_swingDur * 0.32f)
    {
        m_swingHitDone = true;
        SwingHit(ctx);
    }
    if (m_swingT >= m_swingDur)
    {
        m_swingT = -1.0f;
        m_comboTimer = 0.0f;
        m_combo = (m_combo + 1) % 3;
        const bool held = ctx.input && ctx.input->mouseDown[0] && !(ctx.ui && ctx.ui->IsOpen());
        const ItemStack& st = ctx.inventory->Selected();
        if ((m_swingQueued || held) && !st.Empty() && Items::Get(st.id).tool == ToolType::Sword) StartSwing(ctx);
        m_swingQueued = false;
    }
}

bool CombatSystem::HitEntity(GameContext& ctx, Entity& e, float amount, float knockback, const Vec3& from, bool crit, uint32_t sparkRgb)
{
    Mob* mob = dynamic_cast<Mob*>(&e);
    if (mob && mob->Dying()) return false;
    DamageInfo d;
    d.amount = amount;
    d.from = from;
    d.knockback = knockback;
    d.fromPlayer = true;
    m_nextCrit = crit;
    e.OnHit(ctx, d);
    if (!mob) DamageNumber(e.pos + Vec3(0.0f, e.height + 0.3f, 0.0f), amount, crit, false);
    m_nextCrit = false;
    Vec3 toward = from - e.Center();
    toward.y = 0.0f;
    const Vec3 at = e.Center() + Normalize(toward) * std::min(e.radius, 0.6f);
    const uint32_t col = crit ? 0xFFE070u : (mob ? mob->def->fx : sparkRgb);
    const float s = crit ? 0.85f : 0.5f;
    float c[4];
    LinearColor(col, c, 2.0f);
    ctx.particles->SpawnBurst(ParticleType::HitSpark, at, 7 + static_cast<int>(10.0f * s), c, 5.0f + 4.0f * s, 0.06f, 0.25f, 0.4f, 0.06f);
    ctx.particles->SpawnBurst(ParticleType::Sparkle, at, crit ? 5 : 2, c, 2.4f, 0.1f, 0.45f, 0.8f, 0.12f);
    FlashLight(at, col, 3.0f + 2.5f * s, 0.14f);
    PostSound(crit ? "combat.crit" : "combat.hit", at, crit ? 1.0f : 0.85f, 0.9f + 0.2f * Rnd());
    m_calm = 0.0f;
    return true;
}

void CombatSystem::SwingHit(GameContext& ctx)
{
    const Vec3 eye = ctx.game->EyePosition();
    const Vec3 look = ctx.player->LookDir();
    const Vec3 fwd = Normalize(Vec3(look.x, 0.0f, look.z));
    const bool finisher = m_combo == 2;
    const float reach = SWORD_REACH + (finisher ? 0.4f : 0.0f);
    const float cosHalf = std::cos(finisher ? 1.35f : 1.05f);
    m_query.clear();
    ctx.entities->Query(eye, reach + 2.5f, m_query, KIND_HOSTILE);
    int hits = 0;
    bool crits = false;
    const float base = PlayerAttackDamage(ctx) * (finisher ? 1.5f : (m_combo == 1 ? 1.1f : 1.0f));
    for (Entity* e : m_query)
    {
        const Vec3 c = e->Center();
        const Vec3 d = c - eye;
        const float dist = Length(d) - e->radius;
        if (dist > reach) continue;
        const Vec3 dh(d.x, 0.0f, d.z);
        const float lh = HLen(dh);
        const bool inArc = lh < e->radius + 0.7f || Dot(dh / lh, fwd) > cosHalf;
        if (!inArc || d.y < -2.6f || d.y > 1.9f + e->height * 0.5f) continue;
        if (dist > 1.2f && !HasLineOfSight(*ctx.world, eye, c)) continue;
        const bool crit = Rnd() < CritChance();
        if (HitEntity(ctx, *e, base * (crit ? 1.75f : 1.0f), finisher ? 9.0f : 5.5f, ctx.player->Position(), crit,
                      Cozy::ToolMaterialColor(Items::Get(ctx.inventory->Selected().id).toolTier)))
        {
            ++hits;
            crits = crits || crit;
        }
    }
    // Swinging into a slow orb or fireball bats it away.
    for (Shot& s : m_shots)
    {
        if (!s.active) continue;
        const Vec3 d = s.pos - eye;
        const float l = Length(d);
        if (l < reach + 0.5f && Dot(d / std::max(l, 1e-3f), look) > 0.35f)
        {
            s.active = false;
            float col[4];
            LinearColor(s.rgb, col, 2.0f);
            ctx.particles->SpawnBurst(ParticleType::Sparkle, s.pos, 8, col, 3.5f, 0.1f, 0.5f, 0.5f, 0.1f);
            FlashLight(s.pos, s.rgb, 4.0f, 0.15f);
            PostSound("combat.hit", s.pos, 0.7f, 1.5f);
            ++hits;
        }
    }
    if (hits > 0)
    {
        m_hitStop = crits ? 0.09f : 0.06f;
        ctx.game->AddShake(std::min(0.35f, 0.07f + 0.04f * static_cast<float>(hits) + (crits ? 0.1f : 0.0f) + (finisher ? 0.06f : 0.0f)));
    }
}

// ============================================================================================== bow
void CombatSystem::UpdateBow(GameContext& ctx, float dt)
{
    if (!m_drawing) return;
    const ItemStack& st = ctx.inventory->Selected();
    const ItemDef& def = Items::Get(st.Empty() ? ITEM_NONE : st.id);
    if (def.tool != ToolType::Bow || (ctx.ui && ctx.ui->IsOpen()))
    {
        m_drawing = false;
        m_draw = 0.0f;
        return;
    }
    const float drawTime = std::max(0.45f, 0.95f - 0.07f * static_cast<float>(def.toolTier));
    const float before = m_draw;
    m_draw = std::min(1.0f, m_draw + dt / drawTime);
    if (before < 1.0f && m_draw >= 1.0f) PostSound("ui.click", ctx.player->Position(), 0.4f, 1.6f, false);
    ctx.player->SetSpeedMultiplier(0.6f);
    if (!ctx.input || !ctx.input->mouseDown[0])
    {
        if (m_draw > 0.12f) FireArrow(ctx);
        m_drawing = false;
        m_draw = 0.0f;
    }
}

void CombatSystem::FireArrow(GameContext& ctx)
{
    const ItemId arrow = Items::Find("ammo.arrow");
    if (arrow == ITEM_NONE || ctx.inventory->Remove(arrow, 1) <= 0) return;
    const bool gale = HasCharm(CharmEffect::Gale);
    const Vec3 eye = ctx.game->EyePosition();
    const Vec3 dir = ctx.player->LookDir();
    const float yaw = ctx.player->Yaw();
    const Vec3 right(std::cos(yaw), 0.0f, -std::sin(yaw));
    Arrow& a = m_arrows[m_arrowCursor];
    m_arrowCursor = (m_arrowCursor + 1) % m_arrows.size();
    a = Arrow{};
    a.active = true;
    a.pos = eye + dir * 0.6f + right * 0.12f - Vec3(0.0f, 0.08f, 0.0f);
    a.vel = dir * (14.0f + 26.0f * m_draw) * (gale ? 1.2f : 1.0f);
    a.damage = PlayerAttackDamage(ctx) * (0.35f + 0.65f * m_draw) * (gale ? 1.25f : 1.0f);
    a.crit = m_draw >= 1.0f && Rnd() < CritChance() + 0.15f;
    a.life = 6.0f;
    PostSound("combat.bow", ctx.player->Position(), 0.9f, 0.9f + 0.3f * m_draw, false);
}

void CombatSystem::UpdateArrows(GameContext& ctx, float dt)
{
    const World& w = *ctx.world;
    for (Arrow& a : m_arrows)
    {
        if (!a.active) continue;
        a.life -= dt;
        if (a.life <= 0.0f)
        {
            a.active = false;
            continue;
        }
        if (a.stuck) continue;
        a.vel.y -= 13.0f * dt;
        const Vec3 step = a.vel * dt;
        const float len = Length(step);
        const int n = std::max(1, static_cast<int>(std::ceil(len / 0.25f)));
        m_query.clear();
        ctx.entities->Query(a.pos, len + 2.5f, m_query, KIND_HOSTILE);
        bool done = false;
        for (int i = 1; i <= n && !done; ++i)
        {
            const Vec3 p = a.pos + step * (static_cast<float>(i) / static_cast<float>(n));
            if (IsSolidBlockAt(w, FloorToInt(p.x), FloorToInt(p.y), FloorToInt(p.z)) && w.IsBlockLoaded(FloorToInt(p.x), FloorToInt(p.z)))
            {
                a.pos = p - step * (0.5f / static_cast<float>(n));
                a.stuck = true;
                a.life = std::min(a.life, 5.0f);
                float c[4] = {0.5f, 0.45f, 0.38f, 1.0f};
                ctx.particles->SpawnBurst(ParticleType::Debris, a.pos, 3, c, 1.5f, 0.05f, 0.4f, 0.8f, 0.05f);
                PostSound("tool.hand", a.pos, 0.4f, 1.6f);
                done = true;
                break;
            }
            for (Entity* e : m_query)
            {
                if (!e->alive) continue;
                if (std::fabs(p.x - e->pos.x) < e->radius + 0.15f && std::fabs(p.z - e->pos.z) < e->radius + 0.15f && p.y > e->pos.y - 0.1f &&
                    p.y < e->pos.y + e->height + 0.1f)
                {
                    if (HitEntity(ctx, *e, a.damage * (a.crit ? 1.75f : 1.0f), 3.5f, p - Normalize(a.vel) * 2.0f, a.crit, 0xFFF0C8))
                    {
                        a.active = false;
                        m_hitStop = std::max(m_hitStop, 0.03f);
                        ctx.game->AddShake(a.crit ? 0.12f : 0.05f);
                        done = true;
                        break;
                    }
                }
            }
        }
        if (!done) a.pos += step;
    }
}

// ============================================================================================== dodge
void CombatSystem::StartDodge(GameContext& ctx, const Vec3& dir)
{
    const bool bounce = HasCharm(CharmEffect::Bounce);
    m_dodgeT = 0.0f;
    m_dodgeDir = dir;
    m_dodgeCd = bounce ? 0.45f : 0.75f;
    m_dustTimer = 0.0f;
    if (ctx.stats)
    {
        ctx.stats->invuln = std::max(ctx.stats->invuln, bounce ? 0.45f : 0.38f);
        ctx.stats->energy = std::max(0.0f, ctx.stats->energy - 1.0f);
    }
    ctx.player->ApplyImpulse(Vec3(0.0f, 2.2f, 0.0f));
    PostSound("combat.dodge", ctx.player->Position(), 0.8f, 1.0f, false);
    Dust(ctx, ctx.player->Position(), 0.7f);
}

void CombatSystem::UpdateDodge(GameContext& ctx, float dt)
{
    m_dodgeCd = std::max(0.0f, m_dodgeCd - dt);
    const InputState* in = ctx.input;
    if (m_dodgeT >= 0.0f)
    {
        const bool bounce = HasCharm(CharmEffect::Bounce);
        const float dur = bounce ? 0.4f : 0.32f, speed = bounce ? 14.0f : 12.5f;
        m_dodgeT += dt;
        const float k = 1.0f - SmoothStep(0.55f, 1.0f, m_dodgeT / dur);
        const Vec3 want = m_dodgeDir * (speed * k);
        const Vec3 cur = ctx.player->Velocity();
        ctx.player->ApplyImpulse(Vec3(want.x - cur.x, 0.0f, want.z - cur.z));
        m_dustTimer -= dt;
        if (m_dustTimer <= 0.0f && ctx.player->OnGround())
        {
            m_dustTimer = 0.05f;
            float c[4];
            LinearColor(0xD2C2A6, c, 1.0f, 0.5f);
            ctx.particles->SpawnBurst(ParticleType::Mist, ctx.player->Position() + Vec3(0.0f, 0.1f, 0.0f), 2, c, 0.8f, 0.4f, 0.55f, 0.3f, 0.2f);
        }
        if (m_dodgeT >= dur) m_dodgeT = -1.0f;
    }
    const bool prevCtrl = m_prevCtrl;
    m_prevCtrl = in && in->keyDown[VK_CTRL];
    if (!in || (ctx.ui && ctx.ui->IsOpen()) || ctx.player->IsFlying() || ctx.player->InputLocked()) return;

    const float yaw = ctx.player->Yaw();
    const Vec3 fwd(std::sin(yaw), 0.0f, std::cos(yaw)), right(std::cos(yaw), 0.0f, -std::sin(yaw));
    static const int keys[4] = {'W', 'A', 'S', 'D'};
    const Vec3 keyDir[4] = {fwd, -right, -fwd, right};
    bool trigger = false;
    Vec3 dir;
    for (int k = 0; k < 4; ++k)
        if (in->keyPressed[keys[k]])
        {
            if (m_time - m_tapTime[k] < 0.28f)
            {
                trigger = true;
                dir = keyDir[k];
                m_tapTime[k] = -9.0f;
            }
            else
                m_tapTime[k] = m_time;
        }
    if (!trigger && in->keyDown[VK_CTRL] && !prevCtrl)
    {
        // Ctrl is also sprint: it only rolls while a fight is on (hostiles hunting you, or you just struck).
        bool danger = m_calm < 4.0f;
        const Vec3 pp = ctx.player->Position();
        for (const Mob* m : Mob::Registry())
            if (m->aggro && m->Hostile() && Length(m->pos - pp) < 14.0f) danger = true;
        if (danger)
        {
            Vec3 wish = (in->keyDown['W'] ? fwd : Vec3()) - (in->keyDown['S'] ? fwd : Vec3()) + (in->keyDown['D'] ? right : Vec3()) -
                        (in->keyDown['A'] ? right : Vec3());
            dir = HLen(wish) > 0.1f ? Normalize(wish) : -fwd;
            trigger = true;
        }
    }
    if (trigger && m_dodgeCd <= 0.0f && m_dodgeT < 0.0f && ctx.player->OnGround()) StartDodge(ctx, dir);
}

// ============================================================================================== projectiles / fx
void CombatSystem::SpawnShot(const Vec3& pos, const Vec3& vel, float damage, uint32_t rgb, int kind, float radius)
{
    Shot& s = m_shots[m_shotCursor];
    m_shotCursor = (m_shotCursor + 1) % m_shots.size();
    s = Shot{};
    s.active = true;
    s.pos = pos;
    s.vel = vel;
    s.damage = damage;
    s.rgb = rgb;
    s.kind = kind;
    s.radius = radius;
    s.life = 5.0f;
    FlashLight(pos, rgb, 4.0f, 0.2f);
}

void CombatSystem::SpawnBeam(GameContext& ctx, const Vec3& a, const Vec3& b, float damage, uint32_t rgb, float life, float knockback)
{
    BeamFx* slot = &m_beams[0];
    for (BeamFx& x : m_beams)
        if (!x.active)
        {
            slot = &x;
            break;
        }
    *slot = BeamFx{};
    slot->active = true;
    slot->a = a;
    // Stop at the first wall.
    const Vec3 d = b - a;
    const float len = Length(d);
    Vec3 end = b;
    for (float t = 0.5f; t < len; t += 0.25f)
    {
        const Vec3 p = a + d * (t / len);
        if (IsSolidBlockAt(*ctx.world, FloorToInt(p.x), FloorToInt(p.y), FloorToInt(p.z)))
        {
            end = p;
            break;
        }
    }
    slot->b = end;
    slot->damage = damage;
    slot->rgb = rgb;
    slot->life = slot->maxLife = std::max(0.15f, life);
    slot->knockback = knockback;
    float c[4];
    LinearColor(rgb, c, 2.0f);
    const float l2 = Length(end - a);
    for (float t = 0.0f; t < l2; t += 0.6f) ctx.particles->SpawnBurst(ParticleType::Sparkle, a + (end - a) * (t / std::max(l2, 0.01f)), 1, c, 0.6f, 0.1f, 0.5f, 0.2f, 0.05f);
    FlashLight(end, rgb, 5.0f, 0.3f);
}

void CombatSystem::UpdateShots(GameContext& ctx, float dt)
{
    const World& w = *ctx.world;
    const Vec3 pc = ctx.player->Position() + Vec3(0.0f, 0.9f, 0.0f);
    for (Shot& s : m_shots)
    {
        if (!s.active) continue;
        s.life -= dt;
        s.pos += s.vel * dt;
        float c[4];
        LinearColor(s.rgb, c, 1.6f, 0.9f);
        ctx.particles->SpawnBurst(s.kind == 1 ? ParticleType::Ember : ParticleType::Glow, s.pos, 1, c, 0.4f, s.kind == 1 ? 0.12f : 0.18f, 0.45f, 0.2f, 0.06f);
        bool pop = s.life <= 0.0f || IsSolidBlockAt(w, FloorToInt(s.pos.x), FloorToInt(s.pos.y), FloorToInt(s.pos.z));
        if (!pop && Length(s.pos - pc) < s.radius + 0.42f)
        {
            ctx.game->HurtPlayer(s.damage, s.pos - Normalize(s.vel), 5.0f);
            pop = true;
        }
        if (pop)
        {
            s.active = false;
            LinearColor(s.rgb, c, 2.0f);
            ctx.particles->SpawnBurst(s.kind == 1 ? ParticleType::Ember : ParticleType::Sparkle, s.pos, 10, c, 3.0f, 0.1f, 0.5f, 0.5f, 0.1f);
            if (s.kind == 1)
            {
                float sm[4] = {0.12f, 0.1f, 0.1f, 0.6f};
                ctx.particles->SpawnBurst(ParticleType::Smoke, s.pos, 3, sm, 0.8f, 0.4f, 0.9f, 0.6f, 0.1f);
            }
            FlashLight(s.pos, s.rgb, 4.5f, 0.2f);
            PostSound("combat.hit", s.pos, 0.6f, 1.3f);
        }
    }
    for (BeamFx& b : m_beams)
    {
        if (!b.active) continue;
        b.life -= dt;
        if (b.life <= 0.0f)
        {
            b.active = false;
            continue;
        }
        if (!b.hit)
        {
            const Vec3 ab = b.b - b.a;
            const float t = Saturate(Dot(pc - b.a, ab) / std::max(1e-4f, Dot(ab, ab)));
            if (Length(b.a + ab * t - pc) < 0.7f)
            {
                b.hit = true;
                ctx.game->HurtPlayer(b.damage, b.a, b.knockback);
            }
        }
    }
}

void CombatSystem::DamageNumber(const Vec3& pos, float amount, bool crit, bool hurtPlayer)
{
    Number& n = m_numbers[m_numberCursor];
    m_numberCursor = (m_numberCursor + 1) % m_numbers.size();
    n = Number{};
    n.active = true;
    n.pos = pos + Vec3((Rnd() - 0.5f) * 0.4f, 0.0f, (Rnd() - 0.5f) * 0.4f);
    n.vel = Vec3((Rnd() - 0.5f) * 0.8f, 2.2f + (crit ? 0.8f : 0.0f), (Rnd() - 0.5f) * 0.8f);
    n.value = amount;
    n.crit = crit;
    n.player = hurtPlayer;
    n.life = crit ? 1.2f : 0.95f;
}

void CombatSystem::FlashLight(const Vec3& pos, uint32_t rgb, float radius, float life)
{
    Flash& f = m_flashes[m_flashCursor];
    m_flashCursor = (m_flashCursor + 1) % m_flashes.size();
    f.pos = pos;
    float c[4];
    LinearColor(rgb, c, 3.0f);
    f.color[0] = c[0], f.color[1] = c[1], f.color[2] = c[2];
    f.radius = radius;
    f.life = f.maxLife = life;
}

void CombatSystem::Dust(GameContext& ctx, const Vec3& feet, float strength, uint32_t rgb)
{
    float c[4];
    LinearColor(rgb, c, 1.0f, 0.55f);
    const int n = 6 + static_cast<int>(10.0f * strength);
    for (int i = 0; i < n; ++i)
    {
        const float a = static_cast<float>(i) / static_cast<float>(n) * 2.0f * PI + Rnd() * 0.3f;
        const Vec3 dir(std::sin(a), 0.0f, std::cos(a));
        Particle p;
        p.type = ParticleType::Mist;
        p.pos = feet + dir * 0.3f + Vec3(0.0f, 0.12f, 0.0f);
        p.vel = dir * (1.2f + 2.2f * strength) * (0.7f + 0.6f * Rnd()) + Vec3(0.0f, 0.3f + 0.4f * Rnd(), 0.0f);
        for (int k = 0; k < 4; ++k) p.color[k] = c[k];
        p.size = 0.25f + 0.25f * strength;
        p.life = p.maxLife = 0.5f + 0.3f * Rnd();
        ctx.particles->Spawn(p);
    }
}

void CombatSystem::Poof(GameContext& ctx, const Mob& m)
{
    float c[4];
    LinearColor(m.def ? m.def->fx : 0xFFFFFF, c, 1.0f, 0.6f);
    const Vec3 at = m.Center();
    const float s = m.def ? m.def->scale * std::max(0.6f, m.height) : 1.0f;
    ctx.particles->SpawnBurst(ParticleType::Mist, at, 6 + static_cast<int>(4.0f * s), c, 1.4f * s, 0.45f * s, 0.7f, 0.4f, 0.3f * s);
    LinearColor(m.def ? m.def->fx : 0xFFFFFF, c, 2.0f);
    ctx.particles->SpawnBurst(ParticleType::Sparkle, at, 5, c, 2.0f, 0.1f, 0.6f, 0.6f, 0.2f);
}

void CombatSystem::ImpactFx(GameContext& ctx, const Vec3& pos, uint32_t color, float strength)
{
    const float s = Saturate(strength);
    float c[4];
    LinearColor(color, c, 2.0f);
    ctx.particles->SpawnBurst(ParticleType::HitSpark, pos, 5 + static_cast<int>(12.0f * s), c, 4.0f + 5.0f * s, 0.06f, 0.25f, 0.4f, 0.06f);
    ctx.particles->SpawnBurst(ParticleType::Sparkle, pos, 2 + static_cast<int>(4.0f * s), c, 2.5f, 0.1f, 0.45f, 0.6f, 0.12f);
    ctx.particles->SpawnBurst(ParticleType::Glow, pos, 1, c, 0.1f, 0.4f + 0.7f * s, 0.2f, 0.0f, 0.0f);
    FlashLight(pos, color, 3.0f + 3.0f * s, 0.12f + 0.12f * s);
    PostSound("combat.hit", pos, 0.4f + 0.5f * s, 0.85f + 0.3f * Rnd());
    if (s > 0.5f) ctx.game->AddShake(0.1f * s);
}

void CombatSystem::OnMobHit(GameContext& ctx, Mob& m, float amount)
{
    (void)ctx;
    DamageNumber(m.pos + Vec3(0.0f, m.height * (m.def ? m.def->scale : 1.0f) + 0.25f, 0.0f), amount, m_nextCrit, false);
    m_calm = 0.0f;
}

void CombatSystem::OnMobDeath(GameContext& ctx, Mob& m, bool byPlayer)
{
    const MobDef& d = *m.def;
    float c[4];
    LinearColor(d.fx, c, 2.0f);
    ctx.particles->SpawnBurst(ParticleType::Sparkle, m.Center(), 10, c, 3.0f, 0.12f, 0.8f, 1.0f, 0.2f);
    FlashLight(m.Center(), d.fx, 5.0f, 0.3f);
    if (byPlayer)
    {
        ++m_kills[d.key];
        GameEvent e;
        e.type = GameEventType::MobKilled;
        e.tag = d.key;
        e.id = m.id;
        e.x = m.pos.x, e.y = m.pos.y, e.z = m.pos.z;
        ctx.Post(e);
        if (!m.pinned)
            for (const MobDrop& drop : d.drops)
            {
                if (!drop.item || Rnd() >= drop.chance) continue;
                const ItemId id = Items::Find(drop.item);
                if (id == ITEM_NONE) continue;
                const int n = drop.minN + static_cast<int>(Rnd() * static_cast<float>(drop.maxN - drop.minN + 1));
                ctx.game->GiveItem(id, std::clamp(n, drop.minN, drop.maxN), true);
            }
    }
    if (d.split && !m.pinned)
        for (int i = 0; i < 2; ++i)
        {
            const float a = m.yaw + (i == 0 ? 1.4f : -1.4f);
            const Vec3 off(std::sin(a) * 0.5f, 0.0f, std::cos(a) * 0.5f);
            if (Mob* kid = dynamic_cast<Mob*>(SpawnMob(ctx, d.split, m.pos + off + Vec3(0.0f, 0.3f, 0.0f), m.level)))
            {
                kid->vel = off * 6.0f + Vec3(0.0f, 5.5f, 0.0f);
                kid->aggro = true;
                kid->state = MobState::Recover;
                kid->fade = 1.0f;
                kid->nightSpawn = m.nightSpawn;
            }
        }
}

void CombatSystem::UpdateFx(GameContext& ctx, float dt)
{
    (void)ctx;
    for (Number& n : m_numbers)
    {
        if (!n.active) continue;
        n.life -= dt;
        if (n.life <= 0.0f)
        {
            n.active = false;
            continue;
        }
        n.pos += n.vel * dt;
        n.vel = n.vel * std::exp(-3.0f * dt);
    }
    for (Flash& f : m_flashes) f.life = std::max(0.0f, f.life - dt);
}

// ============================================================================================== spawning
bool CombatSystem::InDungeon(const GameContext& ctx, const Vec3& p) const
{
    const IDungeon* d = ctx.System<IDungeon>("DungeonSystem");
    return d && d->InDungeon(p);
}

float CombatSystem::DepthLevel(const GameContext& ctx, const Vec3& p) const
{
    switch (ctx.dimension)
    {
    case Dimension::Surface:
        if (ctx.region == Region::Caves) return 2.0f + Clamp((56.0f - p.y) / 40.0f, 0.0f, 1.0f);
        return 1.0f;
    case Dimension::Sky: return 3.0f;
    case Dimension::Crystal: return 3.0f;
    case Dimension::LostJungle: return 4.0f;
    case Dimension::Magma: return 5.0f;
    case Dimension::Dream: return 6.0f;
    default: return 1.0f;
    }
}

void CombatSystem::RefreshSafeZones(GameContext& ctx)
{
    const Vec3 p = ctx.player->Position();
    const int cx = FloorDiv(FloorToInt(p.x), 256), cz = FloorDiv(FloorToInt(p.z), 256);
    // One 256-block cell per call (World caches the structures, the first query of a cell is the slow one).
    for (int dz = -1; dz <= 1; ++dz)
        for (int dx = -1; dx <= 1; ++dx)
        {
            const int64_t key = (static_cast<int64_t>(cx + dx) << 32) ^ static_cast<uint32_t>(cz + dz);
            if (m_zoneCells.count(key)) continue;
            m_zoneCells.insert(key);
            std::vector<StructureInfo> found;
            const int x0 = (cx + dx) * 256, z0 = (cz + dz) * 256;
            ctx.world->FindStructures(x0, z0, x0 + 255, z0 + 255, found);
            for (const StructureInfo& s : found)
            {
                if (s.type != StructureType::Village && s.type != StructureType::PlayerHome) continue;
                if (!m_zoneIds.insert(s.id).second) continue;
                const int margin = s.type == StructureType::Village ? 40 : 32;
                m_zones.push_back({s.minX - margin, s.minZ - margin, s.maxX + margin, s.maxZ + margin});
            }
            return;
        }
}

bool CombatSystem::NearSafeZone(const GameContext& ctx, const Vec3& p) const
{
    const int x = FloorToInt(p.x), z = FloorToInt(p.z);
    for (const Zone& zn : m_zones)
        if (x >= zn.minX && x <= zn.maxX && z >= zn.minZ && z <= zn.maxZ) return true;
    if (const INpcDirectory* dir = ctx.System<INpcDirectory>("VillageSystem"))
        if (dir->VillageAt(p) != 0) return true;
    return false;
}

bool CombatSystem::FindSpawnSpot(GameContext& ctx, int x, int z, float nearY, bool openSky, Vec3& out) const
{
    const World& w = *ctx.world;
    if (!w.IsBlockLoaded(x, z)) return false;
    if (openSky)
    {
        const int y = w.GetSurfaceHeight(x, z);
        if (y < 1 || !FloorCell(w, x, y, z) || !OpenCell(w, x, y + 1, z) || !OpenCell(w, x, y + 2, z)) return false;
        out = Vec3(x + 0.5f, static_cast<float>(y + 1), z + 0.5f);
        return std::fabs(out.y - nearY) < 24.0f;
    }
    const int base = FloorToInt(nearY);
    for (int i = 0; i <= 24; ++i)
    {
        const int yy = base + ((i & 1) ? (i + 1) / 2 : -(i / 2)) - 1;
        if (yy < 2 || yy > 250) continue;
        if (FloorCell(w, x, yy, z) && OpenCell(w, x, yy + 1, z) && OpenCell(w, x, yy + 2, z))
        {
            out = Vec3(x + 0.5f, static_cast<float>(yy + 1), z + 0.5f);
            return true;
        }
    }
    return false;
}

bool CombatSystem::TrySpawn(GameContext& ctx)
{
    const Vec3 pp = ctx.player->Position();
    const bool surface = ctx.dimension == Dimension::Surface;
    const bool underground = surface && ctx.region == Region::Caves;
    if (surface && !underground)
    {
        const float h = ctx.calendar ? ctx.calendar->HourF() : 12.0f;
        if (h >= 4.5f && h < 20.0f) return false; // peaceful days
    }
    if (InDungeon(ctx, pp)) return false;
    if (surface && !underground && NearSafeZone(ctx, pp)) return false;

    const int cap = surface ? (underground ? 6 : 5) : 7;
    int count = 0;
    for (const Mob* m : Mob::Registry())
        if (!m->pinned && m->state != MobState::Death && Length(m->pos - pp) < 72.0f) ++count;
    if (count >= cap) return false;

    // Pick a species.
    const auto [rules, n] = RosterFor(ctx.dimension, underground);
    float total = 0.0f, weights[8] = {};
    for (int i = 0; i < n && i < 8; ++i)
    {
        float wgt = rules[i].weight;
        if (surface && !underground)
        {
            if (std::strcmp(rules[i].key, "night_spider") == 0) wgt *= IsForest(ctx.region) ? 2.0f : 0.6f;
            if (std::strcmp(rules[i].key, "wisp") == 0 && ctx.region == Region::Swamp) wgt *= 2.5f;
        }
        if (ctx.dimension == Dimension::LostJungle && std::strcmp(rules[i].key, "ancient_guardian") == 0 && ctx.region == Region::AncientCity)
            wgt *= 3.0f;
        weights[i] = wgt;
        total += wgt;
    }
    float r = Rnd() * total;
    int pick = 0;
    for (int i = 0; i < n && i < 8; ++i)
    {
        r -= weights[i];
        if (r <= 0.0f)
        {
            pick = i;
            break;
        }
    }
    const SpawnRule& rule = rules[pick];
    const MobDef* def = FindMob(rule.key);
    if (!def) return false;

    const Vec3 eye = ctx.game->EyePosition();
    const Vec3 look = ctx.player->LookDir();
    const bool openSky = surface && !underground;
    for (int attempt = 0; attempt < 6; ++attempt)
    {
        const float behind = Rnd() < 0.7f ? PI : 0.0f;
        const float a = ctx.player->Yaw() + behind + (Rnd() - 0.5f) * (behind > 0.0f ? 3.0f : 6.2f);
        const float dist = 18.0f + Rnd() * 16.0f;
        const int x = FloorToInt(pp.x + std::sin(a) * dist), z = FloorToInt(pp.z + std::cos(a) * dist);
        Vec3 feet;
        if (!FindSpawnSpot(ctx, x, z, pp.y, openSky, feet)) continue;
        if (BodyCollides(*ctx.world, feet, def->radius, def->height)) continue;
        // Never pop into view: skip spots inside the view cone with a clear line of sight.
        const Vec3 to = feet + Vec3(0.0f, 0.8f, 0.0f) - eye;
        if (Dot(Normalize(to), look) > 0.55f && HasLineOfSight(*ctx.world, eye, feet + Vec3(0.0f, 0.8f, 0.0f))) continue;
        if (openSky && NearSafeZone(ctx, feet)) continue;
        if (InDungeon(ctx, feet)) continue;
        const int group = rule.gmin + static_cast<int>(Rnd() * static_cast<float>(rule.gmax - rule.gmin + 1));
        const float level = DepthLevel(ctx, feet) + Rnd() * 0.4f;
        for (int g = 0; g < std::min(group, cap - count); ++g)
        {
            Vec3 p = feet;
            if (g > 0)
            {
                Vec3 q;
                if (!FindSpawnSpot(ctx, x + static_cast<int>((Rnd() - 0.5f) * 5.0f), z + static_cast<int>((Rnd() - 0.5f) * 5.0f), feet.y, openSky, q)) continue;
                if (std::fabs(q.y - feet.y) > 3.0f) continue;
                p = q;
            }
            if (Mob* m = dynamic_cast<Mob*>(SpawnMob(ctx, rule.key, p, level))) m->nightSpawn = openSky;
        }
        return true;
    }
    return false;
}

void CombatSystem::UpdateSpawning(GameContext& ctx, float dt)
{
    const bool surface = ctx.dimension == Dimension::Surface;
    if (surface)
    {
        m_zoneTimer -= dt;
        const float h = ctx.calendar ? ctx.calendar->HourF() : 12.0f;
        if (m_zoneTimer <= 0.0f && (h >= 19.0f || h < 5.0f))
        {
            m_zoneTimer = 0.5f;
            RefreshSafeZones(ctx);
        }
        // Dawn: the night mobs scatter and fade away.
        m_dawnTimer -= dt;
        if (m_dawnTimer <= 0.0f)
        {
            m_dawnTimer = 1.0f;
            if (h >= 5.0f && h < 19.5f)
                for (Mob* m : Mob::Registry())
                    if (m->nightSpawn) m->StartFlee();
        }
    }
    if (!m_ambient) return;
    m_spawnTimer -= dt;
    if (m_spawnTimer > 0.0f) return;
    m_spawnTimer = 2.0f + 2.0f * Rnd();
    TrySpawn(ctx);
}

Entity* CombatSystem::SpawnMob(GameContext& ctx, const std::string& species, const Vec3& feet, float level)
{
    const MobDef* def = FindMob(species);
    if (!def || !ctx.entities) return nullptr;
    auto m = std::make_unique<Mob>();
    m->pos = feet;
    m->yaw = Rnd() * 2.0f * PI;
    m_rng = m_rng * 1664525u + 1013904223u;
    m->Setup(def, level, this, m_rng >> 8);
    return ctx.entities->Add(std::move(m));
}

// ============================================================================================== frame
void CombatSystem::Update(GameContext& ctx, float dt)
{
    m_time += dt;
    ++m_frames;
    if (!ctx.world || !ctx.player || !ctx.inventory || !ctx.entities) return;
    m_hitStop = std::max(0.0f, m_hitStop - dt);
    m_noArrowToast = std::max(0.0f, m_noArrowToast - dt);
    m_calm += dt;

    const ItemStack& sel = ctx.inventory->Selected();
    const ItemId held = sel.Empty() ? ITEM_NONE : sel.id;
    if (held != m_lastHeld)
    {
        if (!m_swingFrozen) m_swingT = -1.0f;
        m_swingQueued = false;
        m_combo = 0;
        m_drawing = false;
        m_lastHeld = held;
    }

    if (ctx.input && ctx.input->keyPressed['G'] && ctx.ui && !ctx.ui->IsOpen() && m_time - m_gearClosed > 0.25f) OpenGear(ctx, false);

    UpdateDodge(ctx, dt);
    UpdateSword(ctx, dt);
    UpdateBow(ctx, dt);
    UpdateArrows(ctx, dt);
    UpdateShots(ctx, dt);
    UpdateFx(ctx, dt);

    // Charms that work every frame.
    if (HasCharm(CharmEffect::Wing) && m_dodgeT < 0.0f && !m_drawing) ctx.player->SetSpeedMultiplier(1.12f);
    if (HasCharm(CharmEffect::Star) && m_calm > 6.0f && ctx.stats && ctx.stats->health < ctx.stats->maxHealth && !ctx.stats->fainted)
        ctx.game->HealPlayer(1.0f * dt);

    // Music / ambience: how close the nearest hunting mob is.
    if (ctx.mood)
    {
        const Vec3 pp = ctx.player->Position();
        float danger = 0.0f;
        for (const Mob* m : Mob::Registry())
            if (m->aggro && m->Hostile()) danger = std::max(danger, 1.0f - Length(m->pos - pp) / 22.0f);
        ctx.mood->danger = std::max(ctx.mood->danger, danger);
    }

    UpdateSpawning(ctx, dt);
    RunDebug(ctx);
}

void CombatSystem::OnEvent(GameContext& ctx, const GameEvent& e)
{
    (void)ctx;
    if (e.type == GameEventType::PlayerHurt || e.type == GameEventType::PlayerFainted)
    {
        m_calm = 0.0f;
        if (e.type == GameEventType::PlayerFainted)
        {
            m_drawing = false;
            m_dodgeT = -1.0f;
        }
    }
}

// ============================================================================================== rendering
void CombatSystem::CollectRender(const GameContext& ctx, RenderList& out)
{
    if (!ctx.player || !ctx.game) return;
    DrawDecals(ctx, out);
    DrawProjectiles(ctx, out);
    DrawSwingArc(ctx, out);
    DrawBowDraw(ctx, out);
    for (const Flash& f : m_flashes)
    {
        if (f.life <= 0.0f) continue;
        const float k = f.life / std::max(1e-4f, f.maxLife);
        PointLight l;
        l.pos[0] = f.pos.x, l.pos[1] = f.pos.y, l.pos[2] = f.pos.z;
        l.radius = f.radius;
        for (int i = 0; i < 3; ++i) l.color[i] = f.color[i] * k;
        out.lights.push_back(l);
    }
}

namespace
{
// Flat ground decals (translucent, glowing): a ring with a filling disc, and a lane with a filling bar + chevrons.
constexpr uint8_t DECAL = BOX_NO_SHADOW | BOX_EMISSIVE;

void DecalRing(RenderList& out, const Vec3& c, float r, float p, uint32_t rgb, float pulse)
{
    const int segs = std::clamp(static_cast<int>(r * 14.0f), 18, 48);
    const float arc = 2.0f * PI * r / static_cast<float>(segs);
    const uint32_t rim = BoxColor(rgb, static_cast<uint32_t>(170 + 60 * pulse));
    const uint8_t em = static_cast<uint8_t>(110 + 120 * pulse);
    for (int i = 0; i < segs; ++i)
    {
        const float a = (static_cast<float>(i) + 0.5f) / static_cast<float>(segs) * 2.0f * PI;
        const Vec3 tan(std::cos(a), 0.0f, -std::sin(a)), rad(std::sin(a), 0.0f, std::cos(a));
        out.boxes.push_back(AxisBox(c + rad * r, tan * (arc * 1.04f), Vec3(0, 0.02f, 0), rad * 0.11f, rim, DECAL, em));
        if (p > 0.02f)
            out.boxes.push_back(AxisBox(c + rad * (r * p) + Vec3(0, 0.004f, 0), tan * (arc * p * 1.06f), Vec3(0, 0.02f, 0), rad * 0.07f,
                                        BoxColor(rgb, 200), DECAL, 160));
    }
    // soft fill: horizontal strips approximating the disc
    const int strips = std::clamp(static_cast<int>(r * 4.0f), 5, 14);
    const float h = 2.0f * r / static_cast<float>(strips);
    const uint32_t fill = BoxColor(rgb, static_cast<uint32_t>(40 + 50 * p));
    for (int i = 0; i < strips; ++i)
    {
        const float z = -r + (static_cast<float>(i) + 0.5f) * h;
        const float wdt = 2.0f * std::sqrt(std::max(0.0f, r * r - z * z)) * 0.96f;
        out.boxes.push_back(AxisBox(c + Vec3(0, -0.006f, z), Vec3(wdt, 0, 0), Vec3(0, 0.01f, 0), Vec3(0, 0, h * 0.999f), fill, DECAL, 40));
    }
}

void DecalLane(RenderList& out, const Vec3& start, const Vec3& dir, float len, float width, float p, uint32_t rgb, float pulse)
{
    const Vec3 f = Normalize(Vec3(dir.x, 0.0f, dir.z));
    const Vec3 r(f.z, 0.0f, -f.x);
    const uint32_t rim = BoxColor(rgb, static_cast<uint32_t>(170 + 60 * pulse));
    const uint8_t em = static_cast<uint8_t>(110 + 120 * pulse);
    out.boxes.push_back(AxisBox(start + f * (len * 0.5f), r * width, Vec3(0, 0.01f, 0), f * len, BoxColor(rgb, static_cast<uint32_t>(45 + 45 * p)), DECAL, 40));
    if (p > 0.02f)
        out.boxes.push_back(AxisBox(start + f * (len * p * 0.5f) + Vec3(0, 0.004f, 0), r * (width * 0.7f), Vec3(0, 0.012f, 0), f * (len * p),
                                    BoxColor(rgb, 150), DECAL, 120));
    for (int s = -1; s <= 1; s += 2)
        out.boxes.push_back(AxisBox(start + f * (len * 0.5f) + r * (width * 0.5f * s) + Vec3(0, 0.006f, 0), r * 0.09f, Vec3(0, 0.02f, 0), f * len, rim, DECAL, em));
    out.boxes.push_back(AxisBox(start + f * len + Vec3(0, 0.006f, 0), r * width, Vec3(0, 0.02f, 0), f * 0.1f, rim, DECAL, em));
    // chevrons pointing along the lane
    const int n = std::max(1, static_cast<int>(len / 1.3f));
    for (int i = 0; i < n; ++i)
    {
        const Vec3 c = start + f * (len * (static_cast<float>(i) + 0.7f) / static_cast<float>(n)) + Vec3(0, 0.008f, 0);
        for (int s = -1; s <= 1; s += 2)
        {
            const Vec3 arm = Normalize(r * static_cast<float>(s) - f);
            out.boxes.push_back(AxisBox(c + arm * (width * 0.18f), arm * (width * 0.36f), Vec3(0, 0.02f, 0), Normalize(Cross(Vec3(0, 1, 0), arm)) * 0.08f, rim, DECAL, em));
        }
    }
}
} // namespace

void CombatSystem::DrawDecals(const GameContext& ctx, RenderList& out) const
{
    const Vec3 eye = ctx.game->EyePosition();
    for (const Mob* m : Mob::Registry())
    {
        if (!m->alive || !m->def || m->sleeping) continue;
        const bool tele = m->state == MobState::Telegraph;
        const bool atk = m->state == MobState::Attack;
        if (!tele && !atk) continue;
        if (Length(m->pos - eye) > 64.0f) continue;
        const MobDef& d = *m->def;
        const float p = tele ? m->TelegraphProgress() : 1.0f;
        const float pulse = 0.5f + 0.5f * std::sin(m->anim * (p > 0.7f ? 26.0f : 12.0f));
        // Danger colour: warm coral, tinted by the element so a fire / crystal / void attack reads at a glance.
        uint32_t rgb = 0xFF5A46;
        if (d.element == 1) rgb = 0xFF7A28;
        else if (d.element == 3) rgb = 0x50D8FF;
        else if (d.element == 4) rgb = 0xC070FF;
        switch (d.attack)
        {
        case MobAttack::Hop:
            if (tele || (atk && !m->hitPlayer)) DecalRing(out, m->target + Vec3(0, 0.03f, 0), d.area, p, rgb, pulse);
            break;
        case MobAttack::Slam:
        case MobAttack::Pulse:
            if (tele || (atk && m->stateTime < 0.12f)) DecalRing(out, m->attackStart + Vec3(0, 0.03f, 0), d.area, p, rgb, pulse);
            break;
        case MobAttack::Blink:
            if (tele && m->blinked)
            {
                const float half = d.telegraph * 0.42f;
                DecalRing(out, m->target + Vec3(0, 0.03f, 0), d.area, Saturate((m->stateTime - half) / (d.telegraph - half)), rgb, pulse);
            }
            else if (atk && m->stateTime < 0.12f)
                DecalRing(out, m->target + Vec3(0, 0.03f, 0), d.area, 1.0f, rgb, pulse);
            break;
        case MobAttack::Lunge:
            if (tele || atk)
            {
                // Flyers lunge too: paint the lane on the ground under the start point.
                Vec3 s = m->attackStart;
                int y = FloorToInt(s.y + 0.2f);
                for (int i = 0; i < 8 && !IsSolidBlockAt(*ctx.world, FloorToInt(s.x), y - 1, FloorToInt(s.z)); ++i) --y;
                if (IsSolidBlockAt(*ctx.world, FloorToInt(s.x), y - 1, FloorToInt(s.z))) s.y = static_cast<float>(y);
                DecalLane(out, s + Vec3(0, 0.03f, 0), m->aimDir, d.area + d.radius, 1.3f, p, rgb, pulse);
            }
            break;
        case MobAttack::Dive:
            if (tele)
            {
                const Vec3 ground(m->attackStart.x, m->target.y - 0.87f, m->attackStart.z);
                const Vec3 end = m->target + m->aimDir * 3.0f;
                const Vec3 flat(end.x - ground.x, 0.0f, end.z - ground.z);
                DecalLane(out, ground, flat, std::max(1.0f, HLen(flat)), 1.2f, p, rgb, pulse);
                DecalRing(out, Vec3(m->target.x, m->target.y - 0.87f, m->target.z), 0.8f, p, rgb, pulse);
            }
            break;
        case MobAttack::Beam:
            if (tele)
            {
                // Thin flickering aim line, then the beam itself (drawn with the projectiles).
                const Vec3 a = m->Center();
                Vec3 b = a + m->aimDir * (d.range * 1.35f);
                const float len = Length(b - a);
                for (float t = 0.5f; t < len; t += 0.25f)
                {
                    const Vec3 q = a + m->aimDir * t;
                    if (IsSolidBlockAt(*ctx.world, FloorToInt(q.x), FloorToInt(q.y), FloorToInt(q.z)))
                    {
                        b = q;
                        break;
                    }
                }
                const float w = 0.03f + 0.06f * p;
                out.boxes.push_back(SpanBox(a, b, w, BoxColor(rgb, static_cast<uint32_t>(90 + 120 * pulse * p)), DECAL, static_cast<uint8_t>(120 + 120 * p)));
                DecalRing(out, Vec3(m->target.x, m->target.y - 0.87f, m->target.z), 0.7f, p, rgb, pulse);
            }
            break;
        case MobAttack::Shoot:
            if (tele) DecalRing(out, Vec3(m->target.x, m->target.y - 0.87f, m->target.z), 0.6f, p, rgb, pulse);
            break;
        }
    }
}

void CombatSystem::DrawProjectiles(const GameContext& ctx, RenderList& out) const
{
    const Vec3 eye = ctx.game->EyePosition();
    for (const Arrow& a : m_arrows)
    {
        if (!a.active || Length(a.pos - eye) > 96.0f) continue;
        const Vec3 f = Normalize(a.vel);
        const Vec3 tail = a.pos - f * 0.75f;
        const float fade = a.stuck ? Saturate(a.life) : 1.0f;
        const uint32_t alpha = static_cast<uint32_t>(255.0f * fade);
        const uint8_t fl = fade < 0.99f ? BOX_NO_SHADOW : BOX_NONE;
        out.boxes.push_back(SpanBox(tail, a.pos - f * 0.1f, 0.045f, RGBA8(150, 104, 60, alpha), fl));
        out.boxes.push_back(SpanBox(a.pos - f * 0.12f, a.pos, 0.07f, RGBA8(186, 190, 200, alpha), fl));
        out.boxes.push_back(SpanBox(tail - f * 0.02f, tail + f * 0.16f, 0.1f, RGBA8(244, 240, 232, alpha), static_cast<uint8_t>(fl | BOX_NO_SHADOW)));
        if (a.crit && !a.stuck) out.boxes.push_back(SpanBox(tail, a.pos, 0.09f, RGBA8(255, 226, 120, 90), DECAL, 200));
    }
    int lights = 0;
    for (const Shot& s : m_shots)
    {
        if (!s.active || Length(s.pos - eye) > 96.0f) continue;
        const float spin = m_time * 6.0f;
        const Mat34 m = Mat34::Translate(s.pos) * Mat34::RotateY(spin) * Mat34::RotateX(spin * 0.7f);
        RenderBox& core = PushBox(out.boxes, m, Vec3(), Vec3(1, 1, 1) * (s.radius * 1.1f), BoxColor(s.kind == 1 ? 0xFFE080 : 0xFFFFFF), DECAL);
        core.emissive = 255;
        core.pixelDensity = 0.0f;
        RenderBox& halo = PushBox(out.boxes, Mat34::Translate(s.pos) * Mat34::RotateY(-spin), Vec3(), Vec3(1, 1, 1) * (s.radius * 2.0f), BoxColor(s.rgb, 120), DECAL);
        halo.emissive = 160;
        halo.pixelDensity = 0.0f;
        if (lights++ < 6)
        {
            PointLight l;
            l.pos[0] = s.pos.x, l.pos[1] = s.pos.y, l.pos[2] = s.pos.z;
            l.radius = 5.0f;
            float c[4];
            LinearColor(s.rgb, c, 2.2f);
            l.color[0] = c[0], l.color[1] = c[1], l.color[2] = c[2];
            l.flicker = s.kind == 1 ? 0.4f : 0.0f;
            out.lights.push_back(l);
        }
    }
    for (const BeamFx& b : m_beams)
    {
        if (!b.active) continue;
        const float k = b.life / std::max(1e-4f, b.maxLife);
        out.boxes.push_back(SpanBox(b.a, b.b, 0.32f * k + 0.05f, BoxColor(b.rgb, 140), DECAL, 200));
        out.boxes.push_back(SpanBox(b.a, b.b, 0.1f * k + 0.03f, RGBA8(255, 255, 255, 230), DECAL, 255));
        PointLight l;
        const Vec3 mid = (b.a + b.b) * 0.5f;
        l.pos[0] = mid.x, l.pos[1] = mid.y, l.pos[2] = mid.z;
        l.radius = 7.0f;
        float c[4];
        LinearColor(b.rgb, c, 3.0f * k);
        l.color[0] = c[0], l.color[1] = c[1], l.color[2] = c[2];
        out.lights.push_back(l);
    }
}

void CombatSystem::DrawSwingArc(const GameContext& ctx, RenderList& out) const
{
    if (m_swingT < 0.0f) return;
    const float p = Saturate(m_swingT / std::max(0.05f, m_swingDur));
    // The blade tip sweeps during the active part; the trail lingers and fades over the recovery.
    const float head = SmoothStep(0.12f, 0.5f, p);
    const float fade = 1.0f - SmoothStep(0.5f, 0.95f, p);
    if (fade <= 0.01f || head <= 0.0f) return;
    const ItemStack& st = ctx.inventory->Selected();
    const int tier = st.Empty() ? 0 : Items::Get(st.id).toolTier;
    const uint32_t tint = Cozy::ToolMaterialColor(tier);
    const uint32_t tr = tint & 255, tg = (tint >> 8) & 255, tb = (tint >> 16) & 255;

    // View space: +X right, +Y up, +Z forward.
    Vec3 C(0.08f, -0.1f, 0.3f), X(1, 0, 0), Z(0, 0, 1);
    float a0 = 1.25f, a1 = -1.15f, R = 0.78f;
    if (m_combo == 0) // diagonal, upper right -> lower left
        X = Vec3(std::cos(0.45f), std::sin(0.45f), 0.0f);
    else if (m_combo == 1) // left -> right, rising
        X = Vec3(std::cos(-0.25f), std::sin(-0.25f), 0.0f), a0 = -1.2f, a1 = 1.2f;
    else // overhead chop
        X = Vec3(0.12f, 1.0f, 0.0f), a0 = 1.35f, a1 = -0.95f, R = 0.85f, C = Vec3(0.02f, -0.05f, 0.28f);
    X = Normalize(X);
    // Tilt the sweep plane off the view axis so the arc reads as a crescent instead of an edge-on streak.
    Z = Normalize(Z + Normalize(Vec3(-X.y, X.x, 0.0f)) * 0.55f);
    auto P = [&](float a) { return C + X * (std::sin(a) * R) + Z * (std::cos(a) * R); };
    const float aHead = a0 + (a1 - a0) * head;
    const float span = 1.3f;
    const float aTail = a0 + (a1 - a0) * std::max(0.0f, head - span / std::fabs(a1 - a0));
    const int segs = 14;
    const Vec3 nrm = Normalize(Cross(X, Z));
    const uint8_t flags = BOX_VIEW_SPACE | BOX_NO_SHADOW | BOX_EMISSIVE;
    for (int i = 0; i < segs; ++i)
    {
        const float u0 = static_cast<float>(i) / static_cast<float>(segs), u1 = static_cast<float>(i + 1) / static_cast<float>(segs);
        const float b0 = aTail + (aHead - aTail) * u0, b1 = aTail + (aHead - aTail) * u1;
        const Vec3 q0 = P(b0), q1 = P(b1);
        const Vec3 mid = (q0 + q1) * 0.5f;
        const Vec3 radial = Normalize(mid - C);
        const float k = u1 * u1 * fade; // brighter towards the blade
        const float w = 0.03f + 0.16f * u1;
        const Vec3 tng = q1 - q0;
        out.boxes.push_back(AxisBox(mid - radial * (w * 0.4f), tng * 1.05f, radial * w, nrm * 0.006f,
                                    RGBA8(tr, tg, tb, static_cast<uint32_t>(150.0f * k)), flags, 140));
        out.boxes.push_back(AxisBox(mid - radial * 0.01f, tng * 1.05f, radial * (w * 0.3f), nrm * 0.008f,
                                    RGBA8(255, 252, 236, static_cast<uint32_t>(230.0f * k)), flags, 220));
    }
    // A bright ghost of the blade at the head of the arc while it is moving.
    if (p > 0.1f && p < 0.55f)
    {
        const Vec3 tip = P(aHead), radial = Normalize(tip - C);
        out.boxes.push_back(AxisBox(tip - radial * (R * 0.35f), radial * (R * 0.7f), Normalize(Cross(nrm, radial)) * 0.035f, nrm * 0.012f,
                                    RGBA8(255, 250, 230, 150), flags, 200));
    }
}

void CombatSystem::DrawBowDraw(const GameContext& ctx, RenderList& out) const
{
    (void)ctx;
    if (!m_drawing) return;
    const float pull = Ease01(m_draw);
    const Vec3 tip(0.1f, -0.12f, 0.95f - 0.22f * pull), tail(0.1f, -0.16f, 0.3f - 0.22f * pull);
    const uint8_t flags = BOX_VIEW_SPACE | BOX_NO_SHADOW;
    out.boxes.push_back(SpanBox(tail, tip, 0.018f, RGBA8(150, 104, 60), flags));
    out.boxes.push_back(SpanBox(tip - Normalize(tip - tail) * 0.06f, tip, 0.03f, RGBA8(186, 190, 200), flags));
    out.boxes.push_back(SpanBox(tail, tail + Normalize(tip - tail) * 0.1f, 0.04f, RGBA8(244, 240, 232), flags));
    if (m_draw >= 1.0f)
    {
        const float pulse = 0.6f + 0.4f * std::sin(m_time * 14.0f);
        out.boxes.push_back(SpanBox(tip - Normalize(tip - tail) * 0.08f, tip + Normalize(tip - tail) * 0.02f, 0.06f,
                                    RGBA8(255, 226, 120, static_cast<uint32_t>(160 * pulse)), static_cast<uint8_t>(flags | BOX_EMISSIVE), 230));
    }
}

// ============================================================================================== HUD
namespace
{
struct Projector
{
    Vec3 eye, fwd, right, up;
    float tanHalf = 1.0f, aspect = 1.0f, w = 1.0f, h = 1.0f;
    bool Project(const Vec3& p, float& sx, float& sy) const
    {
        const Vec3 d = p - eye;
        const float z = Dot(d, fwd);
        if (z < 0.2f) return false;
        const float nx = Dot(d, right) / (z * tanHalf * aspect), ny = Dot(d, up) / (z * tanHalf);
        if (std::fabs(nx) > 1.1f || std::fabs(ny) > 1.1f) return false;
        sx = (nx * 0.5f + 0.5f) * w;
        sy = (0.5f - ny * 0.5f) * h;
        return true;
    }
};
} // namespace

void CombatSystem::DrawHud(const GameContext& ctx, UiDrawList& ui)
{
    if (!ctx.player || !ctx.game) return;
    Projector pr;
    pr.eye = ctx.game->EyePosition();
    const float yaw = ctx.player->Yaw(), pitch = ctx.player->Pitch();
    pr.fwd = ForwardFromYawPitch(yaw, pitch);
    pr.right = Normalize(Vec3(std::cos(yaw), 0.0f, -std::sin(yaw)));
    pr.up = Cross(pr.fwd, pr.right);
    pr.tanHalf = std::tan(ctx.player->FovY() * 0.5f);
    pr.w = static_cast<float>(std::max(1, ctx.screenW));
    pr.h = static_cast<float>(std::max(1, ctx.screenH));
    pr.aspect = pr.w / pr.h;
    const float k = pr.h / 900.0f * UiUserScale();

    // ---- mob health bars (recently hit) and the targeted mob's name ----
    for (const Mob* m : Mob::Registry())
    {
        if (!m->alive || m->Dying() || !m->def) continue;
        const bool show = m->hpBarTimer > 0.0f || m->highlighted;
        if (!show || Length(m->pos - pr.eye) > 28.0f) continue;
        float sx, sy;
        if (!pr.Project(m->pos + Vec3(0.0f, m->height * m->def->scale + 0.45f, 0.0f), sx, sy)) continue;
        const float a = m->highlighted ? 1.0f : Saturate(m->hpBarTimer / 0.6f);
        const float bw = 64.0f * k, bh = 7.0f * k;
        const float f = Saturate(m->health / std::max(1.0f, m->maxHealth));
        auto alpha = [&](uint32_t c, float x) { return (c & 0x00FFFFFFu) | (static_cast<uint32_t>(static_cast<float>(c >> 24) * x) << 24); };
        ui.Rect(sx - bw * 0.5f - 2.0f * k, sy - 2.0f * k, bw + 4.0f * k, bh + 4.0f * k, alpha(RGBA8(40, 26, 20, 200), a), 4.0f * k);
        const uint32_t top = f > 0.5f ? RGBA8(140, 220, 110) : (f > 0.25f ? RGBA8(250, 210, 90) : RGBA8(240, 110, 90));
        ui.Rect(sx - bw * 0.5f, sy, bw * f, bh, alpha(top, a), 3.0f * k, 0, 0, alpha(ShadeColor(top, 0.75f), a));
        if (m->highlighted)
        {
            char buf[64];
            std::snprintf(buf, sizeof(buf), "%s  Lv %d", m->def->name, static_cast<int>(m->level));
            ui.Text(sx, sy - 14.0f * k, buf, 1.5f * k, RGBA8(255, 246, 224), 1, 0xA0000000u);
        }
    }

    // ---- floating damage numbers ----
    for (const Number& n : m_numbers)
    {
        if (!n.active) continue;
        float sx, sy;
        if (!pr.Project(n.pos, sx, sy)) continue;
        const float maxLife = n.crit ? 1.2f : 0.95f;
        const float age = maxLife - n.life;
        const float a = Saturate(n.life / 0.35f);
        const float pop = 1.0f + 0.5f * std::max(0.0f, 1.0f - age / 0.12f);
        char buf[32];
        std::snprintf(buf, sizeof(buf), n.crit ? "%d!" : "%d", std::max(1, static_cast<int>(std::lround(n.value))));
        const uint32_t col = n.player ? RGBA8(255, 120, 110) : (n.crit ? RGBA8(255, 214, 90) : RGBA8(255, 252, 240));
        const uint32_t ca = (col & 0x00FFFFFFu) | (static_cast<uint32_t>(255.0f * a) << 24);
        ui.Text(sx, sy, buf, (n.crit ? 3.4f : 2.5f) * k * pop, ca, 1, static_cast<uint32_t>(170.0f * a) << 24);
    }

    // ---- bow draw meter under the crosshair ----
    if (m_drawing)
    {
        const float bw = 84.0f * k, bh = 6.0f * k, x = pr.w * 0.5f - bw * 0.5f, y = pr.h * 0.5f + 26.0f * k;
        ui.Rect(x - 2.0f * k, y - 2.0f * k, bw + 4.0f * k, bh + 4.0f * k, RGBA8(40, 26, 20, 170), 4.0f * k);
        const bool full = m_draw >= 1.0f;
        ui.Rect(x, y, bw * m_draw, bh, full ? RGBA8(255, 214, 90) : RGBA8(240, 234, 214), 3.0f * k);
    }
}

// ============================================================================================== save
void CombatSystem::Save(SaveWriter& w) const
{
    w.U8(1);
    w.Str(m_outfit != ITEM_NONE ? Items::Get(m_outfit).key : std::string());
    w.Str(m_charms[0] != ITEM_NONE ? Items::Get(m_charms[0]).key : std::string());
    w.Str(m_charms[1] != ITEM_NONE ? Items::Get(m_charms[1]).key : std::string());
    w.I32(static_cast<int32_t>(m_kills.size()));
    for (const auto& [k, n] : m_kills)
    {
        w.Str(k);
        w.I32(n);
    }
}

void CombatSystem::Load(SaveReader& r, GameContext& ctx)
{
    (void)ctx;
    const uint8_t version = r.U8();
    if (version < 1) return;
    auto item = [](const std::string& key) { return key.empty() ? ITEM_NONE : Items::Find(key); };
    m_outfit = item(r.Str());
    m_charms[0] = item(r.Str());
    m_charms[1] = item(r.Str());
    m_kills.clear();
    const int n = r.I32();
    for (int i = 0; i < n && r.Ok(); ++i)
    {
        std::string k = r.Str();
        m_kills[k] = r.I32();
    }
}

// ============================================================================================== debug
Vec3 CombatSystem::DebugGround(GameContext& ctx, float x, float z, float y) const
{
    const World& w = *ctx.world;
    const int bx = FloorToInt(x), bz = FloorToInt(z);
    int yy = FloorToInt(y);
    for (int i = 0; i < 8 && IsSolidBlockAt(w, bx, yy, bz); ++i) ++yy; // start in the air
    for (int i = 0; i < 48; ++i, --yy)
        if (IsSolidBlockAt(w, bx, yy - 1, bz)) return Vec3(x, static_cast<float>(yy), z);
    return Vec3(x, y - 1.6f, z);
}

void CombatSystem::RunDebug(GameContext& ctx)
{
    if (!m_spawnEnvDone && m_frames > 4 && std::getenv("VOXEL_SPAWN"))
    {
        const Vec3 p = ctx.player->Position();
        if (ctx.world->IsBlockLoaded(FloorToInt(p.x), FloorToInt(p.z)))
        {
            m_spawnEnvDone = true;
            DebugSpawnEnv(ctx);
        }
    }
    if (m_demo == 3 && m_demoTarget)
    {
        // Swing demo: keep the sparks and numbers coming on the target.
        m_demoFx -= ctx.dt;
        Entity* e = ctx.entities->Get(m_demoTarget);
        if (e && m_demoFx <= 0.0f)
        {
            m_demoFx = 0.22f;
            const bool crit = Rnd() < 0.3f;
            HitEntity(ctx, *e, PlayerAttackDamage(ctx) * (crit ? 1.75f : 1.0f) * (0.9f + 0.2f * Rnd()), 0.0f, ctx.player->Position(), crit, 0xFFF0C8);
            m_hitStop = 0.0f;
        }
    }
    if (m_debugDone || m_demo == 0 || m_frames < 4) return;
    const Vec3 pp = ctx.player->Position();
    if (!ctx.world->IsBlockLoaded(FloorToInt(pp.x), FloorToInt(pp.z))) return;
    m_debugDone = true;

    const Vec3 eye = ctx.game->EyePosition();
    const float yaw = ctx.player->Yaw();
    const Vec3 fwd(std::sin(yaw), 0.0f, std::cos(yaw));
    const bool underground = ctx.dimension == Dimension::Surface && ctx.region == Region::Caves;
    const auto [rules, n] = RosterFor(ctx.dimension, underground);
    std::vector<const char*> roster;
    for (int i = 0; i < n; ++i)
        if (std::find_if(roster.begin(), roster.end(), [&](const char* k) { return std::strcmp(k, rules[i].key) == 0; }) == roster.end())
            roster.push_back(rules[i].key);
    if (ctx.dimension == Dimension::Magma) roster.push_back("magma_slimelet");
    const float level = DepthLevel(ctx, pp);
    // A high camera looking down (--cam) would leave mobs at the usual few metres out of view: put them where the
    // crosshair meets the ground (marched along the view ray).
    auto demoDist = [&](float base) {
        const Vec3 g = DebugGround(ctx, eye.x + fwd.x * base, eye.z + fwd.z * base, eye.y);
        if (eye.y - g.y < 3.5f || ctx.player->Pitch() > -0.05f) return base;
        const Vec3 dir = ctx.player->LookDir();
        for (float t = 1.0f; t < 40.0f; t += 0.25f)
        {
            const Vec3 q = eye + dir * t;
            if (IsSolidBlockAt(*ctx.world, FloorToInt(q.x), FloorToInt(q.y), FloorToInt(q.z)))
                return Clamp(HLen(q - eye) - 1.0f, base, 28.0f);
        }
        return base;
    };

    auto give = [&](const char* key, int count) {
        const ItemId id = Items::Find(key);
        if (id != ITEM_NONE) ctx.game->GiveItem(id, count, false);
        return id;
    };
    auto selectItem = [&](ItemId id) {
        for (int i = 0; i < Inventory::SLOTS; ++i)
            if (ctx.inventory->Slot(i).id == id)
            {
                if (i < Inventory::HOTBAR) ctx.inventory->Select(i);
                else ctx.inventory->Swap(i, ctx.inventory->SelectedIndex()); // full hotbar: bring it into the hand
                return;
            }
    };

    if (m_demo == 1)
    {
        const ItemId sword = give("weapon.sword.iron", 1);
        give("weapon.bow.iron", 1);
        give("ammo.arrow", 64);
        for (const char* g : {"armor.iron", "charm.ember", "charm.slime"})
            if (give(g, 1) != ITEM_NONE) Equip(ctx, Items::Find(g));
        selectItem(sword);
        const int count = static_cast<int>(roster.size()) + 1;
        const float base = demoDist(8.0f), spread = 0.45f * 8.0f / base;
        for (int i = 0; i < count; ++i)
        {
            const float a = yaw + (static_cast<float>(i) - static_cast<float>(count - 1) * 0.5f) * spread;
            const float dist = base + 2.0f * static_cast<float>(i % 2);
            const Vec3 g = DebugGround(ctx, eye.x + std::sin(a) * dist, eye.z + std::cos(a) * dist, eye.y);
            if (Mob* m = dynamic_cast<Mob*>(SpawnMob(ctx, roster[static_cast<size_t>(i) % roster.size()], g, level)))
            {
                m->yaw = std::atan2(pp.x - g.x, pp.z - g.z);
                m->despawnDistance = 400.0f;
                std::fprintf(stderr, "[combat] demo: %s at %.1f %.1f %.1f\n", m->def->key, m->pos.x, m->pos.y, m->pos.z);
            }
        }
        std::fprintf(stderr, "[combat] demo: gear given, %d mobs spawned (level %.1f)\n", count, level);
    }
    else if (m_demo == 2)
    {
        const int count = static_cast<int>(roster.size());
        const float base = demoDist(6.5f), spread = 0.55f * 6.5f / base;
        for (int i = 0; i < count; ++i)
        {
            const float a = yaw + (static_cast<float>(i) - static_cast<float>(count - 1) * 0.5f) * spread;
            const float dist = base + 1.0f * static_cast<float>(i % 2);
            const Vec3 g = DebugGround(ctx, eye.x + std::sin(a) * dist, eye.z + std::cos(a) * dist, eye.y);
            if (Mob* m = dynamic_cast<Mob*>(SpawnMob(ctx, roster[static_cast<size_t>(i)], g, level)))
            {
                m->yaw = std::atan2(pp.x - g.x, pp.z - g.z);
                const MobDef& d = *m->def;
                if (d.body == MobBody::Flyer || d.body == MobBody::Floater) m->pos.y += d.hover * 0.6f;
                m->PinState(ctx, MobState::Telegraph);
                std::fprintf(stderr, "[combat] telegraph demo: %s at %.1f %.1f %.1f\n", d.key, m->pos.x, m->pos.y, m->pos.z);
            }
        }
    }
    else if (m_demo == 3)
    {
        const ItemId sword = give("weapon.sword.crystal", 1);
        selectItem(sword);
        m_lastHeld = sword;
        const Vec3 at = eye + fwd * 2.7f;
        Vec3 g = DebugGround(ctx, at.x, at.z, eye.y);
        if (eye.y - g.y > 2.6f) g.y = eye.y - 1.2f;
        if (Mob* m = dynamic_cast<Mob*>(SpawnMob(ctx, roster[0], g, level)))
        {
            m->yaw = std::atan2(pp.x - g.x, pp.z - g.z);
            m->PinState(ctx, MobState::Hurt);
            m_demoTarget = m->id;
        }
        m_swingFrozen = true;
        m_combo = 0;
        m_swingDur = 0.36f;
        m_swingT = m_swingDur * 0.4f;
        std::fprintf(stderr, "[combat] swing demo: frozen swing, target %s\n", roster[0]);
    }
}

void CombatSystem::DebugSpawnEnv(GameContext& ctx)
{
    const char* env = std::getenv("VOXEL_SPAWN");
    if (!env) return;
    struct Item
    {
        const MobDef* d;
        std::string mode;
    };
    std::vector<Item> items;
    const std::string s = env;
    size_t i = 0;
    while (i <= s.size())
    {
        size_t j = s.find(',', i);
        if (j == std::string::npos) j = s.size();
        std::string tok = s.substr(i, j - i);
        i = j + 1;
        if (tok.empty()) continue;
        std::string mode;
        const size_t at = tok.find('@');
        if (at != std::string::npos)
        {
            mode = tok.substr(at + 1);
            tok = tok.substr(0, at);
        }
        int count = 1;
        const size_t star = tok.find('*');
        if (star != std::string::npos)
        {
            count = std::max(1, std::atoi(tok.c_str() + star + 1));
            tok = tok.substr(0, star);
        }
        const MobDef* d = FindMob(tok);
        if (!d) continue; // not a combat species (wildlife handles its own)
        for (int c = 0; c < count; ++c) items.push_back({d, mode});
    }
    if (items.empty()) return;
    const Vec3 pp = ctx.player->Position();
    const float yaw = ctx.player->Yaw();
    const char* distEnv = std::getenv("VOXEL_SPAWN_DIST");
    const float baseDist = distEnv ? static_cast<float>(std::atof(distEnv)) : 6.0f;
    const int n = static_cast<int>(items.size());
    for (int k = 0; k < n; ++k)
    {
        const float a = yaw + (static_cast<float>(k) - static_cast<float>(n - 1) * 0.5f) * (n > 6 ? 0.22f : 0.3f);
        const float dist = baseDist + 1.6f * static_cast<float>(k % 2) * baseDist / 6.0f;
        const Vec3 g = DebugGround(ctx, pp.x + std::sin(a) * dist, pp.z + std::cos(a) * dist, pp.y + 1.6f);
        Mob* m = dynamic_cast<Mob*>(SpawnMob(ctx, items[k].d->key, g, DepthLevel(ctx, g)));
        if (!m) continue;
        m->yaw = std::atan2(pp.x - g.x, pp.z - g.z);
        const MobDef& d = *items[k].d;
        if (d.body == MobBody::Flyer || d.body == MobBody::Floater) m->pos.y += d.hover * 0.6f;
        const std::string& mode = items[k].mode;
        MobState st = MobState::Idle;
        if (mode == "move" || mode == "walk") st = MobState::Chase;
        else if (mode == "telegraph") st = MobState::Telegraph;
        else if (mode == "attack") st = MobState::Attack;
        else if (mode == "hurt") st = MobState::Hurt;
        else if (mode == "death") st = MobState::Death;
        m->PinState(ctx, st);
        std::fprintf(stderr, "[combat] debug spawn %s@%s at %.1f %.1f %.1f\n", d.key, mode.empty() ? "idle" : mode.c_str(), m->pos.x, m->pos.y, m->pos.z);
    }
}
