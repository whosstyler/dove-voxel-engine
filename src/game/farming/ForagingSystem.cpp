#include "game/farming/ForagingSystem.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "audio/SoundCue.h"
#include "game/Game.h"
#include "game/GameState.h"
#include "game/Particles.h"
#include "game/Player.h"
#include "game/cozy/ToolsSystem.h"
#include "game/SaveFile.h"
#include "world/World.h"

REGISTER_GAME_SYSTEM(ForagingSystem, SYS_ORDER_FORAGING);

namespace
{
using namespace Farm;

constexpr float kPi = 3.14159265f;
constexpr int kCell = 5;
constexpr float kReach = 5.0f;
constexpr float kRadius = 46.0f;      // surface: spots exist this far around the player
constexpr float kCaveRadius = 30.0f;
constexpr float kDrawDist = 42.0f;
constexpr size_t kMaxSpots = 40;
constexpr float kSpotChance = 0.15f;
constexpr float kArtifactChance = 0.016f;
constexpr float kCaveChance = 0.11f;

void Lin(uint32_t rgb, float out[4], float a = 1.0f)
{
    out[0] = std::pow(static_cast<float>((rgb >> 16) & 255) / 255.0f, 2.2f);
    out[1] = std::pow(static_cast<float>((rgb >> 8) & 255) / 255.0f, 2.2f);
    out[2] = std::pow(static_cast<float>(rgb & 255) / 255.0f, 2.2f);
    out[3] = a;
}

bool IsPlantBlock(BlockId id)
{
    const RenderType r = GetBlockInfo(id).render;
    return r == RenderType::Cross || r == RenderType::Flat;
}

uint32_t RarityColor(int r)
{
    static const uint32_t c[5] = {0xFFFFFFFFu, 0xFF9CF09Cu, 0xFF8CB4FFu, 0xFFD89CFFu, 0xFFFFD84Au};
    return c[std::max(0, std::min(4, r))];
}

constexpr uint32_t kSoilDark = 0x80593A;

// ---- forage models (local space: x/z = spot centre, y = ground top) ----
void BuildForage(ModelBuilder& b, const ForageDef& d)
{
    const uint32_t c1 = d.c1, c2 = d.c2, c3 = d.c3;
    const uint8_t em = d.glow ? 120 : 0;
    const uint8_t fl = d.glow ? static_cast<uint8_t>(BOX_EMISSIVE) : uint8_t(0);
    switch (d.model)
    {
    case ForageModel::Mushroom:
        for (int k = 0; k < 3; ++k)
        {
            const float sc = k == 0 ? 1.0f : 0.55f - 0.1f * static_cast<float>(k);
            const Vec3 o = k == 0 ? Vec3(0, 0, 0) : Vec3(0.11f * (k == 1 ? 1.0f : -0.8f), 0, 0.07f * (k == 1 ? -1.0f : 1.0f));
            b.Stem(o + Vec3(0, 0, 0), o + Vec3(0, 0.1f * sc, 0), 0.045f * sc + 0.01f, b.Col(c2), false, true);
            b.Cube(o + Vec3(0, 0.12f * sc, 0), Vec3(0.15f * sc, 0.045f * sc, 0.15f * sc), b.Rand() * 3, b.Col(c1), false, true, fl, em);
            b.Cube(o + Vec3(0, 0.155f * sc, 0), Vec3(0.1f * sc, 0.035f * sc, 0.1f * sc), b.Rand() * 3, b.Col(c1, 1.1f), false, true, fl, em);
            b.Cube(o + Vec3(0.03f * sc, 0.176f * sc, 0.02f * sc), Vec3(0.03f * sc, 0.012f, 0.03f * sc), 0.3f, b.Col(c3), true, false, fl, em);
            b.Cube(o + Vec3(-0.03f * sc, 0.17f * sc, -0.03f * sc), Vec3(0.025f * sc, 0.012f, 0.025f * sc), 0.9f, b.Col(c3), true, false, fl, em);
        }
        break;
    case ForageModel::Flower:
        for (int k = 0; k < 3; ++k)
        {
            const Vec3 o = k == 0 ? Vec3(0, 0, 0) : Vec3(0.12f * static_cast<float>(k == 1 ? 1 : -1), 0, 0.08f * static_cast<float>(k));
            const float h = (k == 0 ? 0.2f : 0.14f) + b.Rand() * 0.03f;
            b.Stem(o, o + Vec3(0, h, 0), 0.02f, b.Col(c3));
            b.Leaf(o + Vec3(0, h * 0.3f, 0), k * 2.0f, 0.5f, 0.1f, 0.04f, b.Col(c3, 1.1f), true);
            for (int p = 0; p < 6; ++p)
                b.Leaf(o + Vec3(0, h, 0), static_cast<float>(p) * kPi / 3.0f, 0.1f, 0.075f, 0.045f, b.Col(c1, p % 2 ? 1.0f : 0.92f), false, 0.0f, 0.012f);
            b.Cube(o + Vec3(0, h + 0.012f, 0), Vec3(0.045f, 0.03f, 0.045f), 0.4f, b.Col(c2), false, true, fl, em);
        }
        break;
    case ForageModel::Spikes:
        for (int k = 0; k < 6; ++k)
        {
            const float a = static_cast<float>(k) * 2.4f;
            const Vec3 o(std::sin(a) * 0.07f, 0, std::cos(a) * 0.07f);
            const float h = 0.2f + b.Rand() * 0.14f;
            const Vec3 top = o + Vec3(std::sin(a) * 0.03f, h, std::cos(a) * 0.03f);
            if (d.id[0] == 'c' && d.id[1] == 'o') // coral
            {
                b.Stem(o, top, 0.04f, b.Col(c1, 0.95f), false, true);
                b.Cube(top, Vec3(0.06f, 0.05f, 0.06f), a, b.Col(c2), false, true);
            }
            else
            {
                b.Stem(o, top - Vec3(0, 0.08f, 0), 0.016f, b.Col(c3));
                b.Cube(top - Vec3(0, 0.05f, 0), Vec3(0.034f, 0.1f, 0.034f), a, b.Col(c1, 0.95f), false, true);
                b.Cube(top, Vec3(0.028f, 0.05f, 0.028f), a, b.Col(c2), true, true);
            }
        }
        break;
    case ForageModel::Herb:
        b.Stem(Vec3(0, 0, 0), Vec3(0, 0.14f, 0), 0.02f, b.Col(c3));
        for (int k = 0; k < 7; ++k)
            b.Leaf(Vec3(0, 0.02f + 0.018f * static_cast<float>(k), 0), static_cast<float>(k) * 2.2f, 0.55f - 0.04f * static_cast<float>(k), 0.11f - 0.006f * static_cast<float>(k), 0.06f,
                   b.Col(k % 2 ? c1 : c2, 1.0f), false, 0.4f, 0.012f);
        b.Cube(Vec3(0, 0.15f, 0), Vec3(0.04f, 0.05f, 0.04f), 0.3f, b.Col(c2, 1.1f), false, true, fl, em);
        break;
    case ForageModel::Bush:
        b.Blob(Vec3(0, 0.08f, 0), 0.09f, b.Col(c1));
        b.Blob(Vec3(0.09f, 0.06f, 0.03f), 0.06f, b.Col(c1, 1.1f));
        b.Blob(Vec3(-0.08f, 0.06f, -0.03f), 0.065f, b.Col(c1, 0.95f));
        for (int k = 0; k < 9; ++k)
        {
            const float a = static_cast<float>(k) * 2.1f;
            b.Cube(Vec3(std::sin(a) * 0.11f, 0.05f + 0.07f * b.Rand(), std::cos(a) * 0.11f), Vec3(0.045f, 0.045f, 0.045f), a, b.Col(c2, k % 3 ? 1.0f : 1.15f), false, true);
        }
        break;
    case ForageModel::Shell:
        for (int k = -3; k <= 3; ++k)
            b.Leaf(Vec3(0, 0.025f, 0), static_cast<float>(k) * 0.34f, 0.12f, 0.1f - 0.008f * static_cast<float>(std::abs(k)), 0.04f, b.Col(k % 2 ? c2 : c1), false, 0.0f, 0.02f);
        b.Cube(Vec3(0, 0.02f, -0.015f), Vec3(0.055f, 0.035f, 0.045f), 0.0f, b.Col(c3), false, true);
        break;
    case ForageModel::Star:
        for (int k = 0; k < 5; ++k)
        {
            const float a = static_cast<float>(k) * 2.0f * kPi / 5.0f;
            b.Leaf(Vec3(0, 0.025f, 0), a, 0.02f, 0.14f, 0.055f, b.Col(k % 2 ? c1 : c1, k % 2 ? 1.0f : 0.94f), false, 0.0f, 0.03f);
            b.Cube(Vec3(std::sin(a) * 0.07f, 0.045f, std::cos(a) * 0.07f), Vec3(0.02f, 0.012f, 0.02f), a, b.Col(c3), true);
        }
        b.Cube(Vec3(0, 0.035f, 0), Vec3(0.08f, 0.045f, 0.08f), 0.4f, b.Col(c2), false, true);
        break;
    case ForageModel::Crystal:
        for (int k = 0; k < 5; ++k)
        {
            const float a = static_cast<float>(k) * 1.9f;
            const float tilt = k == 0 ? 0.0f : 0.07f;
            const float h = k == 0 ? 0.3f : 0.14f + 0.07f * b.Rand();
            const Vec3 o(std::sin(a) * (k == 0 ? 0.0f : 0.08f), 0, std::cos(a) * (k == 0 ? 0.0f : 0.08f));
            const Vec3 top = o + Vec3(std::sin(a) * tilt * 2, h, std::cos(a) * tilt * 2);
            b.Stem(o, top, k == 0 ? 0.075f : 0.05f, b.Col(c1, 1.0f, 0.03f), false, true).emissive = em ? 130 : 0;
            b.boxes.back().flags = fl;
            b.Stem(top - (top - o) * 0.25f, top + (top - o) * 0.12f, k == 0 ? 0.045f : 0.03f, b.Col(c2, 1.0f, 0.02f), false, true);
            b.boxes.back().flags = fl;
            b.boxes.back().emissive = em ? 200 : 0;
        }
        break;
    case ForageModel::Cone:
    {
        const float sizes[5] = {0.09f, 0.115f, 0.115f, 0.09f, 0.05f};
        for (int k = 0; k < 5; ++k)
        {
            b.Cube(Vec3(0, 0.03f + 0.04f * static_cast<float>(k), 0), Vec3(sizes[k], 0.05f, sizes[k]), static_cast<float>(k) * 0.8f, b.Col(k % 2 ? c1 : c2), false, true);
            b.Cube(Vec3(0, 0.03f + 0.04f * static_cast<float>(k), 0), Vec3(sizes[k] * 1.12f, 0.02f, sizes[k] * 1.12f), static_cast<float>(k) * 0.8f + 0.4f, b.Col(c3), true);
        }
        break;
    }
    case ForageModel::Nut:
        for (int k = 0; k < 3; ++k)
        {
            const Vec3 o(0.09f * static_cast<float>(k - 1), 0, 0.05f * static_cast<float>((k * 2) % 3 - 1));
            const float sc = k == 1 ? 1.0f : 0.85f;
            b.Cube(o + Vec3(0, 0.04f * sc, 0), Vec3(0.075f * sc, 0.085f * sc, 0.075f * sc), k * 1.3f, b.Col(c1), false, true);
            b.Cube(o + Vec3(0, 0.025f * sc, 0), Vec3(0.045f * sc, 0.04f * sc, 0.045f * sc), k * 1.3f, b.Col(c3), true, true);
            if (d.id[0] == 'a') // acorn: cap and stalk
            {
                b.Cube(o + Vec3(0, 0.09f * sc, 0), Vec3(0.095f * sc, 0.04f * sc, 0.095f * sc), k * 1.3f, b.Col(c2), false, true);
                b.Cube(o + Vec3(0, 0.12f * sc, 0), Vec3(0.02f, 0.03f, 0.02f), 0, b.Col(c2, 0.7f), true);
            }
        }
        break;
    case ForageModel::Leaf:
        for (int k = 0; k < 3; ++k)
        {
            const float a = static_cast<float>(k) * 2.2f + b.Rand();
            const Vec3 o = Vec3(std::sin(a) * 0.08f, 0.006f + 0.008f * static_cast<float>(k), std::cos(a) * 0.08f);
            b.Cube(o, Vec3(0.17f, 0.012f, 0.13f), a, b.Col(k % 2 ? c1 : c2, 1.0f, 0.1f), false, true);
            b.Cube(o + Vec3(0, 0.008f, 0), Vec3(0.11f, 0.008f, 0.07f), a + 0.5f, b.Col(c1, 1.1f), true, true);
            b.Cube(o + Vec3(std::sin(a) * 0.1f, 0, std::cos(a) * 0.1f), Vec3(0.012f, 0.012f, 0.06f), a, b.Col(c3), true);
        }
        break;
    case ForageModel::Pad:
        b.Blob(Vec3(0, 0.07f, 0), 0.09f, b.Col(c1));
        b.Blob(Vec3(0.07f, 0.15f, 0), 0.06f, b.Col(c1, 1.1f));
        b.Cube(Vec3(0.08f, 0.22f, 0), Vec3(0.05f, 0.05f, 0.05f), 0.4f, b.Col(c2), false, true);
        break;
    case ForageModel::Shoot:
        for (int k = 0; k < 3; ++k)
        {
            const Vec3 o(0.1f * static_cast<float>(k - 1), 0, 0.04f * static_cast<float>(k % 2));
            const float sc = k == 1 ? 1.0f : 0.7f;
            b.Cube(o + Vec3(0, 0.04f * sc, 0), Vec3(0.09f * sc, 0.08f * sc, 0.09f * sc), 0.2f * static_cast<float>(k), b.Col(c1), false, true);
            b.Cube(o + Vec3(0, 0.1f * sc, 0), Vec3(0.07f * sc, 0.08f * sc, 0.07f * sc), 0.2f * static_cast<float>(k), b.Col(c1, 1.05f), false, true);
            b.Cube(o + Vec3(0, 0.16f * sc, 0), Vec3(0.045f * sc, 0.07f * sc, 0.045f * sc), 0.2f * static_cast<float>(k), b.Col(c2), false, true);
            b.Cube(o + Vec3(0, 0.075f * sc, 0), Vec3(0.1f * sc, 0.012f, 0.1f * sc), 0.2f * static_cast<float>(k), b.Col(c3), true);
        }
        break;
    case ForageModel::Reed:
        for (int k = 0; k < 4; ++k)
        {
            const float a = static_cast<float>(k) * 1.7f;
            const Vec3 o(std::sin(a) * 0.08f, 0, std::cos(a) * 0.08f);
            const float h = 0.34f + b.Rand() * 0.14f;
            b.Stem(o, o + Vec3(std::sin(a) * 0.02f, h, 0), 0.016f, b.Col(c1));
            b.Cube(o + Vec3(std::sin(a) * 0.02f, h - 0.05f, 0), Vec3(0.04f, 0.14f, 0.04f), a, b.Col(c2), false, true);
            b.Cube(o + Vec3(std::sin(a) * 0.02f, h + 0.045f, 0), Vec3(0.015f, 0.05f, 0.015f), a, b.Col(c3), true);
        }
        break;
    case ForageModel::Blossom:
        b.Stem(Vec3(0, 0, 0), Vec3(0.02f, 0.18f, 0), 0.025f, b.Col(c3));
        b.Stem(Vec3(0.02f, 0.14f, 0), Vec3(0.12f, 0.24f, 0.02f), 0.018f, b.Col(c3));
        for (int k = 0; k < 9; ++k)
        {
            const float a = static_cast<float>(k) * 2.3f;
            const Vec3 o = k < 5 ? Vec3(0.02f, 0.18f, 0) + Vec3(std::sin(a) * 0.05f, 0.03f * std::cos(a * 2), std::cos(a) * 0.05f)
                                 : Vec3(0.12f, 0.24f, 0.02f) + Vec3(std::sin(a) * 0.04f, 0.03f * std::cos(a * 2), std::cos(a) * 0.04f);
            b.Cube(o, Vec3(0.06f, 0.035f, 0.06f), a, b.Col(k % 2 ? c1 : c2), false, true, fl, em);
        }
        break;
    case ForageModel::Orb:
        b.Cube(Vec3(0, 0.16f, 0), Vec3(0.11f, 0.11f, 0.11f), 0.6f, b.Col(c1), false, true, BOX_EMISSIVE, 220);
        b.Cube(Vec3(0, 0.16f, 0), Vec3(0.11f, 0.11f, 0.11f), 0.6f + kPi * 0.25f, b.Col(c2), false, true, BOX_EMISSIVE, 240);
        for (int k = 0; k < 4; ++k)
            b.Cube(Vec3(std::sin(static_cast<float>(k) * 1.57f) * 0.12f, 0.16f + 0.05f * static_cast<float>(k % 2), std::cos(static_cast<float>(k) * 1.57f) * 0.12f), Vec3(0.03f, 0.03f, 0.03f), 0.5f,
                   b.Col(c3), true, false, BOX_EMISSIVE, 255);
        break;
    }
}

// The artifact spot's static part: a patch of disturbed soil with a few pebbles.
void BuildArtifact(ModelBuilder& b)
{
    b.Cube(Vec3(0, 0.02f, 0), Vec3(0.62f, 0.04f, 0.56f), 0.2f, b.Col(kSoilDark, 0.9f, 0.06f), false, false, 0, 60);
    b.Cube(Vec3(0, 0.045f, 0), Vec3(0.44f, 0.03f, 0.4f), 0.7f, b.Col(kSoilDark, 1.05f, 0.08f), false, false, 0, 60);
    b.Cube(Vec3(0.02f, 0.065f, -0.01f), Vec3(0.26f, 0.025f, 0.24f), 1.1f, b.Col(kSoilDark, 0.8f, 0.08f), false, false, 0, 60);
    for (int k = 0; k < 4; ++k)
    {
        const float a = static_cast<float>(k) * 1.7f + 0.4f;
        b.Cube(Vec3(std::sin(a) * 0.27f, 0.05f, std::cos(a) * 0.25f), Vec3(0.07f, 0.05f, 0.06f), a, b.Col(0x8A8680, 1.0f, 0.1f), true);
    }
}
} // namespace

