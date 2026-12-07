// AquaticSystem: fish schools, dolphins, whales, sea turtles, jellyfish, crabs and koi. Spawns them in
// matching water around the player (spread over frames, capped), feeds koi / turtles, draws the schools.
//
// Debug: VOXEL_SPAWN_AQUA=1 force-spawns everything close to the player (looser rules, faster ticks);
//        VOXEL_AQUA_NEST=1 sends turtles to nest regardless of season / time; VOXEL_STATS prints timings.
#include <chrono>
#include <cstdlib>
#include <cstring>

#include "core/Log.h"
#include "game/GameSystem.h"
#include "game/Items.h"
#include "game/wildlife/aquatic/AquaticEntities.h"
#include "game/wildlife/aquatic/FishSchools.h"

using namespace aqua;

namespace
{
// 16x16 dried-fish icon, scaled to `size`.
void PaintFishSnack(uint32_t* px, int size)
{
    auto inside = [](float u, float v) {
        float bx = (u - 8.8f) / 5.0f, by = (v - 8.0f) / 2.9f;
        if (bx * bx + by * by <= 1.0f) return 1;
        if (u >= 2.6f && u <= 4.6f && std::fabs(v - 8.0f) <= (4.6f - u) * 1.4f + 0.7f) return 2; // tail
        return 0;
    };
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x)
        {
            float u = (static_cast<float>(x) + 0.5f) * 16.0f / size, v = (static_cast<float>(y) + 0.5f) * 16.0f / size;
            int in = inside(u, v);
            uint32_t col = 0;
            if (in)
            {
                bool edge = !inside(u - 1.0f, v) || !inside(u + 1.0f, v) || !inside(u, v - 1.0f) || !inside(u, v + 1.0f);
                if (edge) col = RGBA8(128, 64, 24);
                else if (in == 2) col = RGBA8(214, 112, 44);
                else if (v > 8.9f) col = RGBA8(252, 206, 126);
                else col = RGBA8(236, 154, 62);
                float ex = u - 11.6f, ey = v - 7.2f;
                if (in == 1 && ex * ex + ey * ey < 0.7f) col = RGBA8(30, 20, 20);
                if (in == 1 && !edge && std::fabs(u - 8.0f) < 0.6f && v > 6.0f && v < 10.0f) col = RGBA8(200, 110, 44); // gill
            }
            px[y * size + x] = col;
        }
}

struct Timer
{
    using Clock = std::chrono::steady_clock;
    Clock::time_point t0 = Clock::now();
    double Ms() const { return std::chrono::duration<double, std::milli>(Clock::now() - t0).count(); }
};
} // namespace

class AquaticSystem : public GameSystem
{
public:
    const char* Name() const override { return "AquaticSystem"; }

    void RegisterContent() override
    {
        if (Items::Find("food.fish_snack") != ITEM_NONE) return;
        ItemDef d;
        d.key = "food.fish_snack";
        d.name = "Fish Snack";
        d.description = "Crunchy dried fish bits. Koi and sea turtles love them.";
        d.category = ItemCategory::Food;
        d.maxStack = 99;
        d.sellPrice = 8;
        d.buyPrice = 20;
        d.iconColor = RGBA8(236, 154, 62);
        d.paintIcon = &PaintFishSnack;
        Items::Register(d);
    }

    void Init(GameContext& ctx) override
    {
        const char* f = std::getenv("VOXEL_SPAWN_AQUA");
        m_force = f && std::strcmp(f, "0") != 0;
        m_stats = std::getenv("VOXEL_STATS") != nullptr;
        Reset(ctx);
    }

    void OnDimensionChanged(GameContext& ctx) override { Reset(ctx); }

