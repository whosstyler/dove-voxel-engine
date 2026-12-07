#include "game/wildlife/WildlifeSystem.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>

#include "audio/SoundCue.h"
#include "game/Game.h"
#include "game/GameState.h"
#include "game/Particles.h"
#include "game/Player.h"
#include "game/SaveFile.h"
#include "game/Weather.h"
#include "game/EntityPhysics.h"
#include "world/World.h"

REGISTER_GAME_SYSTEM(WildlifeSystem, SYS_ORDER_WILDLIFE);

using namespace wildlife;

namespace
{
constexpr float PI_ = 3.14159265f;
constexpr int TOTAL_CAP = 60;
constexpr int BIRD_CAP = 18;
constexpr int BUG_CAP = 14;

constexpr uint32_t RM(Region r) { return 1u << static_cast<int>(r); }
constexpr uint32_t RM(Region a, Region b) { return RM(a) | RM(b); }
template <class... T> constexpr uint32_t RM(Region a, Region b, Region c, T... rest) { return RM(a) | RM(b, c, rest...); }

// ---- item icons (16..32 px sprites painted procedurally) ----
void Disc(uint32_t* px, int n, float cx, float cy, float r, uint32_t col)
{
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x)
        {
            float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
            if (dx * dx + dy * dy <= r * r) px[y * n + x] = col;
        }
}
void Rect(uint32_t* px, int n, float x0, float y0, float x1, float y1, uint32_t col)
{
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x)
            if (x + 0.5f >= x0 && x + 0.5f <= x1 && y + 0.5f >= y0 && y + 0.5f <= y1) px[y * n + x] = col;
}
void Clear(uint32_t* px, int n) { std::fill(px, px + n * n, 0u); }

void PaintBerries(uint32_t* px, int n)
{
    Clear(px, n);
    float s = n / 16.0f;
    Rect(px, n, 7 * s, 1 * s, 9 * s, 5 * s, RGBA8(70, 120, 50));
    Disc(px, n, 5 * s, 10 * s, 3.2f * s, RGBA8(150, 30, 90));
    Disc(px, n, 10.5f * s, 9 * s, 3.2f * s, RGBA8(176, 40, 100));
    Disc(px, n, 8 * s, 12.5f * s, 3.0f * s, RGBA8(130, 26, 84));
    Disc(px, n, 4.2f * s, 9 * s, 0.9f * s, RGBA8(250, 190, 220));
    Disc(px, n, 9.7f * s, 8 * s, 0.9f * s, RGBA8(255, 200, 224));
}
void PaintFishSnack(uint32_t* px, int n)
{
    Clear(px, n);
    float s = n / 16.0f;
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x)
        {
            float fx = (x + 0.5f) / s, fy = (y + 0.5f) / s;
            float ex = (fx - 7.0f) / 5.0f, ey = (fy - 8.0f) / 3.2f;
            if (ex * ex + ey * ey <= 1.0f) px[y * n + x] = fy > 8.5f ? RGBA8(214, 226, 236) : RGBA8(96, 150, 196);
            if (fx >= 11.5f && fx <= 15.0f && std::fabs(fy - 8.0f) <= (fx - 11.0f) * 1.2f) px[y * n + x] = RGBA8(88, 138, 186);
        }
    Disc(px, n, 4.2f * s, 7.2f * s, 0.8f * s, RGBA8(20, 24, 40));
}
void PaintBamboo(uint32_t* px, int n)
{
    Clear(px, n);
    float s = n / 16.0f;
    Rect(px, n, 6 * s, 1 * s, 10 * s, 15 * s, RGBA8(120, 184, 76));
    Rect(px, n, 6 * s, 1 * s, 7.4f * s, 15 * s, RGBA8(158, 214, 104));
    for (int i = 0; i < 3; ++i) Rect(px, n, 5.6f * s, (4.5f + i * 4.5f) * s, 10.4f * s, (5.4f + i * 4.5f) * s, RGBA8(70, 126, 50));
    Rect(px, n, 10 * s, 3 * s, 14 * s, 4.2f * s, RGBA8(96, 160, 64));
}
void PaintHoney(uint32_t* px, int n)
{
    Clear(px, n);
    float s = n / 16.0f;
    Rect(px, n, 4 * s, 5 * s, 12 * s, 14 * s, RGBA8(240, 170, 40));
    Rect(px, n, 4 * s, 5 * s, 6 * s, 14 * s, RGBA8(255, 206, 90));
    Rect(px, n, 5 * s, 2.5f * s, 11 * s, 5 * s, RGBA8(150, 100, 60));
    Rect(px, n, 4 * s, 11 * s, 12 * s, 14 * s, RGBA8(214, 140, 30));
    Rect(px, n, 6.5f * s, 7 * s, 9.5f * s, 10 * s, RGBA8(255, 240, 200));
}
void PaintEucalyptus(uint32_t* px, int n)
{
    Clear(px, n);
    float s = n / 16.0f;
    Rect(px, n, 7.4f * s, 2 * s, 8.6f * s, 15 * s, RGBA8(110, 90, 60));
    for (int i = 0; i < 3; ++i)
    {
        Disc(px, n, 5 * s, (5 + i * 3.5f) * s, 2.0f * s, RGBA8(138, 176, 150));
        Disc(px, n, 11 * s, (4 + i * 3.5f) * s, 2.0f * s, RGBA8(116, 160, 134));
    }
}

const SpeciesDef* Sp(const char* key) { return FindSpecies(key); }

