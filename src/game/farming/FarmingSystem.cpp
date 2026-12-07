#include "game/farming/FarmingSystem.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "audio/SoundCue.h"
#include "core/Log.h"
#include "game/Game.h"
#include "game/GameState.h"
#include "game/Particles.h"
#include "game/Player.h"
#include "game/SaveFile.h"
#include "game/Weather.h"
#include "game/farming/CropModels.h"
#include "world/World.h"

REGISTER_GAME_SYSTEM(FarmingSystem, SYS_ORDER_FARMING);

namespace
{
using namespace Farm;

constexpr float kPi = 3.14159265f;
constexpr float kReach = 5.2f;
constexpr float kFineDist = 18.0f;  // beyond this only the coarse boxes of a crop are drawn
constexpr float kCullDist = 58.0f;  // crops further away are skipped (trees: kTreeCull)
constexpr float kTreeCull = 90.0f;
constexpr size_t kBoxBudget = 14000;
constexpr float kPixelDensity = 10.0f;

void Lin(uint32_t rgb, float out[4], float a = 1.0f)
{
    auto lin = [](float v) { return std::pow(v, 2.2f); };
    out[0] = lin(static_cast<float>((rgb >> 16) & 255) / 255.0f);
    out[1] = lin(static_cast<float>((rgb >> 8) & 255) / 255.0f);
    out[2] = lin(static_cast<float>(rgb & 255) / 255.0f);
    out[3] = a;
}

uint32_t GoldTint(uint32_t c, float k)
{
    const float r = static_cast<float>(c & 255), g = static_cast<float>((c >> 8) & 255), b = static_cast<float>((c >> 16) & 255);
    auto ch = [](float v) { return static_cast<uint32_t>(std::min(255.0f, std::max(0.0f, v))); };
    return ch(r + (255.0f - r) * k) | (ch(g + (212.0f - g) * k) << 8) | (ch(b + (64.0f - b) * k) << 16) | (c & 0xFF000000u);
}

// Sway strength per model kind (how much of the wind the plant takes).
float SwayFactor(ModelKind k)
{
    switch (k)
    {
    case ModelKind::Rosette: return 0.5f;
    case ModelKind::Root: return 0.7f;
    case ModelKind::Bush: return 0.5f;
    case ModelKind::Tomato: return 0.45f;
    case ModelKind::Corn: return 1.0f;
    case ModelKind::Wheat: return 1.25f;
    case ModelKind::Sunflower: return 0.8f;
    case ModelKind::Gourd: return 0.2f;
    case ModelKind::Flower: return 0.9f;
    case ModelKind::Trellis: return 0.12f;
    case ModelKind::Tree: return 0.3f;
    }
    return 0.5f;
}

float EaseOutBack(float u)
{
    const float c1 = 1.70158f, c3 = c1 + 1.0f;
    const float v = u - 1.0f;
    return 1.0f + c3 * v * v * v + c1 * v * v;
}

bool IsPlantBlock(BlockId id)
{
    const RenderType r = GetBlockInfo(id).render;
    return r == RenderType::Cross || r == RenderType::Flat;
}
} // namespace

// ---------------------------------------------------------------------------------------------- helpers
uint64_t FarmingSystem::Key(int x, int y, int z)
{
    return (static_cast<uint64_t>((x + 0x200000) & 0x3FFFFF) << 32) | (static_cast<uint64_t>((z + 0x200000) & 0x3FFFFF) << 10) |
           static_cast<uint64_t>(y & 0x3FF);
}

float FarmingSystem::Rand01()
{
    m_rng ^= m_rng << 13;
    m_rng ^= m_rng >> 17;
    m_rng ^= m_rng << 5;
    return static_cast<float>(m_rng & 0xFFFFFF) / 16777216.0f;
}

void FarmingSystem::Sync(const GameContext& ctx)
{
    if (!ctx.calendar) return;
    m_today = ctx.calendar->TotalDays();
    m_curSeasonBit = SeasonBit(ctx.calendar->season);
}

FarmingSystem::Crop* FarmingSystem::Find(Dimension d, int x, int y, int z)
{
    Field& f = Fld(d);
    auto it = f.index.find(Key(x, y, z));
    return it == f.index.end() ? nullptr : &f.crops[it->second];
}

FarmingSystem::Crop& FarmingSystem::AddCrop(Dimension d, int x, int y, int z, int type, int age, int wetDay, int quality, int flags)
{
    Field& f = Fld(d);
    Crop c;
    c.x = x, c.y = y, c.z = z;
    c.type = static_cast<int16_t>(type);
    c.age = static_cast<int16_t>(age);
    c.wetDay = wetDay;
    c.quality = static_cast<uint8_t>(quality);
    c.flags = static_cast<uint8_t>(flags);
    c.hash = static_cast<uint8_t>((static_cast<uint32_t>(x) * 73856093u ^ static_cast<uint32_t>(z) * 19349663u ^ static_cast<uint32_t>(y) * 83492791u) >> 7);
    f.index[Key(x, y, z)] = static_cast<uint32_t>(f.crops.size());
    f.crops.push_back(c);
    return f.crops.back();
}

void FarmingSystem::RemoveCrop(Dimension d, uint64_t key)
{
    Field& f = Fld(d);
    auto it = f.index.find(key);
    if (it == f.index.end()) return;
    const uint32_t idx = it->second;
    f.index.erase(it);
    if (idx + 1 != f.crops.size())
    {
        f.crops[idx] = f.crops.back();
        const Crop& moved = f.crops[idx];
        f.index[Key(moved.x, moved.y, moved.z)] = idx;
    }
    f.crops.pop_back();
    if (m_hasTarget && m_target == key) m_hasTarget = false;
}

bool FarmingSystem::Ripe(const Crop& c, uint8_t seasonBit) const
{
    if (c.flags & CF_WITHERED) return false;
    const CropDef& def = Crops()[static_cast<size_t>(c.type)];
    if (def.tree) return c.age >= def.days && m_today >= c.wetDay && ((c.flags & CF_ALWAYS_RIPE) || (def.seasons & seasonBit));
    return c.age >= def.days;
}