    void Update(GameContext& ctx, float dt) override
    {
        if (!ctx.world || !ctx.player || !ctx.entities) return;
        Timer timer;
        m_clock += dt;

        // Splashes scatter nearby fish.
        PlayerEvent evs[8];
        if (!m_cursorInit)
        {
            m_cursorInit = true;
            while (ctx.player->CopyEventsSince(m_cursor, evs, 8) > 0) {}
        }
        int n = ctx.player->CopyEventsSince(m_cursor, evs, 8);
        for (int i = 0; i < n; ++i)
            if (evs[i].type == PlayerEventType::Splash) m_schools.Scatter(evs[i].pos, 7.0f + 8.0f * evs[i].strength, 2.0f);

        m_schools.Update(ctx, dt);

        m_whaleCooldown -= dt;
        m_tick -= dt;
        if (m_tick <= 0.0f)
        {
            const bool fast = m_clock < (m_force ? 20.0f : 8.0f);
            m_tick = m_force ? (fast ? 0.1f : 0.4f) : (fast ? 0.2f : 0.5f);
            SpawnStep(ctx);
        }

        if (m_stats)
        {
            m_updMs += timer.Ms();
            if (++m_statFrames >= 300)
            {
                LogInfo("Aquatic: update %.3f ms/frame, collect %.3f ms/frame, %d fish in %d schools, %d aquatic entities",
                        m_updMs / m_statFrames, m_colMs / std::max(1, m_colFrames), m_schools.FishCount(),
                        m_schools.SchoolCount(), ctx.entities->Count());
                m_updMs = m_colMs = 0.0;
                m_statFrames = m_colFrames = 0;
            }
        }
    }

    // RMB with a fish snack: feeds the koi / turtle you are looking at (a forgiving ray, since they swim
    // under the water surface).
    bool OnUse(GameContext& ctx, UseAction& use) override
    {
        if (use.button != 1 || !use.pressed || use.item == ITEM_NONE || use.item != AquaSnackId()) return false;
        if (use.entity)
        {
            AquaEntity* a = AsAqua(*use.entity);
            return a && (a->aqua == AquaType::Koi || a->aqua == AquaType::Turtle) && AquaFeed(ctx, *a);
        }
        std::vector<Entity*> near;
        ctx.entities->Query(use.eye + use.dir * 3.0f, 4.5f, near, KindBit(EntityKind::Animal));
        AquaEntity* best = nullptr;
        float bestT = 1e9f;
        for (Entity* e : near)
        {
            AquaEntity* a = AsAqua(*e);
            if (!a || (a->aqua != AquaType::Koi && a->aqua != AquaType::Turtle)) continue;
            Vec3 d = e->Center() - use.eye;
            float t = Dot(d, use.dir);
            if (t < 0.3f || t > 6.5f) continue;
            if (Length(d - use.dir * t) > 1.1f) continue;
            if (t < bestT) bestT = t, best = a;
        }
        return best && AquaFeed(ctx, *best);
    }

    void CollectRender(const GameContext& ctx, RenderList& out) override
    {
        if (!ctx.player) return;
        Timer timer;
        m_schools.Collect(ctx, out);
        if (m_stats)
        {
            m_colMs += timer.Ms();
            ++m_colFrames;
        }
    }

private:
    FishSchools m_schools;
    Rng m_rng{0x5EA11FEu};
    bool m_force = false, m_stats = false, m_cursorInit = false;
    uint32_t m_cursor = 0;
    float m_clock = 0.0f, m_tick = 0.5f, m_whaleCooldown = 60.0f, m_villageTimer = 0.0f;
    int m_step = 0;
    std::vector<Vec3> m_villages;
    double m_updMs = 0.0, m_colMs = 0.0;
    int m_statFrames = 0, m_colFrames = 0;

    void Note(const char* what, const Vec3& p) const
    {
        if (m_force) LogInfo("Aquatic: spawned %s at %.0f %.0f %.0f", what, p.x, p.y, p.z);
    }

    void Reset(GameContext& ctx)
    {
        (void)ctx;
        m_schools.Clear();
        m_clock = 0.0f;
        m_tick = 0.2f;
        m_step = 0;
        m_whaleCooldown = m_force ? 3.0f : m_rng.Range(40.0f, 200.0f);
        m_villages.clear();
        m_villageTimer = 0.0f;
        m_cursorInit = false;
    }