// First solid ground below (x, yStart, z) with two free cells above, skipping plants and leaves.
bool StandSpot(const World& w, int x, int z, int yStart, int maxDrop, float& gy, bool& water)
{
    water = false;
    for (int y = yStart; y > std::max(0, yStart - maxDrop); --y)
    {
        BlockId b = w.GetBlock(x, y, z);
        if (b == BlockId::Water)
        {
            water = true;
            return false;
        }
        const BlockInfo& bi = GetBlockInfo(b);
        if (!bi.solid || bi.waving) continue;
        BlockId a1 = w.GetBlock(x, y + 1, z), a2 = w.GetBlock(x, y + 2, z);
        if (GetBlockInfo(a1).solid || GetBlockInfo(a2).solid) return false;
        if (a1 == BlockId::Water) return false;
        gy = static_cast<float>(y + 1);
        return true;
    }
    return false;
}

bool WaterNear(const World& w, int x, int y, int z, int r)
{
    for (int dz = -r; dz <= r; dz += 2)
        for (int dx = -r; dx <= r; dx += 2)
            for (int dy = -1; dy <= 0; ++dy)
                if (w.GetBlock(x + dx, y + dy, z + dz) == BlockId::Water) return true;
    return false;
}
} // namespace

// ---------------------------------------------------------------------------------------------
void WildlifeSystem::RegisterContent()
{
    auto reg = [](const char* key, const char* name, const char* desc, uint32_t color, void (*icon)(uint32_t*, int), int price,
                  float energy, float health, ItemCategory cat) {
        if (Items::Find(key) != ITEM_NONE) return;
        ItemDef d;
        d.key = key;
        d.name = name;
        d.description = desc;
        d.category = cat;
        d.maxStack = 99;
        d.sellPrice = price;
        d.iconColor = color;
        d.paintIcon = icon;
        d.energy = energy;
        d.health = health;
        d.flags = ITEMF_GIFTABLE | (energy > 0.0f ? ITEMF_EDIBLE : 0u);
        Items::Register(d);
    };
    reg("food.berries", "Wild Berries", "Sweet and tart. Woodland creatures can't resist them.", 0xFF5A1E96u, PaintBerries, 8, 6.0f, 2.0f,
        ItemCategory::Forage);
    reg("food.fish_snack", "Fish Snack", "A little dried fish. Foxes, penguins and gulls adore it.", 0xFFC49660u, PaintFishSnack, 12, 0.0f, 0.0f,
        ItemCategory::Food);
    reg("food.bamboo", "Fresh Bamboo", "A tender green shoot. Pandas will happily munch it.", 0xFF4CB878u, PaintBamboo, 10, 0.0f, 0.0f,
        ItemCategory::Forage);
    reg("food.honey", "Honey Jar", "Golden and sticky. Bears (and butterflies) love it.", 0xFF28AAF0u, PaintHoney, 30, 12.0f, 4.0f,
        ItemCategory::Food);
    reg("food.eucalyptus", "Eucalyptus Sprig", "Fragrant grey-green leaves. A koala favourite.", 0xFF96B08Au, PaintEucalyptus, 10, 0.0f, 0.0f,
        ItemCategory::Forage);
}

void WildlifeSystem::Init(GameContext& ctx)
{
    (void)ctx;
    m_counts.assign(SpeciesCount(), 0);
    BuildRules();
    m_debugOnly = std::getenv("VOXEL_SPAWN") != nullptr && std::getenv("VOXEL_SPAWN_KEEP") == nullptr;
}

void WildlifeSystem::OnNewGame(GameContext& ctx)
{
    ClearAffinity();
    if (!ctx.game) return;
    // A handful of treats so the first meadow encounter can already become a friendship.
    ctx.game->GiveItem(Items::Find("food.berries"), 6, false);
    ctx.game->GiveItem(Items::Find("food.fish_snack"), 4, false);
    ctx.game->GiveItem(Items::Find("food.bamboo"), 3, false);
    ctx.game->GiveItem(Items::Find("food.honey"), 2, false);
}

void WildlifeSystem::OnDimensionChanged(GameContext& ctx)
{
    (void)ctx;
    Flocks().clear();
    std::fill(m_counts.begin(), m_counts.end(), 0);
    m_total = m_birds = m_bugs = 0;
    m_fillTimer = 12.0f;
    m_flockTimer = 4.0f;
    m_censusTimer = 0.0f;
    m_spawnTimer = 0.0f;
}

void WildlifeSystem::Save(SaveWriter& w) const
{
    struct Ctx
    {
        std::vector<std::pair<std::string, int>> v;
    } c;
    ForEachAffinity([](const std::string& s, int n, void* u) { static_cast<Ctx*>(u)->v.emplace_back(s, n); }, &c);
    w.U32(static_cast<uint32_t>(c.v.size()));
    for (const auto& kv : c.v)
    {
        w.Str(kv.first);
        w.I32(kv.second);
    }
}

void WildlifeSystem::Load(SaveReader& r, GameContext& ctx)
{
    (void)ctx;
    ClearAffinity();
    uint32_t n = r.U32();
    for (uint32_t i = 0; i < n && i < 512 && r.Ok(); ++i)
    {
        std::string s = r.Str();
        int v = r.I32();
        if (r.Ok()) SetAffinity(s, v);
    }
}