int FarmingSystem::StageOf(const Crop& c) const
{
    const CropDef& def = Crops()[static_cast<size_t>(c.type)];
    if (def.tree)
    {
        if (c.age >= def.days) return Ripe(c, m_curSeasonBit) ? 4 : 3;
        if (c.age * 2 >= def.days) return 2;
        if (c.age * 4 >= def.days) return 1;
        return 0;
    }
    if (c.age <= 0) return 0;
    if (c.age >= def.days) return 4;
    int s = 1 + (c.age - 1) * 3 / std::max(1, def.days - 1);
    if (c.flags & CF_REGROWING) s = std::max(s, 3);
    return std::min(s, 3);
}

int FarmingSystem::AgeForStage(int type, int stage) const
{
    const CropDef& def = Crops()[static_cast<size_t>(type)];
    if (stage <= 0) return 0;
    if (stage >= 4 || (def.tree && stage >= 3)) return def.days;
    for (int a = 1; a < def.days; ++a)
    {
        Crop c;
        c.type = static_cast<int16_t>(type);
        c.age = static_cast<int16_t>(a);
        if (StageOf(c) >= stage) return a;
    }
    return def.days - 1;
}

// ---------------------------------------------------------------------------------------------- lifecycle
void FarmingSystem::RegisterContent()
{
    RegisterCropContent();
}

void FarmingSystem::Init(GameContext& ctx)
{
    (void)ctx;
    for (int b = 1; b < static_cast<int>(BlockId::Count); ++b)
    {
        const BlockInfo& bi = GetBlockInfo(static_cast<BlockId>(b));
        std::string n;
        for (const char* p = bi.name; *p; ++p) n += static_cast<char>(*p >= 'A' && *p <= 'Z' ? *p - 'A' + 'a' : *p);
        const bool grass = n.size() >= 5 && n.compare(n.size() - 5, 5, "grass") == 0;
        m_plantable[b] = bi.render == RenderType::Opaque && (n == "dirt" || n == "podzol" || (grass && n.find("snow") == std::string::npos));
    }
}

void FarmingSystem::OnNewGame(GameContext& ctx)
{
    // A starter pack (also stops the ToolsSystem from handing out its own seeds).
    const struct { const char* id; int n; } pack[] = {{"strawberry", 6}, {"carrot", 6}, {"lettuce", 6}, {"radish", 4}, {"tulip", 3}};
    for (const auto& p : pack)
        for (const CropDef& c : Crops())
            if (!std::strcmp(c.id, p.id)) ctx.inventory->Add(c.seedItem, p.n);
    Sync(ctx);
    for (Field& f : m_fields)
    {
        f.crops.clear();
        f.index.clear();
    }
    m_pops.clear();
    m_popping.clear();
}

void FarmingSystem::OnDimensionChanged(GameContext& ctx)
{
    (void)ctx;
    m_hasTarget = false;
    m_scanCursor = 0;
    m_pops.clear();
}

// ---------------------------------------------------------------------------------------------- events
void FarmingSystem::OnEvent(GameContext& ctx, const GameEvent& e)
{
    Sync(ctx);
    switch (e.type)
    {
    case GameEventType::CropWatered:
        if (Crop* c = Find(ctx.dimension, static_cast<int>(std::lround(e.x)), static_cast<int>(std::lround(e.y)), static_cast<int>(std::lround(e.z))))
        {
            c->wetDay = m_today;
            c->flags &= static_cast<uint8_t>(~CF_STALE);
        }
        break;
    case GameEventType::DayStarted: GrowDay(ctx); break;
    case GameEventType::SeasonStarted:
    {
        const uint8_t bit = static_cast<uint8_t>(1u << (e.id & 3));
        int withered = 0;
        for (Field& f : m_fields)
            for (Crop& c : f.crops)
            {
                const CropDef& def = Crops()[static_cast<size_t>(c.type)];
                if (def.tree || (c.flags & CF_WITHERED) || (def.seasons & bit)) continue;
                c.flags |= CF_WITHERED;
                ++withered;
            }
        if (withered > 0) ctx.Toast("The season changed... some crops withered", 0xFFB8A078u);
        break;
    }
    default: break;
    }
}

void FarmingSystem::GrowDay(GameContext& ctx)
{
    const int today = m_today;
    const bool rainedYesterday = m_rainDay == today - 1;
    const Vec3 pp = ctx.player->Position();
    int grown = 0;
    for (int d = 0; d < static_cast<int>(Dimension::Count); ++d)
    {
        const bool cur = d == static_cast<int>(ctx.dimension);
        for (Crop& c : m_fields[d].crops)
        {
            const CropDef& def = Crops()[static_cast<size_t>(c.type)];
            bool grew = false;
            if (def.tree)
            {
                if (c.age < def.days)
                {
                    ++c.age;
                    grew = true;
                }
            }
            else if (!(c.flags & CF_WITHERED) && c.age < def.days)
            {
                bool wet = c.wetDay >= today - 1;
                if (!wet && d == static_cast<int>(Dimension::Surface) && rainedYesterday)
                    wet = !cur || !ctx.world->IsBlockLoaded(c.x, c.z) || ctx.world->GetSurfaceHeight(c.x, c.z) <= c.y + 2;
                if (wet)
                {
                    ++c.age;
                    grew = true;
                }
            }
            if (cur && !def.tree)
            {
                // The soil still reads wet until the ToolsSystem dries it: do not count that as today's watering.
                if (ctx.world->IsBlockLoaded(c.x, c.z) && ctx.world->GetBlock(c.x, c.y, c.z) == BlockId::WetFarmland) c.flags |= CF_STALE;
            }
            if (grew && cur)
            {
                const float dx = static_cast<float>(c.x) + 0.5f - pp.x, dz = static_cast<float>(c.z) + 0.5f - pp.z;
                if (dx * dx + dz * dz < 40.0f * 40.0f)
                {
                    c.pop = 1.0f;
                    m_popping.push_back(Key(c.x, c.y, c.z));
                    ++grown;
                }
            }
        }
    }
    (void)grown;
    // Day 12: warn about crops that will not survive into the next season.
    if (ctx.calendar->day == Calendar::DAYS_PER_SEASON)
    {
        const uint8_t next = static_cast<uint8_t>(1u << ((static_cast<int>(ctx.calendar->season) + 1) & 3));
        int doomed = 0;
        for (const Crop& c : Fld(ctx.dimension).crops)
        {
            const CropDef& def = Crops()[static_cast<size_t>(c.type)];
            if (!def.tree && !(c.flags & CF_WITHERED) && !(def.seasons & next)) ++doomed;
        }
        if (doomed > 0)
        {
            char buf[96];
            std::snprintf(buf, sizeof(buf), "The season ends tomorrow: %d crop%s will wither", doomed, doomed == 1 ? "" : "s");
            ctx.Toast(buf, 0xFFFFD890u);
        }
    }
}