// ---------------------------------------------------------------------------------------------- helpers
uint64_t ForagingSystem::CellKey(Dimension d, int cx, int cy, int cz)
{
    return (static_cast<uint64_t>(d) << 56) | (static_cast<uint64_t>((cx + 0x80000) & 0xFFFFF) << 36) |
           (static_cast<uint64_t>((cy + 0x800) & 0xFFF) << 24) | (static_cast<uint64_t>((cz + 0x80000) & 0xFFFFF) << 4);
}

uint32_t ForagingSystem::Hash(uint32_t seed, int day, uint64_t key, uint32_t salt)
{
    uint32_t h = seed * 0x9E3779B1u ^ static_cast<uint32_t>(day) * 0x85EBCA6Bu ^ static_cast<uint32_t>(key) * 0xC2B2AE35u ^
                 static_cast<uint32_t>(key >> 32) * 0x27D4EB2Fu ^ salt * 0x165667B1u;
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    h *= 0x297A2D39u;
    h ^= h >> 15;
    return h;
}

float ForagingSystem::Rand01()
{
    m_rng ^= m_rng << 13;
    m_rng ^= m_rng >> 17;
    m_rng ^= m_rng << 5;
    return static_cast<float>(m_rng & 0xFFFFFF) / 16777216.0f;
}

