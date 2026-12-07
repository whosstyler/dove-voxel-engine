// Particle simulation: waterfall mist/splashes, spray along falling water, block-break debris, and the ambient
// life of the world: biome signature effects (jungle leaves and mist, snow flakes and breath, cherry petals,
// desert sand and tumbleweeds, sea spray, forest dust shafts and dandelion seeds, swamp bubbles and spores),
// underground layer effects (crystal sparkles, lost-jungle spores, magma embers, dream stars, sky wisps, cave
// drips) and weather (rain splashes, fog banks, snow, sandstorms). Everything lives in one fixed-capacity pool.
#include "game/Particles.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "render/TextureGen.h"
#include "world/Chunk.h"
#include "world/World.h"

namespace
{
constexpr int SCAN_RADIUS = 40;       // horizontal radius of the waterfall scan (blocks)
constexpr int SCAN_SLICES = 9;        // scan is spread over this many frames-worth of slices
constexpr float SCAN_SLICE_INTERVAL = 0.5f / SCAN_SLICES;
constexpr float EMIT_RANGE = 44.0f;   // emitters farther than this don't spawn
constexpr size_t MAX_EMITTERS = 1500;
constexpr int MAX_COLUMN_SCAN = 96;
constexpr float AMBIENT_RANGE = 46.0f; // ambient particles farther than this from the camera are dropped

// Effect classes counted separately for the spawn caps (ParticleType, plus a few sub-classes of a type).
constexpr int SLOT_FOG = 22;    // big ground-mist / cloud wisps (Spray with size > 1.8)
constexpr int SLOT_ASH = 23;    // dark Snow
constexpr int SLOT_POWDER = 24; // wind-lifted snow powder (Snow with alpha < 0.6)
constexpr int SLOT_SPRAY = static_cast<int>(ParticleType::Spray);

// Fractional spawn accumulators (ParticleSystem::m_acc), one per effect.
enum Acc
{
    ACC_FIREFLY, ACC_POLLEN, ACC_LEAF, ACC_PETAL_AIR, ACC_SNOW, ACC_POWDER, ACC_SNOW_SPARKLE, ACC_SAND,
    ACC_TUMBLE, ACC_SPRAY, ACC_DUST, ACC_SEED, ACC_BUBBLE, ACC_SPORE, ACC_WISP, ACC_CAVE_DUST, ACC_DRIP,
    ACC_CRYSTAL_SPARKLE, ACC_CRYSTAL_GLOW, ACC_LJ_SPORE, ACC_LJ_FLY, ACC_LJ_MIST, ACC_EMBER, ACC_SMOKE, ACC_ASH,
    ACC_DREAM_SPARKLE, ACC_DREAM_GLOW, ACC_SKY_WISP, ACC_SKY_SPARKLE, ACC_UW_BUBBLE, ACC_SKY_STREAK
};

// Sky realm wind streaks are Sand particles (stretched along their velocity) marked by a white colour; desert sand
// is never this blue.
bool IsWindStreak(const Particle& p) { return p.color[2] > 0.95f; }

float Rand01(uint32_t& s)
{
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return static_cast<float>(s >> 8) * (1.0f / 16777216.0f);
}
float RandRange(uint32_t& s, float a, float b) { return a + (b - a) * Rand01(s); }
float Frac(float v) { return v - std::floor(v); }

int SlotOf(const Particle& p)
{
    switch (p.type)
    {
    case ParticleType::Spray: return p.size > 1.8f ? SLOT_FOG : SLOT_SPRAY;
    case ParticleType::Snow: return p.color[0] < 0.5f ? SLOT_ASH : (p.color[3] < 0.6f ? SLOT_POWDER : static_cast<int>(p.type));
    default: return static_cast<int>(p.type);
    }
}

// Incremental scan state (the header has no room for it; there is one particle system).
struct ScanState
{
    int slice = 0;
    int cx = 0, cz = 0;
    std::vector<Vec3> mist, drop;
};
ScanState g_scan;

bool SolidAt(const World& w, const Vec3& p)
{
    return GetBlockInfo(w.GetBlock(FloorToInt(p.x), FloorToInt(p.y), FloorToInt(p.z))).solid;
}

Particle DropletParticle(uint32_t& rng, const Vec3& pos, const Vec3& vel)
{
    Particle p;
    p.pos = pos;
    p.vel = vel;
    float b = RandRange(rng, 0.85f, 1.0f);
    p.color[0] = 0.8f * b;
    p.color[1] = 0.92f * b;
    p.color[2] = 1.0f;
    p.color[3] = RandRange(rng, 0.6f, 0.9f);
    p.size = RandRange(rng, 0.05f, 0.1f);
    p.maxLife = p.life = RandRange(rng, 0.5f, 1.2f);
    p.type = ParticleType::Droplet;
    return p;
}

Particle MistParticle(uint32_t& rng, const Vec3& pos, float size, float alpha, float life)
{
    Particle p;
    p.pos = pos;
    p.vel = Vec3(RandRange(rng, -0.5f, 0.5f), RandRange(rng, 0.4f, 1.1f), RandRange(rng, -0.5f, 0.5f));
    float b = RandRange(rng, 0.92f, 1.0f);
    p.color[0] = b;
    p.color[1] = b;
    p.color[2] = 1.0f;
    p.color[3] = alpha;
    p.size = size;
    p.maxLife = p.life = life;
    p.type = ParticleType::Mist;
    return p;
}

// Scans the columns of one x-slice for waterfall features.
void ScanSlice(const World& world, ScanState& st)
{
    int width = 2 * SCAN_RADIUS + 1;
    int x0 = st.cx - SCAN_RADIUS + st.slice * width / SCAN_SLICES;
    int x1 = st.cx - SCAN_RADIUS + (st.slice + 1) * width / SCAN_SLICES;
    static const int D[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};

    for (int x = x0; x < x1; ++x)
        for (int z = st.cz - SCAN_RADIUS; z <= st.cz + SCAN_RADIUS; ++z)
        {
            if (!world.IsBlockLoaded(x, z)) continue;
            int top = world.GetSurfaceHeight(x, z);
            if (top < 0) continue;
            // Walk down through water/air until something solid ends the column.
            for (int y = top, n = 0; y > 0 && n < MAX_COLUMN_SCAN; --y, ++n)
            {
                BlockId id = world.GetBlock(x, y, z);
                if (GetBlockInfo(id).solid) break;
                if (id != BlockId::Water) continue;
                uint8_t meta = world.GetMeta(x, y, z);
                BlockId below = world.GetBlock(x, y - 1, z);
                bool belowWater = below == BlockId::Water;
                bool belowFalling = belowWater && WaterIsFalling(world.GetMeta(x, y - 1, z));
                bool belowSolid = GetBlockInfo(below).solid;
                if (!WaterIsFalling(meta))
                {
                    // Plain lake / river body. Still or flowing water above a falling column (the lip of
                    // a waterfall, where the stream spills over the edge) keeps the walk going.
                    if (belowSolid || (belowWater && !belowFalling)) break;
                    continue;
                }
                // Falling water block.
                if (belowSolid)
                {
                    if (st.mist.size() < MAX_EMITTERS) st.mist.emplace_back(x + 0.5f, static_cast<float>(y), z + 0.5f);
                    break;
                }
                if (belowWater && !belowFalling)
                {
                    float surf = WaterSurfaceHeight(world.GetMeta(x, y - 1, z));
                    if (st.mist.size() < MAX_EMITTERS)
                        st.mist.emplace_back(x + 0.5f, static_cast<float>(y - 1) + surf, z + 0.5f);
                    break;
                }
                // Column point: spray if open air is next to the falling water.
                if (((x * 7 + y * 13 + z * 3) & 1) == 0 && st.drop.size() < MAX_EMITTERS)
                {
                    for (const auto& d : D)
                    {
                        BlockId nb = world.GetBlock(x + d[0], y, z + d[1]);
                        if (nb == BlockId::Air)
                        {
                            st.drop.emplace_back(x + 0.5f, y + 0.5f, z + 0.5f);
                            break;
                        }
                    }
                }
            }
        }
}

// ---- Leaves: which blocks are foliage, and what they shed ----
enum LeafKind : uint8_t
{
    LK_NONE, LK_OAK, LK_BIRCH, LK_SPRUCE, LK_MAPLE_ORANGE, LK_MAPLE_RED, LK_MAPLE_YELLOW, LK_WILLOW, LK_ACACIA,
    LK_CHERRY, LK_OTHER
};

// Classified by block name once ("... Leaves"), so leaf blocks added by other generators shed leaves too.
LeafKind LeafKindOf(BlockId id)
{
    static uint8_t table[256];
    static bool built = false;
    if (!built)
    {
        built = true;
        for (int i = 0; i < static_cast<int>(BlockId::Count) && i < 256; ++i)
        {
            const char* n = GetBlockInfo(static_cast<BlockId>(i)).name;
            LeafKind k = LK_NONE;
            if (n && std::strstr(n, "Leaves"))
            {
                if (std::strstr(n, "Cherry")) k = LK_CHERRY;
                else if (std::strstr(n, "Spruce")) k = LK_SPRUCE;
                else if (std::strstr(n, "Birch")) k = LK_BIRCH;
                else if (std::strstr(n, "Orange")) k = LK_MAPLE_ORANGE;
                else if (std::strstr(n, "Red")) k = LK_MAPLE_RED;
                else if (std::strstr(n, "Yellow")) k = LK_MAPLE_YELLOW;
                else if (std::strstr(n, "Willow")) k = LK_WILLOW;
                else if (std::strstr(n, "Acacia")) k = LK_ACACIA;
                else if (std::strstr(n, "Oak")) k = LK_OAK;
                else k = LK_OTHER;
            }
            table[i] = k;
        }
    }
    return static_cast<LeafKind>(table[static_cast<uint8_t>(id)]);
}

bool IsSeasonalLeaf(LeafKind k)
{
    return k == LK_OAK || k == LK_BIRCH || k == LK_WILLOW || k == LK_ACACIA || k == LK_OTHER;
}

bool IsGroundCover(BlockId id)
{
    return id == BlockId::Grass || id == BlockId::Dirt || id == BlockId::Mud || id == BlockId::SwampGrass ||
           id == BlockId::AutumnGrass || id == BlockId::DryGrass || id == BlockId::SnowyGrass;
}

bool IsSnowSurface(BlockId id) { return id == BlockId::Snow || id == BlockId::SnowyGrass || id == BlockId::Ice; }

bool IsColdRegion(Region r) { return r == Region::Snow || r == Region::SnowyPeaks || r == Region::Taiga; }
bool IsJungleRegion(Region r) { return r == Region::Jungle || r == Region::BambooJungle; }

float FireflyWeight(Region r)
{
    switch (r)
    {
    case Region::Swamp: return 1.6f;
    case Region::Jungle:
    case Region::BambooJungle: return 1.5f;
    case Region::Forest:
    case Region::BirchForest:
    case Region::CherryGrove: return 1.2f;
    case Region::Meadow:
    case Region::Plains:
    case Region::River:
    case Region::Lake: return 1.0f;
    case Region::AutumnForest: return 0.7f;
    case Region::Savanna: return 0.4f;
    case Region::Ocean:
    case Region::Beach: return 0.2f;
    default: return 0.0f; // snow, desert, mountains, underground
    }
}

float PollenWeight(Region r)
{
    switch (r)
    {
    case Region::Meadow: return 1.6f;
    case Region::Jungle:
    case Region::BambooJungle: return 1.3f;
    case Region::CherryGrove: return 1.2f;
    case Region::Plains:
    case Region::BirchForest: return 1.0f;
    case Region::Forest: return 0.9f;
    case Region::Swamp:
    case Region::Savanna:
    case Region::River:
    case Region::Lake: return 0.5f;
    case Region::AutumnForest: return 0.4f;
    default: return 0.0f;
    }
}

float SeedWeight(Region r)
{
    switch (r)
    {
    case Region::Meadow: return 1.0f;
    case Region::Plains: return 0.45f;
    case Region::BirchForest:
    case Region::Savanna:
    case Region::CherryGrove: return 0.3f;
    case Region::Forest: return 0.25f;
    case Region::AutumnForest: return 0.15f;
    default: return 0.0f;
    }
}

// ---- Region lookup cache: world.GetRegion samples terrain noise, so cache it per 8x8-block cell and cap the
// number of fresh samples per frame (beyond that the player's own region stands in). ----
struct RegionCache
{
    struct Cell
    {
        int cx = 0, cz = 0;
        Region r = Region::Plains;
        bool valid = false;
    };
    static constexpr int N = 64;
    Cell cells[N * N];
    const World* world = nullptr;
    uint32_t seed = 0;
    Dimension dim = Dimension::Surface;
    int budget = 0;
};
RegionCache g_regions;

Region RegionAt(const World& w, int x, int z, Region fallback)
{
    RegionCache& rc = g_regions;
    const int cx = FloorDiv(x, 8), cz = FloorDiv(z, 8);
    RegionCache::Cell& c = rc.cells[(cx & (RegionCache::N - 1)) + (cz & (RegionCache::N - 1)) * RegionCache::N];
    if (c.valid && c.cx == cx && c.cz == cz) return c.r;
    if (rc.budget <= 0) return fallback;
    --rc.budget;
    c.cx = cx;
    c.cz = cz;
    c.r = w.GetRegion(cx * 8 + 4, CHUNK_HEIGHT - 1, cz * 8 + 4);
    c.valid = true;
    return c.r;
}

void ResetRegionCacheIfNeeded(const World& w)
{
    RegionCache& rc = g_regions;
    if (rc.world != &w || rc.seed != w.Seed() || rc.dim != w.GetDimension())
    {
        for (auto& c : rc.cells) c.valid = false;
        rc.world = &w;
        rc.seed = w.Seed();
        rc.dim = w.GetDimension();
    }
    rc.budget = 5;
}
} // namespace