// ---------------------------------------------------------------------------------------------
// Spawn tables
// ---------------------------------------------------------------------------------------------
void WildlifeSystem::BuildRules()
{
    m_rules.clear();
    using R = Region;
    auto add = [&](const char* key, uint32_t regions, float weight, float day, float night, float rain, int gmin, int gmax, Place place,
                   uint8_t seasons = 15, bool flock = false) {
        const SpeciesDef* d = Sp(key);
        if (!d) return;
        Rule r;
        r.species = SpeciesIndex(d);
        r.regions = regions;
        r.weight = weight;
        r.day = day;
        r.night = night;
        r.rain = rain;
        r.gmin = gmin;
        r.gmax = gmax;
        r.place = place;
        r.seasons = seasons;
        r.flock = flock;
        m_rules.push_back(r);
    };
    const uint8_t NOWINTER = SEASON_BIT_SPRING | SEASON_BIT_SUMMER | SEASON_BIT_AUTUMN;
    const uint8_t WARM = SEASON_BIT_SPRING | SEASON_BIT_SUMMER;
    // ---- land mammals ----
    add("deer", RM(R::Forest, R::BirchForest, R::AutumnForest, R::Taiga, R::Meadow, R::CherryGrove), 3.0f, 1.0f, 0.4f, 0.6f, 1, 3, PLACE_GROUND);
    add("deer", RM(R::Plains, R::Savanna, R::Mountains), 1.2f, 1.0f, 0.4f, 0.6f, 1, 2, PLACE_GROUND);
    add("fox", RM(R::Forest, R::BirchForest, R::AutumnForest, R::Taiga, R::Snow, R::CherryGrove, R::Meadow), 1.2f, 0.8f, 1.3f, 0.5f, 1, 1, PLACE_GROUND);
    add("rabbit", RM(R::Meadow, R::Plains, R::CherryGrove), 3.5f, 1.0f, 0.3f, 0.5f, 1, 3, PLACE_GROUND);
    add("rabbit", RM(R::Forest, R::BirchForest, R::Taiga, R::Snow, R::AutumnForest, R::Savanna), 1.2f, 1.0f, 0.3f, 0.5f, 1, 2, PLACE_GROUND);
    add("squirrel", RM(R::Forest, R::BirchForest, R::AutumnForest, R::Taiga, R::CherryGrove), 2.5f, 1.0f, 0.0f, 0.4f, 1, 1, PLACE_TRUNK);
    add("squirrel", RM(R::Jungle), 1.0f, 1.0f, 0.0f, 0.4f, 1, 1, PLACE_TRUNK);
    add("bear", RM(R::Forest, R::Taiga, R::AutumnForest, R::Snow, R::Mountains), 0.6f, 1.0f, 0.5f, 0.8f, 1, 1, PLACE_GROUND);
    add("koala", RM(R::Jungle, R::Savanna), 1.6f, 1.0f, 0.5f, 0.8f, 1, 1, PLACE_TRUNK);
    add("panda", RM(R::BambooJungle), 2.5f, 1.0f, 0.6f, 0.8f, 1, 2, PLACE_GROUND);
    add("penguin", RM(R::Snow), 2.5f, 1.0f, 0.4f, 0.8f, 3, 6, PLACE_GROUND);
    add("penguin", RM(R::SnowyPeaks), 0.4f, 1.0f, 0.4f, 0.8f, 2, 3, PLACE_GROUND);
    // ---- amphibians ----
    add("frog", RM(R::Swamp), 3.0f, 1.0f, 1.4f, 2.5f, 1, 3, PLACE_WATER);
    add("frog", RM(R::Jungle, R::River, R::Lake, R::LostJungle, R::BambooJungle), 0.9f, 1.0f, 1.2f, 2.0f, 1, 2, PLACE_WATER);
    // ---- birds (perched; flocks use the same rows) ----
    add("bird.sparrow", RM(R::Plains, R::Meadow, R::Savanna, R::Forest, R::Beach), 1.5f, 1.0f, 0.0f, 0.2f, 1, 2, PLACE_PERCH, 15, true);
    add("bird.robin", RM(R::Forest, R::AutumnForest, R::BirchForest, R::CherryGrove, R::Taiga), 1.5f, 1.0f, 0.0f, 0.2f, 1, 2, PLACE_PERCH, 15, true);
    add("bird.bluejay", RM(R::BirchForest, R::Forest, R::Taiga, R::Mountains), 1.2f, 1.0f, 0.0f, 0.2f, 1, 2, PLACE_PERCH, 15, true);
    add("bird.finch", RM(R::Meadow, R::Plains, R::Savanna), 1.4f, 1.0f, 0.0f, 0.2f, 1, 2, PLACE_PERCH, 15, true);
    add("bird.parrot", RM(R::Jungle, R::BambooJungle, R::LostJungle), 2.2f, 1.0f, 0.0f, 0.3f, 1, 2, PLACE_PERCH, 15, true);
    add("bird.crow", RM(R::AutumnForest, R::Swamp, R::Snow, R::Taiga, R::Mountains), 1.0f, 1.0f, 0.0f, 0.3f, 1, 2, PLACE_PERCH, 15, true);
    add("bird.dove", RM(R::CherryGrove, R::Meadow, R::Plains, R::Snow, R::SkyIslands), 1.2f, 1.0f, 0.0f, 0.2f, 1, 2, PLACE_PERCH, 15, true);
    add("bird.kingfisher", RM(R::River, R::Lake, R::Swamp), 1.2f, 1.0f, 0.0f, 0.2f, 1, 1, PLACE_WATER, 15, false);
    add("gull", RM(R::Beach), 3.0f, 1.0f, 0.0f, 0.3f, 2, 4, PLACE_PERCH, 15, true);
    add("gull", RM(R::Ocean, R::Lake, R::River), 0.5f, 1.0f, 0.0f, 0.3f, 1, 2, PLACE_PERCH, 15, true);
    add("owl", RM(R::Forest, R::BirchForest, R::AutumnForest, R::Taiga, R::Swamp, R::CherryGrove), 1.3f, 0.0f, 1.5f, 0.6f, 1, 1, PLACE_PERCH);
    add("owl", RM(R::Snow), 0.4f, 0.0f, 1.5f, 0.6f, 1, 1, PLACE_PERCH);
    // ---- bats ----
    add("bat", RM(R::Caves, R::CrystalCaverns, R::LostJungle, R::AncientCity, R::MagmaDepths), 3.0f, 1.0f, 1.0f, 1.0f, 1, 3, PLACE_CAVE);
    add("bat", RM(R::Forest, R::Swamp, R::Jungle, R::Savanna, R::Mountains), 0.8f, 0.0f, 1.0f, 0.4f, 1, 2, PLACE_AIR);
    // ---- bugs ----
    add("butterfly.monarch", RM(R::Plains, R::Meadow, R::Savanna, R::AutumnForest), 1.5f, 1.0f, 0.0f, 0.0f, 1, 3, PLACE_AIR, NOWINTER);
    add("butterfly.white", RM(R::Plains, R::Meadow, R::Forest, R::BirchForest, R::CherryGrove, R::SkyIslands), 1.5f, 1.0f, 0.0f, 0.0f, 1, 3, PLACE_AIR, NOWINTER);
    add("butterfly.blue", RM(R::Meadow, R::Jungle, R::BambooJungle, R::SkyIslands), 1.3f, 1.0f, 0.0f, 0.0f, 1, 2, PLACE_AIR, WARM | SEASON_BIT_AUTUMN);
    add("butterfly.pink", RM(R::CherryGrove), 3.0f, 1.0f, 0.0f, 0.0f, 2, 4, PLACE_AIR, NOWINTER);
    add("butterfly.yellow", RM(R::Meadow, R::Savanna, R::Plains), 1.2f, 1.0f, 0.0f, 0.0f, 1, 2, PLACE_AIR, WARM);
    add("butterfly.morpho", RM(R::Jungle, R::BambooJungle, R::LostJungle), 2.0f, 1.0f, 0.7f, 0.0f, 1, 2, PLACE_AIR);
    add("dragonfly", RM(R::Swamp, R::Lake, R::River, R::Jungle, R::Plains, R::Meadow, R::Forest), 1.5f, 1.0f, 0.0f, 0.0f, 1, 2, PLACE_WATER, NOWINTER);
}