const Farm::CropModel& ForagingSystem::ModelFor(int def)
{
    const size_t n = ForageDefs().size();
    if (m_models.size() != n + 1) m_models.assign(n + 1, CropModel());
    CropModel& m = m_models[def < 0 ? n : static_cast<size_t>(def)];
    if (m.boxes.empty())
    {
        ModelBuilder b(static_cast<uint32_t>(def + 101));
        if (def < 0) BuildArtifact(b);
        else BuildForage(b, ForageDefs()[static_cast<size_t>(def)]);
        b.Finish(m);
    }
    return m;
}

// ---------------------------------------------------------------------------------------------- lifecycle
void ForagingSystem::RegisterContent()
{
    RegisterForageContent();
    RegisterRelicContent();
}

void ForagingSystem::Init(GameContext& ctx)
{
    (void)ctx;
    for (int b = 1; b < static_cast<int>(BlockId::Count); ++b)
    {
        const BlockInfo& bi = GetBlockInfo(static_cast<BlockId>(b));
        std::string n;
        for (const char* p = bi.name; *p; ++p) n += static_cast<char>(*p >= 'A' && *p <= 'Z' ? *p - 'A' + 'a' : *p);
        auto has = [&](const char* s) { return n.find(s) != std::string::npos; };
        const bool bad = has("leaves") || has("leaf") || has("log") || has("wood") || has("plank") || has("brick") || has("cobble") ||
                         has("slab") || has("path") || has("glass") || has("wool") || has("farmland") || has("fence") || has("tile") ||
                         has("carpet") || has("concrete") || has("ice");
        m_ground[b] = bi.render == RenderType::Opaque && !bad;
        const bool grass = n.size() >= 5 && n.compare(n.size() - 5, 5, "grass") == 0;
        m_diggable[b] = bi.render == RenderType::Opaque && !bad &&
                        (n == "dirt" || grass || has("sand") || has("gravel") || has("snow") || has("mud") || has("podzol") || has("clay"));
    }
}