// ---------------------------------------------------------------------------------------------------------
// Ambient spawning
// ---------------------------------------------------------------------------------------------------------
struct AmbientSpawner
{
    ParticleSystem& ps;
    const World& world;
    Vec3 cam;
    float dt;
    const ParticleEnv& env;
    const ParticleWeatherExtras& ext;
    uint32_t& rng;
    float day, night, calm, ws;      // daylight, darkness, 1 - rain, wind strength
    float winter, autumn;            // 0..1 season weights
    float lookAngle;

    struct Col
    {
        int x = 0, z = 0, top = 0;
        BlockId id = BlockId::Air;
        Region region = Region::Plains;
    };

    AmbientSpawner(ParticleSystem& p, const World& w, const Vec3& c, float d)
        : ps(p), world(w), cam(c), dt(d), env(p.m_env), ext(p.m_ext), rng(p.m_rng)
    {
        day = p.m_day;
        night = p.m_night;
        calm = 1.0f - Saturate(env.rain * 2.0f);
        ws = env.windStrength;
        const float ph = env.seasonPhase;
        winter = SmoothStep(2.8f, 3.05f, ph) * (1.0f - SmoothStep(3.8f, 3.99f, ph));
        autumn = SmoothStep(1.85f, 2.3f, ph) * (1.0f - SmoothStep(2.8f, 3.0f, ph));
        lookAngle = std::atan2(ext.look.z, ext.look.x);
    }

    float R01() { return Rand01(rng); }
    float Rr(float a, float b) { return RandRange(rng, a, b); }

    // Number of spawns this frame for an effect running at `rate` per second (fractions carry over).
    int Count(int acc, float rate)
    {
        float& a = ps.m_acc[acc];
        a = std::min(a + rate * dt, 12.0f);
        const int n = static_cast<int>(a);
        a -= static_cast<float>(n);
        return n;
    }
    // Room under the effect's cap, and the pool is not nearly full (gameplay bursts must still fit).
    bool Room(int slot, int cap) const
    {
        return ps.m_count[slot] < cap && ps.m_particles.size() < static_cast<size_t>(ParticleSystem::MAX_PARTICLES * 0.88);
    }

    void Emit(ParticleType type, const Vec3& pos, const Vec3& vel, float size, float life, float r, float g, float b, float a)
    {
        Particle p;
        p.pos = pos;
        p.vel = vel;
        p.size = size;
        p.maxLife = p.life = life;
        p.type = type;
        p.color[0] = r;
        p.color[1] = g;
        p.color[2] = b;
        p.color[3] = a;
        ps.Push(p);
    }

    // A loaded column at a random distance in [rMin, rMax], biased towards where the camera looks.
    bool PickCol(float rMin, float rMax, Col& c, bool wantRegion = true)
    {
        const float a = R01() < 0.7f ? lookAngle + Rr(-1.25f, 1.25f) : Rr(0.0f, 2.0f * PI);
        const float r = rMin + (rMax - rMin) * std::sqrt(R01());
        c.x = FloorToInt(cam.x + std::cos(a) * r);
        c.z = FloorToInt(cam.z + std::sin(a) * r);
        if (!world.IsBlockLoaded(c.x, c.z)) return false;
        c.top = world.GetSurfaceHeight(c.x, c.z);
        if (c.top < 0) return false;
        c.id = world.GetBlock(c.x, c.top, c.z);
        c.region = wantRegion ? RegionAt(world, c.x, c.z, env.region) : env.region;
        return true;
    }

    // A free (air) point at a random distance around the camera, for the underground layers.
    bool PickAir(float rMin, float rMax, Vec3& out)
    {
        for (int tries = 0; tries < 2; ++tries)
        {
            const float a = R01() < 0.65f ? lookAngle + Rr(-1.3f, 1.3f) : Rr(0.0f, 2.0f * PI);
            const float e = Rr(-0.45f, 0.6f);
            const float r = rMin + (rMax - rMin) * std::sqrt(R01());
            out = cam + Vec3(std::cos(a) * std::cos(e), std::sin(e), std::sin(a) * std::cos(e)) * r;
            if (world.GetBlock(FloorToInt(out.x), FloorToInt(out.y), FloorToInt(out.z)) == BlockId::Air) return true;
        }
        return false;
    }

    Vec3 Gust() const { return env.wind * (ws * 3.2f); }

    // ---------------------------------------------------------------- surface: living ground
    void Fireflies()
    {
        if (night < 0.05f) return;
        for (int n = Count(ACC_FIREFLY, 9.0f * night * calm); n > 0; --n)
        {
            if (!Room(static_cast<int>(ParticleType::Firefly), 90)) break;
            Col c;
            if (!PickCol(4.0f, 28.0f, c)) continue;
            if (R01() * 1.6f > FireflyWeight(c.region)) continue;
            const bool plant = GetBlockInfo(c.id).render == RenderType::Cross;
            if (!(IsGroundCover(c.id) || c.id == BlockId::Water || plant)) continue;
            const float base = (c.id == BlockId::Water) ? 0.4f : plant ? 0.3f : 1.0f;
            Vec3 pos(c.x + R01(), static_cast<float>(c.top) + base + Rr(0.2f, 2.2f), c.z + R01());
            if (SolidAt(world, pos)) continue;
            Emit(ParticleType::Firefly, pos, Vec3(Rr(-0.3f, 0.3f), Rr(-0.1f, 0.2f), Rr(-0.3f, 0.3f)), Rr(0.05f, 0.09f),
                 Rr(14.0f, 30.0f), 0.9f, 1.1f, 0.3f, 1.0f);
        }
    }

    void Pollen()
    {
        const float k = day * calm * (1.0f - winter);
        if (k < 0.02f) return;
        for (int n = Count(ACC_POLLEN, 9.0f * k); n > 0; --n)
        {
            if (!Room(static_cast<int>(ParticleType::Pollen), 90)) break;
            Col c;
            if (!PickCol(1.5f, 18.0f, c)) continue;
            if (R01() * 1.6f > PollenWeight(c.region)) continue;
            const bool plant = GetBlockInfo(c.id).render == RenderType::Cross;
            if (!(IsGroundCover(c.id) || LeafKindOf(c.id) != LK_NONE || plant)) continue;
            Vec3 pos(c.x + R01(), static_cast<float>(c.top) + Rr(0.6f, 3.2f), c.z + R01());
            if (SolidAt(world, pos)) continue;
            const bool jungle = IsJungleRegion(c.region);
            Emit(ParticleType::Pollen, pos, Vec3(Rr(-0.1f, 0.1f), Rr(-0.03f, 0.08f), Rr(-0.1f, 0.1f)), Rr(0.025f, 0.05f),
                 Rr(8.0f, 15.0f), 1.0f, jungle ? 0.98f : 0.94f, jungle ? 0.55f : 0.7f, Rr(0.3f, 0.5f));
        }
    }