// ---------------------------------------------------------------------------------------------
// Feeding
// ---------------------------------------------------------------------------------------------
bool WildlifeSystem::OnUse(GameContext& ctx, UseAction& use)
{
    if (use.button != 1 || !use.pressed || !use.entity || !use.stack || use.stack->Empty()) return false;
    WildAnimal* a = dynamic_cast<WildAnimal*>(use.entity);
    if (!a || !a->Likes(use.item)) return false;
    if (!a->Feedable())
    {
        ctx.Toast(std::string("The ") + a->DisplayName() + " is too scared to eat right now.", 0xFFE0E0E0u);
        return true;
    }
    Vec3 d = a->pos - ctx.player->Position();
    if (d.x * d.x + d.z * d.z > 7.0f * 7.0f) return false;
    a->Feed(ctx);
    if (ctx.inventory) ctx.inventory->ConsumeSelected(1);
    PostSound("item.eat", a->pos, 0.6f, 1.3f);
    return true;
}

// ---------------------------------------------------------------------------------------------
// Per-frame update
// ---------------------------------------------------------------------------------------------
void WildlifeSystem::Census(GameContext& ctx)
{
    std::fill(m_counts.begin(), m_counts.end(), 0);
    m_total = m_birds = m_bugs = 0;
    ctx.entities->ForEach([&](Entity& e) {
        WildAnimal* a = dynamic_cast<WildAnimal*>(&e);
        if (!a || !a->def) return;
        ++m_counts[SpeciesIndex(a->def)];
        ++m_total;
        if (a->def->model == Model::Songbird || a->def->model == Model::Gull) ++m_birds;
        if (a->def->kind == EntityKind::Bug) ++m_bugs;
    });
}

void WildlifeSystem::UpdateFlocks(GameContext& ctx, float dt)
{
    std::vector<FlockInfo>& fl = Flocks();
    if (fl.empty()) return;
    for (FlockInfo& f : fl)
    {
        f.center = Vec3();
        f.vel = Vec3();
        f.count = 0;
    }
    ctx.entities->ForEach([&](Entity& e) {
        if (e.kind != EntityKind::Animal) return;
        WildAnimal* a = dynamic_cast<WildAnimal*>(&e);
        if (!a || !a->flockId) return;
        for (FlockInfo& f : fl)
            if (f.id == a->flockId)
            {
                f.center += a->pos;
                f.vel += a->vel;
                ++f.count;
                break;
            }
    });
    for (size_t i = 0; i < fl.size();)
    {
        FlockInfo& f = fl[i];
        if (f.count <= 0)
        {
            fl[i] = fl.back();
            fl.pop_back();
            continue;
        }
        float inv = 1.0f / static_cast<float>(f.count);
        f.center = f.center * inv;
        f.vel = f.vel * inv;
        f.center.y = 0.0f;
        // the whole flock drifts gently left / right
        float turn = 0.06f * std::sin(ctx.time * 0.31f + static_cast<float>(f.id)) * dt;
        float c = std::cos(turn), s = std::sin(turn);
        f.dir = Vec3(f.dir.x * c + f.dir.z * s, 0.0f, -f.dir.x * s + f.dir.z * c);
        ++i;
    }
}

void WildlifeSystem::Update(GameContext& ctx, float dt)
{
    if (!ctx.world || !ctx.player || !ctx.entities) return;
    if (static_cast<int>(m_counts.size()) != SpeciesCount()) m_counts.assign(SpeciesCount(), 0);
    ++m_frames;
    if (!m_debugDone && std::getenv("VOXEL_SPAWN") && m_frames > 3)
    {
        Vec3 p = ctx.player->Position();
        if (ctx.world->IsBlockLoaded(FloorToInt(p.x), FloorToInt(p.z)))
        {
            DebugSpawn(ctx);
            m_debugDone = true;
        }
    }
    UpdateFlocks(ctx, dt);
    m_censusTimer -= dt;
    if (m_censusTimer <= 0.0f)
    {
        m_censusTimer = 0.5f;
        Census(ctx);
    }
    if (m_debugOnly || ctx.dimension == Dimension::Dream) return;
    // the spawner works on a few attempts per frame; it fills the world quickly after loading, then trickles
    m_fillTimer -= dt;
    m_spawnTimer -= dt;
    const bool initial = m_fillTimer > 0.0f;
    int attempts = initial ? 2 : (m_spawnTimer <= 0.0f ? 1 : 0);
    if (!initial && m_spawnTimer <= 0.0f) m_spawnTimer = 0.35f;
    for (int i = 0; i < attempts && m_total < TOTAL_CAP; ++i) TrySpawn(ctx, initial);
    // sky flocks
    m_flockTimer -= dt;
    if (m_flockTimer <= 0.0f)
    {
        m_flockTimer = Rnd() * 30.0f + 18.0f;
        SpawnFlock(ctx);
    }
}