// ---------------------------------------------------------------------------------------------- per frame
void FarmingSystem::Update(GameContext& ctx, float dt)
{
    ++m_frame;
    Sync(ctx);
    m_plantCd = std::max(0.0f, m_plantCd - dt);
    m_infoCd = std::max(0.0f, m_infoCd - dt);
    RunDemo(ctx);
    if (ctx.weather && ctx.dimension == Dimension::Surface && ctx.weather->Rain() > 0.35f) m_rainDay = m_today;

    ScanCrops(ctx);
    UpdateTarget(ctx);

    // growth / harvest pop animations
    Field& f = Fld(ctx.dimension);
    for (size_t i = 0; i < m_popping.size();)
    {
        auto it = f.index.find(m_popping[i]);
        bool done = it == f.index.end();
        if (!done)
        {
            Crop& c = f.crops[it->second];
            c.pop -= dt / 0.6f;
            if (c.pop <= 0.0f)
            {
                c.pop = 0.0f;
                done = true;
            }
        }
        if (done)
        {
            m_popping[i] = m_popping.back();
            m_popping.pop_back();
        }
        else
            ++i;
    }

    // flying harvest items
    const Vec3 target = ctx.game->EyePosition() + Vec3(0, -0.4f, 0);
    for (size_t i = 0; i < m_pops.size();)
    {
        Pop& p = m_pops[i];
        p.t += dt;
        if (p.t < 0.32f)
        {
            p.vel.y -= 14.0f * dt;
            p.pos += p.vel * dt;
        }
        else
        {
            const float u = Saturate((p.t - 0.32f) / 0.34f);
            p.pos = Lerp(p.pos, target, Saturate(dt * (4.0f + 40.0f * u * u)));
        }
        if (p.t > 0.7f)
        {
            m_pops[i] = m_pops.back();
            m_pops.pop_back();
        }
        else
            ++i;
    }
}

void FarmingSystem::Sparkle(GameContext& ctx, const Crop& c, bool strong)
{
    const CropModel& m = GetCropModel(c.type, StageOf(c), (c.flags & CF_WITHERED) != 0);
    Particle p;
    p.pos = Vec3(static_cast<float>(c.x) + 0.5f + (Rand01() - 0.5f) * 0.5f, static_cast<float>(c.y) + 1.0f + m.height * (0.3f + 0.65f * Rand01()),
                 static_cast<float>(c.z) + 0.5f + (Rand01() - 0.5f) * 0.5f);
    p.vel = Vec3((Rand01() - 0.5f) * 0.1f, 0.16f + Rand01() * 0.12f, (Rand01() - 0.5f) * 0.1f);
    const bool gold = c.quality > 0 || strong;
    p.color[0] = 1.0f, p.color[1] = gold ? 0.82f : 0.95f, p.color[2] = gold ? 0.3f : 0.7f, p.color[3] = 1.0f;
    p.size = gold ? 0.2f : 0.13f;
    p.life = p.maxLife = 1.0f + Rand01() * 0.5f;
    p.type = ParticleType::Sparkle;
    ctx.particles->Spawn(p);
}

void FarmingSystem::ScanCrops(GameContext& ctx)
{
    Field& f = Fld(ctx.dimension);
    if (f.crops.empty()) return;
    World& world = *ctx.world;
    const bool raining = ctx.weather && ctx.dimension == Dimension::Surface && ctx.weather->Rain() > 0.35f;
    const Vec3 pp = ctx.player->Position();
    for (int step = 0; step < 24 && !f.crops.empty(); ++step)
    {
        if (m_scanCursor >= f.crops.size()) m_scanCursor = 0;
        Crop& c = f.crops[m_scanCursor];
        if (!world.IsBlockLoaded(c.x, c.z))
        {
            ++m_scanCursor;
            continue;
        }
        const CropDef& def = Crops()[static_cast<size_t>(c.type)];
        const BlockId soil = world.GetBlock(c.x, c.y, c.z);
        const BlockInfo& above = GetBlockInfo(world.GetBlock(c.x, c.y + 1, c.z));
        bool gone = above.solid;
        if (def.tree) gone = gone || !GetBlockInfo(soil).solid;
        else gone = gone || (soil != BlockId::Farmland && soil != BlockId::WetFarmland);
        if (gone)
        {
            const Vec3 at(static_cast<float>(c.x) + 0.5f, static_cast<float>(c.y) + 1.2f, static_cast<float>(c.z) + 0.5f);
            float col[4];
            Lin(def.leaf, col);
            ctx.particles->SpawnBurst(ParticleType::Leaf, at, 5, col, 1.4f, 0.1f, 0.9f, 1.0f, 0.2f);
            RemoveCrop(ctx.dimension, Key(c.x, c.y, c.z));
            continue; // the swapped-in crop takes this slot
        }
        if (!def.tree)
        {
            if (soil == BlockId::Farmland) c.flags &= static_cast<uint8_t>(~CF_STALE);
            else if (!(c.flags & CF_STALE)) c.wetDay = m_today;
            if (raining && world.GetSurfaceHeight(c.x, c.z) <= c.y + 2) c.wetDay = m_today;
        }
        const float dx = static_cast<float>(c.x) + 0.5f - pp.x, dz = static_cast<float>(c.z) + 0.5f - pp.z;
        if (dx * dx + dz * dz < 26.0f * 26.0f && Ripe(c, m_curSeasonBit))
        {
            const float chance = c.quality > 0 ? 0.22f : 0.06f;
            if (Rand01() < chance) Sparkle(ctx, c, false);
        }
        ++m_scanCursor;
    }
}