void ForagingSystem::OnNewGame(GameContext& ctx)
{
    (void)ctx;
    m_spots.clear();
    m_cells.clear();
    m_picked.clear();
    m_found.clear();
    m_day = -1;
}

void ForagingSystem::OnDimensionChanged(GameContext& ctx)
{
    (void)ctx;
    m_spots.erase(std::remove_if(m_spots.begin(), m_spots.end(), [](const Spot& s) { return !s.demo; }), m_spots.end());
    m_cells.clear();
    m_hasTarget = false;
    m_scanTimer = 0.0f;
    m_lastScan = Vec3(1e9f, 0, 0);
}

void ForagingSystem::OnEvent(GameContext& ctx, const GameEvent& e)
{
    (void)ctx, (void)e; // a new day is detected through the calendar in Update
}

// ---------------------------------------------------------------------------------------------- spot generation
int ForagingSystem::MakeSpot(GameContext& ctx, int cx, int cy, int cz, bool cave, uint64_t key)
{
    World& w = *ctx.world;
    if (m_picked.count(key)) return 0;
    const uint32_t h1 = Hash(ctx.seed, m_day, key, 2), h2 = Hash(ctx.seed, m_day, key, 3), h3 = Hash(ctx.seed, m_day, key, 4);
    const uint32_t h4 = Hash(ctx.seed, m_day, key, 5), h5 = Hash(ctx.seed, m_day, key, 6);
    const int x = cx * kCell + std::min(kCell - 1, static_cast<int>(H01(h1) * kCell));
    const int z = cz * kCell + std::min(kCell - 1, static_cast<int>(H01(h2) * kCell));
    if (!w.IsBlockLoaded(x, z)) return -1;
    int gy = -1;
    if (!cave)
    {
        const int sh = w.GetSurfaceHeight(x, z);
        if (sh < 1) return 0;
        for (int y = sh; y >= std::max(1, sh - 24); --y)
        {
            const BlockId b = w.GetBlock(x, y, z);
            const BlockInfo& bi = GetBlockInfo(b);
            if (bi.render == RenderType::Water) return 0;
            if (m_ground[static_cast<uint8_t>(b)])
            {
                gy = y;
                break;
            }
        }
        if (gy < 0) return 0;
        const BlockId a1 = w.GetBlock(x, gy + 1, z);
        if (a1 != BlockId::Air && !IsPlantBlock(a1)) return 0;
        if (GetBlockInfo(w.GetBlock(x, gy + 2, z)).solid) return 0;
    }
    else
    {
        const int start = static_cast<int>(H01(h3) * kCell);
        for (int i = 0; i < kCell && gy < 0; ++i)
        {
            const int y = cy * kCell + (start + i) % kCell;
            if (y < 1) continue;
            if (m_ground[static_cast<uint8_t>(w.GetBlock(x, y, z))] && w.GetBlock(x, y + 1, z) == BlockId::Air && w.GetBlock(x, y + 2, z) == BlockId::Air) gy = y;
        }
        if (gy < 0) return 0;
    }
    const Region region = w.GetRegion(x, gy, z);
    Spot s;
    s.key = key;
    s.pos = Vec3(static_cast<float>(x) + 0.5f + (H01(h5) - 0.5f) * 0.5f, static_cast<float>(gy) + 1.0f, static_cast<float>(z) + 0.5f + (H01(h5 >> 7 ^ h4) - 0.5f) * 0.5f);
    s.hash = static_cast<uint8_t>(h5 >> 20);
    s.born = ctx.time;
    s.region = region;
    if (!cave && H01(h4) < kArtifactChance / (kArtifactChance + kSpotChance))
    {
        if (!m_diggable[static_cast<uint8_t>(w.GetBlock(x, gy, z))]) return 0;
        s.def = -1;
    }
    else
    {
        const std::vector<ForageDef>& defs = ForageDefs();
        float total = 0.0f;
        for (const ForageDef& d : defs)
            if ((d.regions & RegionBit(region)) && (d.seasons == 0 || (d.seasons & m_seasonBit)) && d.underground == cave && d.item != ITEM_NONE) total += d.weight;
        if (total <= 0.0f) return 0;
        float r = H01(h3 >> 5 ^ h4 * 31u) * total;
        s.def = -2;
        for (size_t i = 0; i < defs.size(); ++i)
        {
            const ForageDef& d = defs[i];
            if (!((d.regions & RegionBit(region)) && (d.seasons == 0 || (d.seasons & m_seasonBit)) && d.underground == cave && d.item != ITEM_NONE)) continue;
            s.def = static_cast<int>(i);
            r -= d.weight;
            if (r <= 0.0f) break;
        }
        if (s.def < 0) return 0;
    }
    m_spots.push_back(s);
    return 1;
}