int WildlifeSystem::PickVariant(const SpeciesDef& d, Region region, Season season, uint32_t& rng) const
{
    auto rnd = [&]() { rng = rng * 1664525u + 1013904223u; return static_cast<float>((rng >> 8) & 0xFFFFFF) / 16777216.0f; };
    const bool cold = region == Region::Snow || region == Region::SnowyPeaks;
    switch (d.model)
    {
    case Model::Deer:
        if (region == Region::Taiga || cold || region == Region::Mountains) return 1;
        if (region == Region::AutumnForest || region == Region::Savanna) return 2;
        return 0;
    case Model::Fox:
        if (cold) return 2;
        if (region == Region::AutumnForest || region == Region::Taiga) return 1;
        return 0;
    case Model::Rabbit:
        if (cold || region == Region::Taiga || (season == Season::Winter && rnd() < 0.6f)) return 1;
        if (region == Region::Mountains || region == Region::Savanna) return 2;
        return rnd() < 0.2f ? 2 : 0;
    case Model::Squirrel: return region == Region::BirchForest || region == Region::Taiga || rnd() < 0.3f ? 1 : 0;
    case Model::Bear:
        if (cold) return 2;
        return rnd() < 0.35f ? 1 : 0;
    case Model::Penguin: return rnd() < 0.35f ? 1 : 0;
    case Model::Frog:
        if (region == Region::LostJungle) return 2;
        if (region == Region::Jungle || region == Region::BambooJungle) return rnd() < 0.5f ? 2 : 0;
        return region == Region::Swamp && rnd() < 0.6f ? 1 : 0;
    case Model::Owl:
        if (cold || region == Region::Taiga) return 1;
        return rnd() < 0.3f ? 2 : 0;
    case Model::Bat:
        if (region == Region::CrystalCaverns) return 1;
        if (region == Region::MagmaDepths) return 2;
        return 0;
    case Model::Dragonfly: return rnd() < 0.3f ? 1 : (region == Region::Lake ? 2 : 0);
    default: return 0;
    }
}

// Picks a spot around the player and a species that fits it. Returns true if something spawned.
bool WildlifeSystem::TrySpawn(GameContext& ctx, bool initial)
{
    World& w = *ctx.world;
    const Vec3 pp = ctx.player->Position();
    const bool cavern = (ctx.dimension != Dimension::Surface && ctx.dimension != Dimension::Sky) || ctx.region == Region::Caves;
    float ang = Rnd() * 2.0f * PI_;
    float dist = cavern ? 10.0f + Rnd() * 26.0f : (initial ? 14.0f + Rnd() * 48.0f : 24.0f + Rnd() * 40.0f);
    int x = FloorToInt(pp.x + std::sin(ang) * dist), z = FloorToInt(pp.z + std::cos(ang) * dist);
    if (!w.IsBlockLoaded(x, z)) return false;
    int y;
    if (cavern)
    {
        y = FloorToInt(pp.y) + static_cast<int>(Rnd() * 18.0f) - 8;
        if (y < 2 || y > 250) return false;
        if (GetBlockInfo(w.GetBlock(x, y, z)).solid || GetBlockInfo(w.GetBlock(x, y + 1, z)).solid) return false;
    }
    else
    {
        y = w.GetSurfaceHeight(x, z);
        if (y < 0) return false;
    }
    // keep spawns out of sight (unless the world is still filling up)
    if (!initial)
    {
        Vec3 look = ctx.player->LookDir();
        float dx = x + 0.5f - pp.x, dz = z + 0.5f - pp.z;
        float l = std::max(1.0f, std::sqrt(dx * dx + dz * dz));
        float cosA = (dx * look.x + dz * look.z) / (l * std::max(0.2f, std::sqrt(look.x * look.x + look.z * look.z)));
        if (cosA > 0.45f && l < 56.0f) return false;
    }
    Region region = w.GetRegion(x, y, z);
    // weights
    const float tod = ctx.calendar ? ctx.calendar->timeOfDay : 0.5f;
    const bool night = tod < 0.23f || tod > 0.82f;
    const float rain = ctx.weather ? Saturate(ctx.weather->Rain() * 1.5f) : 0.0f;
    const Season season = ctx.calendar ? ctx.calendar->season : Season::Spring;
    const uint8_t sbit = static_cast<uint8_t>(1u << static_cast<int>(season));
    float total = 0.0f;
    float wts[64];
    const int nr = static_cast<int>(std::min<size_t>(m_rules.size(), 64));
    for (int i = 0; i < nr; ++i)
    {
        const Rule& r = m_rules[i];
        wts[i] = 0.0f;
        if (!(r.regions & (1u << static_cast<int>(region)))) continue;
        if (!(r.seasons & sbit)) continue;
        const SpeciesDef& d = SpeciesAt(r.species);
        if (m_counts[r.species] >= d.cap) continue;
        if (d.model == Model::Songbird || d.model == Model::Gull)
        {
            if (m_birds >= BIRD_CAP) continue;
        }
        if (d.kind == EntityKind::Bug && m_bugs >= BUG_CAP) continue;
        // underground the day/night cycle is irrelevant
        float tw = cavern ? 1.0f : (night ? r.night : r.day);
        float rw = Lerp(1.0f, r.rain, rain);
        if (cavern && r.place != PLACE_CAVE && r.place != PLACE_AIR && r.place != PLACE_GROUND && r.place != PLACE_WATER) continue;
        // winter: snow dwellers only, fewer of everything else
        float sw = (season == Season::Winter && region != Region::Snow && region != Region::SnowyPeaks) ? 0.7f : 1.0f;
        float wgt = r.weight * tw * rw * sw;
        wts[i] = wgt;
        total += wgt;
    }
    if (total <= 0.001f) return false;
    float pick = Rnd() * total;
    int chosen = -1;
    for (int i = 0; i < nr; ++i)
    {
        pick -= wts[i];
        if (pick <= 0.0f && wts[i] > 0.0f)
        {
            chosen = i;
            break;
        }
    }
    if (chosen < 0) return false;
    const Rule& rule = m_rules[chosen];
    int group = (++m_groupSeq & 63) + 1;
    int n = rule.gmin + static_cast<int>(Rnd() * (rule.gmax - rule.gmin + 1));
    n = std::min(n, SpeciesAt(rule.species).cap - m_counts[rule.species]);
    bool any = false;
    for (int i = 0; i < n; ++i)
    {
        Vec3 base(x + 0.5f, static_cast<float>(y), z + 0.5f);
        if (i > 0)
        {
            float a = Rnd() * 2.0f * PI_, r = 1.0f + Rnd() * 3.5f;
            base.x += std::sin(a) * r;
            base.z += std::cos(a) * r;
        }
        if (SpawnOne(ctx, rule, base, group, initial, region)) any = true;
    }
    return any;
}