    // Leaves peeling off nearby canopies (seasonal colours; cherry blossom sheds petals instead).
    void CanopyShedding()
    {
        const bool stormy = ws > 0.6f;
        float rate = 16.0f * (0.8f + 2.0f * Saturate(env.rain) + (stormy ? 3.0f * (ws - 0.6f) : 0.0f));
        if (IsJungleRegion(env.region)) rate *= 1.5f;
        for (int n = Count(ACC_LEAF, rate); n > 0; --n)
        {
            Col c;
            if (!PickCol(2.0f, 22.0f, c, false)) continue;
            for (int y = c.top, k = 0; y > 1 && k < 12; --y, ++k)
            {
                const BlockId id = world.GetBlock(c.x, y, c.z);
                const LeafKind kind = LeafKindOf(id);
                if (kind == LK_NONE)
                {
                    if (GetBlockInfo(id).solid) break;
                    continue;
                }
                if (world.GetBlock(c.x, y - 1, c.z) != BlockId::Air) continue;
                const Vec3 pos(c.x + R01(), static_cast<float>(y) - 0.05f, c.z + R01());
                if (kind == LK_CHERRY)
                {
                    if (Room(static_cast<int>(ParticleType::Petal), 260)) SpawnPetal(pos, Vec3(Rr(-0.3f, 0.3f), Rr(-0.5f, -0.2f), Rr(-0.3f, 0.3f)));
                    break;
                }
                if (!Room(static_cast<int>(ParticleType::Leaf), 40 + (stormy ? 30 : 0))) break;
                // Winter strips deciduous trees; evergreens and maples thin out.
                const float keep = IsSeasonal(kind) ? 1.0f - winter : (kind == LK_SPRUCE ? 1.0f - 0.5f * winter : 1.0f - 0.7f * winter);
                if (R01() > keep) break;
                float col[3];
                LeafColor(kind, c, col);
                Emit(ParticleType::Leaf, pos, Vec3(Rr(-0.3f, 0.3f), Rr(-0.6f, -0.2f), Rr(-0.3f, 0.3f)), Rr(0.11f, 0.19f),
                     Rr(9.0f, 15.0f), col[0], col[1], col[2], 1.0f);
                break;
            }
        }
    }
    static bool IsSeasonal(LeafKind k) { return IsSeasonalLeaf(k); }

    void LeafColor(LeafKind kind, const Col& c, float out[3])
    {
        float r = 0.28f, g = 0.5f, b = 0.12f;
        switch (kind)
        {
        case LK_BIRCH: r = 0.5f, g = 0.62f, b = 0.16f; break;
        case LK_SPRUCE: r = 0.12f, g = 0.3f, b = 0.14f; break;
        case LK_MAPLE_ORANGE: r = 0.85f, g = 0.38f, b = 0.06f; break;
        case LK_MAPLE_RED: r = 0.7f, g = 0.1f, b = 0.06f; break;
        case LK_MAPLE_YELLOW: r = 0.9f, g = 0.7f, b = 0.1f; break;
        case LK_WILLOW: r = 0.38f, g = 0.56f, b = 0.2f; break;
        case LK_ACACIA: r = 0.45f, g = 0.5f, b = 0.14f; break;
        case LK_OTHER: r = 0.16f, g = 0.5f, b = 0.14f; break;
        default: break;
        }
        if (IsSeasonal(kind))
        {
            // spring: fresh and yellowish; autumn (always in autumn forests): orange / red / gold
            const float spring = SmoothStep(0.0f, 0.15f, env.seasonPhase) * (1.0f - SmoothStep(0.6f, 1.0f, env.seasonPhase));
            r += 0.08f * spring, g += 0.1f * spring;
            const float a = c.region == Region::AutumnForest ? 1.0f : autumn;
            if (R01() < a)
            {
                const float pick = R01();
                if (pick < 0.45f) r = 0.85f, g = 0.4f, b = 0.07f;
                else if (pick < 0.75f) r = 0.72f, g = 0.12f, b = 0.06f;
                else r = 0.92f, g = 0.68f, b = 0.1f;
            }
        }
        const float j = Rr(0.85f, 1.15f);
        out[0] = Saturate(r * j);
        out[1] = Saturate(g * j);
        out[2] = Saturate(b * j);
    }

    void SpawnPetal(const Vec3& pos, const Vec3& vel)
    {
        static const float PALETTE[4][3] = {{1.0f, 0.66f, 0.76f}, {1.0f, 0.78f, 0.85f}, {0.95f, 0.5f, 0.66f}, {1.0f, 0.9f, 0.93f}};
        const float* c = PALETTE[static_cast<int>(R01() * 3.99f)];
        const float j = Rr(0.92f, 1.06f);
        Emit(ParticleType::Petal, pos, vel, Rr(0.12f, 0.2f), Rr(10.0f, 18.0f), Saturate(c[0] * j), Saturate(c[1] * j),
             Saturate(c[2] * j), 1.0f);
    }

    // Petals on the wind all through a cherry grove, not only under the canopy.
    void CherryAir()
    {
        for (int n = Count(ACC_PETAL_AIR, 20.0f * (0.7f + ws)); n > 0; --n)
        {
            if (!Room(static_cast<int>(ParticleType::Petal), 260)) break;
            Col c;
            if (!PickCol(2.0f, 30.0f, c)) continue;
            if (c.region != Region::CherryGrove) continue;
            const Vec3 pos(c.x + R01(), static_cast<float>(c.top) + Rr(1.0f, 7.0f), c.z + R01());
            if (SolidAt(world, pos)) continue;
            SpawnPetal(pos, Gust() * 0.5f + Vec3(Rr(-0.3f, 0.3f), Rr(-0.4f, 0.0f), Rr(-0.3f, 0.3f)));
        }
    }

    // Dandelion seeds on meadow and forest-edge breezes.
    void Seeds()
    {
        const float k = day * calm * (1.0f - winter) * (1.0f - Saturate(ws - 0.6f) * 2.0f);
        if (k < 0.05f) return;
        for (int n = Count(ACC_SEED, 3.5f * k); n > 0; --n)
        {
            if (!Room(static_cast<int>(ParticleType::Seed), 55)) break;
            Col c;
            if (!PickCol(2.0f, 24.0f, c)) continue;
            if (R01() > SeedWeight(c.region) || !IsGroundCover(c.id)) continue;
            const Vec3 pos(c.x + R01(), static_cast<float>(c.top) + Rr(1.1f, 2.4f), c.z + R01());
            if (SolidAt(world, pos)) continue;
            Emit(ParticleType::Seed, pos, Gust() * 0.4f + Vec3(0.0f, Rr(0.1f, 0.4f), 0.0f), Rr(0.1f, 0.16f), Rr(9.0f, 16.0f),
                 1.0f, 0.98f, 0.92f, Rr(0.8f, 1.0f));
        }
    }

    // Motes of dust hanging in the air under the canopy: visible only where a sun shaft lights them.
    void DustShafts()
    {
        const float k = day * calm * (1.0f - Saturate(env.fog) * 0.5f);
        if (k < 0.3f) return;
        for (int n = Count(ACC_DUST, 12.0f * k); n > 0; --n)
        {
            if (!Room(static_cast<int>(ParticleType::DustMote), 110)) break;
            Col c;
            if (!PickCol(2.5f, 24.0f, c, false)) continue;
            if (LeafKindOf(c.id) == LK_NONE) continue;
            int y = c.top;
            while (y > 2 && LeafKindOf(world.GetBlock(c.x, y, c.z)) != LK_NONE) --y; // underside of the canopy
            if (GetBlockInfo(world.GetBlock(c.x, y, c.z)).solid) continue;
            int gy = y;
            while (gy > 1 && gy > y - 14 && !GetBlockInfo(world.GetBlock(c.x, gy - 1, c.z)).solid) --gy;
            if (y - gy < 2) continue;
            const Vec3 pos(c.x + R01(), Rr(static_cast<float>(gy) + 0.6f, static_cast<float>(y) + 0.4f), c.z + R01());
            if (SolidAt(world, pos)) continue;
            Emit(ParticleType::DustMote, pos, Vec3(Rr(-0.05f, 0.05f), Rr(-0.02f, 0.05f), Rr(-0.05f, 0.05f)), Rr(0.03f, 0.06f),
                 Rr(8.0f, 14.0f), 1.0f, 0.95f, 0.82f, Rr(0.5f, 0.9f));
        }
    }

    // ---------------------------------------------------------------- snow
    void Snowfall()
    {
        const float sf = env.snowfall;
        if (sf < 0.03f) return;
        for (int n = Count(ACC_SNOW, 170.0f * sf); n > 0; --n)
        {
            if (!Room(static_cast<int>(ParticleType::Snow), static_cast<int>(1100.0f * sf))) break;
            const float a = R01() < 0.6f ? lookAngle + Rr(-1.2f, 1.2f) : Rr(0.0f, 2.0f * PI);
            const float r = 0.4f + 18.0f * R01() * std::sqrt(R01());
            const int x = FloorToInt(cam.x + std::cos(a) * r), z = FloorToInt(cam.z + std::sin(a) * r);
            if (!world.IsBlockLoaded(x, z)) continue;
            const int top = world.GetSurfaceHeight(x, z);
            float y = cam.y + Rr(1.5f, 9.0f);
            if (y < static_cast<float>(top) + 1.5f) continue; // sheltered or underground
            y = std::min(y, static_cast<float>(top) + Rr(6.0f, 20.0f));
            const float fall = Rr(0.7f, 1.5f);
            const Vec3 pos(x + R01(), y, z + R01());
            Emit(ParticleType::Snow, pos, Vec3(Gust().x * 0.6f, -fall, Gust().z * 0.6f), Rr(0.055f, 0.11f),
                 (y - static_cast<float>(top)) / fall + 1.0f, 0.95f, 0.97f, 1.0f, Rr(0.7f, 0.95f));
        }
    }