    // One spawner per tick, rotating, so no tick does more than a handful of lookups.
    void SpawnStep(GameContext& ctx)
    {
        int counts[static_cast<int>(AquaType::Count)] = {};
        ctx.entities->ForEach([&](Entity& e) {
            if (AquaEntity* a = AsAqua(e)) ++counts[static_cast<int>(a->aqua)];
        });
        const bool under = IsUndergroundCtx(ctx);
        switch (m_step++ % 7)
        {
        case 0: m_schools.TrySpawn(ctx, m_rng, m_force); break;
        case 1:
            if (!under) TrySpawnKoi(ctx, counts[static_cast<int>(AquaType::Koi)]);
            break;
        case 2:
            if (!under) TrySpawnDolphins(ctx, counts[static_cast<int>(AquaType::Dolphin)]);
            break;
        case 3:
            if (!under) TrySpawnTurtle(ctx, counts[static_cast<int>(AquaType::Turtle)]);
            break;
        case 4: TrySpawnJellyfish(ctx, counts[static_cast<int>(AquaType::Jellyfish)], under); break;
        case 5:
            if (!under) TrySpawnCrab(ctx, counts[static_cast<int>(AquaType::Crab)]);
            break;
        case 6:
            if (!under) TrySpawnWhale(ctx, counts[static_cast<int>(AquaType::Whale)]);
            break;
        }
    }

    bool NearVillage(GameContext& ctx, float x, float z)
    {
        m_villageTimer -= ctx.dt;
        if (m_villageTimer <= 0.0f || m_villages.empty())
        {
            if (m_villageTimer <= 0.0f)
            {
                m_villageTimer = 10.0f;
                m_villages.clear();
                Vec3 p = ctx.player->Position();
                std::vector<StructureInfo> found;
                ctx.world->FindStructures(FloorToInt(p.x) - 160, FloorToInt(p.z) - 160, FloorToInt(p.x) + 160,
                                          FloorToInt(p.z) + 160, found);
                for (const StructureInfo& s : found)
                    if (s.type == StructureType::Village) m_villages.push_back(Vec3(static_cast<float>(s.x), 0.0f, static_cast<float>(s.z)));
            }
        }
        for (const Vec3& v : m_villages)
            if (HorizDist(v, Vec3(x, 0, z)) < 70.0f) return true;
        return false;
    }

    int CountNear(GameContext& ctx, const Vec3& c, float r, AquaType t)
    {
        std::vector<Entity*> v;
        ctx.entities->Query(c, r, v, KindBit(EntityKind::Animal));
        int n = 0;
        for (Entity* e : v)
            if (AquaEntity* a = AsAqua(*e))
                if (a->aqua == t) ++n;
        return n;
    }

    void TrySpawnKoi(GameContext& ctx, int have)
    {
        if (have >= (m_force ? 14 : 10)) return;
        const World& w = *ctx.world;
        for (int attempt = 0; attempt < 6; ++attempt)
        {
            WaterSpot sp;
            if (!SampleWater(ctx, m_rng, m_force ? 6.0f : 12.0f, m_force ? 28.0f : 40.0f, false, sp)) continue;
            if (sp.col.depth < 1 || sp.col.depth > 6) continue;
            bool ok;
            if (m_force) ok = sp.region != Region::Ocean && sp.region != Region::Beach;
            else
                ok = sp.region == Region::CherryGrove || NearVillage(ctx, static_cast<float>(sp.x), static_cast<float>(sp.z)) ||
                     (sp.region == Region::Lake && m_rng.Chance(0.35f));
            if (!ok || sp.region == Region::Ocean || sp.region == Region::River) continue;
            if (OpenRing(w, sp.x, sp.col.topCell, sp.z, 2) < 3) continue;
            Vec3 home(sp.x + 0.5f, sp.col.surfaceY - 0.6f, sp.z + 0.5f);
            if (CountNear(ctx, home, 10.0f, AquaType::Koi) > 0) continue;
            int n = m_rng.Int(3, 5);
            for (int i = 0; i < n; ++i)
            {
                Vec3 p = home;
                for (int tries = 0; tries < 4; ++tries)
                {
                    Vec3 q(home.x + m_rng.Range(-2.0f, 2.0f), 0, home.z + m_rng.Range(-2.0f, 2.0f));
                    q.y = Clamp(sp.col.surfaceY - m_rng.Range(0.4f, 1.2f), sp.col.FloorY() + 0.1f,
                                std::max(sp.col.FloorY() + 0.1f, sp.col.surfaceY - 0.4f));
                    if (OpenWater(w, q + Vec3(0, 0.12f, 0)))
                    {
                        p = q;
                        break;
                    }
                }
                SpawnKoi(ctx, p, home, m_rng);
            }
            Note("koi", home);
            return;
        }
    }