void ForagingSystem::Scan(GameContext& ctx)
{
    const Vec3 pp = ctx.player->Position();
    const bool cave = (ctx.dimension != Dimension::Surface && ctx.dimension != Dimension::Sky) || ctx.region == Region::Caves ||
                      ctx.region == Region::AncientCity;
    const float radius = cave ? kCaveRadius : kRadius;
    const int cr = static_cast<int>(radius / kCell) + 1;
    const int pcx = FloorToInt(pp.x / kCell), pcz = FloorToInt(pp.z / kCell);
    const int cyLo = cave ? FloorToInt((pp.y - 12.0f) / kCell) : 0, cyHi = cave ? FloorToInt((pp.y + 8.0f) / kCell) : 0;
    const float chance = cave ? kCaveChance : kSpotChance + kArtifactChance;
    int budget = 16;
    for (int cz = pcz - cr; cz <= pcz + cr; ++cz)
        for (int cx = pcx - cr; cx <= pcx + cr; ++cx)
        {
            const float dx = (static_cast<float>(cx) + 0.5f) * kCell - pp.x, dz = (static_cast<float>(cz) + 0.5f) * kCell - pp.z;
            if (dx * dx + dz * dz > radius * radius) continue;
            for (int cy = cyLo; cy <= cyHi; ++cy)
            {
                const uint64_t key = CellKey(ctx.dimension, cx, cy, cz);
                if (H01(Hash(ctx.seed, m_day, key, 1)) >= chance) continue;
                if (m_cells.count(key)) continue;
                if (m_spots.size() >= 80 || budget <= 0) return;
                const int r = MakeSpot(ctx, cx, cy, cz, cave, key);
                if (r < 0) continue;
                --budget;
                m_cells[key] = CellInfo{cx, cy, cz, r > 0};
            }
        }
}

void ForagingSystem::UpdateTarget(GameContext& ctx)
{
    m_hasTarget = false;
    if (m_spots.empty() || !ctx.game) return;
    const Vec3 eye = ctx.game->EyePosition();
    const Vec3 dir = ctx.player->LookDir();
    const float blockDist = ctx.player->HasTarget() ? ctx.player->TargetDistance() : 99.0f;
    float best = kReach;
    for (size_t i = 0; i < m_spots.size(); ++i)
    {
        const Spot& s = m_spots[i];
        if (std::fabs(s.pos.x - eye.x) > kReach + 1 || std::fabs(s.pos.z - eye.z) > kReach + 1 || std::fabs(s.pos.y - eye.y) > kReach + 2) continue;
        const bool art = s.def < 0;
        const float hx = art ? 0.42f : 0.28f, h = art ? 0.2f : (s.def >= 0 && ForageDefs()[static_cast<size_t>(s.def)].model == ForageModel::Orb ? 0.55f : 0.34f);
        const float lo[3] = {s.pos.x - hx, s.pos.y, s.pos.z - hx}, hi[3] = {s.pos.x + hx, s.pos.y + h, s.pos.z + hx};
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
        if (hit && t0 < best && t0 < blockDist + 0.35f)
        {
            best = t0;
            m_target = i;
            m_hasTarget = true;
        }
    }
}

void ForagingSystem::Update(GameContext& ctx, float dt)
{
    ++m_frame;
    if (ctx.calendar)
    {
        const int today = ctx.calendar->TotalDays();
        m_seasonBit = SeasonBit(ctx.calendar->season);
        if (today != m_day)
        {
            m_day = today;
            m_picked.clear();
            m_spots.erase(std::remove_if(m_spots.begin(), m_spots.end(), [](const Spot& s) { return !s.demo; }), m_spots.end());
            m_cells.clear();
            m_lastScan = Vec3(1e9f, 0, 0);
            m_hasTarget = false;
        }
    }
    m_hintCd = std::max(0.0f, m_hintCd - dt);
    RunDemo(ctx);

    const Vec3 pp = ctx.player->Position();
    m_scanTimer -= dt;
    const float mdx = pp.x - m_lastScan.x, mdy = pp.y - m_lastScan.y, mdz = pp.z - m_lastScan.z;
    if (m_scanTimer <= 0.0f || mdx * mdx + mdz * mdz > 36.0f || mdy * mdy > 36.0f)
    {
        m_scanTimer = 0.5f;
        m_lastScan = pp;
        Scan(ctx);
        // let go of spots / cells the player has left far behind
        const float keep = (kRadius + 16.0f) * (kRadius + 16.0f);
        for (size_t i = 0; i < m_spots.size();)
        {
            const Spot& s = m_spots[i];
            const float dx = s.pos.x - pp.x, dz = s.pos.z - pp.z, dy = s.pos.y - pp.y;
            if (!s.demo && (dx * dx + dz * dz > keep || dy * dy > 60.0f * 60.0f))
            {
                m_cells.erase(s.key);
                m_spots[i] = m_spots.back();
                m_spots.pop_back();
            }
            else
                ++i;
        }
        if (m_cells.size() > 300)
            for (auto it = m_cells.begin(); it != m_cells.end();)
            {
                const float dx = (static_cast<float>(it->second.cx) + 0.5f) * kCell - pp.x, dz = (static_cast<float>(it->second.cz) + 0.5f) * kCell - pp.z;
                if (!it->second.has && dx * dx + dz * dz > keep) it = m_cells.erase(it);
                else ++it;
            }
    }
    UpdateTarget(ctx);

    // a glint now and then on a nearby spot
    m_sparkleTimer -= dt;
    if (m_sparkleTimer <= 0.0f && !m_spots.empty())
    {
        m_sparkleTimer = 0.18f + Rand01() * 0.2f;
        const Spot& s = m_spots[static_cast<size_t>(Rand01() * static_cast<float>(m_spots.size())) % m_spots.size()];
        const float dx = s.pos.x - pp.x, dz = s.pos.z - pp.z;
        if (dx * dx + dz * dz < 24.0f * 24.0f)
        {
            Particle p;
            p.pos = s.pos + Vec3((Rand01() - 0.5f) * 0.3f, 0.1f + Rand01() * 0.3f, (Rand01() - 0.5f) * 0.3f);
            p.vel = Vec3(0, 0.12f + Rand01() * 0.1f, 0);
            if (s.def >= 0) Lin(ForageDefs()[static_cast<size_t>(s.def)].c2, p.color);
            else p.color[0] = 1.0f, p.color[1] = 0.85f, p.color[2] = 0.45f, p.color[3] = 1.0f;
            p.color[0] = std::min(1.0f, p.color[0] + 0.4f), p.color[1] = std::min(1.0f, p.color[1] + 0.4f), p.color[2] = std::min(1.0f, p.color[2] + 0.3f);
            p.size = s.def < 0 ? 0.17f : 0.11f;
            p.life = p.maxLife = 0.9f + Rand01() * 0.5f;
            p.type = ParticleType::Sparkle;
            ctx.particles->Spawn(p);
        }
    }
}