    // Gusts lift powder off snow drifts; glints twinkle on them in the sun.
    void SnowGround()
    {
        const bool coldHere = IsColdRegion(env.region);
        if (!coldHere && env.snowfall < 0.05f) return;
        if (ws > 0.38f)
        {
            for (int n = Count(ACC_POWDER, 36.0f * (ws - 0.35f)); n > 0; --n)
            {
                if (!Room(SLOT_POWDER, 120)) break;
                Col c;
                if (!PickCol(2.0f, 26.0f, c, false) || !IsSnowSurface(c.id)) continue;
                const Vec3 pos(c.x + R01(), static_cast<float>(c.top) + 1.05f, c.z + R01());
                if (SolidAt(world, pos)) continue;
                const Vec3 v = env.wind * (ws * Rr(3.5f, 6.5f)) + Vec3(Rr(-0.4f, 0.4f), Rr(0.6f, 1.8f), Rr(-0.4f, 0.4f));
                Emit(ParticleType::Snow, pos, v, Rr(0.05f, 0.1f), Rr(1.6f, 3.2f), 0.95f, 0.97f, 1.0f, Rr(0.4f, 0.55f));
            }
        }
        const float sun = day * calm;
        if (sun > 0.3f)
        {
            for (int n = Count(ACC_SNOW_SPARKLE, 24.0f * sun); n > 0; --n)
            {
                if (!Room(static_cast<int>(ParticleType::Sparkle), 90)) break;
                Col c;
                if (!PickCol(3.0f, 30.0f, c, false) || !IsSnowSurface(c.id)) continue;
                const Vec3 pos(c.x + R01(), static_cast<float>(c.top) + 1.04f + Rr(0.0f, 0.06f), c.z + R01());
                if (SolidAt(world, pos)) continue;
                Emit(ParticleType::Sparkle, pos, Vec3(), Rr(0.07f, 0.15f), Rr(0.8f, 1.8f), 1.0f, 1.0f, 1.0f, 1.0f);
            }
        }
    }

    // The player's breath in the cold: a puff in front of the eye every ~3 s.
    void Breath()
    {
        if (ext.cold < 0.3f) return;
        ps.m_breathTimer -= dt;
        if (ps.m_breathTimer > 0.0f) return;
        ps.m_breathTimer = Rr(2.7f, 3.4f);
        const Vec3 look = ext.look;
        const Vec3 mouth = cam + look * 0.4f + Vec3(0.0f, -0.13f, 0.0f);
        for (int i = 0; i < 4; ++i)
        {
            const Vec3 v = look * Rr(0.35f, 0.8f) + Vec3(Rr(-0.08f, 0.08f), Rr(0.08f, 0.22f), Rr(-0.08f, 0.08f)) + env.playerVel * 0.8f;
            Emit(ParticleType::Breath, mouth + look * (0.04f * i), v, Rr(0.08f, 0.13f), Rr(1.2f, 1.8f), 0.92f, 0.96f, 1.0f,
                 Rr(0.3f, 0.5f));
        }
    }

    // ---------------------------------------------------------------- desert
    void Desert()
    {
        const float storm = ext.sandstorm;
        const bool desertHere = env.region == Region::Desert;
        float rate = (desertHere ? 24.0f * std::max(0.0f, ws - 0.2f) : 0.0f) + 480.0f * storm;
        if (rate > 0.01f)
        {
            const int cap = static_cast<int>(160.0f + 560.0f * storm);
            for (int n = Count(ACC_SAND, rate); n > 0; --n)
            {
                if (!Room(static_cast<int>(ParticleType::Sand), cap)) break;
                Col c;
                if (!PickCol(1.0f, 28.0f, c)) continue;
                if (c.region != Region::Desert && storm < 0.2f) continue;
                if (c.id == BlockId::Water) continue;
                const Vec3 pos(c.x + R01(), static_cast<float>(c.top) + Rr(0.15f, 0.9f + 2.6f * storm), c.z + R01());
                if (SolidAt(world, pos)) continue;
                const float sp = (5.0f + 6.0f * ws + 3.0f * storm) * Rr(0.8f, 1.2f);
                Emit(ParticleType::Sand, pos, env.wind * sp + Vec3(Rr(-0.4f, 0.4f), Rr(-0.1f, 0.5f), Rr(-0.4f, 0.4f)),
                     Rr(0.09f, 0.18f), Rr(0.8f, 1.6f), 0.88f, 0.72f, 0.45f, Rr(0.4f, 0.7f));
            }
        }
        // Tumbleweeds roll across the dunes and dry plains.
        if ((env.region == Region::Desert || env.region == Region::Savanna) && day > 0.1f)
        {
            for (int n = Count(ACC_TUMBLE, 0.12f); n > 0; --n)
            {
                if (!Room(static_cast<int>(ParticleType::Tumbleweed), 4)) break;
                Col c;
                if (!PickCol(18.0f, 34.0f, c)) continue;
                if (c.region != Region::Desert && c.region != Region::Savanna) continue;
                if (c.id == BlockId::Water) continue;
                const float size = Rr(0.8f, 1.3f);
                Emit(ParticleType::Tumbleweed, Vec3(c.x + 0.5f, static_cast<float>(c.top) + 1.0f + size * 0.5f, c.z + 0.5f),
                     env.wind * Rr(2.0f, 3.5f), size, Rr(18.0f, 30.0f), 0.62f, 0.5f, 0.3f, 1.0f);
            }
        }
    }