// ---------------------------------------------------------------------------------------------- targeting
void FarmingSystem::UpdateTarget(GameContext& ctx)
{
    m_hasTarget = false;
    Field& f = Fld(ctx.dimension);
    if (f.crops.empty() || !ctx.game || !ctx.player) return;
    const Vec3 eye = ctx.game->EyePosition();
    const Vec3 dir = ctx.player->LookDir();
    const float blockDist = ctx.player->HasTarget() ? ctx.player->TargetDistance() : 99.0f;
    float best = kReach;
    uint64_t bestKey = 0;
    bool found = false;
    for (const Crop& c : f.crops)
    {
        const float cx = static_cast<float>(c.x) + 0.5f, cz = static_cast<float>(c.z) + 0.5f, cy = static_cast<float>(c.y) + 1.0f;
        if (std::fabs(cx - eye.x) > kReach + 1.0f || std::fabs(cz - eye.z) > kReach + 1.0f || std::fabs(cy - eye.y) > kReach + 2.5f) continue;
        const CropModel& m = GetCropModel(c.type, StageOf(c), (c.flags & CF_WITHERED) != 0);
        const float hx = Clamp(m.radius * 0.8f, 0.22f, 0.48f);
        const float h = std::max(0.22f, m.height * 0.97f);
        const float lo[3] = {cx - hx, cy, cz - hx}, hi[3] = {cx + hx, cy + h, cz + hx};
        const float o[3] = {eye.x, eye.y, eye.z}, dv[3] = {dir.x, dir.y, dir.z};
        float t0 = 0.0f, t1 = best;
        bool hit = true;
        for (int a = 0; a < 3 && hit; ++a)
        {
            if (std::fabs(dv[a]) < 1e-6f)
            {
                if (o[a] < lo[a] || o[a] > hi[a]) hit = false;
                continue;
            }
            float ta = (lo[a] - o[a]) / dv[a], tb = (hi[a] - o[a]) / dv[a];
            if (ta > tb) std::swap(ta, tb);
            t0 = std::max(t0, ta);
            t1 = std::min(t1, tb);
            if (t0 > t1) hit = false;
        }
        if (hit && t0 < best)
        {
            best = t0;
            bestKey = Key(c.x, c.y, c.z);
            found = true;
        }
    }
    if (found && best < blockDist + 0.35f)
    {
        m_hasTarget = true;
        m_target = bestKey;
        m_targetDist = best;
    }
}

// ---------------------------------------------------------------------------------------------- use
bool FarmingSystem::OnUse(GameContext& ctx, UseAction& use)
{
    Sync(ctx);
    const bool sec = use.button == 1;
    Field& f = Fld(ctx.dimension);
    const bool emptyHand = !use.stack || use.stack->Empty() || use.item == ITEM_NONE;
    const ItemDef& held = Items::Get(use.item);

    if (m_hasTarget && !use.entity)
    {
        auto it = f.index.find(m_target);
        if (it != f.index.end())
        {
            Crop& c = f.crops[it->second];
            const CropDef& def = Crops()[static_cast<size_t>(c.type)];
            if (c.flags & CF_WITHERED)
            {
                if (use.pressed) ClearWithered(ctx, c);
                return true;
            }
            if (Ripe(c, m_curSeasonBit))
            {
                if (use.pressed) Harvest(ctx, c);
                return true;
            }
            // Not ripe yet: hands and seeds never mine the soil under it; an empty RMB reports its progress.
            if (sec && emptyHand)
            {
                if (use.pressed && m_infoCd <= 0.0f)
                {
                    char buf[160];
                    bool needsWater = false;
                    if (def.tree)
                    {
                        if (c.age < def.days) std::snprintf(buf, sizeof(buf), "%s tree: still growing (%d more days)", def.name, def.days - c.age);
                        else std::snprintf(buf, sizeof(buf), "%s tree: bears fruit in %s", def.name, def.seasons == SEASON_BIT_SPRING ? "spring" : def.seasons == SEASON_BIT_SUMMER ? "summer" : "autumn");
                    }
                    else
                    {
                        const int left = std::max(1, def.days - c.age);
                        needsWater = c.wetDay < m_today;
                        std::snprintf(buf, sizeof(buf), "%s: ripe in %d watered day%s%s", def.name, left, left == 1 ? "" : "s", needsWater ? " - needs water!" : "");
                    }
                    ctx.Toast(buf, needsWater ? 0xFFB8E0FFu : 0xFFD8F0C0u);
                    m_infoCd = 0.7f;
                }
                return true;
            }
            if (!sec && (emptyHand || held.category == ItemCategory::Seed)) return true;
        }
    }

    if (sec && !emptyHand)
    {
        const int ci = CropIndexForSeed(use.item);
        if (ci >= 0)
        {
            if (!use.pressed && m_plantCd > 0.0f) return use.hasBlock;
            return TryPlant(ctx, use, ci);
        }
    }
    return false;
}