// ---------------------------------------------------------------------------------------------- use
bool ForagingSystem::OnUse(GameContext& ctx, UseAction& use)
{
    if (!m_hasTarget || use.entity || !use.pressed || m_target >= m_spots.size()) return false;
    const Spot& s = m_spots[m_target];
    if (s.def >= 0)
    {
        Pick(ctx, m_target);
        return true;
    }
    if (Items::Get(use.item).tool == ToolType::Shovel)
    {
        if (auto* tools = dynamic_cast<ToolsSystem*>(ctx.game->FindSystem("ToolsSystem")))
            tools->PlaySwing(Cozy::SwingKind::Hoe, 0.42f);
        Dig(ctx, m_target);
        return true;
    }
    if (use.button == 1 && m_hintCd <= 0.0f)
    {
        ctx.Toast("Something is wriggling in the dirt... dig it up with a shovel!", 0xFFFFE0A0u);
        m_hintCd = 2.5f;
        PostSound("npc.talk", s.pos, 0.3f, 1.6f);
    }
    return false;
}

void ForagingSystem::Pick(GameContext& ctx, size_t idx)
{
    const Spot s = m_spots[idx];
    const ForageDef& d = ForageDefs()[static_cast<size_t>(s.def)];
    Inventory& inv = *ctx.inventory;
    if (inv.RoomFor(d.item) <= 0)
    {
        ctx.Toast("Your bag is full!", 0xFF8080FFu);
        return;
    }
    int n = 1;
    if (Rand01() < 0.1f) ++n;
    n = std::min(n, inv.RoomFor(d.item));
    inv.Add(d.item, n);
    ctx.Post(GameEventType::ItemGained, Items::Get(d.item).key, 0, d.item, n);
    GameEvent e;
    e.type = GameEventType::ForageCollected;
    e.item = d.item;
    e.count = n;
    e.x = s.pos.x, e.y = s.pos.y, e.z = s.pos.z;
    e.tag = d.id;
    ctx.Post(e);
    char buf[128];
    std::snprintf(buf, sizeof(buf), n > 1 ? "+%d %s (lucky find!)" : "+%d %s", n, Items::Get(d.item).name.c_str());
    ctx.Toast(buf, RarityColor(d.rarity));
    PostSound("forage.pick", s.pos, 0.8f, 0.95f + Rand01() * 0.2f);
    PostUiSound("item.pickup", 0.5f);

    const Vec3 at = s.pos + Vec3(0, 0.18f, 0);
    float c1[4], c2[4];
    Lin(d.c1, c1);
    Lin(d.c2, c2);
    for (float& v : c2) v = std::min(1.0f, v + 0.3f);
    ctx.particles->SpawnBurst(ParticleType::Sparkle, at, d.rarity >= 2 ? 12 : 6, c2, 1.4f, 0.13f, 0.9f, 1.0f, 0.25f);
    const bool plant = d.model == ForageModel::Flower || d.model == ForageModel::Herb || d.model == ForageModel::Blossom || d.model == ForageModel::Leaf ||
                       d.model == ForageModel::Bush || d.model == ForageModel::Spikes;
    ctx.particles->SpawnBurst(plant ? ParticleType::Leaf : ParticleType::Debris, at, 5, c1, 1.6f, 0.09f, 0.9f, 1.4f, 0.25f);
    if (d.glow) ctx.particles->SpawnBurst(ParticleType::Glow, at, 4, c2, 0.8f, 0.2f, 1.0f, 0.8f, 0.2f);

    m_picked.insert(s.key);
    m_spots[idx] = m_spots.back();
    m_spots.pop_back();
    m_hasTarget = false;
}

void ForagingSystem::Dig(GameContext& ctx, size_t idx)
{
    const Spot s = m_spots[idx];
    Inventory& inv = *ctx.inventory;
    ItemId item = ITEM_NONE;
    int rarity = 0;
    bool relic = false;
    if (Rand01() < 0.7f)
    {
        const std::vector<RelicDef>& rel = Relics();
        float total = 0.0f;
        auto weight = [&](const RelicDef& r) {
            if (r.regions && !(r.regions & RegionBit(s.region))) return 0.0f;
            return r.weight * (m_found.count(r.item) ? 1.0f : 1.6f);
        };
        for (const RelicDef& r : rel) total += weight(r);
        if (total > 0.0f)
        {
            float roll = Rand01() * total;
            for (const RelicDef& r : rel)
            {
                const float wgt = weight(r);
                if (wgt <= 0.0f) continue;
                item = r.item;
                rarity = r.rarity;
                roll -= wgt;
                if (roll <= 0.0f) break;
            }
            relic = item != ITEM_NONE;
        }
    }
    if (!relic)
    {
        const char* mats[4] = {"material.clay", "material.stick", "material.stone", "material.fibre"};
        const float wts[4] = {0.35f, 0.3f, 0.15f, 0.2f};
        float roll = Rand01();
        int pick = 0;
        for (int i = 0; i < 4; ++i)
        {
            pick = i;
            roll -= wts[i];
            if (roll <= 0.0f) break;
        }
        item = Items::Find(mats[pick]);
        if (item == ITEM_NONE) item = Items::Find("material.stick");
        rarity = 0;
    }
    if (item == ITEM_NONE) return;
    if (inv.RoomFor(item) <= 0)
    {
        ctx.Toast("Your bag is full!", 0xFF8080FFu);
        return;
    }
    const int n = relic ? 1 : 1 + static_cast<int>(Rand01() * 2.0f);
    inv.Add(item, n);
    ctx.Post(GameEventType::ItemGained, Items::Get(item).key, 0, item, n);
    if (relic)
    {
        m_found.insert(item);
        GameEvent e;
        e.type = GameEventType::Custom;
        e.tag = "farming:relic_dug";
        e.item = item;
        e.x = s.pos.x, e.y = s.pos.y, e.z = s.pos.z;
        ctx.Post(e);
    }
    char buf[160];
    if (relic) std::snprintf(buf, sizeof(buf), "You dug up: %s!", Items::Get(item).name.c_str());
    else std::snprintf(buf, sizeof(buf), "+%d %s", n, Items::Get(item).name.c_str());
    ctx.Toast(buf, RarityColor(rarity));
    PostSound("tool.shovel", s.pos, 0.8f, 0.9f + Rand01() * 0.2f);
    PostUiSound(relic ? "ui.reward" : "item.pickup", 0.6f);

    const Vec3 at = s.pos + Vec3(0, 0.15f, 0);
    float soil[4], gold[4] = {1.0f, 0.82f, 0.35f, 1.0f};
    Lin(0x6A4A30, soil);
    ctx.particles->SpawnBurst(ParticleType::Debris, at, 14, soil, 2.2f, 0.08f, 0.7f, 2.0f, 0.25f);
    ctx.particles->SpawnBurst(ParticleType::Sparkle, at, relic ? 6 + 4 * rarity : 3, gold, 1.8f, 0.16f, 1.1f, 1.6f, 0.3f);
    if (relic && rarity >= 3) ctx.particles->SpawnBurst(ParticleType::Glow, at, 6, gold, 1.0f, 0.3f, 1.3f, 1.2f, 0.3f);

    m_picked.insert(s.key);
    m_spots[idx] = m_spots.back();
    m_spots.pop_back();
    m_hasTarget = false;
}