    // ---------------------------------------------------------------- water
    // Foam puffs and spray where the water meets the sand; whitecaps on a windy sea.
    void Shore()
    {
        const Region r = env.region;
        if (!(r == Region::Beach || r == Region::Ocean || r == Region::Lake || r == Region::River)) return;
        for (int n = Count(ACC_SPRAY, 8.0f + 10.0f * ws); n > 0; --n)
        {
            if (!Room(SLOT_SPRAY, 80)) break;
            Col c;
            if (!PickCol(3.0f, 36.0f, c)) continue;
            if (c.id != BlockId::Water) continue;
            if (c.region != Region::Beach && c.region != Region::Ocean && c.region != Region::Lake) continue;
            static const int D[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
            const int* d = D[static_cast<int>(R01() * 3.99f)];
            const BlockId nb = world.GetBlock(c.x + d[0], c.top, c.z + d[1]);
            const bool bank = GetBlockInfo(nb).solid ||
                              (nb == BlockId::Air && GetBlockInfo(world.GetBlock(c.x + d[0], c.top - 1, c.z + d[1])).solid);
            const bool whitecap = c.region == Region::Ocean && ws > 0.5f && R01() < (ws - 0.45f) * 1.2f;
            if (!bank && !whitecap) continue;
            const float surf = static_cast<float>(c.top) + WaterSurfaceHeight(world.GetMeta(c.x, c.top, c.z)) + 0.05f;
            const Vec3 pos(c.x + 0.5f + (bank ? d[0] * 0.5f : 0.0f) + Rr(-0.4f, 0.4f), surf, c.z + 0.5f + (bank ? d[1] * 0.5f : 0.0f) + Rr(-0.4f, 0.4f));
            Emit(ParticleType::Spray, pos, Vec3(-d[0] * 0.25f + Rr(-0.15f, 0.15f), Rr(0.05f, 0.3f), -d[1] * 0.25f + Rr(-0.15f, 0.15f)),
                 Rr(0.5f, 1.0f), Rr(2.0f, 3.5f), 1.0f, 1.0f, 1.0f, Rr(0.3f, 0.55f));
            if (R01() < 0.35f)
                for (int k = 0; k < 4; ++k)
                {
                    Particle dp = DropletParticle(rng, pos, Vec3(Rr(-0.7f, 0.7f) + env.wind.x * ws * 2.0f, Rr(2.0f, 4.2f),
                                                                   Rr(-0.7f, 0.7f) + env.wind.z * ws * 2.0f));
                    dp.color[3] = Rr(0.35f, 0.6f);
                    dp.size = Rr(0.03f, 0.06f);
                    ps.Push(dp);
                }
        }
    }

    void Swamp()
    {
        // Bubbles rise from the swamp water (a trickle elsewhere).
        for (int n = Count(ACC_BUBBLE, env.region == Region::Swamp ? 9.0f : 1.0f); n > 0; --n)
        {
            if (!Room(static_cast<int>(ParticleType::Bubble), 70)) break;
            Col c;
            if (!PickCol(2.0f, 22.0f, c)) continue;
            if (c.id != BlockId::Water) continue;
            if (c.region != Region::Swamp && R01() > 0.12f) continue;
            int depth = 0;
            while (depth < 5 && world.GetBlock(c.x, c.top - depth - 1, c.z) == BlockId::Water) ++depth;
            const float y = static_cast<float>(c.top) + 0.6f - Rr(0.2f, 0.6f + static_cast<float>(depth));
            const Vec3 pos(c.x + R01(), y, c.z + R01());
            if (world.GetBlock(FloorToInt(pos.x), FloorToInt(pos.y), FloorToInt(pos.z)) != BlockId::Water) continue;
            Emit(ParticleType::Bubble, pos, Vec3(0.0f, Rr(0.45f, 0.85f), 0.0f), Rr(0.05f, 0.12f), Rr(3.0f, 6.0f), 0.8f, 0.95f, 1.0f,
                 Rr(0.8f, 1.0f));
        }
        if (env.region != Region::Swamp) return;
        // Glowing spores in the swamp night.
        if (night > 0.1f)
            for (int n = Count(ACC_SPORE, 14.0f * night * calm); n > 0; --n)
            {
                if (!Room(static_cast<int>(ParticleType::Spore), 90)) break;
                Col c;
                if (!PickCol(3.0f, 24.0f, c)) continue;
                if (c.region != Region::Swamp) continue;
                const Vec3 pos(c.x + R01(), static_cast<float>(c.top) + Rr(0.5f, 2.8f), c.z + R01());
                if (SolidAt(world, pos)) continue;
                const float j = Rr(0.8f, 1.2f);
                Emit(ParticleType::Spore, pos, Vec3(Rr(-0.1f, 0.1f), Rr(0.0f, 0.1f), Rr(-0.1f, 0.1f)), Rr(0.06f, 0.11f),
                     Rr(8.0f, 14.0f), 0.35f * j, 1.0f * j, 0.55f * j, 1.0f);
            }
    }

    // Ground-hugging fog: banks of weather fog, swamp haze, low jungle mist.
    void Mist()
    {
        const float fog = std::max(ext.fog, env.fog);
        const bool swamp = env.region == Region::Swamp;
        const bool jungle = IsJungleRegion(env.region);
        const float local = swamp ? 3.5f : (jungle ? 1.6f : 0.0f);
        const float rate = local + 16.0f * fog;
        if (rate < 0.05f) return;
        const int cap = static_cast<int>((swamp ? 45.0f : (jungle ? 22.0f : 0.0f)) + 80.0f * fog);
        for (int n = Count(ACC_WISP, rate); n > 0; --n)
        {
            if (!Room(SLOT_FOG, cap)) break;
            Col c;
            if (!PickCol(3.0f, 34.0f, c)) continue;
            const bool cSwamp = c.region == Region::Swamp, cJungle = IsJungleRegion(c.region);
            if (!cSwamp && !cJungle && fog < 0.1f) continue;
            const float y = static_cast<float>(c.top) + (c.id == BlockId::Water ? 0.9f : 0.5f) + Rr(0.0f, 1.6f);
            const Vec3 pos(c.x + R01(), y, c.z + R01());
            float r = 0.9f, g = 0.93f, b = 0.97f, a = Rr(0.08f, 0.16f);
            if (cSwamp) r = 0.68f, g = 0.78f, b = 0.64f, a = Rr(0.12f, 0.22f);
            else if (cJungle && fog < 0.1f) r = 0.85f, g = 1.0f, b = 0.9f, a = Rr(0.07f, 0.12f);
            Emit(ParticleType::Spray, pos, Vec3(Rr(-0.15f, 0.15f), Rr(-0.02f, 0.05f), Rr(-0.15f, 0.15f)), Rr(3.0f, 6.5f),
                 Rr(8.0f, 14.0f), r, g, b, a);
        }
    }

    void RainSplashes()
    {
        if (env.rain < 0.05f) return;
        ps.m_rainTimer += dt * env.rain * 90.0f;
        const int splashes = std::min(static_cast<int>(ps.m_rainTimer), 12);
        ps.m_rainTimer -= static_cast<float>(static_cast<int>(ps.m_rainTimer));
        for (int i = 0; i < splashes; ++i)
        {
            Col c;
            if (!PickCol(1.0f, 14.0f, c, false)) continue;
            if (c.id == BlockId::Water) continue;
            const Vec3 pos(c.x + R01(), static_cast<float>(c.top) + 1.02f, c.z + R01());
            for (int k = 0; k < 2; ++k)
            {
                Particle d = DropletParticle(rng, pos, Vec3(Rr(-0.6f, 0.6f), Rr(1.3f, 2.4f), Rr(-0.6f, 0.6f)));
                d.size = Rr(0.025f, 0.045f);
                d.maxLife = d.life = Rr(0.2f, 0.34f);
                d.color[3] = 0.55f;
                ps.Push(d);
            }
        }
    }

    // ---------------------------------------------------------------- the world below and above
    void CaveLife()
    {
        for (int n = Count(ACC_CAVE_DUST, 6.0f); n > 0; --n)
        {
            if (!Room(static_cast<int>(ParticleType::Pollen), 60)) break;
            Vec3 pos;
            if (!PickAir(2.0f, 16.0f, pos)) continue;
            Emit(ParticleType::Pollen, pos, Vec3(Rr(-0.05f, 0.05f), Rr(-0.04f, 0.04f), Rr(-0.05f, 0.05f)), Rr(0.02f, 0.045f),
                 Rr(9.0f, 16.0f), 0.55f, 0.5f, 0.45f, Rr(0.25f, 0.45f));
        }
        // Drips fall from the ceiling.
        for (int n = Count(ACC_DRIP, 1.2f); n > 0; --n)
        {
            if (!Room(static_cast<int>(ParticleType::Droplet), 24)) break;
            Vec3 pos;
            if (!PickAir(3.0f, 18.0f, pos)) continue;
            const int x = FloorToInt(pos.x), z = FloorToInt(pos.z);
            int y = FloorToInt(pos.y);
            int k = 0;
            while (k < 8 && world.GetBlock(x, y + 1, z) == BlockId::Air) ++y, ++k;
            if (!GetBlockInfo(world.GetBlock(x, y + 1, z)).solid) continue;
            Particle d = DropletParticle(rng, Vec3(x + Rr(0.3f, 0.7f), static_cast<float>(y) + 0.95f, z + Rr(0.3f, 0.7f)), Vec3(0.0f, -0.2f, 0.0f));
            d.size = Rr(0.04f, 0.06f);
            d.maxLife = d.life = 3.0f;
            ps.Push(d);
        }
    }

    void CrystalLife()
    {
        static const float PAL[4][3] = {{0.6f, 0.92f, 1.0f}, {1.0f, 0.72f, 0.96f}, {0.8f, 0.8f, 1.0f}, {1.0f, 1.0f, 1.0f}};
        for (int n = Count(ACC_CRYSTAL_SPARKLE, 15.0f); n > 0; --n)
        {
            if (!Room(static_cast<int>(ParticleType::Sparkle), 100)) break;
            Vec3 pos;
            if (!PickAir(2.0f, 24.0f, pos)) continue;
            const float* c = PAL[static_cast<int>(R01() * 3.99f)];
            Emit(ParticleType::Sparkle, pos, Vec3(Rr(-0.05f, 0.05f), Rr(0.0f, 0.1f), Rr(-0.05f, 0.05f)), Rr(0.08f, 0.17f),
                 Rr(1.0f, 2.4f), c[0], c[1], c[2], 1.0f);
        }
        for (int n = Count(ACC_CRYSTAL_GLOW, 6.0f); n > 0; --n)
        {
            if (!Room(static_cast<int>(ParticleType::Glow), 60)) break;
            Vec3 pos;
            if (!PickAir(2.0f, 22.0f, pos)) continue;
            const float* c = PAL[static_cast<int>(R01() * 2.99f)];
            Emit(ParticleType::Glow, pos, Vec3(Rr(-0.12f, 0.12f), Rr(0.03f, 0.2f), Rr(-0.12f, 0.12f)), Rr(0.07f, 0.14f),
                 Rr(7.0f, 12.0f), c[0] * 0.6f, c[1] * 0.6f, c[2] * 0.6f, 1.0f);
        }
    }

    void LostJungleLife()
    {
        for (int n = Count(ACC_LJ_SPORE, 9.0f); n > 0; --n)
        {
            if (!Room(static_cast<int>(ParticleType::Spore), 110)) break;
            Vec3 pos;
            if (!PickAir(2.0f, 24.0f, pos)) continue;
            const float j = Rr(0.8f, 1.2f), mix = R01();
            Emit(ParticleType::Spore, pos, Vec3(Rr(-0.1f, 0.1f), Rr(0.0f, 0.12f), Rr(-0.1f, 0.1f)), Rr(0.06f, 0.12f),
                 Rr(8.0f, 14.0f), Lerp(0.25f, 0.7f, mix) * j, 1.0f * j, Lerp(0.6f, 0.3f, mix) * j, 1.0f);
        }
        for (int n = Count(ACC_LJ_FLY, 3.0f); n > 0; --n)
        {
            if (!Room(static_cast<int>(ParticleType::Firefly), 45)) break;
            Vec3 pos;
            if (!PickAir(3.0f, 24.0f, pos)) continue;
            Emit(ParticleType::Firefly, pos, Vec3(Rr(-0.3f, 0.3f), Rr(-0.1f, 0.2f), Rr(-0.3f, 0.3f)), Rr(0.05f, 0.09f),
                 Rr(14.0f, 30.0f), 0.4f, 1.1f, 0.8f, 1.0f);
        }
        for (int n = Count(ACC_LJ_MIST, 0.8f); n > 0; --n)
        {
            if (!Room(SLOT_FOG, 22)) break;
            Vec3 pos;
            if (!PickAir(4.0f, 28.0f, pos)) continue;
            Emit(ParticleType::Spray, pos, Vec3(Rr(-0.12f, 0.12f), 0.0f, Rr(-0.12f, 0.12f)), Rr(3.0f, 5.5f), Rr(9.0f, 14.0f),
                 0.55f, 0.95f, 0.8f, Rr(0.07f, 0.12f));
        }
    }

    void MagmaLife()
    {
        for (int n = Count(ACC_EMBER, 44.0f); n > 0; --n)
        {
            if (!Room(static_cast<int>(ParticleType::Ember), 220)) break;
            Vec3 pos;
            if (!PickAir(2.0f, 26.0f, pos)) continue;
            const float h = R01();
            Emit(ParticleType::Ember, pos, Vec3(Rr(-0.3f, 0.3f), Rr(0.8f, 1.8f), Rr(-0.3f, 0.3f)), Rr(0.045f, 0.1f),
                 Rr(2.0f, 4.5f), Lerp(2.4f, 3.2f, h), Lerp(0.7f, 1.3f, h), Lerp(0.12f, 0.3f, h), 1.0f);
        }
        for (int n = Count(ACC_SMOKE, 3.0f); n > 0; --n)
        {
            if (!Room(static_cast<int>(ParticleType::Smoke), 36)) break;
            Vec3 pos;
            if (!PickAir(3.0f, 24.0f, pos)) continue;
            Emit(ParticleType::Smoke, pos, Vec3(Rr(-0.2f, 0.2f), Rr(0.5f, 1.2f), Rr(-0.2f, 0.2f)), Rr(1.2f, 2.4f), Rr(5.0f, 8.0f),
                 0.12f, 0.1f, 0.1f, Rr(0.14f, 0.26f));
        }
        // Slow ash drifting down.
        for (int n = Count(ACC_ASH, 14.0f); n > 0; --n)
        {
            if (!Room(SLOT_ASH, 90)) break;
            Vec3 pos;
            if (!PickAir(2.0f, 22.0f, pos)) continue;
            Emit(ParticleType::Snow, pos + Vec3(0.0f, 2.0f, 0.0f), Vec3(Rr(-0.2f, 0.2f), Rr(-0.4f, -0.15f), Rr(-0.2f, 0.2f)),
                 Rr(0.03f, 0.07f), Rr(6.0f, 11.0f), 0.28f, 0.24f, 0.22f, Rr(0.6f, 0.9f));
        }
    }

    void DreamLife()
    {
        static const float PAL[3][3] = {{1.0f, 1.0f, 1.0f}, {0.8f, 0.7f, 1.0f}, {1.0f, 0.9f, 0.6f}};
        for (int n = Count(ACC_DREAM_SPARKLE, 17.0f); n > 0; --n)
        {
            if (!Room(static_cast<int>(ParticleType::Sparkle), 110)) break;
            Vec3 pos;
            if (!PickAir(2.0f, 26.0f, pos)) continue;
            const float* c = PAL[static_cast<int>(R01() * 2.99f)];
            Emit(ParticleType::Sparkle, pos, Vec3(Rr(-0.08f, 0.08f), Rr(0.0f, 0.12f), Rr(-0.08f, 0.08f)), Rr(0.09f, 0.2f),
                 Rr(1.2f, 3.0f), c[0], c[1], c[2], 1.0f);
        }
        for (int n = Count(ACC_DREAM_GLOW, 5.0f); n > 0; --n)
        {
            if (!Room(static_cast<int>(ParticleType::Glow), 80)) break;
            Vec3 pos;
            if (!PickAir(3.0f, 26.0f, pos)) continue;
            const float* c = PAL[static_cast<int>(R01() * 2.99f)];
            Emit(ParticleType::Glow, pos, Vec3(Rr(-0.15f, 0.15f), Rr(0.05f, 0.25f), Rr(-0.15f, 0.15f)), Rr(0.1f, 0.22f),
                 Rr(8.0f, 14.0f), c[0] * 0.5f, c[1] * 0.5f, c[2] * 0.6f, 1.0f);
        }
    }

    void SkyLife()
    {
        for (int n = Count(ACC_SKY_WISP, 1.6f); n > 0; --n)
        {
            if (!Room(SLOT_FOG, 40)) break;
            Vec3 pos;
            if (!PickAir(8.0f, 36.0f, pos)) continue;
            Emit(ParticleType::Spray, pos, Gust() * 0.5f + Vec3(0.0f, Rr(-0.05f, 0.05f), 0.0f), Rr(4.0f, 8.0f), Rr(9.0f, 15.0f),
                 1.0f, 1.0f, 1.0f, Rr(0.1f, 0.2f));
        }
        for (int n = Count(ACC_SKY_SPARKLE, 4.0f * (0.4f + 0.6f * day)); n > 0; --n)
        {
            if (!Room(static_cast<int>(ParticleType::Sparkle), 40)) break;
            Vec3 pos;
            if (!PickAir(3.0f, 22.0f, pos)) continue;
            Emit(ParticleType::Sparkle, pos, Vec3(Gust().x * 0.2f, Rr(0.0f, 0.1f), Gust().z * 0.2f), Rr(0.07f, 0.15f), Rr(1.0f, 2.2f),
                 1.0f, 0.95f, 0.75f, 1.0f);
        }
        // Wind streaks: thin, fast white lines racing past with the high-altitude wind.
        for (int n = Count(ACC_SKY_STREAK, 9.0f * (0.5f + ws)); n > 0; --n)
        {
            if (!Room(static_cast<int>(ParticleType::Sand), 45)) break;
            Vec3 pos;
            if (!PickAir(4.0f, 26.0f, pos)) continue;
            const float sp = (10.0f + 6.0f * ws) * Rr(0.8f, 1.25f);
            Emit(ParticleType::Sand, pos, env.wind * sp + Vec3(0.0f, Rr(-0.15f, 0.15f), 0.0f), Rr(0.05f, 0.08f), Rr(0.7f, 1.3f),
                 1.0f, 1.0f, 1.0f, Rr(0.16f, 0.3f));
        }
    }

    void Underwater()
    {
        for (int n = Count(ACC_UW_BUBBLE, 4.0f); n > 0; --n)
        {
            if (!Room(static_cast<int>(ParticleType::Bubble), 40)) break;
            const Vec3 pos = cam + Vec3(Rr(-4.0f, 4.0f), Rr(-3.0f, 1.0f), Rr(-4.0f, 4.0f));
            if (world.GetBlock(FloorToInt(pos.x), FloorToInt(pos.y), FloorToInt(pos.z)) != BlockId::Water) continue;
            Emit(ParticleType::Bubble, pos, Vec3(0.0f, Rr(0.5f, 0.9f), 0.0f), Rr(0.04f, 0.1f), Rr(3.0f, 6.0f), 0.8f, 0.95f, 1.0f, 0.9f);
        }
    }

    void Run()
    {
        if (env.dimension == Dimension::Surface && !world.IsBlockLoaded(FloorToInt(cam.x), FloorToInt(cam.z))) return;
        if (world.GetBlock(FloorToInt(cam.x), FloorToInt(cam.y), FloorToInt(cam.z)) == BlockId::Water)
        {
            Underwater();
            return;
        }
        switch (env.dimension)
        {
        case Dimension::Crystal: CrystalLife(); return;
        case Dimension::LostJungle: LostJungleLife(); return;
        case Dimension::Magma: MagmaLife(); return;
        case Dimension::Dream: DreamLife(); return;
        case Dimension::Sky: SkyLife(); return;
        default: break;
        }
        if (env.region == Region::Caves)
        {
            CaveLife();
            return;
        }
        Fireflies();
        Pollen();
        CanopyShedding();
        CherryAir();
        Seeds();
        DustShafts();
        Snowfall();
        SnowGround();
        Breath();
        Desert();
        Shore();
        Swamp();
        Mist();
        RainSplashes();
    }
};

ParticleSystem::ParticleSystem() { m_particles.reserve(MAX_PARTICLES); }

void ParticleSystem::Push(const Particle& p)
{
    if (m_particles.size() < MAX_PARTICLES)
        m_particles.push_back(p);
    else
    {
        // Pool full: recycle slots round-robin (gameplay effects beat ambient ones, which stop spawning at 88%).
        m_particles[m_cursor] = p;
        m_cursor = (m_cursor + 1) % MAX_PARTICLES;
    }
    ++m_count[SlotOf(p)];
}

void ParticleSystem::UpdateAmbient(const World& world, const Vec3& cam, float dt)
{
    const float sunH = -std::cos(m_timeOfDay * 2.0f * PI); // 1 at noon, -1 at midnight
    m_night = 1.0f - SmoothStep(-0.30f, 0.0f, sunH);
    m_day = SmoothStep(0.05f, 0.40f, sunH);
    ResetRegionCacheIfNeeded(world);
    AmbientSpawner sp(*this, world, cam, dt);
    sp.Run();
}

// ---------------------------------------------------------------------------------------------------------
// Integration
// ---------------------------------------------------------------------------------------------------------
namespace
{
struct Sim
{
    const World& world;
    const ParticleEnv& env;
    Vec3 cam;
    float dt, time, night, day;
    bool surface;       // night/day logic applies (Surface dimension)
    float windScale;    // wind is felt on the surface and in the sky only
    bool reverseFall = false; // dream realm: spray droplets drift upward like its falls
    bool pushOn = false;
    Vec3 pushCenter, pushVel;
    float pushSpeed = 0.0f;