// ---------------------------------------------------------------------------------------------- planting / harvesting
bool FarmingSystem::TryPlant(GameContext& ctx, UseAction& use, int cropIdx)
{
    if (!use.hasBlock) return false;
    const CropDef& def = Crops()[static_cast<size_t>(cropIdx)];
    World& w = *ctx.world;
    const int x = use.block[0], y = use.block[1], z = use.block[2];
    const BlockId soil = w.GetBlock(x, y, z);
    const bool farm = soil == BlockId::Farmland || soil == BlockId::WetFarmland;
    if (def.tree ? !(farm || m_plantable[static_cast<uint8_t>(soil)]) : !farm) return false;
    Field& f = Fld(ctx.dimension);
    if (f.index.count(Key(x, y, z))) return true; // occupied
    const BlockId above = w.GetBlock(x, y + 1, z);
    if (above != BlockId::Air && !IsPlantBlock(above)) return false;
    if (!(def.seasons & m_curSeasonBit) && !def.tree)
    {
        if (m_infoCd <= 0.0f)
        {
            char buf[96];
            std::snprintf(buf, sizeof(buf), "%s won't grow in %s", def.name, SeasonName(ctx.calendar->season));
            ctx.Toast(buf, 0xFFFFB0A0u);
            m_infoCd = 1.0f;
        }
        return true;
    }
    if (def.tree)
    {
        for (int k = 2; k <= 4; ++k)
        {
            const BlockId b = w.GetBlock(x, y + k, z);
            if (b != BlockId::Air && GetBlockInfo(b).solid)
            {
                if (m_infoCd <= 0.0f)
                {
                    ctx.Toast("There is not enough room for a tree here", 0xFFFFB0A0u);
                    m_infoCd = 1.0f;
                }
                return true;
            }
        }
        for (int dz = -1; dz <= 1; ++dz)
            for (int dx = -1; dx <= 1; ++dx)
                if (Crop* o = Find(ctx.dimension, x + dx, y, z + dz))
                    if (Crops()[static_cast<size_t>(o->type)].tree)
                    {
                        if (m_infoCd <= 0.0f)
                        {
                            ctx.Toast("Trees need some space between them", 0xFFFFB0A0u);
                            m_infoCd = 1.0f;
                        }
                        return true;
                    }
    }
    if (above != BlockId::Air) w.SetBlock(x, y + 1, z, BlockId::Air);
    const bool golden = !def.tree && Rand01() < 0.06f;
    Crop& c = AddCrop(ctx.dimension, x, y, z, cropIdx, 0, def.tree ? m_today : (soil == BlockId::WetFarmland ? m_today : -1), golden ? 1 : 0, 0);
    c.pop = 1.0f;
    m_popping.push_back(Key(x, y, z));
    ctx.inventory->ConsumeSelected(1);
    m_plantCd = 0.2f;

    GameEvent e;
    e.type = GameEventType::CropPlanted;
    e.item = def.seedItem;
    e.x = static_cast<float>(x), e.y = static_cast<float>(y), e.z = static_cast<float>(z);
    e.tag = def.id;
    ctx.Post(e);
    const Vec3 at(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 1.05f, static_cast<float>(z) + 0.5f);
    float soilCol[4] = {0.12f, 0.06f, 0.03f, 1.0f};
    ctx.particles->SpawnBurst(ParticleType::Debris, at, 7, soilCol, 1.4f, 0.07f, 0.6f, 1.2f, 0.15f);
    if (def.tree)
    {
        float leaf[4];
        Lin(def.leaf, leaf);
        ctx.particles->SpawnBurst(ParticleType::Leaf, at + Vec3(0, 0.3f, 0), 5, leaf, 1.0f, 0.1f, 1.0f, 0.8f, 0.2f);
    }
    PostSound("crop.plant", at, 0.7f, 1.0f + Rand01() * 0.2f);
    return true;
}

void FarmingSystem::Harvest(GameContext& ctx, Crop& c)
{
    const CropDef& def = Crops()[static_cast<size_t>(c.type)];
    Inventory& inv = *ctx.inventory;
    const int room = inv.RoomFor(def.cropItem);
    if (room <= 0)
    {
        ctx.Toast("Your bag is full!", 0xFF8080FFu);
        return;
    }
    int n = def.yieldMin + static_cast<int>(Rand01() * static_cast<float>(def.yieldMax - def.yieldMin + 1));
    n = std::min(n, def.yieldMax);
    if (Rand01() < 0.1f) ++n;
    const bool golden = c.quality > 0 || Rand01() < 0.04f;
    if (golden) n *= 2;
    n = std::min(n, room);
    inv.Add(def.cropItem, n);

    const Vec3 at(static_cast<float>(c.x) + 0.5f, static_cast<float>(c.y) + 1.0f, static_cast<float>(c.z) + 0.5f);
    const CropModel& model = GetCropModel(c.type, StageOf(c), false);
    const Vec3 top = at + Vec3(0, std::min(model.height * 0.6f, 1.4f), 0);
    const int cx = c.x, cy = c.y, cz = c.z;

    ctx.Post(GameEventType::ItemGained, Items::Get(def.cropItem).key, 0, def.cropItem, n);
    GameEvent e;
    e.type = GameEventType::CropHarvested;
    e.item = def.cropItem;
    e.count = n;
    e.x = static_cast<float>(cx), e.y = static_cast<float>(cy), e.z = static_cast<float>(cz);
    e.tag = def.id;
    ctx.Post(e);
    char buf[128];
    if (golden)
    {
        std::snprintf(buf, sizeof(buf), "Golden %s! +%d", def.name, n);
        ctx.Toast(buf, 0xFFFFD84Au);
    }
    else
    {
        std::snprintf(buf, sizeof(buf), "+%d %s", n, def.name);
        ctx.Toast(buf);
    }
    PostSound("crop.harvest", at, 0.9f, 0.95f + Rand01() * 0.2f);
    PostUiSound("item.pickup", 0.5f);

    // juice: leaves, sparkles and the fruit popping towards the player
    float leaf[4], fruit[4], gold[4] = {1.0f, 0.8f, 0.3f, 1.0f};
    Lin(def.leaf, leaf);
    Lin(def.fruit, fruit);
    ctx.particles->SpawnBurst(ParticleType::Leaf, top, 9, leaf, 2.2f, 0.12f, 1.1f, 1.8f, 0.3f);
    ctx.particles->SpawnBurst(ParticleType::Sparkle, top, golden ? 14 : 6, gold, 1.6f, golden ? 0.2f : 0.14f, 0.9f, 1.2f, 0.3f);
    ctx.particles->SpawnBurst(ParticleType::Debris, top, 4, fruit, 1.6f, 0.06f, 0.5f, 1.6f, 0.2f);
    for (int k = 0; k < std::min(n, 4) && m_pops.size() < 24; ++k)
    {
        Pop p;
        p.pos = top + Vec3((Rand01() - 0.5f) * 0.2f, 0.0f, (Rand01() - 0.5f) * 0.2f);
        p.vel = Vec3((Rand01() - 0.5f) * 2.2f, 3.2f + Rand01() * 1.4f, (Rand01() - 0.5f) * 2.2f);
        p.color = def.fruit;
        p.golden = golden;
        m_pops.push_back(p);
    }

    if (def.regrow > 0)
    {
        if (def.tree) c.wetDay = m_today + def.regrow;
        else
        {
            c.age = static_cast<int16_t>(std::max(1, def.days - def.regrow));
            c.flags |= CF_REGROWING;
        }
        c.quality = 0;
        c.pop = 1.0f;
        m_popping.push_back(Key(cx, cy, cz));
    }
    else
        RemoveCrop(ctx.dimension, Key(cx, cy, cz));
}