WildAnimal* WildlifeSystem::SpawnOne(GameContext& ctx, const Rule& rule, const Vec3& around, int group, bool initial, Region region)
{
    World& w = *ctx.world;
    const SpeciesDef& d = SpeciesAt(rule.species);
    const Season season = ctx.calendar ? ctx.calendar->season : Season::Spring;
    const float tod = ctx.calendar ? ctx.calendar->timeOfDay : 0.5f;
    const bool night = tod < 0.23f || tod > 0.82f;
    const bool cavern = (ctx.dimension != Dimension::Surface && ctx.dimension != Dimension::Sky) || ctx.region == Region::Caves;
    int x = FloorToInt(around.x), z = FloorToInt(around.z);
    if (!w.IsBlockLoaded(x, z)) return nullptr;
    int yStart = cavern ? FloorToInt(around.y) + 1 : w.GetSurfaceHeight(x, z);
    if (yStart < 1) return nullptr;
    const int drop = cavern ? 14 : 48;

    auto a = std::make_unique<WildAnimal>();
    uint32_t seed = (m_spawnSeq++) * 7919u + static_cast<uint32_t>(x * 73856093) ^ static_cast<uint32_t>(z * 19349663);
    uint32_t vr = seed;
    a->Setup(&d, seed, PickVariant(d, region, season, vr));
    a->group = group;
    Vec3 p;
    float gy = 0.0f;
    bool water = false;
    bool placedOnTrunk = false;
    switch (rule.place)
    {
    case PLACE_GROUND:
    {
        if (!StandSpot(w, x, z, yStart, drop, gy, water)) return nullptr;
        p = Vec3(around.x, gy, around.z);
        break;
    }
    case PLACE_TRUNK:
    {
        if (!StandSpot(w, x, z, yStart, drop, gy, water)) return nullptr;
        p = Vec3(around.x, gy, around.z);
        a->pos = p;
        if (!a->PlaceOnTrunk(w, 9.0f, d.model == Model::Koala || Rnd() < 0.4f)) return nullptr;
        p = a->pos;
        placedOnTrunk = true;
        break;
    }
    case PLACE_WATER:
    {
        if (!StandSpot(w, x, z, yStart, drop, gy, water))
        {
            if (!water || d.model != Model::Dragonfly) return nullptr;
            gy = static_cast<float>(yStart) + 1.0f; // over the water (dragonfly)
        }
        if (!WaterNear(w, x, FloorToInt(gy) - 1, z, 5)) return nullptr;
        p = Vec3(around.x, gy, around.z);
        if (d.model == Model::Frog)
        {
            // a lily pad within a few blocks is the nicest seat
            for (int tries = 0; tries < 24; ++tries)
            {
                int px = x + static_cast<int>(Rnd() * 13.0f) - 6, pz = z + static_cast<int>(Rnd() * 13.0f) - 6;
                for (int py = FloorToInt(gy) + 1; py >= FloorToInt(gy) - 2; --py)
                    if (w.GetBlock(px, py, pz) == BlockId::LilyPad)
                    {
                        a->onPad = true;
                        a->padY = static_cast<float>(py) + 0.06f;
                        p = Vec3(px + 0.5f, a->padY, pz + 0.5f);
                        tries = 99;
                        break;
                    }
            }
        }
        else if (d.model == Model::Dragonfly)
            p.y += 0.8f;
        else if (d.model == Model::Songbird)
            p.y += 0.0f;
        break;
    }
    case PLACE_PERCH:
    {
        // canopy top or the ground
        int sy = cavern ? yStart : w.GetSurfaceHeight(x, z);
        BlockId top = w.GetBlock(x, sy, z);
        if (!cavern && sy > 0 && Rnd() < 0.5f && GetBlockInfo(top).waving && d.model != Model::Gull)
        {
            gy = static_cast<float>(sy + 1);
            p = Vec3(around.x, gy, around.z);
        }
        else
        {
            if (!StandSpot(w, x, z, yStart, drop, gy, water))
            {
                // beach gulls also stand in the shallows / on the sand edge
                return nullptr;
            }
            p = Vec3(around.x, gy, around.z);
        }
        break;
    }
    case PLACE_AIR:
    {
        if (!StandSpot(w, x, z, yStart, drop, gy, water))
        {
            if (!water) return nullptr;
            gy = static_cast<float>(yStart) + 1.0f;
        }
        float h = d.model == Model::Bat ? 5.0f + Rnd() * 6.0f : 0.8f + Rnd() * 1.8f;
        p = Vec3(around.x, gy + h, around.z);
        break;
    }
    case PLACE_CAVE:
    {
        // hang from a ceiling within 9 blocks above a free cell
        int cy = FloorToInt(around.y);
        if (GetBlockInfo(w.GetBlock(x, cy, z)).solid) return nullptr;
        int ceil = -1;
        for (int y = cy + 1; y < cy + 10; ++y)
            if (GetBlockInfo(w.GetBlock(x, y, z)).solid)
            {
                ceil = y;
                break;
            }
        if (ceil < 0 || GetBlockInfo(w.GetBlock(x, ceil - 1, z)).solid) return nullptr;
        p = Vec3(around.x, static_cast<float>(ceil) - 0.3f - 0.02f, around.z);
        if (Rnd() < 0.55f)
        {
            a->pos = p;
            a->SetBatHanging();
        }
        else
            p.y = static_cast<float>(cy) + 0.5f;
        break;
    }
    }
    if (!placedOnTrunk) a->pos = p;
    // never on top of the player
    {
        Vec3 pd = a->pos - ctx.player->Position();
        if (pd.x * pd.x + pd.z * pd.z < 10.0f * 10.0f && !initial) return nullptr;
        if (pd.x * pd.x + pd.z * pd.z < 8.0f * 8.0f) return nullptr;
    }
    a->home = a->pos;
    if (rule.place == PLACE_AIR || rule.place == PLACE_WATER)
        if (d.kind == EntityKind::Bug) a->homeRadius = 0.0f;
    // initial behaviour
    switch (d.model)
    {
    case Model::Songbird:
    case Model::Gull:
    case Model::Owl: a->SetPerch(); break;
    case Model::Butterfly:
    case Model::Dragonfly: a->SetFlying(); break;
    case Model::Bat:
        if (!a->hanging) a->SetFlying();
        break;
    default:
        if (a->state == AState::Idle)
            a->stateTimer = (night && (d.flags & SF_DIURNAL)) ? 0.05f : Rnd() * 4.0f;
        break;
    }
    a->yaw = Rnd() * 2.0f * PI_;
    if (a->state != AState::OnTree && a->state != AState::Climb) a->heading = a->yaw;
    WildAnimal* raw = a.get();
    ctx.entities->Add(std::move(a));
    ++m_counts[rule.species];
    ++m_total;
    if (d.model == Model::Songbird || d.model == Model::Gull) ++m_birds;
    if (d.kind == EntityKind::Bug) ++m_bugs;
    return raw;
}