// ---------------------------------------------------------------------------------------------- rendering
void ForagingSystem::CollectRender(const GameContext& ctx, RenderList& out)
{
    if (m_spots.empty() || !ctx.game || !ctx.player) return;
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

    struct LightCand { float d; Vec3 p; uint32_t rgb; };
    LightCand lights[6];
    int nLights = 0;
    int drawn = 0;

    for (size_t si = 0; si < m_spots.size(); ++si)
    {
        const Spot& s = m_spots[si];
        const ForageDef* def = s.def >= 0 ? &ForageDefs()[static_cast<size_t>(s.def)] : nullptr;
        const float dx = s.pos.x - eye.x, dy = s.pos.y - eye.y, dz = s.pos.z - eye.z;
        const float d2 = dx * dx + dz * dz + dy * dy * 0.4f;
        if (d2 > kDrawDist * kDrawDist) continue;
        const float d = std::sqrt(d2) + 0.001f;
        if (d > 2.5f)
        {
            const float margin = 0.8f;
            const float inv = 1.0f / std::sqrt(d * d + margin * margin);
            const float cosLimit = cosHalf * d * inv - sinHalf * margin * inv;
            if ((dx * look.x + dy * look.y + dz * look.z) / d < cosLimit) continue;
        }
        if (drawn >= (s.demo ? 60 : 28)) break;
        ++drawn;
        const bool isTarget = m_hasTarget && m_target == si;
        const CropModel& m = ModelFor(s.def);
        const float hv = static_cast<float>(s.hash) * (1.0f / 255.0f);
        const float phase = s.pos.x * 0.6f + s.pos.z * 0.43f;
        const float grow = Saturate((t - s.born) / 0.7f);
        const float pop = 1.0f + 1.70158f * 2.0f * std::pow(grow - 1.0f, 3.0f) + 1.70158f * std::pow(grow - 1.0f, 2.0f) * 1.0f;
        const bool orb = def && def->model == ForageModel::Orb;
        float yaw = hv * 6.2831f + (orb ? t * 0.8f : 0.0f);
        const float scale = (1.35f + 0.25f * hv) * (0.4f + 0.6f * Saturate(pop));
        const float sy = scale;
        const float lift = orb ? 0.06f + 0.05f * std::sin(t * 2.0f + phase) : 0.0f;
        float sway = 0.0f;
        if (def)
            switch (def->model)
            {
            case ForageModel::Flower: case ForageModel::Herb: case ForageModel::Spikes: case ForageModel::Reed: case ForageModel::Blossom: sway = 0.7f; break;
            case ForageModel::Bush: case ForageModel::Shoot: sway = 0.3f; break;
            default: break;
            }
        const float h = std::max(m.height * sy, 0.1f), invH = 1.0f / h;
        const float osc = 0.5f * std::sin(t * (1.5f + wind) + phase) + 0.3f * std::sin(t * (2.8f + wind) + phase * 1.6f);
        const float K = sway * h * (0.03f + 0.12f * wind) * (osc + 0.3f + wind);
        const float cs = std::cos(yaw), sn = std::sin(yaw);
        const float pulse = 0.75f + 0.25f * std::sin(t * 2.2f + phase);

        for (const ModelBox& b : m.boxes)
        {
            RenderBox rb;
            const float lx = b.c[0] * scale, ly = b.c[1] * sy, lz = b.c[2] * scale;
            const float yn = ly * invH;
            const float off = K * yn * yn;
            rb.m[0][3] = s.pos.x + cs * lx + sn * lz + wd.x * off;
            rb.m[1][3] = s.pos.y + ly + lift;
            rb.m[2][3] = s.pos.z - sn * lx + cs * lz + wd.z * off;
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
            rb.emissive = b.emissive ? static_cast<uint8_t>(std::min(255.0f, static_cast<float>(b.emissive) * pulse)) : uint8_t(0);
            rb.pixelDensity = b.fine ? 0.0f : 12.0f;
            if (b.fine) rb.flags |= BOX_NO_SHADOW;
            if (isTarget) rb.flags |= BOX_OUTLINE;
            out.boxes.push_back(rb);
        }

        if (!def) // the wiggling worms and a stick poking out of the soil
        {
            for (int w = 0; w < 3; ++w)
            {
                const float a = static_cast<float>(w) * 2.1f + hv * 6.0f;
                const Vec3 base = s.pos + Vec3(std::sin(a) * 0.17f, 0.06f, std::cos(a) * 0.15f);
                const float up = 0.5f + 0.5f * std::sin(t * 1.7f + a * 3.0f);
                Vec3 prev = base;
                for (int k = 1; k <= 4; ++k)
                {
                    const float f = static_cast<float>(k) * 0.25f;
                    const float wob = std::sin(t * 4.0f + a * 5.0f + static_cast<float>(k) * 1.2f);
                    const Vec3 cur = base + Vec3(wob * 0.045f * f + std::sin(a) * 0.03f * f, (0.05f + 0.13f * up) * f * (1.0f + 0.4f * static_cast<float>(k) * 0.25f), std::cos(wob * 2.0f) * 0.02f * f);
                    const Vec3 dvec = cur - prev;
                    const float len = std::max(Length(dvec), 0.001f);
                    const Vec3 dir = dvec / len;
                    const Vec3 upv = std::fabs(dir.y) > 0.95f ? Vec3(1, 0, 0) : Vec3(0, 1, 0);
                    const Vec3 u = Normalize(Cross(dir, upv)), v = Cross(dir, u);
                    RenderBox rb;
                    const Vec3 c = (prev + cur) * 0.5f;
                    const float th = 0.034f - 0.004f * static_cast<float>(k);
                    const Vec3 ax[3] = {u * th, dvec * 1.25f, v * th};
                    for (int q = 0; q < 3; ++q) rb.m[0][q] = ax[q].x, rb.m[1][q] = ax[q].y, rb.m[2][q] = ax[q].z;
                    rb.m[0][3] = c.x, rb.m[1][3] = c.y, rb.m[2][3] = c.z;
                    rb.color = k == 1 ? RGBA8(210, 140, 130) : RGBA8(232, 170, 160);
                    rb.flags = BOX_NO_SHADOW | (isTarget ? static_cast<uint8_t>(BOX_OUTLINE) : uint8_t(0));
                    rb.pixelDensity = 0.0f;
                    out.boxes.push_back(rb);
                    prev = cur;
                }
            }
            // stick
            const Vec3 a0 = s.pos + Vec3(0.12f, 0.04f, -0.1f);
            const Vec3 a1 = a0 + Vec3(0.1f + 0.01f * std::sin(t * 2.0f), 0.2f, 0.06f);
            const Vec3 dv = a1 - a0;
            const Vec3 dir = Normalize(dv);
            const Vec3 u = Normalize(Cross(dir, Vec3(0, 0, 1))), v = Cross(dir, u);
            RenderBox rb;
            const Vec3 c = (a0 + a1) * 0.5f;
            const Vec3 ax[3] = {u * 0.035f, dv, v * 0.035f};
            for (int q = 0; q < 3; ++q) rb.m[0][q] = ax[q].x, rb.m[1][q] = ax[q].y, rb.m[2][q] = ax[q].z;
            rb.m[0][3] = c.x, rb.m[1][3] = c.y, rb.m[2][3] = c.z;
            rb.color = RGBA8(138, 106, 64);
            rb.flags = BOX_NO_SHADOW | (isTarget ? static_cast<uint8_t>(BOX_OUTLINE) : uint8_t(0));
            rb.pixelDensity = 0.0f;
            out.boxes.push_back(rb);
        }
        else if (def->glow && def->underground && nLights < 6)
            lights[nLights++] = {d, s.pos + Vec3(0, 0.3f, 0), def->c1};
    }
    for (int i = 0; i < nLights; ++i)
    {
        PointLight pl;
        pl.pos[0] = lights[i].p.x, pl.pos[1] = lights[i].p.y, pl.pos[2] = lights[i].p.z;
        pl.radius = 4.0f;
        float c[4];
        Lin(lights[i].rgb, c);
        pl.color[0] = c[0] * 1.2f, pl.color[1] = c[1] * 1.2f, pl.color[2] = c[2] * 1.2f;
        pl.flicker = 0.04f;
        out.lights.push_back(pl);
    }
}