void FarmingSystem::ClearWithered(GameContext& ctx, Crop& c)
{
    const CropDef& def = Crops()[static_cast<size_t>(c.type)];
    const Vec3 at(static_cast<float>(c.x) + 0.5f, static_cast<float>(c.y) + 1.2f, static_cast<float>(c.z) + 0.5f);
    float col[4];
    Lin(0x8A6A3A, col);
    ctx.particles->SpawnBurst(ParticleType::Leaf, at, 8, col, 1.8f, 0.1f, 1.0f, 1.2f, 0.25f);
    ctx.particles->SpawnBurst(ParticleType::Debris, at, 4, col, 1.4f, 0.06f, 0.5f, 1.2f, 0.2f);
    PostSound("crop.harvest", at, 0.5f, 0.7f);
    if (Rand01() < 0.5f)
    {
        const ItemId fibre = Items::Find("material.fibre");
        if (fibre != ITEM_NONE && ctx.inventory->RoomFor(fibre) > 0)
        {
            ctx.inventory->Add(fibre, 1);
            ctx.Post(GameEventType::ItemGained, Items::Get(fibre).key, 0, fibre, 1);
            ctx.Toast("+1 " + Items::Get(fibre).name);
        }
    }
    else
        ctx.Toast(std::string("Cleared the withered ") + def.name);
    RemoveCrop(ctx.dimension, Key(c.x, c.y, c.z));
}

