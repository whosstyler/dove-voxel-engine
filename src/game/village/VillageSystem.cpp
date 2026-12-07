#include "game/village/VillageSystem.h"

#include <DirectXMath.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "audio/SoundCue.h"
#include "core/Log.h"
#include "game/EntityPhysics.h"
#include "game/Game.h"
#include "game/GameState.h"
#include "game/Items.h"
#include "game/Particles.h"
#include "game/Player.h"
#include "game/SaveFile.h"
#include "game/Weather.h"
#include "game/cozy/Recipes.h"
#include "game/village/VillageLines.h"
#include "game/village/VillageUi.h"
#include "ui/Screen.h"
#include "ui/UiSprites.h"
#include "ui/Widgets.h"
#include "world/World.h"

namespace village
{
namespace
{
// Adds the scope's wall time (ms) to `acc` when VOXEL_STATS is set.
struct StatScope
{
    using Clock = std::chrono::steady_clock;
    bool on;
    double& acc;
    Clock::time_point t0 = Clock::now();
    StatScope(bool enabled, double& a) : on(enabled), acc(a) {}
    StatScope(const StatScope&) = delete;
    StatScope& operator=(const StatScope&) = delete;
    ~StatScope()
    {
        if (on) acc += std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
    }
};

constexpr float PI = 3.14159265f;
constexpr float RING_R = 8.3f;
constexpr float SPAWN_DIST = 64.0f;
constexpr float DESPAWN_DIST = 80.0f;

float WrapAngle(float a)
{
    while (a > PI) a -= 2.0f * PI;
    while (a < -PI) a += 2.0f * PI;
    return a;
}
float Dist2D(const Vec3& a, const Vec3& b)
{
    const float dx = a.x - b.x, dz = a.z - b.z;
    return std::sqrt(dx * dx + dz * dz);
}
float YawTo(const Vec3& from, const Vec3& to) { return std::atan2(to.x - from.x, to.z - from.z); }
// Distance from c to the segment a-b (XZ).
float SegDist(const Vec3& c, const Vec3& a, const Vec3& b)
{
    const float abx = b.x - a.x, abz = b.z - a.z;
    const float len2 = abx * abx + abz * abz;
    float t = len2 > 1e-6f ? ((c.x - a.x) * abx + (c.z - a.z) * abz) / len2 : 0.0f;
    t = std::clamp(t, 0.0f, 1.0f);
    const Vec3 p(a.x + abx * t, 0.0f, a.z + abz * t);
    return Dist2D(c, p);
}
Vec3 Cardinal(float dx, float dz)
{
    if (std::fabs(dx) > std::fabs(dz)) return {dx > 0 ? 1.0f : -1.0f, 0.0f, 0.0f};
    return {0.0f, 0.0f, dz > 0 ? 1.0f : -1.0f};
}
bool StartsWith(const std::string& s, const char* p) { return s.rfind(p, 0) == 0; }

const char* MusicFor(Region r)
{
    switch (r)
    {
    case Region::CherryGrove: return "village.cherry";
    case Region::Snow:
    case Region::Taiga:
    case Region::SnowyPeaks: return "village.snow";
    case Region::Desert:
    case Region::Savanna: return "village.desert";
    case Region::Beach:
    case Region::Ocean: return "village.beach";
    case Region::Jungle:
    case Region::BambooJungle: return "village.jungle";
    case Region::Swamp: return "village.swamp";
    case Region::Forest:
    case Region::BirchForest:
    case Region::AutumnForest:
    case Region::Mountains: return "village.forest";
    default: return "village.meadow";
    }
}

uint32_t PortraitColor(Personality p)
{
    switch (p)
    {
    case Personality::Cheerful: return UiTheme::butter;
    case Personality::Grumpy: return UiTheme::coral;
    case Personality::Shy: return UiTheme::pink;
    case Personality::Dreamy: return UiTheme::lavender;
    case Personality::Sporty: return UiTheme::mint;
    default: return UiTheme::sky;
    }
}

WorkProp PropFor(const std::string& role)
{
    if (role == "shop:blacksmith") return WorkProp::Hammer;
    if (role == "shop:cafe") return WorkProp::Cup;
    if (role == "museum") return WorkProp::Book;
    if (role == "mayor") return WorkProp::Clipboard;
    if (role == "shop:fishmonger") return WorkProp::Fish;
    if (role == "shop:tailor") return WorkProp::Yarn;
    if (role == "shop:general") return WorkProp::Crate;
    return WorkProp::None;
}

const char* RecipeFor(Personality p)
{
    switch (p)
    {
    case Personality::Cheerful: return "fruit_salad";
    case Personality::Grumpy: return "cook_mushroom_soup";
    case Personality::Shy: return "cook_berry_pie";
    case Personality::Dreamy: return "herbal_tea";
    case Personality::Sporty: return "cook_forager_stew";
    default: return "cook_baked_apple";
    }
}

std::string LowerStr(const char* s)
{
    std::string r = s ? s : "";
    for (char& c : r) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return r;
}

void Burst(GameContext& ctx, ParticleType t, const Vec3& p, int n, float r, float g, float b, float speed, float size,
           float life, float up, float spread)
{
    if (!ctx.particles) return;
    const float col[4] = {r, g, b, 1.0f};
    ctx.particles->SpawnBurst(t, p, n, col, speed, size, life, up, spread);
}
} // namespace

REGISTER_GAME_SYSTEM(VillageSystem, SYS_ORDER_VILLAGE);

int VillageSystem::VillageRec::FindBuilding(const std::string& anchor) const
{
    for (size_t i = 0; i < buildingNames.size(); ++i)
        if (buildingNames[i] == anchor) return static_cast<int>(i);
    return -1;
}

// =============================================================================================
// Setup
// =============================================================================================
void VillageSystem::RegisterContent()
{
    ItemDef d;
    d.key = "letter.villager";
    d.name = "Letter";
    d.description = "A handwritten letter from a villager friend. Right-click to read it.";
    d.category = ItemCategory::Misc;
    d.maxStack = 1;
    d.paintIcon = PaintLetterIcon;
    d.iconColor = 0xFFE0F6FFu;
    d.rarity = 1;
    d.flags = ITEMF_UNIQUE;
    m_letterItem = Items::Register(d);

    ItemDef h = d;
    h.key = "letter.heartfelt";
    h.name = "Heartfelt Letter";
    h.description = "A letter from your best friend, sealed with a heart. Right-click to read it.";
    h.paintIcon = PaintHeartLetterIcon;
    h.iconColor = 0xFFECE6FFu;
    h.rarity = 3;
    m_heartLetterItem = Items::Register(h);
}

void VillageSystem::Init(GameContext& ctx)
{
    (void)ctx;
    if (const char* d = std::getenv("VOXEL_VILLAGE_DEMO")) {
        m_demo = d[0] && d[0] != '0';
        m_demoClose = d[0] == '2';
    }
    if (const char* s = std::getenv("VOXEL_OPEN_SCREEN")) m_openScreen = s;
    m_stats = std::getenv("VOXEL_STATS") != nullptr;
}

void VillageSystem::OnDimensionChanged(GameContext& ctx)
{
    for (auto& np : m_npcs)
    {
        NpcRec& n = *np;
        if (n.entityId && ctx.entities)
            if (auto* v = dynamic_cast<Villager*>(ctx.entities->Get(n.entityId))) v->alive = false;
        n.entityId = 0;
        n.present = false;
        n.goal = Goal::None;
        n.inside = -1;
    }
    for (auto& v : m_villages) std::fill(v->benchOwner.begin(), v->benchOwner.end(), -1);
    m_scanTimer = 0.0f;
    m_talkNpc = -1;
    m_pending = {};
    m_pendingGiftNpc = -1;
}

// =============================================================================================
// Discovery
// =============================================================================================
void VillageSystem::Scan(GameContext& ctx)
{
    if (!ctx.world || !ctx.player) return;
    const Vec3 p = ctx.player->Position();
    const int R = 160;
    std::vector<StructureInfo> found;
    ctx.world->FindStructures(static_cast<int>(p.x) - R, static_cast<int>(p.z) - R, static_cast<int>(p.x) + R,
                              static_cast<int>(p.z) + R, found);
    for (const StructureInfo& s : found)
    {
        if (s.type != StructureType::Village) continue;
        bool known = false;
        for (const auto& v : m_villages)
            if (v->info.id == s.id && v->dim == ctx.dimension) known = true;
        if (!known) AddVillage(ctx, s);
    }
}

void VillageSystem::AddVillage(GameContext& ctx, const StructureInfo& s)
{
    auto v = std::make_unique<VillageRec>();
    v->info = s;
    v->dim = ctx.dimension;
    const StructureAnchor* well = s.FindAnchor("well");
    v->center = well ? Vec3(static_cast<float>(well->x) + 0.5f, static_cast<float>(well->y), static_cast<float>(well->z) + 0.5f)
                     : Vec3(static_cast<float>(s.x) + 0.5f, static_cast<float>(s.y), static_cast<float>(s.z) + 0.5f);
    for (const auto& a : s.anchors)
    {
        if (StartsWith(a.name, "bench:")) v->benches.push_back(a);
        if (StartsWith(a.name, "shop:") || a.name == "museum" || StartsWith(a.name, "home:")) v->buildingNames.push_back(a.name);
    }
    v->benchOwner.assign(v->benches.size(), -1);
    v->buildings.resize(v->buildingNames.size());
    const int vi = static_cast<int>(m_villages.size());

    std::vector<NpcProfile> profiles;
    GenerateVillageNpcs(s, ctx.seed, profiles);
    for (NpcProfile& p : profiles)
    {
        int idx = FindNpc(p.key);
        if (idx >= 0 && m_npcs[idx]->generated)
        {
            // Another village with the same first word: keep keys unique.
            char buf[16];
            std::snprintf(buf, sizeof(buf), "_%04x", s.id & 0xFFFFu);
            p.key += buf;
            idx = FindNpc(p.key);
        }
        if (idx < 0)
        {
            m_npcs.push_back(std::make_unique<NpcRec>());
            idx = static_cast<int>(m_npcs.size()) - 1;
        }
        NpcRec& n = *m_npcs[idx];
        n.prof = std::move(p);
        n.village = vi;
        n.generated = true;
        n.thinkTimer = static_cast<float>(idx % 7) * 0.13f;
        v->npcs.push_back(idx);
    }
    m_villages.push_back(std::move(v));
}

void VillageSystem::EnsurePortrait(NpcRec& n)
{
    if (n.portraitReady) return;
    n.portrait.width = n.portrait.height = 64;
    PaintPortrait(n.prof, n.portrait.pixels, 64);
    ++n.portrait.version;
    n.portraitReady = true;
}

float VillageSystem::GroundAt(GameContext& ctx, float x, float y, float z) const
{
    if (!ctx.world) return y;
    const float g = FindGroundBelow(*ctx.world, x, y, z, 10);
    return g < -1e8f ? y : g;
}

bool VillageSystem::PrepareBuilding(GameContext& ctx, VillageRec& v, int b)
{
    if (b < 0 || b >= static_cast<int>(v.buildings.size())) return false;
    Building& B = v.buildings[b];
    if (B.ready) return true;
    const StructureAnchor* a = v.info.FindAnchor(v.buildingNames[b].c_str());
    if (!a || !ctx.world || !ctx.world->IsBlockLoaded(a->x, a->z)) return false;
    const World& w = *ctx.world;

    Vec3 primary;
    if (StartsWith(v.buildingNames[b], "home:"))
    {
        const std::string bed = "bed:" + v.buildingNames[b].substr(5);
        const StructureAnchor* bd = v.info.FindAnchor(bed.c_str());
        primary = bd ? Cardinal(static_cast<float>(bd->x - a->x), static_cast<float>(bd->z - a->z))
                     : Cardinal(static_cast<float>(a->x) - v.center.x, static_cast<float>(a->z) - v.center.z);
    }
    else
        primary = Cardinal(static_cast<float>(a->x) + 0.5f - v.center.x, static_cast<float>(a->z) + 0.5f - v.center.z);
    // Doorway test: the cell past the door anchor must be open (feet + head), and the one after it too.
    auto open = [&](const Vec3& d) {
        const int x1 = a->x + static_cast<int>(d.x), z1 = a->z + static_cast<int>(d.z);
        const int x2 = a->x + 2 * static_cast<int>(d.x), z2 = a->z + 2 * static_cast<int>(d.z);
        return !IsSolidBlockAt(w, x1, a->y, z1) && !IsSolidBlockAt(w, x1, a->y + 1, z1) && !IsSolidBlockAt(w, x2, a->y, z2);
    };
    Vec3 dir = primary;
    if (!open(primary))
    {
        const Vec3 cands[4] = {{1, 0, 0}, {-1, 0, 0}, {0, 0, 1}, {0, 0, -1}};
        for (const Vec3& c : cands)
            if (open(c))
            {
                dir = c;
                break;
            }
    }
    B.inDir = dir;
    const float ax = static_cast<float>(a->x) + 0.5f, az = static_cast<float>(a->z) + 0.5f, ay = static_cast<float>(a->y);
    B.doorOut = Vec3(ax, GroundAt(ctx, ax, ay + 0.5f, az), az);
    B.doorIn = Vec3(ax + dir.x, 0.0f, az + dir.z);
    B.doorIn.y = GroundAt(ctx, B.doorIn.x, ay + 0.5f, B.doorIn.z);
    B.inside = B.doorIn;
    for (float k : {2.6f, 2.0f, 3.2f, 1.6f})
    {
        Vec3 p(ax + dir.x * k, 0.0f, az + dir.z * k);
        p.y = GroundAt(ctx, p.x, ay + 0.5f, p.z);
        if (!BodyCollides(w, p, 0.28f, 1.4f))
        {
            B.inside = p;
            break;
        }
    }
    B.ready = true;
    return true;
}

// =============================================================================================
// Schedules
// =============================================================================================
VillageSystem::Goal VillageSystem::Decide(const GameContext& ctx, const NpcRec& n, int& param) const
{
    param = -1;
    const NpcProfile& p = n.prof;
    const VillageRec& v = *m_villages[n.village];
    const float h = ctx.calendar ? ctx.calendar->HourF() : 12.0f;
    const int day = ctx.calendar ? ctx.calendar->TotalDays() : 0;
    const int wd = ctx.calendar ? ctx.calendar->Weekday() : 0;
    const bool hasHome = p.home >= 0 && v.FindBuilding("home:" + std::to_string(p.home)) >= 0;
    bool storm = false, wet = false;
    if (ctx.weather)
    {
        const WeatherKind k = ctx.weather->Kind();
        storm = k == WeatherKind::Storm || k == WeatherKind::Sandstorm;
        wet = storm || (ctx.weather->Rain() > 0.35f && !ctx.weather->IsSnow());
    }
    const uint32_t hh = Hash32(p.seed, static_cast<uint32_t>(day), static_cast<uint32_t>(h * 2.0f));
    const bool braveWet = !storm && Hash32(p.seed, static_cast<uint32_t>(day), 77u) % 4u == 0u;
    const bool hasCafe = v.FindBuilding("shop:cafe") >= 0;

    if (hasHome && (h < p.wakeHour || h >= p.bedHour)) return Goal::Sleep;
    if (hasHome && h < p.wakeHour + 0.75f) return Goal::HomeIdle;
    const bool sunday = wd == 6;
    const bool keeper = StartsWith(p.role, "shop:") || p.role == "museum";
    if (keeper && !sunday && h >= 8.0f && h < 17.5f)
    {
        if (h >= 12.0f && h < 13.0f && p.role != "shop:cafe") return hasCafe ? Goal::Cafe : Goal::Lunch;
        return Goal::Work;
    }
    if (p.role == "mayor" && !sunday && h >= 9.0f && h < 16.0f && !wet)
    {
        if (h >= 12.0f && h < 13.0f) return hasCafe ? Goal::Cafe : Goal::Lunch;
        return Goal::Work;
    }
    if (wet && !braveWet)
    {
        if (h < 20.0f && hasCafe && hh % 3u == 0u) return Goal::Cafe;
        return hasHome ? Goal::HomeIdle : Goal::Cafe;
    }
    if (h >= 20.5f && hasHome) return Goal::HomeIdle;
    param = static_cast<int>(hh % 12u);
    if (h >= 12.0f && h < 13.0f) return Goal::Lunch;
    if (h >= 17.0f)
    {
        const uint32_t r = hh % 4u;
        return r == 0 ? Goal::Bench : r == 1 ? Goal::Well : Goal::Wander;
    }
    const uint32_t r = (hh >> 4) % 6u;
    if (r == 0 && v.info.FindAnchor("farm")) return Goal::Farm;
    if (r == 1) return Goal::Bench;
    if (r == 2) return Goal::Well;
    if (r == 3 && hasCafe && h >= 14.0f && h < 16.0f) return Goal::Cafe;
    return Goal::Wander;
}

VillageSystem::Spot VillageSystem::MakeSpot(GameContext& ctx, NpcRec& n, Goal g, int param)
{
    VillageRec& v = *m_villages[n.village];
    const NpcProfile& p = n.prof;
    Spot s;
    const int idx = FindNpc(p.key);
    const uint32_t hs = Hash32(p.seed, static_cast<uint32_t>(param + 3), ctx.calendar ? static_cast<uint32_t>(ctx.calendar->TotalDays()) : 0u);
    auto plaza = [&](float angle, float r) {
        Vec3 q(v.center.x + std::sin(angle) * r, 0.0f, v.center.z + std::cos(angle) * r);
        q.y = GroundAt(ctx, q.x, v.center.y + 3.0f, q.z);
        return q;
    };
    auto indoor = [&](const std::string& anchor, Act act, float lateral) {
        const int b = v.FindBuilding(anchor);
        if (b < 0 || !PrepareBuilding(ctx, v, b)) return;
        const Building& B = v.buildings[b];
        Vec3 q = B.inside;
        if (lateral != 0.0f && ctx.world)
        {
            const Vec3 side(-B.inDir.z, 0.0f, B.inDir.x);
            const Vec3 t = q + side * lateral;
            if (!BodyCollides(*ctx.world, t, 0.28f, 1.4f)) q = t;
        }
        s.stand = q;
        s.act = act;
        s.yaw = std::atan2(-B.inDir.x, -B.inDir.z) + (lateral != 0.0f ? 0.5f * (lateral > 0 ? 1.0f : -1.0f) : 0.0f);
        s.hasYaw = true;
        s.building = b;
        s.valid = true;
    };

    switch (g)
    {
    case Goal::Sleep:
    {
        const std::string home = "home:" + std::to_string(p.home);
        const std::string bedName = "bed:" + std::to_string(p.home);
        const StructureAnchor* bed = v.info.FindAnchor(bedName.c_str());
        const int b = v.FindBuilding(home);
        if (!bed || b < 0 || !PrepareBuilding(ctx, v, b)) break;
        const Building& B = v.buildings[b];
        const float bx = static_cast<float>(bed->x) + 0.5f, bz = static_cast<float>(bed->z) + 0.5f;
        const float by = GroundAt(ctx, bx, static_cast<float>(bed->y) + 0.5f, bz);
        s.actPos = Vec3(bx, by + 0.02f, bz);
        s.stand = Vec3(bx - B.inDir.x, 0.0f, bz - B.inDir.z);
        s.stand.y = GroundAt(ctx, s.stand.x, static_cast<float>(bed->y) + 0.2f, s.stand.z);
        if (ctx.world && BodyCollides(*ctx.world, s.stand, 0.28f, 1.4f)) s.stand = B.inside;
        s.act = Act::Sleep;
        s.yaw = std::atan2(-B.inDir.x, -B.inDir.z);
        s.hasYaw = true;
        s.building = b;
        s.valid = true;
        break;
    }
    case Goal::HomeIdle: indoor("home:" + std::to_string(p.home), Act::Idle, 0.0f); break;
    case Goal::Work:
        if (p.role == "mayor")
        {
            const StructureAnchor* tb = v.info.FindAnchor("taskboard");
            if (!tb) tb = v.info.FindAnchor("plaza");
            if (!tb) break;
            Vec3 t(static_cast<float>(tb->x) + 0.5f, 0.0f, static_cast<float>(tb->z) + 0.5f);
            Vec3 toC = v.center - t;
            toC.y = 0.0f;
            const float l = Length(toC);
            if (l > 0.01f) toC = toC * (1.0f / l);
            s.stand = t + toC * 1.6f;
            s.stand.y = GroundAt(ctx, s.stand.x, static_cast<float>(tb->y) + 2.0f, s.stand.z);
            s.act = Act::Work;
            s.yaw = std::atan2(toC.x, toC.z);
            s.hasYaw = true;
            s.valid = true;
        }
        else
            indoor(p.workAnchor, Act::Work, 0.0f);
        break;
    case Goal::Cafe: indoor("shop:cafe", Act::Eat, (idx % 2 ? 0.9f : -0.9f)); break;
    case Goal::Bench:
    {
        const int nb = static_cast<int>(v.benches.size());
        for (int k = 0; k < nb; ++k)
        {
            const int bi = static_cast<int>((hs + static_cast<uint32_t>(k)) % static_cast<uint32_t>(nb));
            if (v.benchOwner[bi] >= 0 && v.benchOwner[bi] != idx) continue;
            const StructureAnchor& a = v.benches[bi];
            const float bx = static_cast<float>(a.x) + 0.5f, bz = static_cast<float>(a.z) + 0.5f;
            Vec3 toC(v.center.x - bx, 0.0f, v.center.z - bz);
            const float l = Length(toC);
            if (l > 0.01f) toC = toC * (1.0f / l);
            const Vec3 card = Cardinal(toC.x, toC.z);
            s.actPos = Vec3(bx, GroundAt(ctx, bx, static_cast<float>(a.y) + 1.5f, bz) + 0.02f, bz);
            s.stand = Vec3(bx + card.x * 1.0f, 0.0f, bz + card.z * 1.0f);
            s.stand.y = GroundAt(ctx, s.stand.x, static_cast<float>(a.y) + 1.5f, s.stand.z);
            s.act = Act::Sit;
            s.yaw = std::atan2(card.x, card.z);
            s.hasYaw = true;
            s.valid = true;
            v.benchOwner[bi] = idx;
            break;
        }
        if (!s.valid) return MakeSpot(ctx, n, Goal::Wander, param);
        break;
    }
    case Goal::Well:
    {
        const float a = static_cast<float>(hs % 628u) * 0.01f;
        s.stand = plaza(a, 2.5f);
        s.act = Act::Idle;
        s.yaw = a + PI;
        s.hasYaw = true;
        s.valid = true;
        break;
    }
    case Goal::Farm:
    {
        const StructureAnchor* fa = v.info.FindAnchor("farm");
        if (!fa) break;
        Vec3 q(static_cast<float>(fa->x) + 0.5f + static_cast<float>(hs % 5u) * 0.6f - 1.2f, 0.0f,
               static_cast<float>(fa->z) + 0.5f + static_cast<float>((hs >> 8) % 5u) * 0.6f - 1.2f);
        q.y = GroundAt(ctx, q.x, static_cast<float>(fa->y) + 2.0f, q.z);
        if (ctx.world && BodyCollides(*ctx.world, q, 0.28f, 1.4f))
            q = Vec3(static_cast<float>(fa->x) + 0.5f, GroundAt(ctx, static_cast<float>(fa->x) + 0.5f, static_cast<float>(fa->y) + 2.0f, static_cast<float>(fa->z) + 0.5f),
                     static_cast<float>(fa->z) + 0.5f);
        s.stand = q;
        s.act = Act::Farm;
        s.yaw = static_cast<float>(hs % 628u) * 0.01f;
        s.hasYaw = true;
        s.valid = true;
        break;
    }
    case Goal::Lunch:
    case Goal::Wander:
    default:
    {
        const float a = static_cast<float>(std::max(param, 0)) * (PI / 6.0f) + static_cast<float>(hs % 100u) * 0.004f;
        const float r = 6.6f + static_cast<float>((hs >> 6) % 3u) * 0.7f;
        s.stand = plaza(a, r);
        if (ctx.world && BodyCollides(*ctx.world, s.stand, 0.28f, 1.4f)) s.stand = plaza(a + 0.3f, RING_R);
        s.act = g == Goal::Lunch ? Act::Eat : Act::Idle;
        s.yaw = (hs & 1u) ? a + PI : a; // look at the well, or out over the village
        s.hasYaw = true;
        s.valid = true;
        break;
    }
    }
    return s;
}

std::vector<Vec3> VillageSystem::MakeRoute(GameContext& ctx, const VillageRec& v, const Vec3& from, int fromB,
                                           const Spot& to) const
{
    (void)ctx;
    std::vector<Vec3> pts;
    Vec3 cur = from;
    const Vec3 c = v.center;
    if (fromB >= 0 && fromB == to.building)
    {
        pts.push_back(to.stand);
        return pts;
    }
    if (fromB >= 0 && fromB < static_cast<int>(v.buildings.size()) && v.buildings[fromB].ready)
    {
        const Building& B = v.buildings[fromB];
        pts.push_back(B.doorIn);
        pts.push_back(B.doorOut);
        cur = B.doorOut;
    }
    const bool toB = to.building >= 0 && v.buildings[to.building].ready;
    const Vec3 dest = toB ? v.buildings[to.building].doorOut : to.stand;
    const float d0 = Dist2D(cur, c), d1 = Dist2D(dest, c);
    if (Dist2D(cur, dest) > 5.0f && (d0 > RING_R + 1.0f || d1 > RING_R + 1.0f || SegDist(c, cur, dest) < 2.8f))
    {
        auto ring = [&](float a) { return Vec3(c.x + std::sin(a) * RING_R, c.y, c.z + std::cos(a) * RING_R); };
        const float a0 = std::atan2(cur.x - c.x, cur.z - c.z), a1 = std::atan2(dest.x - c.x, dest.z - c.z);
        const float da = WrapAngle(a1 - a0);
        if (d0 > RING_R + 1.0f) pts.push_back(ring(a0));
        const int steps = static_cast<int>(std::fabs(da) / (PI / 6.0f));
        for (int i = 1; i <= steps; ++i) pts.push_back(ring(a0 + da * static_cast<float>(i) / static_cast<float>(steps + 1)));
        if (d1 > RING_R + 1.0f) pts.push_back(ring(a1));
    }
    if (toB)
    {
        const Building& B = v.buildings[to.building];
        pts.push_back(B.doorOut);
        pts.push_back(B.doorIn);
    }
    pts.push_back(to.stand);
    return pts;
}

void VillageSystem::Think(GameContext& ctx, int idx, bool force)
{
    NpcRec& n = *m_npcs[idx];
    if (n.village < 0) return;
    VillageRec& v = *m_villages[n.village];
    int param = -1;
    const Goal g = Decide(ctx, n, param);
    Villager* e = GetVillager(ctx, n);
    if (e && e->pinned) return;
    if (!force && g == n.goal && param == n.goalParam && n.spot.valid) return;
    for (int& o : v.benchOwner)
        if (o == idx) o = -1;
    Spot s = MakeSpot(ctx, n, g, param);
    if (!s.valid) s = MakeSpot(ctx, n, Goal::Wander, std::max(param, 0));
    n.goal = g;
    n.goalParam = param;
    if (e)
    {
        e->SetRoute(MakeRoute(ctx, v, e->pos, n.inside, s), s.act, s.actPos, s.yaw, s.hasYaw);
        e->indoors = false;
    }
    n.inside = s.building;
    n.spot = s;
}

Villager* VillageSystem::GetVillager(GameContext& ctx, NpcRec& n) const
{
    if (!n.entityId || !ctx.entities) return nullptr;
    auto* v = dynamic_cast<Villager*>(ctx.entities->Get(n.entityId));
    if (!v || !v->alive)
    {
        n.entityId = 0;
        n.present = false;
        return nullptr;
    }
    return v;
}

void VillageSystem::SpawnNpc(GameContext& ctx, int idx)
{
    NpcRec& n = *m_npcs[idx];
    if (!n.spot.valid || !ctx.entities) return;
    const Spot& s = n.spot;
    auto e = std::make_unique<Villager>(idx, n.prof);
    e->workProp = PropFor(n.prof.role);
    const bool seat = s.act == Act::Sit || s.act == Act::Sleep;
    e->pos = seat ? s.actPos : s.stand;
    e->standPos = s.stand;
    e->actPos = s.actPos;
    e->yaw = s.yaw;
    e->faceYaw = s.yaw;
    e->hasFaceYaw = s.hasYaw;
    e->goalAct = s.act;
    e->current = s.act;
    if (s.act == Act::Sit) e->sitAmt = 1.0f;
    if (s.act == Act::Sleep) e->lieAmt = 1.0f, e->blink = 0.0f;
    e->indoors = s.building >= 0;
    Entity* raw = ctx.entities->Add(std::move(e));
    n.entityId = raw ? raw->id : 0;
    n.present = n.entityId != 0;
    n.pos = s.stand;
}

void VillageSystem::Despawn(GameContext& ctx, NpcRec& n)
{
    if (Villager* e = GetVillager(ctx, n)) e->alive = false;
    n.entityId = 0;
    n.present = false;
}

// =============================================================================================
// Update
// =============================================================================================
void VillageSystem::Update(GameContext& ctx, float dt)
{
    ++m_frame;
    if (m_stats && ++m_statFrames >= 300)
    {
        int present = 0;
        for (const auto& n : m_npcs) present += n->present ? 1 : 0;
        LogInfo("Village: update %.3f ms/frame, hud %.3f ms/frame, %d villages, %d npcs (%d spawned)",
                m_updMs / m_statFrames, m_hudMs / m_statFrames, static_cast<int>(m_villages.size()),
                static_cast<int>(m_npcs.size()), present);
        m_updMs = m_hudMs = 0.0;
        m_statFrames = 0;
    }
    StatScope stat(m_stats, m_updMs);
    if (!ctx.world || !ctx.player) return;
    HandlePending(ctx);

    m_scanTimer -= dt;
    if (m_scanTimer <= 0.0f)
    {
        m_scanTimer = 1.0f;
        Scan(ctx);
    }

    const Vec3 pp = ctx.player->Position();
    // Music / mood inside a village.
    for (const auto& v : m_villages)
    {
        if (v->dim != ctx.dimension) continue;
        const StructureInfo& s = v->info;
        if (pp.x >= s.minX - 6 && pp.x <= s.maxX + 6 && pp.z >= s.minZ - 6 && pp.z <= s.maxZ + 6 && ctx.mood)
        {
            ctx.mood->inVillage = true;
            ctx.mood->musicOverride = MusicFor(s.theme);
        }
    }

    // Schedules, spawning and despawning: a few villagers per frame, each at most once a second.
    const int count = static_cast<int>(m_npcs.size());
    for (auto& np : m_npcs) np->thinkTimer -= dt;
    for (int k = 0, budget = 4; k < count && budget > 0; ++k)
    {
        m_thinkCursor = (m_thinkCursor + 1) % count;
        NpcRec& n = *m_npcs[m_thinkCursor];
        if (n.village < 0 || m_villages[n.village]->dim != ctx.dimension || n.thinkTimer > 0.0f) continue;
        --budget;
        n.thinkTimer = 1.0f;
        const VillageRec& v = *m_villages[n.village];
        const float villageDist = Dist2D(pp, v.center);
        if (villageDist > 220.0f)
        {
            if (n.entityId) Despawn(ctx, n);
            continue;
        }
        Think(ctx, m_thinkCursor, false);
        Villager* e = GetVillager(ctx, n);
        if (e)
        {
            if (Dist2D(e->pos, pp) > DESPAWN_DIST && !e->pinned) Despawn(ctx, n);
        }
        else if (n.spot.valid && Dist2D(n.spot.stand, pp) < SPAWN_DIST &&
                 ctx.world->IsBlockLoaded(static_cast<int>(std::floor(n.spot.stand.x)), static_cast<int>(std::floor(n.spot.stand.z))) &&
                 !(m_demo && n.village == m_demoVillage))
        {
            Think(ctx, m_thinkCursor, true); // refresh the spot with loaded terrain
            SpawnNpc(ctx, m_thinkCursor);
        }
    }

    UpdatePresent(ctx, dt);
    m_gossipTimer -= dt;
    if (m_gossipTimer <= 0.0f)
    {
        m_gossipTimer = 2.0f;
        UpdateGossip(ctx);
    }
    if (m_demo && !m_demoDone && m_frame > 30) RunDemo(ctx);

    if (!m_openDone && (m_openScreen == "demo_npc" || m_openScreen == "demo_gift") && m_frame > 50 && ctx.ui && !ctx.ui->IsOpen())
    {
        // Pick the villager nearest the centre of view (so the speaker is on screen).
        int best = -1;
        float bd = 1e9f;
        Vec3 look = ctx.player->LookDir();
        look.y = 0.0f;
        look = Length(look) > 0.01f ? Normalize(look) : Vec3(0.0f, 0.0f, 1.0f);
        for (int i = 0; i < count; ++i)
        {
            NpcRec& n = *m_npcs[i];
            if (!n.present) continue;
            Vec3 to = n.pos - pp;
            to.y = 0.0f;
            const float len = Length(to);
            if (len > 24.0f) continue;
            const float facing = len > 0.01f ? Dot(to, look) / len : 1.0f;
            const float d = (1.0f - facing) * 40.0f + len;
            if (d < bd) bd = d, best = i;
        }
        if (best >= 0)
        {
            m_openDone = true;
            if (m_openScreen == "demo_npc") BeginTalk(ctx, best);
            else
            {
                NpcRec& n = *m_npcs[best];
                EnsurePortrait(n);
                m_talkNpc = best;
                ctx.ui->Open(MakeGiftScreen(n.prof.name, &n.portrait, PortraitColor(n.prof.personality),
                                            [this, best](int slot) { m_pendingGiftNpc = best, m_pendingGiftSlot = slot; }),
                             ctx);
            }
        }
    }
}

void VillageSystem::UpdatePresent(GameContext& ctx, float dt)
{
    const Vec3 eye = ctx.player->EyePosition();
    const float h = ctx.calendar ? ctx.calendar->HourF() : 12.0f;
    const bool night = h >= 19.5f || h < 6.0f;
    bool rain = false;
    if (ctx.weather)
        rain = (ctx.weather->Rain() > 0.12f && !ctx.weather->IsSnow()) || ctx.weather->Kind() == WeatherKind::Storm;
    const bool uiOpen = ctx.ui && ctx.ui->IsOpen();
    if (m_talkNpc >= 0 && !uiOpen) m_talkNpc = -1;

    // Nearest lantern carriers get a real point light.
    std::vector<std::pair<float, Villager*>> lanterns;
    for (int i = 0; i < static_cast<int>(m_npcs.size()); ++i)
    {
        NpcRec& n = *m_npcs[i];
        Villager* e = GetVillager(ctx, n);
        if (!e) continue;
        n.present = true;
        n.pos = e->pos;
        e->indoors = n.spot.building >= 0 && !e->Travelling() && !e->pinned;
        e->umbrella = rain;
        e->lantern = night || (m_demo && e->pinned && night);
        e->emitLight = false;
        if (e->lanternAmt > 0.05f) lanterns.push_back({e->distToPlayer, e});

        if (m_talkNpc == i) e->TalkTo(eye, 0.3f);

        // Wave hello when the player comes close.
        n.greetCooldown -= dt;
        if (!e->pinned && n.greetCooldown <= 0.0f && e->distToPlayer < 6.0f && e->distToPlayer > 1.6f && m_talkNpc != i &&
            !e->Travelling() && e->current != Act::Sleep && e->current != Act::Sit && !uiOpen)
        {
            e->Wave(eye);
            n.greetCooldown = 90.0f;
            PostSound("npc.greet", e->Center(), 0.5f, 0.9f + static_cast<float>(n.prof.seed % 20u) * 0.01f);
        }
        // Ambient emotes: snoozing, humming.
        n.fxTimer -= dt;
        if (n.fxTimer <= 0.0f)
        {
            n.fxTimer = 5.0f + static_cast<float>((n.prof.seed + static_cast<uint32_t>(m_frame)) % 70u) * 0.1f;
            if (e->current == Act::Sleep && e->lieAmt > 0.8f) e->ShowEmote(Emote::Zzz, 4.0f);
            else if (e->emote == Emote::None && !e->Travelling() && e->current == Act::Idle && (n.prof.seed + m_frame) % 3 == 0)
                e->ShowEmote(n.prof.personality == Personality::Dreamy ? Emote::Star : Emote::Music, 2.5f);
        }
        if (e->distToPlayer > 28.0f) continue;
        // Blacksmith sparks on each hammer strike; watering-can droplets on the farm.
        const Vec3 fwd(std::sin(e->yaw), 0.0f, std::cos(e->yaw));
        if (e->workProp == WorkProp::Hammer && e->workAmt > 0.8f)
        {
            const float t = e->age + static_cast<float>(i) * 1.37f;
            const int strike = static_cast<int>(std::floor((t * 6.0f - PI * 0.5f) / (2.0f * PI)));
            if (strike != n.lastStrike)
            {
                n.lastStrike = strike;
                const Vec3 hp = e->pos + fwd * (0.55f * e->look.scale) + Vec3(0.12f, 0.45f * e->look.scale, 0.0f);
                Burst(ctx, ParticleType::HitSpark, hp, 6, 1.0f, 0.62f, 0.22f, 2.6f, 0.05f, 0.35f, 0.7f, 0.08f);
                PostSound("village.anvil", hp, 0.45f, 1.0f + static_cast<float>(strike & 3) * 0.04f);
            }
        }
        if (e->farmAmt > 0.8f && ((m_frame + i) % 8) == 0)
        {
            const Vec3 sp = e->pos + fwd * (0.6f * e->look.scale) + Vec3(0.0f, 0.35f * e->look.scale, 0.0f);
            Burst(ctx, ParticleType::Droplet, sp, 2, 0.55f, 0.75f, 1.0f, 0.8f, 0.04f, 0.5f, -0.2f, 0.06f);
        }
    }
    std::sort(lanterns.begin(), lanterns.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (size_t k = 0; k < lanterns.size() && k < 6; ++k) lanterns[k].second->emitLight = true;

    // Demo poses are refreshed every frame.
    if (m_demo && m_demoDone)
    {
        for (const auto& [npc, pose] : m_demoPoses)
        {
            Villager* e = GetVillager(ctx, *m_npcs[npc]);
            if (!e) continue;
            e->lantern = night;
            if (pose == 1 && e->waveAmt < 0.2f) e->Wave(eye);
            if (pose == 2) e->TalkTo(eye, 0.5f);
            if (pose == 3) e->moveAmt = 1.0f;
            if (pose == 0 && e->emote == Emote::None) e->ShowEmote(Emote::Heart, 3.0f), e->happy = 1.0f;
        }
    }
}

void VillageSystem::UpdateGossip(GameContext& ctx)
{
    std::vector<Villager*> idle;
    for (auto& np : m_npcs)
    {
        Villager* e = GetVillager(ctx, *np);
        if (!e || e->pinned) continue;
        if (e->current == Act::Chat)
        {
            // Drop the chat when the partner left.
            auto* p = dynamic_cast<Villager*>(ctx.entities->Get(e->chatPartner));
            if (!p || p->current != Act::Chat || p->Travelling())
            {
                e->current = Act::Idle;
                e->chatPartner = 0;
            }
            continue;
        }
        if (!e->Travelling() && e->current == Act::Idle && !e->indoors && np->spot.building < 0) idle.push_back(e);
    }
    for (size_t i = 0; i < idle.size(); ++i)
    {
        if (!idle[i] || idle[i]->current != Act::Idle) continue;
        for (size_t j = i + 1; j < idle.size(); ++j)
        {
            if (!idle[j] || idle[j]->current != Act::Idle) continue;
            if (Dist2D(idle[i]->pos, idle[j]->pos) > 4.5f) continue;
            Villager* a = idle[i];
            Villager* b = idle[j];
            a->current = b->current = Act::Chat;
            a->chatPartner = b->id;
            b->chatPartner = a->id;
            a->chatTarget = b->pos + Vec3(0.0f, 1.0f, 0.0f);
            b->chatTarget = a->pos + Vec3(0.0f, 1.0f, 0.0f);
            static const Emote kChat[] = {Emote::Music, Emote::Dots, Emote::Exclaim, Emote::Heart};
            a->ShowEmote(kChat[(a->id + static_cast<uint32_t>(m_frame)) % 4], 2.5f);
            break;
        }
    }
}

void VillageSystem::RunDemo(GameContext& ctx)
{
    const Vec3 pp = ctx.player->Position();
    if (!ctx.world->IsBlockLoaded(static_cast<int>(std::floor(pp.x)), static_cast<int>(std::floor(pp.z)))) return;
    int best = -1;
    float bd = 1e9f;
    for (int i = 0; i < static_cast<int>(m_villages.size()); ++i)
    {
        if (m_villages[i]->dim != ctx.dimension || m_villages[i]->npcs.empty()) continue;
        const float d = Dist2D(m_villages[i]->center, pp);
        if (d < bd) bd = d, best = i;
    }
    if (best < 0) return;
    m_demoDone = true;
    m_demoVillage = best;
    const VillageRec& v = *m_villages[best];
    Vec3 f = ctx.player->LookDir();
    f.y = 0.0f;
    if (Length(f) < 0.01f) f = Vec3(0.0f, 0.0f, 1.0f);
    f = Normalize(f);
    const int n = static_cast<int>(v.npcs.size());
    const bool wet = ctx.weather && ctx.weather->Rain() > 0.12f;
    for (int k = 0; k < n; ++k)
    {
        const int idx = v.npcs[k];
        NpcRec& rec = *m_npcs[idx];
        Despawn(ctx, rec);
        const float a = (static_cast<float>(k) - static_cast<float>(n - 1) * 0.5f) * 0.3f;
        const float c = std::cos(a), s = std::sin(a);
        const Vec3 dir(f.x * c + f.z * s, 0.0f, -f.x * s + f.z * c);
        // Stand on open ground near the player's level (not on a roof or inside the well).
        const float base = m_demoClose ? 2.4f + static_cast<float>(k % 2) * 0.6f
                                       : 4.6f + static_cast<float>(k % 2) * 1.1f;
        Vec3 p;
        bool ok = false;
        for (float dist : {base, base - 1.0f, base + 1.2f, base - 1.9f, base + 2.4f})
        {
            p = pp + dir * dist;
            p.y = GroundAt(ctx, p.x, pp.y + 2.5f, p.z);
            if (std::fabs(p.y - pp.y) < 0.3f && !BodyCollides(*ctx.world, p, 0.28f, 1.4f))
            {
                ok = true;
                break;
            }
        }
        if (!ok)
        {
            p = pp + dir * base;
            p.y = GroundAt(ctx, p.x, pp.y + 6.0f, p.z);
        }
        auto e = std::make_unique<Villager>(idx, rec.prof);
        e->pinned = true;
        e->pos = p;
        e->yaw = YawTo(p, pp);
        e->workProp = PropFor(rec.prof.role);
        const int pose = k % 7;
        switch (pose)
        {
        case 4: e->current = e->goalAct = Act::Work; break;
        case 5: e->current = e->goalAct = wet ? Act::Idle : Act::Eat; break;
        case 6: e->current = e->goalAct = Act::Farm; break;
        default: break;
        }
        Entity* raw = ctx.entities->Add(std::move(e));
        rec.entityId = raw ? raw->id : 0;
        rec.present = rec.entityId != 0;
        rec.pos = p;
        m_demoPoses.push_back({idx, pose});
    }
}

// =============================================================================================
// Talking
// =============================================================================================
bool VillageSystem::OnUse(GameContext& ctx, UseAction& use)
{
    if (use.button != 1 || !use.pressed || !ctx.player) return false;
    if (ctx.ui && ctx.ui->IsOpen()) return false;
    // Read a letter.
    if (use.stack && !use.stack->Empty() && (use.stack->id == m_letterItem || use.stack->id == m_heartLetterItem))
    {
        for (const Letter& l : m_letters)
            if (l.serial == use.stack->data)
            {
                ctx.ui->Open(MakeLetterScreen(l.from, l.text, l.heart), ctx);
                PostUiSound("ui.page");
                return true;
            }
        ctx.ui->Open(MakeLetterScreen("", "The ink has smudged in the rain... but you can tell it was written with love.",
                                      use.stack->id == m_heartLetterItem),
                     ctx);
        return true;
    }
    // Talk: the targeted villager, or the nearest one in front within 3.5 blocks.
    if (auto* v = dynamic_cast<Villager*>(use.entity)) return BeginTalk(ctx, v->npc);
    if (use.entity) return false;
    const bool placing = Items::Get(use.item).placesBlock != BlockId::Air && use.hasBlock;
    if (placing) return false;
    int best = -1;
    float bestScore = 1e9f;
    for (int i = 0; i < static_cast<int>(m_npcs.size()); ++i)
    {
        NpcRec& n = *m_npcs[i];
        if (!n.present) continue;
        Villager* e = GetVillager(ctx, n);
        if (!e) continue;
        const Vec3 to = e->Center() - use.eye;
        const float d = Length(to);
        if (d > 3.5f || d < 0.01f) continue;
        const float dot = Dot(to * (1.0f / d), use.dir);
        if (dot < 0.8f) continue;
        const float score = d * (2.0f - dot);
        if (score < bestScore) bestScore = score, best = i;
    }
    return best >= 0 && BeginTalk(ctx, best);
}

bool VillageSystem::IsBirthday(const GameContext& ctx, const NpcRec& n) const
{
    return ctx.calendar && static_cast<int>(ctx.calendar->season) == n.prof.birthSeason && ctx.calendar->day == n.prof.birthDay;
}

NpcInfo VillageSystem::MakeInfo(const NpcRec& n) const
{
    NpcInfo i;
    i.key = n.prof.key;
    i.name = n.prof.name;
    i.role = n.prof.role;
    i.personality = PersonalityName(n.prof.personality);
    i.villageId = n.prof.villageId;
    i.villageName = n.prof.villageName;
    i.theme = n.prof.theme;
    i.pos = n.pos;
    i.present = n.present;
    i.friendship = n.friendship;
    return i;
}

int VillageSystem::FindNpc(const std::string& key) const
{
    for (size_t i = 0; i < m_npcs.size(); ++i)
        if (m_npcs[i]->prof.key == key) return static_cast<int>(i);
    return -1;
}

std::vector<std::string> VillageSystem::SmallTalk(GameContext& ctx, NpcRec& n)
{
    const int today = ctx.calendar ? ctx.calendar->TotalDays() : 0;
    const float hour = ctx.calendar ? ctx.calendar->HourF() : 12.0f;
    const bool again = n.lastTalkDay == today;
    const uint32_t h = Hash32(n.prof.seed, static_cast<uint32_t>(today), static_cast<uint32_t>(m_frame));
    const TimeSlot slot = hour >= 5.0f && hour < 12.0f ? TimeSlot::Morning
                          : hour >= 12.0f && hour < 17.0f ? TimeSlot::Afternoon
                          : hour >= 17.0f && hour < 21.0f ? TimeSlot::Evening
                                                           : TimeSlot::Night;
    WeatherTalk wt = WeatherTalk::Clear;
    std::string weatherWord = "sunshine";
    if (ctx.weather)
    {
        switch (ctx.weather->Kind())
        {
        case WeatherKind::Rain: wt = ctx.weather->IsSnow() ? WeatherTalk::Snow : WeatherTalk::Rain; break;
        case WeatherKind::Storm: wt = WeatherTalk::Storm; break;
        case WeatherKind::Snow: wt = WeatherTalk::Snow; break;
        case WeatherKind::Fog: wt = WeatherTalk::Fog; break;
        case WeatherKind::Sandstorm: wt = WeatherTalk::Sandstorm; break;
        case WeatherKind::Cloudy: wt = WeatherTalk::Cloudy; break;
        default: break;
        }
        weatherWord = LowerStr(ctx.weather->Name());
    }
    const int season = ctx.calendar ? static_cast<int>(ctx.calendar->season) : 0;
    const char* seasonName = SeasonName(static_cast<Season>(season));
    const Personality pers = n.prof.personality;
    const bool sunday = ctx.calendar && ctx.calendar->Weekday() == 6;

    std::vector<std::string> raw;
    raw.push_back(again ? RepeatLine(pers, h) : GreetingLine(pers, slot, h));
    if (IsBirthday(ctx, n) && !again) raw.push_back(BirthdayLine(pers));
    const uint32_t pick = (h >> 8) % 6u;
    const char* second = nullptr;
    if (wt != WeatherTalk::Clear && (pick < 2 || !again)) second = WeatherLine(wt, h >> 3);
    else if (pick == 0) second = SeasonLine(season, h >> 5);
    else if (pick == 1) second = FriendshipLine(pers, n.friendship / 100, h >> 2);
    else if (pick == 2) second = RoleLine(n.prof.role, sunday, h >> 4);
    else if (pick == 3) second = ThemeLine(n.prof.look.outfit, h >> 6);
    else if (pick == 4) second = WeatherLine(wt, h >> 7);
    else second = FriendshipLine(pers, n.friendship / 100, h >> 9);
    if (second) raw.push_back(second);
    std::vector<std::string> pages;
    for (const std::string& s : raw) pages.push_back(Fill(s, n.prof, weatherWord.c_str(), seasonName));
    return pages;
}

bool VillageSystem::HeartSceneDue(const NpcRec& n, int& level) const
{
    const int hearts = n.friendship / 100;
    for (int k = 0; k < 4; ++k)
        if (hearts >= 2 * (k + 1) && !(n.scenes & (1u << k)))
        {
            level = k;
            return true;
        }
    return false;
}

void VillageSystem::DeliverLetter(GameContext& ctx, NpcRec& n, const std::string& text, bool heart)
{
    Letter l;
    l.serial = m_nextLetter++;
    l.from = n.prof.name;
    l.text = text;
    l.heart = heart;
    m_letters.push_back(l);
    const ItemId id = heart ? m_heartLetterItem : m_letterItem;
    if (ctx.inventory && ctx.inventory->Add(id, 1, l.serial) > 0)
    {
        ctx.Toast(std::string("Received a letter from ") + n.prof.first + "!", UiTheme::pink);
        ctx.Post(GameEventType::ItemGained, "", 0, id, 1);
    }
    else
        ctx.Toast("Your bag is full - the letter fluttered away...", UiTheme::bad);
}

void VillageSystem::PlayHeartScene(GameContext& ctx, int idx, int level, std::vector<std::string>& pages)
{
    NpcRec& n = *m_npcs[idx];
    for (const std::string& s : HeartScene(n.prof.personality, level)) pages.push_back(Fill(s, n.prof, nullptr, nullptr));
    n.scenes = static_cast<uint8_t>(n.scenes | (1u << level));
    std::string slug = n.prof.key.substr(4);
    std::replace(slug.begin(), slug.end(), '.', '_');
    auto giveFirst = [&](std::initializer_list<const char*> keys) {
        for (const char* k : keys)
        {
            const ItemId id = Items::Find(k);
            if (id != ITEM_NONE && ctx.game)
            {
                ctx.game->GiveItem(id, 1, true);
                return;
            }
        }
    };
    switch (level)
    {
    case 0:
    {
        const char* key = RecipeFor(n.prof.personality);
        if (const Recipe* r = Recipes::Find(key))
        {
            if (ctx.collections) ctx.collections->Discover(std::string("recipe.") + key);
            const ItemId out = Items::Find(r->output);
            ctx.Toast(std::string("Recipe shared: ") + (out ? Items::Get(out).name : std::string(key)), UiTheme::butter);
        }
        break;
    }
    case 1:
    {
        DeliverLetter(ctx, n, LetterText(n.prof.personality, 1, n.prof), false);
        std::string love = n.prof.tastes.loves.empty() ? std::string("food.berry_pie") : n.prof.tastes.loves.front();
        giveFirst({love.c_str(), "food.berry_pie", "food.bread"});
        break;
    }
    case 2:
        if (ctx.collections) ctx.collections->Discover("flag." + slug + "_secret");
        ctx.Toast(n.prof.first + " shared a secret with you.", UiTheme::lavender);
        break;
    default:
        DeliverLetter(ctx, n, LetterText(n.prof.personality, 3, n.prof), true);
        giveFirst({"gem.moonstone", "gem.skyglass", "ingot.gold", "gem.jade"});
        if (ctx.collections) ctx.collections->Discover("flag." + slug + "_bestie");
        ctx.Toast("You and " + n.prof.first + " are best friends!", UiTheme::pink);
        break;
    }
    PostUiSound("npc.happy");
    if (Villager* e = GetVillager(ctx, n))
    {
        Burst(ctx, ParticleType::Sparkle, e->Center() + Vec3(0.0f, 0.6f, 0.0f), 10, 1.0f, 0.8f, 0.4f, 1.4f, 0.12f, 1.2f, 0.8f, 0.4f);
        e->happy = 1.0f;
    }
}

bool VillageSystem::BeginTalk(GameContext& ctx, int idx)
{
    if (idx < 0 || idx >= static_cast<int>(m_npcs.size()) || !ctx.ui || ctx.ui->IsOpen() || !ctx.player) return false;
    NpcRec& n = *m_npcs[idx];
    Villager* e = GetVillager(ctx, n);
    if (!e) return false;
    EnsurePortrait(n);
    const Vec3 eye = ctx.player->EyePosition();
    const uint32_t pc = PortraitColor(n.prof.personality);
    if (e->current == Act::Sleep && e->lieAmt > 0.5f)
    {
        e->ShowEmote(Emote::Zzz, 3.0f);
        OpenDialogue(ctx, n.prof.name, {SleepTalkLine(Hash32(n.prof.seed, static_cast<uint32_t>(m_frame)))}, {},
                     [](int) {}, &n.portrait, pc);
        return true;
    }
    e->TalkTo(eye, 1.0f);
    m_talkNpc = idx;
    PostSound("npc.talk", e->Center(), 0.8f, 0.85f + static_cast<float>(n.prof.seed % 30u) * 0.01f);
    ctx.Post(GameEventType::NpcTalked, n.prof.key, 0, ITEM_NONE, 1);
    const int today = ctx.calendar ? ctx.calendar->TotalDays() : 0;

    std::vector<std::string> pages;
    const NpcInfo info = MakeInfo(n);
    bool overridden = false;
    for (const char* name : NPC_TALK_PROVIDERS)
    {
        auto* prov = dynamic_cast<INpcTalkProvider*>(ctx.FindSystem(name));
        if (prov && prov->GetTalkOverride(ctx, info, pages) && !pages.empty())
        {
            overridden = true;
            break;
        }
    }
    int level = -1;
    if (!overridden)
    {
        if (!n.met)
        {
            for (const std::string& s : IntroPages(n.prof.personality)) pages.push_back(Fill(s, n.prof, nullptr, nullptr));
            n.met = true;
            e->ShowEmote(Emote::Exclaim, 2.0f);
        }
        else if (HeartSceneDue(n, level))
            PlayHeartScene(ctx, idx, level, pages);
        else
            pages = SmallTalk(ctx, n);
    }
    if (n.lastTalkDay != today)
    {
        n.lastTalkDay = today;
        AddFriendship(ctx, n.prof.key, 20);
    }
    OpenTalk(ctx, idx, pages, true);
    return true;
}

void VillageSystem::OpenTalk(GameContext& ctx, int idx, std::vector<std::string> pages, bool withChoices)
{
    NpcRec& n = *m_npcs[idx];
    EnsurePortrait(n);
    std::vector<std::string> labels;
    m_options.clear();
    if (withChoices)
    {
        const NpcInfo info = MakeInfo(n);
        for (const char* name : NPC_TALK_PROVIDERS)
            if (auto* prov = dynamic_cast<INpcTalkProvider*>(ctx.FindSystem(name))) prov->GetTalkOptions(ctx, info, m_options);
        std::stable_sort(m_options.begin(), m_options.end(),
                         [](const NpcTalkOption& a, const NpcTalkOption& b) { return a.priority > b.priority; });
        for (const auto& o : m_options) labels.push_back(o.label);
        labels.push_back("Give a gift");
        labels.push_back("Goodbye");
    }
    m_talkNpc = idx;
    OpenDialogue(
        ctx, n.prof.name, pages, labels,
        [this, idx, withChoices](int c) {
            if (withChoices) m_pending = {idx, c};
        },
        &n.portrait, PortraitColor(n.prof.personality));
}

void VillageSystem::HandlePending(GameContext& ctx)
{
    if (m_pending.choice != -2 && m_pending.npc >= 0)
    {
        const int idx = m_pending.npc, c = m_pending.choice;
        m_pending = {};
        NpcRec& n = *m_npcs[idx];
        ctx.Post(GameEventType::DialogueChoice, n.prof.key, c, ITEM_NONE, 1);
        const int nOpt = static_cast<int>(m_options.size());
        const int today = ctx.calendar ? ctx.calendar->TotalDays() : 0;
        if (c >= 0 && c < nOpt)
        {
            auto fn = m_options[c].onPick;
            m_options.clear();
            if (fn) fn(ctx);
        }
        else if (c == nOpt)
        {
            if (n.lastGiftDay == today)
                OpenTalk(ctx, idx, {Fill(AlreadyGiftedLine(n.prof.personality), n.prof, nullptr, nullptr)}, false);
            else if (ctx.ui)
            {
                m_talkNpc = idx;
                ctx.ui->Open(MakeGiftScreen(n.prof.name, &n.portrait, PortraitColor(n.prof.personality),
                                            [this, idx](int slot) { m_pendingGiftNpc = idx, m_pendingGiftSlot = slot; }),
                             ctx);
            }
        }
        else if (Villager* e = GetVillager(ctx, n))
            e->Wave(ctx.player->EyePosition());
    }
    if (m_pendingGiftNpc >= 0)
    {
        const int idx = m_pendingGiftNpc, slot = m_pendingGiftSlot;
        m_pendingGiftNpc = -1;
        GiveGift(ctx, idx, slot);
    }
}

void VillageSystem::GiveGift(GameContext& ctx, int idx, int slot)
{
    if (!ctx.inventory || slot < 0 || slot >= Inventory::SLOTS) return;
    NpcRec& n = *m_npcs[idx];
    ItemStack& st = ctx.inventory->Slot(slot);
    if (st.Empty() || !(Items::Get(st.id).flags & ITEMF_GIFTABLE)) return;
    const ItemId id = st.id;
    if (--st.count <= 0) st = ItemStack{};
    const Reaction r = ReactionTo(n.prof, id);
    const int ri = static_cast<int>(r);
    int pts = r == Reaction::Love ? 80 : r == Reaction::Like ? 45 : r == Reaction::Neutral ? 20 : -20;
    const bool bday = IsBirthday(ctx, n);
    if (bday) pts *= 2;
    n.lastGiftDay = ctx.calendar ? ctx.calendar->TotalDays() : 0;
    AddFriendship(ctx, n.prof.key, pts);
    ctx.Post(GameEventType::GiftGiven, n.prof.key, ri, id, 1);

    if (Villager* e = GetVillager(ctx, n))
    {
        e->Celebrate(ri);
        const Vec3 head = e->pos + Vec3(0.0f, e->height + 0.1f, 0.0f);
        if (r == Reaction::Love)
        {
            Burst(ctx, ParticleType::Heart, head, 10, 1.0f, 0.35f, 0.55f, 1.0f, 0.22f, 1.6f, 1.0f, 0.35f);
            Burst(ctx, ParticleType::Sparkle, head, 8, 1.0f, 0.8f, 0.4f, 1.6f, 0.1f, 1.0f, 0.6f, 0.4f);
        }
        else if (r == Reaction::Like)
            Burst(ctx, ParticleType::Heart, head, 4, 1.0f, 0.35f, 0.55f, 0.8f, 0.2f, 1.4f, 1.0f, 0.3f);
        else if (r == Reaction::Neutral)
            Burst(ctx, ParticleType::Sparkle, head, 4, 1.0f, 0.9f, 0.6f, 1.0f, 0.08f, 0.8f, 0.6f, 0.3f);
        else
            Burst(ctx, ParticleType::Smoke, head, 4, 0.45f, 0.42f, 0.45f, 0.6f, 0.18f, 1.0f, 0.8f, 0.2f);
    }
    PostUiSound(r == Reaction::Love ? "npc.love" : r == Reaction::Dislike ? "npc.sad" : "npc.happy");
    std::vector<std::string> pages;
    pages.push_back(Fill(GiftLine(n.prof.personality, ri, Hash32(n.prof.seed, id)), n.prof, nullptr, nullptr));
    if (bday && ri >= 0) pages.push_back(BirthdayGiftLine(n.prof.seed + id));
    OpenTalk(ctx, idx, pages, false);
}

// =============================================================================================
// INpcDirectory
// =============================================================================================
void VillageSystem::GetNpcs(std::vector<NpcInfo>& out) const
{
    for (const auto& n : m_npcs) out.push_back(MakeInfo(*n));
}

bool VillageSystem::GetNpc(const std::string& key, NpcInfo& out) const
{
    const int i = FindNpc(key);
    if (i < 0) return false;
    out = MakeInfo(*m_npcs[i]);
    return true;
}

void VillageSystem::AddFriendship(GameContext& ctx, const std::string& key, int points)
{
    const int i = FindNpc(key);
    if (i < 0) return;
    NpcRec& n = *m_npcs[i];
    const int before = n.friendship / 100;
    n.friendship = std::clamp(n.friendship + points, 0, 1000);
    const int after = n.friendship / 100;
    if (after > before)
    {
        ctx.Toast(n.prof.first + ": " + std::to_string(after) + (after == 1 ? " heart!" : " hearts!"), UiTheme::pink);
        PostUiSound("npc.heart");
        if (Villager* e = GetVillager(ctx, n))
            Burst(ctx, ParticleType::Heart, e->pos + Vec3(0.0f, e->height + 0.2f, 0.0f), 6, 1.0f, 0.35f, 0.55f, 0.9f, 0.24f,
                  1.6f, 1.0f, 0.3f);
    }
}

uint32_t VillageSystem::VillageAt(const Vec3& p) const
{
    for (const auto& v : m_villages)
    {
        const StructureInfo& s = v->info;
        if (p.x >= static_cast<float>(s.minX) && p.x <= static_cast<float>(s.maxX) + 1.0f && p.z >= static_cast<float>(s.minZ) &&
            p.z <= static_cast<float>(s.maxZ) + 1.0f)
            return s.id;
    }
    return 0;
}

// =============================================================================================
// HUD: name tags, hearts and emote bubbles
// =============================================================================================
void VillageSystem::DrawHud(const GameContext& ctx, UiDrawList& ui)
{
    StatScope stat(m_stats, m_hudMs);
    if (!ctx.player || !ctx.entities || !ctx.world) return;
    if (ctx.ui && ctx.ui->IsOpen() && m_talkNpc < 0) return;
    using namespace DirectX;
    const Vec3 eye = ctx.player->EyePosition();
    const Vec3 fwd = ctx.player->LookDir();
    const XMMATRIX view = XMMatrixLookToLH(XMVectorSet(eye.x, eye.y, eye.z, 1.0f), XMVectorSet(fwd.x, fwd.y, fwd.z, 0.0f),
                                           XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f));
    const float aspect = static_cast<float>(ctx.screenW) / static_cast<float>(std::max(1, ctx.screenH));
    const XMMATRIX vp = view * XMMatrixPerspectiveFovLH(ctx.player->FovY(), aspect, 0.05f, 500.0f);
    UiPainter p;
    p.Begin(&ui, ctx.screenW, ctx.screenH);
    const float t = ctx.time;

    for (int i = 0; i < static_cast<int>(m_npcs.size()); ++i)
    {
        const NpcRec& n = *m_npcs[i];
        if (!n.present || !n.entityId) continue;
        const auto* e = dynamic_cast<const Villager*>(ctx.entities->Get(n.entityId));
        if (!e) continue;
        const float d = Length(e->pos - eye);
        if (d > 24.0f) continue;
        const float top = e->height * (1.0f - 0.55f * e->lieAmt) - 0.36f * e->sitAmt + 0.28f;
        const Vec3 head = e->pos + Vec3(0.0f, top, 0.0f);
        const XMVECTOR cl = XMVector4Transform(XMVectorSet(head.x, head.y, head.z, 1.0f), vp);
        const float w = XMVectorGetW(cl);
        if (w < 0.2f) continue;
        const float nx = XMVectorGetX(cl) / w, ny = XMVectorGetY(cl) / w;
        if (std::fabs(nx) > 1.15f || std::fabs(ny) > 1.15f) continue;
        if (!HasLineOfSight(*ctx.world, eye, head)) continue;
        const float sx = std::floor((nx * 0.5f + 0.5f) * p.Width());
        float sy = std::floor((0.5f - ny * 0.5f) * p.Height());

        // Name tag + hearts (close range only).
        const float tagA = std::clamp((13.0f - d) / 4.0f, 0.0f, 1.0f) * (m_talkNpc == i ? 0.0f : 1.0f);
        if (tagA > 0.01f)
        {
            const std::string& name = n.prof.name;
            const float tw = p.TextW(name, 0.75f);
            UiRect r{sx - tw * 0.5f - 5.0f, sy - 13.0f, tw + 10.0f, 10.0f};
            p.Rect(r, UiColor::Alpha(UiTheme::plate, tagA), 4.0f, UiColor::Alpha(UiTheme::plateLine, tagA), 0.75f,
                   UiColor::Alpha(UiTheme::plateBottom, tagA));
            p.Text(sx, r.y + 1.5f, name, 0.75f, UiColor::Alpha(IsBirthday(ctx, n) ? UiTheme::textGold : UiTheme::textLight, tagA), 1,
                   UiColor::Alpha(UiTheme::textShadow, tagA));
            const int hearts = n.friendship / 100;
            const float hx0 = sx - 5.5f * 5.0f;
            for (int k = 0; k < 10; ++k)
                p.Image(UiRect{hx0 + static_cast<float>(k) * 5.5f, r.Bottom() + 1.5f, 5.0f, 5.0f},
                        UiSpriteImage(k < hearts ? UiSprite::HeartFull : UiSprite::HeartEmpty), UiColor::Alpha(0xFFFFFFFFu, tagA * (k < hearts ? 1.0f : 0.7f)));
            if (IsBirthday(ctx, n))
                p.Text(sx, r.y - 9.0f, "Birthday!", 0.75f, UiColor::Alpha(UiTheme::textGold, tagA), 1, UiColor::Alpha(UiTheme::textShadow, tagA));
            sy = r.y - (IsBirthday(ctx, n) ? 10.0f : 1.0f);
        }

        // Emote bubble (or "!" for someone new / with a story to tell).
        Emote em = e->emote;
        int lvl = 0;
        if (em == Emote::None && (!n.met || HeartSceneDue(n, lvl)) && e->current != Act::Sleep) em = Emote::Exclaim;
        if (em == Emote::None) continue;
        const float bubA = std::clamp((24.0f - d) / 5.0f, 0.0f, 1.0f);
        const float bob = std::sin(t * 3.0f + static_cast<float>(i)) * 1.2f;
        const float pop = e->emoteTimer > 0.0f ? std::min(1.0f, (e->emoteTimer) * 4.0f) : 1.0f;
        const float bw = 15.0f * pop, bh = 12.0f * pop;
        UiRect b{sx - bw * 0.5f, sy - bh - 5.0f + bob, bw, bh};
        p.Shadow(b, 5.0f, 3.0f, UiColor::Alpha(UiTheme::shadow, bubA), 1.0f);
        p.Rect(b, UiColor::Alpha(0xFFFFFFFFu, bubA), 5.0f, UiColor::Alpha(UiTheme::cardLine, bubA), 1.0f, UiColor::Alpha(UiTheme::creamBottom, bubA));
        p.Rect(UiRect{sx - 1.5f, b.Bottom() - 0.5f, 3.0f, 3.0f}, UiColor::Alpha(UiTheme::creamBottom, bubA));
        if (pop < 0.6f) continue;
        const char* glyph = nullptr;
        uint32_t gc = UiTheme::text;
        switch (em)
        {
        case Emote::Heart: p.Image(UiRect{sx - 4.5f, b.y + 1.5f, 9.0f, 9.0f}, UiSpriteImage(UiSprite::HeartFull), UiColor::Alpha(0xFFFFFFFFu, bubA)); break;
        case Emote::Exclaim: glyph = "!", gc = UiTheme::coral; break;
        case Emote::Question: glyph = "?", gc = UiTheme::sky; break;
        case Emote::Music: glyph = "~", gc = UiColor::Rgb(0x6FA8DC); break;
        case Emote::Dots: glyph = "...", gc = UiTheme::textDim; break;
        case Emote::Zzz: glyph = "Zz", gc = UiColor::Rgb(0x8A7FD0); break;
        case Emote::Sweat: glyph = ";", gc = UiTheme::sky; break;
        case Emote::Angry: glyph = "#", gc = UiTheme::bad; break;
        case Emote::Star: glyph = "*", gc = UiColor::Rgb(0xE8B030); break;
        default: break;
        }
        if (glyph) p.TextIn(b, glyph, 1.0f, UiColor::Alpha(gc, bubA));
    }
}

// =============================================================================================
// Save / Load
// =============================================================================================
void VillageSystem::Save(SaveWriter& w) const
{
    w.U32(1);
    w.U32(static_cast<uint32_t>(m_npcs.size()));
    for (const auto& np : m_npcs)
    {
        const NpcRec& n = *np;
        w.Str(n.prof.key);
        w.Str(n.prof.name);
        w.Str(n.prof.role);
        w.Str(PersonalityName(n.prof.personality));
        w.U32(n.prof.villageId);
        w.Str(n.prof.villageName);
        w.U8(static_cast<uint8_t>(n.prof.theme));
        w.I32(n.friendship);
        w.Bool(n.met);
        w.I32(n.lastTalkDay);
        w.I32(n.lastGiftDay);
        w.U8(n.scenes);
    }
    w.U32(m_nextLetter);
    w.U32(static_cast<uint32_t>(m_letters.size()));
    for (const Letter& l : m_letters)
    {
        w.U32(l.serial);
        w.Str(l.from);
        w.Str(l.text);
        w.Bool(l.heart);
    }
}

void VillageSystem::Load(SaveReader& r, GameContext& ctx)
{
    (void)ctx;
    const uint32_t version = r.U32();
    if (!r.Ok() || version < 1) return;
    for (auto& n : m_npcs)
    {
        n->friendship = 0;
        n->met = false;
        n->lastTalkDay = n->lastGiftDay = -1;
        n->scenes = 0;
    }
    const uint32_t count = r.U32();
    for (uint32_t i = 0; i < count && r.Ok(); ++i)
    {
        NpcProfile p;
        p.key = r.Str();
        p.name = r.Str();
        p.role = r.Str();
        p.personality = PersonalityFromName(r.Str());
        p.villageId = r.U32();
        p.villageName = r.Str();
        p.theme = static_cast<Region>(r.U8());
        const int friendship = r.I32();
        const bool met = r.Bool();
        const int lastTalk = r.I32(), lastGift = r.I32();
        const uint8_t scenes = r.U8();
        if (!r.Ok()) break;
        int idx = FindNpc(p.key);
        if (idx < 0)
        {
            // Not generated yet this session: keep a stub until its village is found again.
            m_npcs.push_back(std::make_unique<NpcRec>());
            idx = static_cast<int>(m_npcs.size()) - 1;
            p.first = p.name.rfind("Mayor ", 0) == 0 ? p.name.substr(6) : p.name;
            m_npcs[idx]->prof = p;
        }
        NpcRec& n = *m_npcs[idx];
        n.friendship = std::clamp(friendship, 0, 1000);
        n.met = met;
        n.lastTalkDay = lastTalk;
        n.lastGiftDay = lastGift;
        n.scenes = scenes;
    }
    m_letters.clear();
    m_nextLetter = r.U32();
    const uint32_t letters = r.U32();
    for (uint32_t i = 0; i < letters && r.Ok(); ++i)
    {
        Letter l;
        l.serial = r.U32();
        l.from = r.Str();
        l.text = r.Str();
        l.heart = r.Bool();
        if (r.Ok()) m_letters.push_back(std::move(l));
    }
    if (m_nextLetter == 0) m_nextLetter = 1;
}
} // namespace village