void WildlifeSystem::SpawnFlock(GameContext& ctx)
{
    if (m_debugOnly) return;
    if (ctx.dimension != Dimension::Surface && ctx.dimension != Dimension::Sky) return;
    if (ctx.region == Region::Caves) return;
    const float tod = ctx.calendar ? ctx.calendar->timeOfDay : 0.5f;
    if (tod < 0.27f || tod > 0.78f) return;
    if (ctx.weather && ctx.weather->Rain() > 0.5f) return;
    if (m_birds > BIRD_CAP - 7 || m_total > TOTAL_CAP - 7) return;
    // species fitting the player's region
    float total = 0.0f;
    for (const Rule& r : m_rules)
        if (r.flock && (r.regions & (1u << static_cast<int>(ctx.region))) && m_counts[r.species] < SpeciesAt(r.species).cap + 4) total += r.weight;
    if (total <= 0.0f) return;
    float pick = Rnd() * total;
    const Rule* rule = nullptr;
    for (const Rule& r : m_rules)
        if (r.flock && (r.regions & (1u << static_cast<int>(ctx.region))) && m_counts[r.species] < SpeciesAt(r.species).cap + 4)
        {
            pick -= r.weight;
            rule = &r;
            if (pick <= 0.0f) break;
        }
    if (!rule) return;
    const SpeciesDef& d = SpeciesAt(rule->species);
    const Vec3 pp = ctx.player->Position();
    float ang = Rnd() * 2.0f * PI_;
    Vec3 start = pp + Vec3(std::sin(ang), 0, std::cos(ang)) * 78.0f;
    Vec3 aim = pp + Vec3((Rnd() - 0.5f) * 60.0f, 0, (Rnd() - 0.5f) * 60.0f);
    Vec3 dir = Normalize(Vec3(aim.x - start.x, 0, aim.z - start.z));
    int gh = ctx.world->GetSurfaceHeight(FloorToInt(start.x), FloorToInt(start.z));
    if (gh < 0) return;
    FlockInfo f;
    f.id = ++m_flockSeq;
    f.dir = dir;
    f.alt = 12.0f + Rnd() * 12.0f;
    float cruise = d.model == Model::Gull ? 6.0f : 7.5f;
    f.vel = dir * cruise;
    int n = 4 + static_cast<int>(Rnd() * 5.0f);
    f.count = n;
    Season season = ctx.calendar ? ctx.calendar->season : Season::Spring;
    uint32_t vr = m_spawnSeq;
    for (int i = 0; i < n; ++i)
    {
        auto a = std::make_unique<WildAnimal>();
        uint32_t seed = (m_spawnSeq++) * 7919u + 17u;
        a->Setup(&d, seed, PickVariant(d, ctx.region, season, vr));
        float ox = (Rnd() - 0.5f) * 7.0f, oz = (Rnd() - 0.5f) * 7.0f;
        a->target = Vec3(ox, 0, oz);
        a->pos = Vec3(start.x + ox, static_cast<float>(gh) + 1.0f + f.alt + (Rnd() - 0.5f) * 3.0f, start.z + oz);
        a->home = a->pos;
        a->flockId = f.id;
        a->heading = std::atan2(dir.x, dir.z);
        a->yaw = a->heading;
        a->speedNow = cruise;
        a->vel = dir * cruise;
        a->altitude = f.alt;
        a->groundH = static_cast<float>(gh) + 1.0f;
        a->SetFlying();
        a->stateTimer = 200.0f;
        a->despawnDistance = 125.0f;
        ctx.entities->Add(std::move(a));
        ++m_counts[rule->species];
        ++m_total;
        ++m_birds;
    }
    f.center = start;
    Flocks().push_back(f);
}