// ---------------------------------------------------------------------------------------------- rendering
void FarmingSystem::CollectRender(const GameContext& ctx, RenderList& out)
{
    Field& f = Fld(ctx.dimension);
    if (!ctx.game || !ctx.player) return;
    const Vec3 eye = ctx.game->EyePosition();
    const Vec3 look = ctx.player->LookDir();
    const float halfV = ctx.player->FovY() * 0.5f;
    const float aspect = static_cast<float>(ctx.screenW) / static_cast<float>(std::max(1, ctx.screenH));
    const float half = std::min(std::max(halfV, std::atan(std::tan(halfV) * aspect)) * 1.1f, 1.5f);
    const float cosHalf = std::cos(half), sinHalf = std::sin(half);
    const ParticleEnv& env = ctx.particles->Environment();
    const Vec3 wd = Normalize(Vec3(env.wind.x, 0.0f, env.wind.z) + Vec3(0.0001f, 0, 0));
    const float wind = Saturate(env.windStrength);
    const float t = ctx.time;
    const uint8_t seasonBit = m_curSeasonBit;
    const float tod = ctx.calendar ? ctx.calendar->timeOfDay : 0.5f;
    const float night = tod < 0.25f ? 1.0f : tod > 0.8125f ? 1.0f : tod > 0.7f ? (tod - 0.7f) / 0.1125f : tod < 0.3f ? (0.3f - tod) / 0.05f : 0.0f;

    struct LightCand { float d; Vec3 p; };
    LightCand lights[3] = {{1e9f, {}}, {1e9f, {}}, {1e9f, {}}};
    size_t budget = kBoxBudget;

    for (const Crop& c : f.crops)
    {
        const CropDef& def = Crops()[static_cast<size_t>(c.type)];
        const float ox = static_cast<float>(c.x) + 0.5f, oy = static_cast<float>(c.y) + 1.0f, oz = static_cast<float>(c.z) + 0.5f;
        const float dx = ox - eye.x, dy = oy - eye.y, dz = oz - eye.z;
        const float d2 = dx * dx + dz * dz + dy * dy * 0.4f;
        const float cull = def.tree ? kTreeCull : kCullDist;
        if (d2 > cull * cull) continue;
        const float d = std::sqrt(d2) + 0.001f;
        if (d > 2.5f)
        {
            // outside the view cone (with a margin for the size of the plant)?
            const float margin = (def.tree ? 2.4f : 1.3f);
            const float inv = 1.0f / std::sqrt(d * d + margin * margin);
            const float cm = d * inv, sm = margin * inv;
            const float cosLimit = cosHalf * cm - sinHalf * sm;
            if ((dx * look.x + dy * look.y + dz * look.z) / d < cosLimit) continue;
        }
        const bool withered = (c.flags & CF_WITHERED) != 0;
        const int stage = StageOf(c);
        const CropModel& m = GetCropModel(c.type, stage, withered);
        size_t count = (d > kFineDist + (def.tree ? 14.0f : 0.0f)) ? m.coarseCount : m.boxes.size();
        if (count > budget) count = std::min(count, m.coarseCount);
        if (count > budget) break;
        budget -= count;

        const bool isTarget = m_hasTarget && m_target == Key(c.x, c.y, c.z);
        const bool ripe = !withered && Ripe(c, seasonBit);
        const bool golden = ripe && c.quality > 0;

        // tile variation, pop animation and wind
        const float hv = static_cast<float>(c.hash) * (1.0f / 255.0f);
        const float yaw = def.kind == ModelKind::Trellis ? 0.0f : hv * 6.2831f;
        float scale = def.tree ? 0.94f + 0.14f * hv : 0.92f + 0.16f * hv;
        float sy = scale * (withered ? 0.78f : 1.0f);
        if (c.pop > 0.0f)
        {
            const float u = 1.0f - c.pop;
            sy *= 0.55f + 0.45f * EaseOutBack(u);
            scale *= 1.0f + 0.12f * std::sin(u * kPi);
        }
        const float phase = static_cast<float>(c.x) * 0.45f + static_cast<float>(c.z) * 0.31f;
        const float h = std::max(m.height * sy, 0.25f);
        const float invH = 1.0f / h;
        const float kf = SwayFactor(def.kind);
        float K;
        if (withered) K = 0.1f * kf * h + 0.02f * h * std::sin(t * 0.8f + phase);
        else
        {
            const float osc = 0.5f * std::sin(t * (1.4f + 0.9f * wind) + phase) + 0.25f * std::sin(t * (2.6f + 1.3f * wind) + phase * 1.7f);
            K = kf * h * (0.02f + 0.1f * wind) * (osc + 0.35f + 1.2f * wind);
        }
        const float cs = std::cos(yaw), sn = std::sin(yaw);
        const float goldPulse = 0.5f + 0.5f * std::sin(t * 3.0f + phase);

        const ModelBox* mb = m.boxes.data();
        for (size_t i = 0; i < count; ++i)
        {
            const ModelBox& b = mb[i];
            RenderBox rb;
            const float lx = b.c[0] * scale, ly = b.c[1] * sy, lz = b.c[2] * scale;
            const float yn = ly * invH;
            const float off = K * yn * yn;
            rb.m[0][3] = ox + cs * lx + sn * lz + wd.x * off;
            rb.m[1][3] = oy + ly;
            rb.m[2][3] = oz - sn * lx + cs * lz + wd.z * off;
            const float shear = 2.0f * K * ly * invH * invH;
            const float* e[3] = {b.e0, b.e1, b.e2};
            for (int a = 0; a < 3; ++a)
            {
                const float ex = e[a][0] * scale, ey = e[a][1] * sy, ez = e[a][2] * scale;
                rb.m[0][a] = cs * ex + sn * ez + wd.x * shear * ey;
                rb.m[1][a] = ey;
                rb.m[2][a] = -sn * ex + cs * ez + wd.z * shear * ey;
            }
            rb.color = b.color;
            rb.flags = b.flags;
            rb.emissive = b.emissive;
            rb.pixelDensity = b.fine ? 0.0f : kPixelDensity;
            if (b.fine && !(b.flags & BOX_EMISSIVE)) rb.flags |= BOX_NO_SHADOW;
            if (golden && b.fruit)
            {
                rb.color = GoldTint(b.color, 0.5f);
                rb.flags |= BOX_EMISSIVE;
                rb.emissive = static_cast<uint8_t>(50.0f + 40.0f * goldPulse);
            }
            if (isTarget) rb.flags |= BOX_OUTLINE;
            out.boxes.push_back(rb);
        }

        // a soft light from the frost lilies at night
        if (night > 0.05f && def.glowIcon && !withered && stage >= 3 && d < 24.0f)
            for (int k = 0; k < 3; ++k)
                if (d < lights[k].d)
                {
                    for (int j = 2; j > k; --j) lights[j] = lights[j - 1];
                    lights[k] = {d, Vec3(ox, oy + 0.35f, oz)};
                    break;
                }
    }
    for (const LightCand& l : lights)
    {
        if (l.d > 1e8f) continue;
        PointLight pl;
        pl.pos[0] = l.p.x, pl.pos[1] = l.p.y, pl.pos[2] = l.p.z;
        pl.radius = 4.5f;
        pl.color[0] = 0.25f * night, pl.color[1] = 0.7f * night, pl.color[2] = 1.0f * night;
        pl.flicker = 0.05f;
        out.lights.push_back(pl);
    }

    // harvested produce flying to the player
    for (const Pop& p : m_pops)
    {
        const float sz = 0.13f * (p.t < 0.45f ? 1.0f : Saturate(1.0f - (p.t - 0.45f) / 0.25f) * 0.8f + 0.2f);
        const float a = p.t * 9.0f;
        RenderBox rb;
        rb.m[0][0] = std::cos(a) * sz, rb.m[2][0] = -std::sin(a) * sz;
        rb.m[1][1] = sz;
        rb.m[0][2] = std::sin(a) * sz, rb.m[2][2] = std::cos(a) * sz;
        rb.m[0][3] = p.pos.x, rb.m[1][3] = p.pos.y, rb.m[2][3] = p.pos.z;
        const uint32_t c = p.color;
        const uint32_t abgr = RGBA8((c >> 16) & 255, (c >> 8) & 255, c & 255);
        rb.color = p.golden ? GoldTint(abgr, 0.5f) : abgr;
        rb.flags = BOX_NO_SHADOW | BOX_EMISSIVE;
        rb.emissive = p.golden ? 150 : 70;
        rb.pixelDensity = 0.0f;
        out.boxes.push_back(rb);
    }
}

// ---------------------------------------------------------------------------------------------- saving
void FarmingSystem::Save(SaveWriter& w) const
{
    w.U32(1); // version
    w.I32(m_rainDay);
    for (const Field& f : m_fields)
    {
        w.I32(static_cast<int32_t>(f.crops.size()));
        for (const Crop& c : f.crops)
        {
            w.I32(c.x), w.I32(c.y), w.I32(c.z);
            w.Str(Crops()[static_cast<size_t>(c.type)].id);
            w.I32(c.age);
            w.I32(c.wetDay);
            w.U8(c.quality);
            w.U8(c.flags);
        }
    }
}