// ---------------------------------------------------------------------------------------------- saving
void ForagingSystem::Save(SaveWriter& w) const
{
    w.U32(1);
    w.I32(m_day);
    w.I32(static_cast<int32_t>(m_picked.size()));
    for (uint64_t k : m_picked) w.I64(static_cast<int64_t>(k));
    std::vector<std::string> keys;
    for (int id : m_found) keys.push_back(Items::Get(static_cast<ItemId>(id)).key);
    w.I32(static_cast<int32_t>(keys.size()));
    for (const std::string& k : keys) w.Str(k);
}

void ForagingSystem::Load(SaveReader& r, GameContext& ctx)
{
    (void)ctx;
    m_picked.clear();
    m_found.clear();
    m_spots.clear();
    m_cells.clear();
    if (r.U32() != 1) return;
    m_day = r.I32();
    const int n = r.I32();
    for (int i = 0; i < n && r.Ok(); ++i) m_picked.insert(static_cast<uint64_t>(r.I64()));
    const int f = r.I32();
    for (int i = 0; i < f && r.Ok(); ++i)
    {
        const ItemId id = Items::Find(r.Str());
        if (id != ITEM_NONE) m_found.insert(id);
    }
}

// ---------------------------------------------------------------------------------------------- debug demo
void ForagingSystem::RunDemo(GameContext& ctx)
{
    static const char* env = std::getenv("VOXEL_FARM_DEMO");
    if (!env || !*env || m_demoStage != 0 || m_frame < 44) return;
    const std::string mode = env;
    if (mode == "home") return;
    m_demoStage = 1;
    World& w = *ctx.world;
    const Vec3 feet = ctx.player->Position();
    const Vec3 look = ctx.player->LookDir();
    int fx = 0, fz = 0;
    if (std::fabs(look.x) > std::fabs(look.z)) fx = look.x > 0 ? 1 : -1;
    else fz = look.z > 0 ? 1 : -1;
    const int rx = -fz, rz = fx;
    const float colOff = mode == "forage" ? -5.0f : 17.0f;
    const float rowOff = mode == "forage" ? 3.0f : 3.0f;
    const int bx = FloorToInt(feet.x), bz = FloorToInt(feet.z);
    const std::vector<ForageDef>& defs = ForageDefs();
    const int total = static_cast<int>(defs.size()) + 3;
    for (int i = 0; i < total; ++i)
    {
        const int col = i % 8, row = i / 8;
        const float fcol = colOff + static_cast<float>(col) * 1.6f, frow = rowOff + static_cast<float>(row) * 1.7f;
        const float px = static_cast<float>(bx) + 0.5f + static_cast<float>(fx) * frow + static_cast<float>(rx) * fcol;
        const float pz = static_cast<float>(bz) + 0.5f + static_cast<float>(fz) * frow + static_cast<float>(rz) * fcol;
        const int x = FloorToInt(px), z = FloorToInt(pz);
        if (!w.IsBlockLoaded(x, z)) continue;
        const int sh = w.GetSurfaceHeight(x, z);
        int gy = -1;
        for (int y = sh; y > sh - 20 && y > 0; --y)
            if (m_ground[static_cast<uint8_t>(w.GetBlock(x, y, z))])
            {
                gy = y;
                break;
            }
        if (gy < 0) continue;
        Spot s;
        s.key = 0xDEADBEEF00ull + static_cast<uint64_t>(i);
        s.pos = Vec3(px, static_cast<float>(gy) + 1.0f, pz);
        s.def = i < 3 ? -1 : i - 3; // the three artifact spots come first (nearest the camera)
        s.hash = static_cast<uint8_t>(i * 37);
        s.born = ctx.time;
        s.demo = true;
        s.region = w.GetRegion(x, gy, z);
        m_spots.push_back(s);
    }
}