// ---------------------------------------------------------------------------------------------
// Debug: VOXEL_SPAWN=deer,fox@sleep,bird.robin*3
// ---------------------------------------------------------------------------------------------
void WildlifeSystem::DebugSpawn(GameContext& ctx)
{
    const char* env = std::getenv("VOXEL_SPAWN");
    if (!env) return;
    struct Item
    {
        const SpeciesDef* d;
        std::string mode;
    };
    std::vector<Item> items;
    std::string s = env;
    size_t i = 0;
    while (i <= s.size())
    {
        size_t j = s.find(',', i);
        if (j == std::string::npos) j = s.size();
        std::string tok = s.substr(i, j - i);
        i = j + 1;
        if (tok.empty()) continue;
        int count = 1;
        std::string mode;
        size_t at = tok.find('@');
        if (at != std::string::npos)
        {
            mode = tok.substr(at + 1);
            tok = tok.substr(0, at);
        }
        size_t star = tok.find('*');
        if (star != std::string::npos)
        {
            count = std::max(1, std::atoi(tok.c_str() + star + 1));
            tok = tok.substr(0, star);
        }
        const SpeciesDef* d = FindSpecies(tok);
        if (!d)
            for (int k = 0; k < SpeciesCount() && !d; ++k)
                if (std::strncmp(SpeciesAt(k).key, tok.c_str(), tok.size()) == 0) d = &SpeciesAt(k);
        if (!d) continue;
        for (int c = 0; c < count; ++c) items.push_back({d, mode});
    }
    const World& w = *ctx.world;
    Vec3 pp = ctx.player->Position();
    float yawLook = ctx.player->Yaw();
    const int n = static_cast<int>(items.size());
    const char* distEnv = std::getenv("VOXEL_SPAWN_DIST"); // arc distance from the camera (default 6)
    const float baseDist = distEnv ? static_cast<float>(std::atof(distEnv)) : 6.0f;
    for (int k = 0; k < n; ++k)
    {
        const SpeciesDef* d = items[k].d;
        float a = yawLook + (k - (n - 1) * 0.5f) * (n > 6 ? 0.22f : 0.3f);
        float dist = baseDist + 1.6f * (k % 2) * baseDist / 6.0f + 0.4f * (k / 8);
        float x = pp.x + std::sin(a) * dist, z = pp.z + std::cos(a) * dist;
        float gy = pp.y;
        bool water = false;
        bool ok = false;
        for (int dy = 6; dy < 40 && !ok; dy += 6)
            ok = StandSpot(w, FloorToInt(x), FloorToInt(z), FloorToInt(pp.y) + dy, 60, gy, water);
        if (!ok) gy = pp.y;
        std::fprintf(stderr, "[wildlife] debug spawn %s at %.1f %.1f %.1f (ground %s)\n", d->key, x, gy, z, ok ? "found" : "NOT found");
        auto e = std::make_unique<WildAnimal>();
        uint32_t seed = 1000u + static_cast<uint32_t>(k) * 31u;
        int variant = 0;
        const std::string& mode = items[k].mode;
        if (!mode.empty() && mode[0] >= '1' && mode[0] <= '3')
            variant = mode[0] - '1';
        e->Setup(d, seed, variant);
        e->scale = 1.0f;
        e->radius = d->radius;
        e->height = d->height;
        e->sex = (k % 2) ? 0 : 1;
        e->pos = Vec3(x, gy, z);
        e->home = e->pos;
        e->homeRadius = 3.0f;
        e->tame = true;
        e->pinned = true;
        e->yaw = std::atan2(pp.x - x, pp.z - z);
        e->heading = e->yaw;
        e->group = 0;
        e->despawnDistance = 400.0f;
        e->persistent = true;
        std::string m = mode;
        if (!m.empty() && m[0] >= '1' && m[0] <= '3') m = m.substr(1);
        switch (d->model)
        {
        case Model::Songbird:
        case Model::Gull:
        case Model::Owl: e->SetPerch(); break;
        case Model::Butterfly:
        case Model::Dragonfly:
            e->pos.y += 1.4f;
            e->home = e->pos;
            e->SetFlying();
            break;
        case Model::Bat:
            e->pos.y += 2.0f;
            e->home = e->pos;
            e->SetFlying();
            break;
        default: break;
        }
        if (m == "sleep") e->SetDebugState(AState::Sleep);
        else if (m == "alert") e->SetDebugState(AState::Alert);
        else if (m == "graze") e->SetDebugState(AState::Graze);
        else if (m == "stand") e->SetDebugState(AState::Stand);
        else if (m == "sit") e->SetDebugState(AState::Sit);
        else if (m == "roll") e->SetDebugState(AState::Roll);
        else if (m == "slide") e->SetDebugState(AState::Slide);
        else if (m == "pounce") e->SetDebugState(AState::Pounce);
        else if (m == "run")
        {
            e->forceRun = true;
            e->SetDebugState(AState::Wander);
        }
        else if (m == "walk") e->SetDebugState(AState::Wander);
        else if (m == "fly")
        {
            e->pos.y += 1.5f;
            e->home = e->pos;
            e->SetFlying();
        }
        else if (m == "hang")
        {
            e->pos.y += 1.0f;
            e->SetBatHanging();
        }
        else if (m == "tree")
            e->PlaceOnTrunk(w, 12.0f, true);
        ctx.entities->Add(std::move(e));
    }
}
