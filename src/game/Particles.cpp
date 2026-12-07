// Particle simulation: waterfall mist/splashes, spray along falling water, block-break debris.
#include "game/Particles.h"

#include <cmath>

#include "render/TextureGen.h"
#include "world/Chunk.h"
#include "world/World.h"

namespace
{
constexpr size_t MAX_PARTICLES = 6000;
constexpr int SCAN_RADIUS = 40;       // horizontal radius of the waterfall scan (blocks)
constexpr int SCAN_SLICES = 9;        // scan is spread over this many frames-worth of slices
constexpr float SCAN_SLICE_INTERVAL = 0.5f / SCAN_SLICES;
constexpr float EMIT_RANGE = 44.0f;   // emitters farther than this don't spawn
constexpr size_t MAX_EMITTERS = 1500;
constexpr int MAX_COLUMN_SCAN = 96;

float Rand01(uint32_t& s)
{
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return static_cast<float>(s >> 8) * (1.0f / 16777216.0f);
}
float RandRange(uint32_t& s, float a, float b) { return a + (b - a) * Rand01(s); }

// Incremental scan state (the header has no room for it; there is one particle system).
struct ScanState
{
    int slice = 0;
    int cx = 0, cz = 0;
    std::vector<Vec3> mist, drop;
};
ScanState g_scan;

void PushParticle(std::vector<Particle>& v, const Particle& p)
{
    if (v.size() >= MAX_PARTICLES)
        v.erase(v.begin(), v.begin() + 256); // drop the oldest
    v.push_back(p);
}

bool SolidAt(const World& w, const Vec3& p)
{
    return GetBlockInfo(w.GetBlock(FloorToInt(p.x), FloorToInt(p.y), FloorToInt(p.z))).solid;
}

void MakeDroplet(std::vector<Particle>& out, uint32_t& rng, const Vec3& pos, const Vec3& vel)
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
    PushParticle(out, p);
}

void MakeMist(std::vector<Particle>& out, uint32_t& rng, const Vec3& pos, float size, float alpha, float life)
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
    PushParticle(out, p);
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
            MakeMist(m_particles, m_rng, p, RandRange(m_rng, 1.5f, 3.0f), RandRange(m_rng, 0.15f, 0.25f),
                     RandRange(m_rng, 2.0f, 4.0f));
        }
        for (int i = emitCount(12.0f * w); i > 0; --i)
        {
            float a = RandRange(m_rng, 0.0f, 2.0f * PI);
            float out = RandRange(m_rng, 1.0f, 2.5f);
            Vec3 v(std::cos(a) * out, RandRange(m_rng, 2.0f, 5.0f), std::sin(a) * out);
            MakeDroplet(m_particles, m_rng, e + Vec3(v.x * 0.06f, 0.1f, v.z * 0.06f), v);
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
            Vec3 v(std::cos(a) * out, RandRange(m_rng, -4.0f, -1.0f), std::sin(a) * out);
            Vec3 p = e + Vec3(std::cos(a) * 0.55f, RandRange(m_rng, -0.5f, 0.5f), std::sin(a) * 0.55f);
            MakeDroplet(m_particles, m_rng, p, v);
        }
    }

    // ---- Integration ----
    for (Particle& p : m_particles)
    {
        p.life -= dt;
        if (p.life <= 0.0f) continue;
        switch (p.type)
        {
        case ParticleType::Mist:
        {
            p.vel.y += 0.25f * dt; // buoyant
            float drag = std::exp(-1.2f * dt);
            p.vel *= drag;
            p.pos += p.vel * dt;
            p.size *= 1.0f + 0.3f * dt; // slowly expands
            break;
        }
        case ParticleType::Droplet:
        {
            p.vel.y -= 16.0f * dt;
            p.vel.x *= std::exp(-0.5f * dt);
            p.vel.z *= std::exp(-0.5f * dt);
            p.pos += p.vel * dt;
            int bx = FloorToInt(p.pos.x), by = FloorToInt(p.pos.y), bz = FloorToInt(p.pos.z);
            BlockId id = world.GetBlock(bx, by, bz);
            if (GetBlockInfo(id).solid)
                p.life = 0.0f;
            else if (id == BlockId::Water)
            {
                uint8_t m = world.GetMeta(bx, by, bz);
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
        }
    }
    m_particles.erase(std::remove_if(m_particles.begin(), m_particles.end(),
                                     [](const Particle& p) { return p.life <= 0.0f; }),
                      m_particles.end());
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
        PushParticle(m_particles, p);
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
        MakeDroplet(m_particles, m_rng, pos + Vec3(v.x * 0.1f, 0.05f, v.z * 0.1f), v);
    }
    int mist = 2 + static_cast<int>(strength * 3.0f);
    for (int i = 0; i < mist; ++i)
        MakeMist(m_particles, m_rng, pos + Vec3(RandRange(m_rng, -0.3f, 0.3f), 0.2f, RandRange(m_rng, -0.3f, 0.3f)),
                 RandRange(m_rng, 0.8f, 1.4f), RandRange(m_rng, 0.12f, 0.2f), RandRange(m_rng, 1.0f, 1.8f));
}