    void TrySpawnDolphins(GameContext& ctx, int have)
    {
        if (have > 2) return;
        const float night = NightAmount(ctx);
        if (!m_force && !m_rng.Chance(Lerp(0.8f, 0.25f, night))) return;
        const World& w = *ctx.world;
        for (int attempt = 0; attempt < 6; ++attempt)
        {
            WaterSpot sp;
            if (!SampleWater(ctx, m_rng, m_force ? 14.0f : 35.0f, m_force ? 45.0f : 90.0f, false, sp)) continue;
            if (sp.col.depth < (m_force ? 5 : 7)) continue;
            if (!m_force && sp.region != Region::Ocean) continue;
            if (OpenRing(w, sp.x, sp.col.topCell - 1, sp.z, 8) < 7) continue;
            Vec3 c(sp.x + 0.5f, sp.col.surfaceY, sp.z + 0.5f);
            if (CountNear(ctx, c, 40.0f, AquaType::Dolphin) > 0) continue;
            SpawnDolphinPod(ctx, c, sp.col.surfaceY, m_rng.Int(2, 4), m_rng);
            Note("dolphins", c);
            return;
        }
    }

    void TrySpawnTurtle(GameContext& ctx, int have)
    {
        if (have >= (m_force ? 5 : 3)) return;
        const World& w = *ctx.world;
        for (int attempt = 0; attempt < 6; ++attempt)
        {
            WaterSpot sp;
            if (!SampleWater(ctx, m_rng, m_force ? 8.0f : 12.0f, m_force ? 35.0f : 45.0f, false, sp)) continue;
            if (sp.col.depth < 2 || sp.col.depth > 18) continue;
            if (!m_force && sp.region != Region::Ocean && sp.region != Region::Beach) continue;
            if (OpenRing(w, sp.x, sp.col.topCell, sp.z, 3) < 5) continue;
            Vec3 c(sp.x + 0.5f, Lerp(sp.col.FloorY() + 0.4f, sp.col.surfaceY - 0.9f, m_rng.F()), sp.z + 0.5f);
            if (CountNear(ctx, c, 25.0f, AquaType::Turtle) > 0) continue;
            SpawnTurtle(ctx, c, sp.col.surfaceY, m_rng);
            Note("turtle", c);
            return;
        }
    }

    void TrySpawnJellyfish(GameContext& ctx, int have, bool under)
    {
        const float night = NightAmount(ctx);
        int cap = under ? 6 : static_cast<int>(Lerp(3.0f, 8.0f, night));
        if (m_force) cap = 8;
        if (have >= cap) return;
        const World& w = *ctx.world;
        const bool glowLayer = ctx.dimension == Dimension::Crystal || ctx.dimension == Dimension::LostJungle;
        if (under && !glowLayer && !m_force) return;
        for (int attempt = 0; attempt < 6; ++attempt)
        {
            WaterSpot sp;
            if (!SampleWater(ctx, m_rng, m_force ? 8.0f : 12.0f, m_force ? 35.0f : 45.0f, under, sp)) continue;
            if (sp.col.depth < (under ? 3 : (m_force ? 4 : 6))) continue;
            if (!under && !m_force && sp.region != Region::Ocean) continue;
            if (OpenRing(w, sp.x, sp.y, sp.z, 2) < 3) continue;
            int n = m_rng.Int(1, 3);
            for (int i = 0; i < n; ++i)
            {
                float lo = sp.col.FloorY() + 1.6f, hi = sp.col.surfaceY - 1.5f;
                float y = under ? static_cast<float>(sp.y) + 0.5f : (hi > lo ? m_rng.Range(lo, hi) : (lo + hi) * 0.5f);
                Vec3 p(sp.x + 0.5f + m_rng.Range(-2.0f, 2.0f), y, sp.z + 0.5f + m_rng.Range(-2.0f, 2.0f));
                if (!OpenWater(w, p) || !OpenWater(w, p + Vec3(0, 1.0f, 0)) || !OpenWater(w, p - Vec3(0, 1.0f, 0)))
                    p = Vec3(sp.x + 0.5f, y, sp.z + 0.5f);
                SpawnJellyfish(ctx, p, m_rng);
            }
            Note("jellyfish", Vec3(sp.x + 0.5f, static_cast<float>(sp.y), sp.z + 0.5f));
            return;
        }
    }