    // Gusty wind velocity at a point (blocks/s).
    Vec3 Wind(const Vec3& p) const
    {
        const float g = 0.8f + 0.2f * std::sin(time * 0.9f + p.x * 0.06f + p.z * 0.045f) + 0.15f * std::sin(time * 2.3f + p.z * 0.11f);
        return env.wind * (env.windStrength * 3.2f * g * windScale);
    }

    // The player running through light particles throws them: pushed away, dragged along and lifted in a swirl.
    // Returns the strength of the disturbance 0..1.
    float Disturb(Particle& p, float radius, float gain) const
    {
        if (!pushOn) return 0.0f;
        Vec3 d = p.pos - pushCenter;
        d.y *= 0.6f;
        const float d2 = Dot(d, d);
        if (d2 > radius * radius) return 0.0f;
        const float dist = std::sqrt(d2) + 1e-3f;
        float k = 1.0f - dist / radius;
        k *= k;
        const Vec3 radial = d / dist;
        const Vec3 swirl(radial.z, 0.0f, -radial.x);
        const float side = Dot(swirl, pushVel) >= 0.0f ? 1.0f : -1.0f;
        const Vec3 impulse = pushVel * 0.55f + Vec3(radial.x, 0.0f, radial.z) * (pushSpeed * 0.5f) + Vec3(0.0f, pushSpeed * 0.3f, 0.0f) +
                             swirl * (side * pushSpeed * 0.35f);
        p.vel += impulse * (k * gain * dt * 5.0f);
        return k;
    }
};


// Advances one particle. Sets p.life to 0 to remove it.
void Step(Particle& p, Sim& s)
{
    const World& world = s.world;
    const float dt = s.dt, time = s.time;
    const Vec3 d = p.pos - s.cam;
    const bool distant = Dot(d, d) > AMBIENT_RANGE * AMBIENT_RANGE;
    switch (p.type)
    {
    case ParticleType::Firefly:
    {
        const float ph = p.maxLife * 12.9898f;
        const Vec3 a(std::sin(time * 0.8f + ph) + 0.6f * std::sin(time * 1.9f + ph * 2.1f), 0.55f * std::sin(time * 0.9f + ph * 1.3f),
                     std::cos(time * 0.7f + ph * 0.7f) + 0.6f * std::sin(time * 2.3f + ph * 1.7f));
        p.vel = p.vel * std::exp(-1.4f * dt) + a * dt;
        const Vec3 np = p.pos + p.vel * dt;
        if (SolidAt(world, np))
            p.vel = Vec3(-p.vel.x * 0.5f, std::fabs(p.vel.y) + 0.2f, -p.vel.z * 0.5f);
        else
            p.pos = np;
        // the shader does the blinking; surface fireflies are gone by dawn
        if ((s.surface && s.night < 0.1f) || distant) p.life -= 4.0f * dt;
        break;
    }
    case ParticleType::Leaf:
    {
        const float ph = p.maxLife * 7.77f;
        const Vec3 w = s.Wind(p.pos) * (0.6f + 0.4f * std::sin(time * 0.7f + ph * 0.3f));
        const Vec3 target(w.x + 0.45f * std::sin(time * 3.1f + ph), -0.85f + 0.45f * std::sin(time * 3.7f + ph * 1.3f),
                          w.z + 0.45f * std::cos(time * 2.6f + ph * 1.7f));
        if (s.Disturb(p, 2.6f, 0.45f) > 0.05f && p.life < p.maxLife * 0.3f) p.life = p.maxLife * 0.5f; // lifted off the ground
        p.vel += (target - p.vel) * (1.0f - std::exp(-2.5f * dt));
        const Vec3 np = p.pos + p.vel * dt;
        if (SolidAt(world, np))
        {
            p.vel = Vec3();
            p.life = std::min(p.life, p.maxLife * 0.25f); // lies there and fades
        }
        else
            p.pos = np;
        if (distant) p.life = 0.0f;
        break;
    }
    case ParticleType::Petal:
    {
        const float ph = p.maxLife * 5.97f;
        const Vec3 w = s.Wind(p.pos);
        if (s.Disturb(p, 2.6f, 0.4f) > 0.05f && p.life < p.maxLife * 0.3f) p.life = p.maxLife * 0.5f;
        const Vec3 target(w.x * 0.9f + 0.4f * std::sin(time * 2.3f + ph), -0.55f + 0.3f * std::sin(time * 3.1f + ph * 1.3f),
                          w.z * 0.9f + 0.4f * std::cos(time * 2.0f + ph * 1.7f));
        p.vel += (target - p.vel) * (1.0f - std::exp(-2.2f * dt));
        Vec3 np = p.pos + p.vel * dt;
        const int bx = FloorToInt(np.x), by = FloorToInt(np.y), bz = FloorToInt(np.z);
        const BlockId id = world.GetBlock(bx, by, bz);
        if (id == BlockId::Water)
        {
            const uint8_t meta = world.GetMeta(bx, by, bz);
            const float sy = static_cast<float>(by) + WaterSurfaceHeight(meta);
            if (!WaterIsFalling(meta) && np.y <= sy + 0.05f)
            {
                // lands on the water: floats there, drifting with a hint of the wind, then fades
                p.pos = Vec3(np.x, sy + 0.03f, np.z);
                p.vel = Vec3(w.x * 0.1f + 0.05f * std::sin(time * 0.7f + ph), 0.0f, w.z * 0.1f + 0.05f * std::cos(time * 0.6f + ph));
                p.life = std::min(p.life, 6.0f);
                break;
            }
        }
        if (GetBlockInfo(id).solid)
        {
            p.vel = Vec3();
            p.life = std::min(p.life, p.maxLife * 0.25f);
        }
        else
            p.pos = np;
        if (distant) p.life = 0.0f;
        break;
    }
    case ParticleType::Seed:
    {
        const float ph = p.maxLife * 3.71f;
        const Vec3 w = s.Wind(p.pos);
        const Vec3 target(w.x * 0.9f + 0.25f * std::sin(time * 1.3f + ph), 0.22f * std::sin(time * 0.8f + ph * 1.7f) + 0.05f,
                          w.z * 0.9f + 0.25f * std::cos(time * 1.1f + ph));
        s.Disturb(p, 2.4f, 0.35f);
        p.vel += (target - p.vel) * (1.0f - std::exp(-1.2f * dt));
        const Vec3 np = p.pos + p.vel * dt;
        if (SolidAt(world, np))
            p.vel = Vec3(-p.vel.x * 0.3f, std::fabs(p.vel.y) + 0.3f, -p.vel.z * 0.3f);
        else
            p.pos = np;
        if ((s.surface && s.day < 0.05f) || distant) p.life -= 3.0f * dt;
        break;
    }
    case ParticleType::Pollen:
    case ParticleType::DustMote:
    case ParticleType::Spore:
    {
        const float ph = p.maxLife * 5.31f;
        const float amp = p.type == ParticleType::Spore ? 0.14f : (p.type == ParticleType::DustMote ? 0.08f : 0.25f);
        const float wa = time * 0.03f;
        const Vec3 a(amp * std::sin(time * 0.5f + ph) + 0.15f * std::cos(wa) * s.env.windStrength,
                     amp * 0.5f * std::sin(time * 0.6f + ph * 1.9f) + (p.type == ParticleType::Spore ? 0.02f : 0.03f),
                     amp * std::cos(time * 0.45f + ph * 1.2f) + 0.15f * std::sin(wa) * s.env.windStrength);
        if (p.type != ParticleType::Spore) s.Disturb(p, 2.0f, 0.12f);
        p.vel = p.vel * std::exp(-0.8f * dt) + a * dt;
        const Vec3 np = p.pos + p.vel * dt;
        if (SolidAt(world, np))
            p.vel = -p.vel;
        else
            p.pos = np;
        bool fade = distant;
        if (s.surface)
        {
            if (p.type == ParticleType::Spore) fade = fade || s.night < 0.1f;
            else fade = fade || s.day < 0.1f;
        }
        if (fade) p.life -= 3.0f * dt;
        break;
    }
    case ParticleType::Mist:
    {
        p.vel.y += 0.25f * dt; // buoyant
        p.vel *= std::exp(-1.2f * dt);
        p.pos += p.vel * dt;
        p.size *= 1.0f + 0.3f * dt; // slowly expands
        break;
    }
    case ParticleType::Spray:
    {
        // foam and fog drift lazily with the wind and swell slowly
        const bool fog = p.size > 1.8f;
        p.vel = p.vel * std::exp(-0.7f * dt) + s.Wind(p.pos) * ((fog ? 0.35f : 0.2f) * dt);
        p.pos += p.vel * dt;
        p.size *= 1.0f + (fog ? 0.04f : 0.12f) * dt;
        if (distant) p.life = 0.0f;
        break;
    }
    case ParticleType::Droplet:
    {
        p.vel.y += (s.reverseFall ? 7.0f : -16.0f) * dt;
        p.vel.x *= std::exp(-0.5f * dt);
        p.vel.z *= std::exp(-0.5f * dt);
        p.pos += p.vel * dt;
        const int bx = FloorToInt(p.pos.x), by = FloorToInt(p.pos.y), bz = FloorToInt(p.pos.z);
        const BlockId id = world.GetBlock(bx, by, bz);
        if (GetBlockInfo(id).solid)
            p.life = 0.0f;
        else if (id == BlockId::Water)
        {
            const uint8_t m = world.GetMeta(bx, by, bz);
            if (!WaterIsFalling(m) && p.pos.y < static_cast<float>(by) + WaterSurfaceHeight(m) && p.vel.y < 0.0f)
                p.life = 0.0f; // fell back into a pool
        }
        break;
    }
    case ParticleType::Debris:
    {
        p.vel.y -= 22.0f * dt;
        Vec3 np = p.pos;
        np.x += p.vel.x * dt;
        if (SolidAt(world, np)) { p.vel.x *= -0.3f; np.x = p.pos.x; }
        np.z += p.vel.z * dt;
        if (SolidAt(world, np)) { p.vel.z *= -0.3f; np.z = p.pos.z; }
        np.y += p.vel.y * dt;
        if (SolidAt(world, np))
        {
            np.y = p.pos.y;
            p.vel.y = (p.vel.y < -2.0f) ? -p.vel.y * 0.35f : 0.0f; // bounce, then rest
            p.vel.x *= 0.6f;
            p.vel.z *= 0.6f;
        }
        p.pos = np;
        break;
    }
    case ParticleType::Snow:
    {
        const float ph = p.maxLife * 9.13f;
        const bool ash = p.color[0] < 0.5f;
        const bool powder = !ash && p.color[3] < 0.6f;
        const Vec3 w = s.Wind(p.pos) * (powder ? 0.9f : 0.7f);
        const float fall = ash ? 0.35f : (powder ? 0.5f : 0.8f + 0.7f * Frac(ph));
        const Vec3 target(w.x + 0.25f * std::sin(time * 1.7f + ph), -fall + 0.1f * std::sin(time * 2.3f + ph * 1.3f),
                          w.z + 0.25f * std::cos(time * 1.4f + ph * 1.7f));
        if (powder) s.Disturb(p, 2.2f, 0.7f);
        p.vel += (target - p.vel) * (1.0f - std::exp(-(powder ? 0.6f : 1.3f) * dt));
        const Vec3 np = p.pos + p.vel * dt;
        if (SolidAt(world, np))
            p.life = 0.0f; // settles
        else
            p.pos = np;
        if (distant) p.life = 0.0f;
        break;
    }
    case ParticleType::Sand:
    {
        if (IsWindStreak(p)) // rides straight on its own speed: no gravity, no hops, gone at the first island
        {
            p.pos += p.vel * dt;
            if (distant || SolidAt(world, p.pos)) p.life = 0.0f;
            break;
        }
        const Vec3 w = s.Wind(p.pos) * 1.8f + Vec3(0.0f, 0.0f, 0.0f);
        s.Disturb(p, 2.0f, 0.35f);
        p.vel.x += (w.x - p.vel.x) * (1.0f - std::exp(-1.6f * dt));
        p.vel.z += (w.z - p.vel.z) * (1.0f - std::exp(-1.6f * dt));
        p.vel.y -= 4.0f * dt;
        const Vec3 np = p.pos + p.vel * dt;
        if (SolidAt(world, np))
            p.vel.y = 0.9f + 0.8f * Frac(p.maxLife * 31.7f); // saltation: hops along the ground
        else
            p.pos = np;
        if (distant) p.life = 0.0f;
        break;
    }
    case ParticleType::Tumbleweed:
    {
        const float radius = p.size * 0.5f;
        const Vec3 w = s.Wind(p.pos) * 0.9f + s.env.wind * 2.0f;
        p.vel.x += (w.x - p.vel.x) * (1.0f - std::exp(-1.2f * dt));
        p.vel.z += (w.z - p.vel.z) * (1.0f - std::exp(-1.2f * dt));
        p.vel.y -= 22.0f * dt;
        Vec3 np = p.pos + p.vel * dt;
        // obstacle ahead at body height: hop over it
        if (SolidAt(world, Vec3(np.x, p.pos.y, np.z)))
        {
            p.vel.x *= -0.2f;
            p.vel.z *= -0.2f;
            p.vel.y = std::max(p.vel.y, 6.0f);
            np.x = p.pos.x;
            np.z = p.pos.z;
        }
        const int gy = FloorToInt(np.y - radius);
        if (GetBlockInfo(world.GetBlock(FloorToInt(np.x), gy, FloorToInt(np.z))).solid)
        {
            np.y = static_cast<float>(gy + 1) + radius;
            p.vel.y = p.vel.y < -2.0f ? -p.vel.y * 0.5f : 1.6f + 0.9f * Frac(p.maxLife * 17.3f); // small hops while rolling
        }
        p.pos = np;
        if (Dot(d, d) > (AMBIENT_RANGE * 1.3f) * (AMBIENT_RANGE * 1.3f)) p.life = 0.0f;
        break;
    }
    case ParticleType::Bubble:
    {
        const float ph = p.maxLife * 6.1f;
        p.pos.x += std::sin(time * 3.0f + ph) * 0.12f * dt;
        p.pos.z += std::cos(time * 2.6f + ph) * 0.12f * dt;
        p.pos.y += p.vel.y * dt;
        if (world.GetBlock(FloorToInt(p.pos.x), FloorToInt(p.pos.y), FloorToInt(p.pos.z)) != BlockId::Water) p.life = 0.0f; // pops
        break;
    }
    case ParticleType::Ember:
    {
        const float ph = p.maxLife * 8.3f;
        p.vel.x += (1.2f * std::sin(time * 2.1f + ph) - p.vel.x * 0.8f) * dt;
        p.vel.z += (1.2f * std::cos(time * 1.7f + ph * 1.3f) - p.vel.z * 0.8f) * dt;
        p.vel.y = p.vel.y * std::exp(-0.5f * dt) + 0.9f * dt;
        const Vec3 np = p.pos + p.vel * dt;
        if (SolidAt(world, np))
            p.life = 0.0f;
        else
            p.pos = np;
        p.size *= 1.0f - 0.15f * dt;
        if (distant) p.life = 0.0f;
        break;
    }
    case ParticleType::Smoke:
    {
        p.vel.y += 0.4f * dt;
        p.vel = p.vel * std::exp(-0.9f * dt) + s.Wind(p.pos) * (0.3f * dt);
        p.pos += p.vel * dt;
        p.size *= 1.0f + 0.45f * dt;
        break;
    }
    case ParticleType::Breath:
    {
        p.vel *= std::exp(-1.8f * dt);
        p.vel.y += 0.1f * dt;
        p.pos += p.vel * dt;
        p.size *= 1.0f + 1.4f * dt;
        break;
    }
    case ParticleType::Sparkle:
    {
        p.vel *= std::exp(-1.0f * dt);
        p.pos += p.vel * dt;
        if (distant) p.life = 0.0f;
        break;
    }
    case ParticleType::Glow:
    {
        const float ph = p.maxLife * 4.7f;
        const Vec3 a(0.3f * std::sin(time * 0.7f + ph), 0.15f * std::sin(time * 0.9f + ph * 1.4f), 0.3f * std::cos(time * 0.6f + ph * 1.1f));
        p.vel = p.vel * std::exp(-0.7f * dt) + a * dt;
        p.pos += p.vel * dt;
        break;
    }
    case ParticleType::HitSpark:
    {
        p.vel.y -= 14.0f * dt;
        p.vel *= std::exp(-3.0f * dt);
        p.pos += p.vel * dt;
        break;
    }
    case ParticleType::Heart:
    {
        const float ph = p.maxLife * 6.6f;
        p.vel *= std::exp(-1.6f * dt);
        p.vel.y += 1.3f * dt;
        p.pos += (p.vel + Vec3(0.18f * std::sin(time * 4.0f + ph), 0.0f, 0.18f * std::cos(time * 3.4f + ph))) * dt;
        break;
    }
    }
}
} // namespace

void ParticleSystem::Update(const World& world, const Vec3& cameraPos, float dt)
{
    dt = Clamp(dt, 0.0f, 0.1f);

    // ---- Amortized waterfall scan ----
    m_scanTimer += dt;
    if (m_scanTimer >= SCAN_SLICE_INTERVAL)
    {
        m_scanTimer = 0.0f;
        if (g_scan.slice == 0)
        {
            g_scan.cx = FloorToInt(cameraPos.x);
            g_scan.cz = FloorToInt(cameraPos.z);
            g_scan.mist.clear();
            g_scan.drop.clear();
        }
        ScanSlice(world, g_scan);
        if (++g_scan.slice >= SCAN_SLICES)
        {
            g_scan.slice = 0;
            m_mistEmitters.swap(g_scan.mist);
            m_dropletEmitters.swap(g_scan.drop);
        }
    }

    // ---- Emission ----
    auto emitCount = [&](float rate) {
        float e = rate * dt;
        int n = static_cast<int>(e);
        if (Rand01(m_rng) < e - static_cast<float>(n)) ++n;
        return n;
    };
    for (const Vec3& e : m_mistEmitters)
    {
        float d = Length(e - cameraPos);
        if (d > EMIT_RANGE) continue;
        float w = 1.0f - d / EMIT_RANGE;
        for (int i = emitCount(3.5f * (0.25f + 0.75f * w)); i > 0; --i)
        {
            Vec3 p = e + Vec3(RandRange(m_rng, -0.5f, 0.5f), RandRange(m_rng, 0.1f, 0.8f), RandRange(m_rng, -0.5f, 0.5f));
            Push(MistParticle(m_rng, p, RandRange(m_rng, 1.5f, 3.0f), RandRange(m_rng, 0.15f, 0.25f), RandRange(m_rng, 2.0f, 4.0f)));
        }
        for (int i = emitCount(12.0f * w); i > 0; --i)
        {
            float a = RandRange(m_rng, 0.0f, 2.0f * PI);
            float out = RandRange(m_rng, 1.0f, 2.5f);
            Vec3 v(std::cos(a) * out, RandRange(m_rng, 2.0f, 5.0f), std::sin(a) * out);
            Push(DropletParticle(m_rng, e + Vec3(v.x * 0.06f, 0.1f, v.z * 0.06f), v));
        }
    }
    for (const Vec3& e : m_dropletEmitters)
    {
        float d = Length(e - cameraPos);
        if (d > EMIT_RANGE) continue;
        float w = 1.0f - d / EMIT_RANGE;
        for (int i = emitCount(3.0f * w); i > 0; --i)
        {
            float a = RandRange(m_rng, 0.0f, 2.0f * PI);
            float out = RandRange(m_rng, 0.5f, 1.6f);
            Vec3 v(std::cos(a) * out, RandRange(m_rng, -4.0f, -1.0f) * (m_env.dimension == Dimension::Dream ? -1.0f : 1.0f),
                   std::sin(a) * out);
            Vec3 p = e + Vec3(std::cos(a) * 0.55f, RandRange(m_rng, -0.5f, 0.5f), std::sin(a) * 0.55f);
            Push(DropletParticle(m_rng, p, v));
        }
    }

    m_time += dt;
    m_camera = cameraPos;
    UpdateAmbient(world, cameraPos, dt);

    // ---- Integration: one pass, dead particles are squeezed out in place ----
    Sim sim{world, m_env, cameraPos, dt, m_time, m_night, m_day, m_env.dimension == Dimension::Surface,
            (m_env.dimension == Dimension::Surface || m_env.dimension == Dimension::Sky) ? 1.0f : 0.15f};
    const Vec3 pv(m_env.playerVel.x, 0.0f, m_env.playerVel.z);
    sim.reverseFall = m_env.dimension == Dimension::Dream;
    sim.pushSpeed = Length(pv);
    sim.pushOn = sim.pushSpeed > 0.8f && dt > 0.0f;
    sim.pushVel = pv;
    sim.pushCenter = m_env.playerPos + Vec3(0.0f, 0.9f, 0.0f);

    std::memset(m_count, 0, sizeof(m_count));
    const size_t n = m_particles.size();
    size_t w = 0;
    for (size_t r = 0; r < n; ++r)
    {
        Particle& p = m_particles[r];
        p.life -= dt;
        if (p.life <= 0.0f) continue;
        Step(p, sim);
        if (p.life <= 0.0f) continue;
        ++m_count[SlotOf(p)];
        if (w != r) m_particles[w] = p;
        ++w;
    }
    m_particles.resize(w);
    if (m_cursor >= w) m_cursor = 0;
}

void ParticleSystem::SpawnBlockBreak(int x, int y, int z, BlockId id)
{
    float rgb[3] = {0.5f, 0.5f, 0.5f};
    GetTextureAverageColor(static_cast<int>(GetBlockInfo(id).tex[FACE_POS_X]), rgb);
    Vec3 center(x + 0.5f, y + 0.5f, z + 0.5f);
    int count = 20 + static_cast<int>(Rand01(m_rng) * 10.0f);
    for (int i = 0; i < count; ++i)
    {
        Particle p;
        p.pos = center + Vec3(RandRange(m_rng, -0.4f, 0.4f), RandRange(m_rng, -0.4f, 0.4f), RandRange(m_rng, -0.4f, 0.4f));
        Vec3 dir = Normalize(p.pos - center + Vec3(0.0f, 0.01f, 0.0f));
        float sp = RandRange(m_rng, 1.5f, 4.0f);
        p.vel = dir * sp + Vec3(0.0f, RandRange(m_rng, 1.0f, 3.0f), 0.0f);
        float j = RandRange(m_rng, 0.85f, 1.15f);
        p.color[0] = Saturate(rgb[0] * j);
        p.color[1] = Saturate(rgb[1] * j);
        p.color[2] = Saturate(rgb[2] * j);
        p.color[3] = 1.0f;
        p.size = RandRange(m_rng, 0.08f, 0.15f);
        p.maxLife = p.life = RandRange(m_rng, 0.6f, 1.2f);
        p.type = ParticleType::Debris;
        Push(p);
    }
}

void ParticleSystem::Spawn(const Particle& p) { Push(p); }

void ParticleSystem::SpawnBurst(ParticleType type, const Vec3& pos, int count, const float color[4], float speed,
                                float size, float life, float upBias, float spread)
{
    for (int i = 0; i < count; ++i)
    {
        Particle p;
        Vec3 dir(RandRange(m_rng, -1.0f, 1.0f), RandRange(m_rng, -1.0f, 1.0f), RandRange(m_rng, -1.0f, 1.0f));
        dir = Normalize(dir);
        p.pos = pos + dir * RandRange(m_rng, 0.0f, spread);
        p.vel = dir * (speed * RandRange(m_rng, 0.3f, 1.0f)) + Vec3(0.0f, upBias, 0.0f);
        for (int c = 0; c < 4; ++c) p.color[c] = color[c];
        p.size = size * RandRange(m_rng, 0.7f, 1.3f);
        p.maxLife = p.life = life * RandRange(m_rng, 0.7f, 1.3f);
        p.type = type;
        Push(p);
    }
}

void ParticleSystem::SpawnSplash(const Vec3& pos, float strength)
{
    strength = Saturate(strength);
    int count = 10 + static_cast<int>(strength * 24.0f);
    for (int i = 0; i < count; ++i)
    {
        float a = RandRange(m_rng, 0.0f, 2.0f * PI);
        float out = RandRange(m_rng, 0.8f, 1.6f) * (0.6f + 1.4f * strength);
        Vec3 v(std::cos(a) * out, RandRange(m_rng, 2.0f, 4.0f) * (0.6f + 0.8f * strength), std::sin(a) * out);
        Push(DropletParticle(m_rng, pos + Vec3(v.x * 0.1f, 0.05f, v.z * 0.1f), v));
    }
    int mist = 2 + static_cast<int>(strength * 3.0f);
    for (int i = 0; i < mist; ++i)
        Push(MistParticle(m_rng, pos + Vec3(RandRange(m_rng, -0.3f, 0.3f), 0.2f, RandRange(m_rng, -0.3f, 0.3f)),
                          RandRange(m_rng, 0.8f, 1.4f), RandRange(m_rng, 0.12f, 0.2f), RandRange(m_rng, 1.0f, 1.8f)));
}