void FarmingSystem::Load(SaveReader& r, GameContext& ctx)
{
    (void)ctx;
    for (Field& f : m_fields)
    {
        f.crops.clear();
        f.index.clear();
    }
    m_popping.clear();
    m_hasTarget = false;
    const uint32_t version = r.U32();
    if (version != 1) return;
    m_rainDay = r.I32();
    for (int d = 0; d < static_cast<int>(Dimension::Count) && r.Ok(); ++d)
    {
        const int n = r.I32();
        for (int i = 0; i < n && r.Ok(); ++i)
        {
            const int x = r.I32(), y = r.I32(), z = r.I32();
            const std::string id = r.Str();
            const int age = r.I32(), wet = r.I32();
            const int q = r.U8(), flags = r.U8();
            int type = -1;
            for (size_t k = 0; k < Crops().size(); ++k)
                if (id == Crops()[k].id) type = static_cast<int>(k);
            if (type < 0) continue;
            AddCrop(static_cast<Dimension>(d), x, y, z, type, age, wet, q, flags & ~CF_STALE);
        }
    }
}

// ---------------------------------------------------------------------------------------------- debug demo
// VOXEL_FARM_DEMO=1    a showcase in front of the camera: every crop in a row of stages 0-4 plus a withered one
//                      (alternating wet / dry rows, some golden), and the fruit trees behind it.
// VOXEL_FARM_DEMO=home tills and plants the PlayerHome farm plot (anchors farm_min / farm_max).
void FarmingSystem::RunDemo(GameContext& ctx)
{
    static const char* env = std::getenv("VOXEL_FARM_DEMO");
    if (!env || !*env || m_demoStage != 0 || m_frame < 40) return;
    m_demoStage = 1;
    World& w = *ctx.world;
    const std::string mode = env;
    if (mode == "forage") return; // foraging showcase only
    const std::vector<CropDef>& defs = Crops();
    std::vector<int> plain, trees;
    for (size_t i = 0; i < defs.size(); ++i) (defs[i].tree ? trees : plain).push_back(static_cast<int>(i));

    // Tills the soil of one column (clearing plants above) and returns its y, or -1.
    auto till = [&](int x, int z, bool wet) -> int {
        if (!w.IsBlockLoaded(x, z)) return -1;
        int y = w.GetSurfaceHeight(x, z);
        if (y < 1) return -1;
        BlockId top = w.GetBlock(x, y, z);
        if (GetBlockInfo(top).render == RenderType::Water) return -1;
        if (IsPlantBlock(top))
        {
            w.SetBlock(x, y, z, BlockId::Air);
            --y;
        }
        w.SetBlock(x, y, z, wet ? BlockId::WetFarmland : BlockId::Farmland);
        for (int k = 1; k <= 4; ++k)
            if (w.GetBlock(x, y + k, z) != BlockId::Air) w.SetBlock(x, y + k, z, BlockId::Air);
        return y;
    };
    auto plant = [&](int x, int z, int type, int stage, bool wet, int quality, int flags) {
        const int y = till(x, z, wet);
        if (y < 0) return;
        RemoveCrop(ctx.dimension, Key(x, y, z));
        AddCrop(ctx.dimension, x, y, z, type, AgeForStage(type, stage), wet ? m_today : -1, quality, flags);
    };

    if (mode == "home")
    {
        const Vec3 pp = ctx.player->Position();
        std::vector<StructureInfo> found;
        w.FindStructures(FloorToInt(pp.x) - 400, FloorToInt(pp.z) - 400, FloorToInt(pp.x) + 400, FloorToInt(pp.z) + 400, found);
        for (const StructureInfo& si : found)
        {
            if (si.type != StructureType::PlayerHome) continue;
            const StructureAnchor* a = si.FindAnchor("farm_min");
            const StructureAnchor* b = si.FindAnchor("farm_max");
            if (!a || !b) continue;
            const int x0 = std::min(a->x, b->x), x1 = std::max(a->x, b->x), z0 = std::min(a->z, b->z), z1 = std::max(a->z, b->z);
            LogInfo("FarmDemo: home farm %d,%d .. %d,%d", x0, z0, x1, z1);
            for (int z = z0; z <= z1; ++z)
                for (int x = x0; x <= x1; ++x)
                {
                    const int ix = x - x0, iz = z - z0;
                    const int type = plain[static_cast<size_t>(ix + iz * 2) % plain.size()];
                    plant(x, z, type, (ix * 2 + iz) % 5, iz % 2 == 0, (ix + iz) % 7 == 0 ? 1 : 0, 0);
                }
            return;
        }
        LogInfo("FarmDemo: no PlayerHome farm found near the player, using the showcase");
    }

    const Vec3 feet = ctx.player->Position();
    const Vec3 look = ctx.player->LookDir();
    int fx = 0, fz = 0;
    if (std::fabs(look.x) > std::fabs(look.z)) fx = look.x > 0 ? 1 : -1;
    else fz = look.z > 0 ? 1 : -1;
    const int rx = -fz, rz = fx;
    const int bx = FloorToInt(feet.x), bz = FloorToInt(feet.z);
    auto at = [&](int row, int col, int& x, int& z) {
        x = bx + fx * (row + 3) + rx * col;
        z = bz + fz * (row + 3) + rz * col;
    };
    for (size_t i = 0; i < plain.size(); ++i)
    {
        const int g = static_cast<int>(i % 3), rowIdx = static_cast<int>(i / 3);
        for (int k = 0; k < 6; ++k)
        {
            int x, z;
            at(rowIdx * 2, g * 8 - 11 + k, x, z);
            const bool wet = rowIdx % 2 == 0;
            const int stage = k == 5 ? 4 : k;
            plant(x, z, plain[i], stage, wet, (k == 4 && i % 4 == 0) ? 1 : 0, k == 5 ? CF_WITHERED : 0);
        }
    }
    const int treeRow = static_cast<int>((plain.size() + 2) / 3) * 2 + 2;
    for (size_t t = 0; t < trees.size(); ++t)
        for (int s = 0; s < 5; ++s)
        {
            int x, z;
            at(treeRow + static_cast<int>(t) * 4, (s - 2) * 3, x, z);
            plant(x, z, trees[t], s, false, 0, s == 4 ? CF_ALWAYS_RIPE : 0);
        }
}