    void TrySpawnCrab(GameContext& ctx, int have)
    {
        if (have >= (m_force ? 10 : 8)) return;
        const World& w = *ctx.world;
        const Vec3 pp = ctx.player->Position();
        for (int attempt = 0; attempt < 8; ++attempt)
        {
            float a = m_rng.Range(0.0f, 2.0f * PI), r = m_rng.Range(m_force ? 5.0f : 10.0f, m_force ? 30.0f : 38.0f);
            int x = FloorToInt(pp.x + std::sin(a) * r), z = FloorToInt(pp.z + std::cos(a) * r);
            int top = ColumnTop(w, x, z, FloorToInt(pp.y) + 12);
            if (top < 0 || w.GetBlock(x, top, z) != BlockId::Sand || w.GetBlock(x, top + 1, z) != BlockId::Air) continue;
            if (!m_force && w.GetRegion(x, top, z) != Region::Beach) continue;
            bool wet = false;
            static const int D[8][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {-1, 1}, {1, -1}, {-1, -1}};
            for (int k = 3; k <= 5 && !wet; ++k)
                for (const auto& d : D)
                    if (w.GetBlock(x + d[0] * k, top, z + d[1] * k) == BlockId::Water ||
                        w.GetBlock(x + d[0] * k, top - 1, z + d[1] * k) == BlockId::Water)
                    {
                        wet = true;
                        break;
                    }
            if (!wet) continue;
            Vec3 c(x + 0.5f, static_cast<float>(top + 1), z + 0.5f);
            if (CountNear(ctx, c, 4.0f, AquaType::Crab) > 0) continue;
            int n = m_rng.Int(1, 2);
            for (int i = 0; i < n; ++i)
            {
                Vec3 p = c + Vec3(m_rng.Range(-0.8f, 0.8f), 0, m_rng.Range(-0.8f, 0.8f));
                int px = FloorToInt(p.x), pz = FloorToInt(p.z);
                if (w.GetBlock(px, top, pz) == BlockId::Sand && w.GetBlock(px, top + 1, pz) == BlockId::Air) SpawnCrab(ctx, p, m_rng);
                else SpawnCrab(ctx, c, m_rng);
            }
            Note("crab", c);
            return;
        }
    }

    void TrySpawnWhale(GameContext& ctx, int have)
    {
        if (have >= 1 || m_whaleCooldown > 0.0f) return;
        if (!m_force && !m_rng.Chance(0.4f)) return;
        const World& w = *ctx.world;
        for (int attempt = 0; attempt < 8; ++attempt)
        {
            WaterSpot sp;
            if (!SampleWater(ctx, m_rng, m_force ? 40.0f : 75.0f, m_force ? 75.0f : 140.0f, false, sp)) continue;
            if (sp.region != Region::Ocean || sp.col.depth < 12) continue;
            if (OpenRing(w, sp.x, FloorToInt(sp.col.surfaceY - 6.0f), sp.z, 10) < 7) continue;
            SpawnWhale(ctx, Vec3(sp.x + 0.5f, sp.col.surfaceY, sp.z + 0.5f), sp.col.surfaceY, m_rng);
            m_whaleCooldown = m_force ? 9999.0f : m_rng.Range(240.0f, 520.0f);
            Note("whale", Vec3(sp.x + 0.5f, sp.col.surfaceY, sp.z + 0.5f));
            return;
        }
    }
};

REGISTER_GAME_SYSTEM(AquaticSystem, SYS_ORDER_WILDLIFE + 10);
