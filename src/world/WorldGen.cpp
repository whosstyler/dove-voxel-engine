#include "world/WorldGen.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <mutex>
#include <unordered_map>
#include <vector>

#include "world/Noise.h"
#include "world/WaterSim.h"
#include "world/gen/surface/SurfaceStructures.h"

namespace
{
constexpr int PAD = 7;                       // border of the per-chunk column grid (features reaching in)
constexpr int GRID = CHUNK_SIZE_X + 2 * PAD; // padded column grid width
constexpr int TREE_REACH = 5;                // max horizontal extent of a tree from its trunk
constexpr int TREE_CELL = 4;                 // one tree candidate per TREE_CELL^2 columns (jittered grid)
constexpr int BOULDER_CELL = 20;
constexpr int BOULDER_REACH = 3;
constexpr int FCELL_CHUNKS = 8;              // water features are simulated per cell of FCELL_CHUNKS^2 chunks
constexpr int FCELL = FCELL_CHUNKS * CHUNK_SIZE_X;
constexpr int FEATURE_MARGIN = 3;            // feature water/mods keep this distance from the cell border
constexpr int SIM_BORDER = 6;                // natural terrain simulated around a cell (rules read 5 columns out)
constexpr int SIM_W = FCELL + 2 * SIM_BORDER;
constexpr int FEATURE_MAX_STEPS = 300000;    // per trial
constexpr int FEATURE_MAX_CELLS = 6000;      // new water cells per trial
constexpr size_t FEATURE_CACHE_GENERATION = 96;
constexpr int LAKE_CELL = 160; // at most one lake per LAKE_CELL^2 cell, fully inside it
constexpr int LAKE_MARGIN = 45;
constexpr int SNOW_LINE = 152;
constexpr int GIANT_CELL = 24;  // giant forest / jungle trees: at most one per GIANT_CELL^2 columns
constexpr int GIANT_REACH = 6;  // max horizontal extent from the trunk's (x, z) corner
constexpr int SPIKE_CELL = 26;  // ice spikes on snowy plains
constexpr int SPIKE_REACH = 2;
constexpr int STACK_CELL = 48;  // sea stacks off the coasts

static_assert(TREE_REACH + 2 <= PAD, "tree validity checks need padded neighbours");
static_assert(GIANT_REACH + 1 <= PAD, "giant tree trunks (2x2) must lie inside the padded grid");
static_assert(PAD <= CHUNK_SIZE_X, "feature buckets of the 3x3 neighbouring chunks must cover the padded grid");
static_assert(2 * FEATURE_MARGIN > WaterRules::MAX_SLOPE_DISTANCE + 1 && SIM_BORDER > WaterRules::MAX_SLOPE_DISTANCE,
              "features of neighbouring cells must not see each other");

constexpr int DX4[4] = {1, -1, 0, 0};
constexpr int DZ4[4] = {0, 0, 1, -1};

uint32_t SubSeed(uint32_t seed, uint32_t k) { return Hash32(seed ^ Hash32(k * 0x9E3779B9U + 0x7F4A7C15U)); }

float PiecewiseLinear(float x, const float* xs, const float* ys, int n)
{
    if (x <= xs[0]) return ys[0];
    for (int i = 1; i < n; ++i)
        if (x <= xs[i]) return Lerp(ys[i - 1], ys[i], (x - xs[i - 1]) / (xs[i] - xs[i - 1]));
    return ys[n - 1];
}

// Large-scale fields of one column, shared by the height function and biome selection.
struct Climate
{
    float cont = 0.0f;    // continentalness: <0 ocean, >0 inland
    float ero = 0.0f;     // erosion: low = mountainous
    float pv = 0.0f;      // peaks & valleys (ridged), 0..1
    float temp = 0.0f;
    float humid = 0.0f;
    float inland = 0.0f;  // 0..1
    float mnt = 0.0f;     // mountain influence 0..1
    float riverN = 1.0f;  // |river noise|, ~0 at a river's centre line
    float channel = 0.0f; // > 0 inside a river channel
    float swamp = 0.0f;   // 0..1 swamp weight (low flat ground at sea level)
};

struct LakeInfo
{
    bool valid = false;
    float cx = 0.0f, cz = 0.0f, radius = 0.0f, depth = 0.0f;
    int level = 0;      // water surface y
    bool spill = false; // overflows through a notch at its lowest rim point (tarns -> waterfalls)
    float spillX = 0.0f, spillZ = 0.0f;
};

struct LakeCache
{
    struct Entry
    {
        int gx, gz;
        LakeInfo info;
    };
    std::vector<Entry> entries;
    // Structure plans of the index cells seen so far (terraforming is applied while sampling).
    struct Structs
    {
        int cx, cz;
        std::shared_ptr<const surface::PlanList> plans;
    };
    std::vector<Structs> structs;
};

struct Surface
{
    BlockId top = BlockId::Grass;
    BlockId filler = BlockId::Dirt;
    BlockId under = BlockId::Stone;
    int fillerDepth = 3;
    int underDepth = 0;
};

// ---- Pre-simulated water features (waterfalls, spillways, plunge pools) ----
struct ColumnMod
{
    int x, z, newH; // the column's terrain top is lowered to newH
    BlockId top;
};
struct WaterCell
{
    int x, z;
    int16_t y;
    uint8_t meta;
};
struct WaterFeature // the feature mods/water of one chunk
{
    std::vector<ColumnMod> mods;
    std::vector<WaterCell> water;
};
struct CellFeatures
{
    std::array<WaterFeature, FCELL_CHUNKS * FCELL_CHUNKS> chunks; // bucket = chunk within the cell
};
struct FeatureEntry
{
    std::once_flag once;
    CellFeatures data;
};

// Cross plants and flat ground cover (petals, lily pads): trees and boulders may overwrite them.
bool IsPlant(BlockId b)
{
    RenderType r = GetBlockInfo(b).render;
    return r == RenderType::Cross || r == RenderType::Flat;
}
bool IsLeaves(BlockId b)
{
    const BlockInfo& i = GetBlockInfo(b);
    return i.render == RenderType::Cutout && i.waving;
}
bool IsLog(BlockId b)
{
    switch (b)
    {
    case BlockId::OakLog:
    case BlockId::BirchLog:
    case BlockId::SpruceLog:
    case BlockId::CherryLog:
    case BlockId::AcaciaLog:
    case BlockId::JungleLog:
    case BlockId::PalmLog:
    case BlockId::MangroveRoots:
    case BlockId::FallenLogX:
    case BlockId::FallenLogZ: return true;
    default: return false;
    }
}
bool IsGrassy(BlockId b)
{
    return b == BlockId::Grass || b == BlockId::AutumnGrass || b == BlockId::DryGrass || b == BlockId::SwampGrass ||
           b == BlockId::JungleGrass;
}

// Writes feature blocks clipped to one chunk (features are evaluated for every chunk they reach).
struct Writer
{
    Chunk& c;
    int x0, z0;

    bool In(int x, int y, int z) const
    {
        return x >= x0 && x < x0 + CHUNK_SIZE_X && z >= z0 && z < z0 + CHUNK_SIZE_Z && y >= 0 && y < CHUNK_HEIGHT;
    }
    BlockId Get(int x, int y, int z) const { return c.Get(x - x0, y, z - z0); }
    void Log(int x, int y, int z, BlockId id)
    {
        if (!In(x, y, z)) return;
        BlockId b = Get(x, y, z);
        if (b == BlockId::Air || IsPlant(b) || IsLeaves(b)) c.Set(x - x0, y, z - z0, id);
    }
    void Leaf(int x, int y, int z, BlockId id)
    {
        if (!In(x, y, z)) return;
        BlockId b = Get(x, y, z);
        if (b == BlockId::Air || IsPlant(b)) c.Set(x - x0, y, z - z0, id);
    }
    void Rock(int x, int y, int z, BlockId id)
    {
        if (!In(x, y, z)) return;
        BlockId b = Get(x, y, z);
        if (b != BlockId::Water && b != BlockId::Bedrock && !IsLog(b)) c.Set(x - x0, y, z - z0, id);
    }
    void Ground(int x, int y, int z)
    {
        if (!In(x, y, z)) return;
        BlockId b = Get(x, y, z);
        if (IsGrassy(b) || b == BlockId::SnowyGrass) c.Set(x - x0, y, z - z0, BlockId::Dirt);
    }
    // Plant (vines, mushrooms...) only into empty air.
    void Plant(int x, int y, int z, BlockId id)
    {
        if (In(x, y, z) && Get(x, y, z) == BlockId::Air) c.Set(x - x0, y, z - z0, id);
    }
};
} // namespace

const char* BiomeName(Biome b)
{
    switch (b)
    {
    case Biome::Ocean: return "Ocean";
    case Biome::Beach: return "Beach";
    case Biome::Plains: return "Plains";
    case Biome::Forest: return "Forest";
    case Biome::BirchForest: return "Birch Forest";
    case Biome::Desert: return "Desert";
    case Biome::Taiga: return "Taiga";
    case Biome::SnowyTaiga: return "Snowy Taiga";
    case Biome::Mountains: return "Mountains";
    case Biome::SnowyPeaks: return "Snowy Peaks";
    case Biome::River: return "River";
    case Biome::Lake: return "Lake";
    case Biome::CherryGrove: return "Cherry Grove";
    case Biome::AutumnForest: return "Autumn Forest";
    case Biome::FlowerMeadow: return "Flower Meadow";
    case Biome::Swamp: return "Swamp";
    case Biome::Savanna: return "Savanna";
    case Biome::Jungle: return "Jungle";
    case Biome::BambooJungle: return "Bamboo Jungle";
    case Biome::SnowyPlains: return "Snowy Plains";
    default: return "?";
    }
}

// =============================================================================================
// Impl: noise fields, height function, lakes, column sampling, surface rules
// =============================================================================================
struct WorldGen::Impl final : surface::TerrainSource
{
    explicit Impl(uint32_t s)
        : seed(s), nWarp(SubSeed(s, 1)), nCont(SubSeed(s, 2)), nEro(SubSeed(s, 3)), nPV(SubSeed(s, 4)),
          nJag(SubSeed(s, 5)), nHills(SubSeed(s, 6)), nDetail(SubSeed(s, 7)), nTemp(SubSeed(s, 8)),
          nHumid(SubSeed(s, 9)), nTerrace(SubSeed(s, 10)), nRiver(SubSeed(s, 11)), nRiverWarp(SubSeed(s, 12)),
          nLakeShore(SubSeed(s, 13)), nPatch(SubSeed(s, 14)), nForest(SubSeed(s, 15)), nCaveA(SubSeed(s, 16)),
          nCaveB(SubSeed(s, 17)), nCheese(SubSeed(s, 18)), nOver(SubSeed(s, 19)), nVar(SubSeed(s, 20)), nSwamp(SubSeed(s, 21))
    {
        layout = std::make_unique<surface::StructureLayout>(s, *this);
    }

    uint32_t seed;
    Noise nWarp, nCont, nEro, nPV, nJag, nHills, nDetail, nTemp, nHumid, nTerrace, nRiver, nRiverWarp, nLakeShore,
        nPatch, nForest, nCaveA, nCaveB, nCheese, nOver, nVar, nSwamp;

    // Water features per feature cell (pure function of the seed; cached because all 64 chunks of a cell
    // and their neighbours need them). Two generations: lookups promote, the old one is dropped wholesale.
    mutable std::mutex cacheMutex;
    mutable std::unordered_map<ChunkCoord, std::shared_ptr<FeatureEntry>, ChunkCoordHash> cacheCur, cachePrev;
    // Lakes are expensive to evaluate (~25 height samples) and every column needs its cell's lake: shared by all threads.
    mutable std::mutex lakeMutex;
    mutable std::unordered_map<uint64_t, LakeInfo> lakeCache;
    // Villages, the player's home, monuments and rifts (planned lazily from the natural terrain).
    std::unique_ptr<surface::StructureLayout> layout;

    float TerrainHeight(float x, float z, Climate& c) const;
    // Continentalness at (x, z) given its domain-warped position (wx, wz); ContinentAt warps it itself.
    float Continent(float x, float z, float wx, float wz) const;
    float ContinentAt(float x, float z) const;
    LakeInfo ComputeLake(int gx, int gz) const;
    LakeInfo Lake(LakeCache& cache, int gx, int gz) const;
    float LakeDn(const LakeInfo& lake, float x, float z) const;
    // Natural column (no structures).
    ColumnSample SampleRaw(int x, int z, LakeCache& cache) const;
    // Natural column reshaped by the structures around it: what chunks are built from.
    ColumnSample Sample(int x, int z, LakeCache& cache) const;
    // Height bump of a sea stack at (x, z), 0 if none.
    float SeaStack(float x, float z) const;

    // surface::TerrainSource
    ColumnSample RawColumn(int x, int z) const override;
    bool LakeNear(int minX, int minZ, int maxX, int maxZ) const override;
    void PlaceTree(Chunk& chunk, int x, int y, int z, Biome biome, uint32_t hash) const override;
    Surface ChooseSurface(const ColumnSample& s, int x, int z, int slope) const;
    float TreeDensity(const ColumnSample& s, int x, int z) const;
    // Biome variant fields (~[-1, 1], ragged edges): v1 picks cherry (< 0) / autumn (> 0) forests, v2 flower meadows.
    void Variants(float x, float z, float& v1, float& v2) const;

    std::shared_ptr<FeatureEntry> Features(const ChunkCoord& cell) const;
    void ComputeCellFeatures(const ChunkCoord& cell, CellFeatures& out) const;

    void Generate(Chunk& chunk) const;
};

float WorldGen::Impl::Continent(float x, float z, float wx, float wz) const
{
    // Gentle bias toward land around the origin so the default spawn is not in an ocean.
    float spawnBias = 0.35f * std::exp(-(x * x + z * z) * (1.0f / (1000.0f * 1000.0f)));
    return Clamp(nCont.Fbm2(wx / 1600.0f, wz / 1600.0f, 5) * 1.8f + 0.08f + spawnBias, -1.0f, 1.0f);
}

float WorldGen::Impl::ContinentAt(float x, float z) const
{
    float wx = x, wz = z;
    nWarp.Warp2(wx, wz, 70.0f, 1.0f / 450.0f, 3);
    return Continent(x, z, wx, wz);
}

float WorldGen::Impl::TerrainHeight(float x, float z, Climate& c) const
{
    // Shared domain warp so coastlines and mountain ranges meander instead of following noise blobs.
    float wx = x, wz = z;
    nWarp.Warp2(wx, wz, 70.0f, 1.0f / 450.0f, 3);

    c.cont = Continent(x, z, wx, wz);
    c.ero = Clamp(nEro.Fbm2(wx / 1000.0f, wz / 1000.0f, 4) * 1.8f, -1.0f, 1.0f);
    c.pv = nPV.Ridged2(wx / 460.0f, wz / 460.0f, 5);
    c.temp = nTemp.Fbm2(x / 1400.0f, z / 1400.0f, 3) * 1.8f + 0.05f * nDetail.Simplex2(x / 37.0f, z / 37.0f);
    c.humid =
        nHumid.Fbm2(x / 1100.0f, z / 1100.0f, 3) * 1.8f + 0.05f * nDetail.Simplex2(x / 37.0f + 61.0f, z / 37.0f);

    // Continentalness -> base elevation: deep ocean, shelf, coast, lowlands, inland uplands.
    static const float CX[] = {-1.0f, -0.45f, -0.22f, -0.12f, -0.05f, 0.05f, 0.35f, 1.0f};
    static const float CY[] = {24.0f, 36.0f, 50.0f, 58.0f, 63.0f, 66.0f, 74.0f, 90.0f};
    float h = PiecewiseLinear(c.cont, CX, CY, 8);

    c.inland = SmoothStep(-0.06f, 0.18f, c.cont);
    c.mnt = c.inland * SmoothStep(0.12f, -0.38f, c.ero);

    // Biome-dependent hill amplitude, blended continuously (no seams between biomes).
    float wDesert = SmoothStep(0.18f, 0.38f, c.temp) * SmoothStep(0.02f, -0.18f, c.humid);
    float wCold = SmoothStep(-0.18f, -0.4f, c.temp);
    float wForest = SmoothStep(-0.05f, 0.2f, c.humid) * (1.0f - wDesert);
    float hillAmp = 7.0f + 9.0f * wForest + 10.0f * wCold - 3.0f * wDesert;
    h += nHills.Fbm2(x / 170.0f, z / 170.0f, 4) * 1.7f * hillAmp * c.inland * (1.0f - 0.6f * c.mnt);
    h += 1.5f * nDetail.Simplex2(x / 23.0f, z / 23.0f);
    if (wDesert > 0.01f) h += wDesert * c.inland * 6.0f * (nDetail.Ridged2(x / 40.0f, z / 64.0f, 2) - 0.35f);

    // Plateaus: broad uplands far inland where erosion is moderate.
    float plateau = c.inland * SmoothStep(0.2f, 0.6f, c.cont) * SmoothStep(-0.25f, 0.0f, c.ero) *
                    SmoothStep(0.55f, 0.3f, c.ero);
    h += plateau * 28.0f;

    // Mountains: ridged peaks scaled by the mountain factor, plus jagged detail.
    if (c.mnt > 0.001f)
    {
        float peaks = std::pow(c.pv, 1.6f);
        h += c.mnt * (10.0f + 150.0f * peaks);
        h += c.mnt * 16.0f * nJag.Ridged2(x / 60.0f, z / 60.0f, 3);
    }

    // Terraces: stepped slopes with sheer cliff bands between flat shelves (home of most waterfalls).
    float tmask = SmoothStep(0.0f, 0.25f, nTerrace.Fbm2(x / 520.0f, z / 520.0f, 2) + 0.3f * c.mnt + 0.2f * plateau) *
                  SmoothStep(70.0f, 84.0f, h);
    if (tmask > 0.001f)
    {
        float step = 9.0f + 7.0f * (0.5f + 0.5f * nTerrace.Simplex2(x / 310.0f + 71.0f, z / 310.0f - 13.0f));
        float f = (h - 60.0f) / step;
        float fi = std::floor(f);
        float t = f - fi;
        float tt = 0.12f * t + 0.88f * SmoothStep(0.62f, 0.9f, t);
        h = Lerp(h, 60.0f + (fi + tt) * step, tmask);
    }

    // Swamps: coastal lowlands (hot-ish, humid) are flattened to just around sea level, so shallow pools fill the
    // dips and the rest is mud flats a block or two above the water. Static water only (sea-level sources).
    {
        float swampN = nSwamp.Fbm2(x / 380.0f, z / 380.0f, 2) * 1.8f;
        c.swamp = SmoothStep(0.0f, 0.18f, swampN) * SmoothStep(-0.01f, 0.08f, c.cont) * SmoothStep(0.45f, 0.28f, c.cont) *
                  SmoothStep(-0.16f, 0.0f, c.temp) * SmoothStep(0.6f, 0.4f, c.temp) *
                  SmoothStep(-0.3f, -0.05f, c.humid) * (1.0f - c.mnt);
        if (c.swamp > 0.001f)
        {
            float target = static_cast<float>(SEA_LEVEL) + 3.4f * nDetail.Fbm2(x / 24.0f + 17.0f, z / 24.0f - 9.0f, 2) + 0.2f;
            h = Lerp(h, target, c.swamp);
        }
    }

    // Rivers: where |noise| ~ 0. A channel below sea level (so it fills with sea-level water and joins
    // the ocean), inside a valley that is wide and gentle in lowlands and a steep canyon in mountains.
    float rx = x + 40.0f * nRiverWarp.Fbm2(x / 240.0f, z / 240.0f, 2);
    float rz = z + 40.0f * nRiverWarp.Fbm2(x / 240.0f + 91.3f, z / 240.0f - 33.1f, 2);
    c.riverN = std::fabs(nRiver.Fbm2(rx / 1200.0f, rz / 1200.0f, 4));
    float rs = SmoothStep(-0.14f, -0.03f, c.cont);
    float channelW = 0.010f + 0.006f * (1.0f - c.mnt);
    float valleyW = channelW + 0.03f + 0.045f * (1.0f - c.mnt);
    if (rs > 0.0f && c.riverN < valleyW)
    {
        float target;
        if (c.riverN < channelW)
        {
            float k = 1.0f - c.riverN / channelW;
            target = static_cast<float>(SEA_LEVEL) - 1.0f - 4.5f * std::sqrt(k);
            c.channel = rs;
        }
        else
        {
            float t = (c.riverN - channelW) / (valleyW - channelW);
            float p = Lerp(1.7f, 0.4f, c.mnt);
            target = SEA_LEVEL + 1.0f + std::max(0.0f, h - SEA_LEVEL - 1.0f) * std::pow(t, p);
        }
        if (target < h) h = Lerp(h, target, rs);
    }

    // Ocean shelf: continentalness changes so slowly that the curve alone leaves the sea a few blocks deep for
    // hundreds of blocks. Estimate the distance to the coast contour (cont ~ COAST, h ~ SEA_LEVEL) from the local
    // gradient and let the sea floor ease down to ~25 blocks deep over the first ~60 blocks: a gentle beach
    // slope, then a real shelf. Seamless: at cont = COAST the shelf is at sea level, and from cont = -0.44 on the
    // curve itself is deeper than the shelf can get. The gradient is a wide central difference: the finest noise
    // octave (~100 blocks) barely moves cont but would dominate a local slope and make shoals mid-sea.
    constexpr float COAST = -0.064f;
    if (c.cont < COAST && c.cont > -0.44f)
    {
        constexpr float STEP = 40.0f;
        const float gx = (ContinentAt(x + STEP, z) - ContinentAt(x - STEP, z)) / (2.0f * STEP);
        const float gz = (ContinentAt(x, z + STEP) - ContinentAt(x, z - STEP)) / (2.0f * STEP);
        const float grad = std::max(std::sqrt(gx * gx + gz * gz), 3e-4f); // flat saddles: assume a gentle slope
        const float dist = (COAST - c.cont) / grad;
        const float s = Clamp((dist - 3.0f) / 58.0f, 0.0f, 1.0f);
        const float shelf = static_cast<float>(SEA_LEVEL) - 25.0f * s * s * (3.0f - 2.0f * s);
        h = std::min(h, shelf);
    }
    return h;
}

LakeInfo WorldGen::Impl::ComputeLake(int gx, int gz) const
{
    LakeInfo L;
    uint32_t h = HashInts(seed, gx, gz, 0x1A4E5);
    if (Hash01(h) > 0.55f) return L;
    Rng rng(h);
    float span = static_cast<float>(LAKE_CELL - 2 * LAKE_MARGIN);
    L.cx = static_cast<float>(gx * LAKE_CELL + LAKE_MARGIN) + rng.Float() * span;
    L.cz = static_cast<float>(gz * LAKE_CELL + LAKE_MARGIN) + rng.Float() * span;
    L.radius = 9.0f + rng.Float() * 14.0f;
    L.depth = 3.0f + rng.Float() * 5.0f;

    Climate c;
    float hc = TerrainHeight(L.cx, L.cz, c);
    if (c.cont < 0.0f || hc < SEA_LEVEL + 4.0f || c.riverN < 0.1f) return L;

    // The water level is set by the lowest point of the surrounding rim: a natural basin.
    float rimMin = 1e9f, rimMax = -1e9f, spillAngle = 0.0f;
    for (int i = 0; i < 16; ++i)
    {
        float a = static_cast<float>(i) * (2.0f * PI / 16.0f);
        Climate cc;
        float hh = TerrainHeight(L.cx + std::cos(a) * L.radius * 1.2f, L.cz + std::sin(a) * L.radius * 1.2f, cc);
        if (cc.riverN < 0.09f) return L; // keep lakes away from rivers
        if (hh < rimMin)
        {
            rimMin = hh;
            spillAngle = a;
        }
        rimMax = std::max(rimMax, hh);
    }
    float innerMax = hc;
    for (int i = 0; i < 6; ++i)
    {
        float a = static_cast<float>(i) * (2.0f * PI / 6.0f) + 0.5f;
        Climate cc;
        innerMax =
            std::max(innerMax, TerrainHeight(L.cx + std::cos(a) * L.radius * 0.55f, L.cz + std::sin(a) * L.radius * 0.55f, cc));
    }
    L.level = static_cast<int>(std::floor(rimMin)) - 1;
    if (L.level < SEA_LEVEL + 3) return L;
    if (innerMax > L.level + 8.0f || rimMax - rimMin > 30.0f) return L; // would be a crater / a dam on a slope
    L.spill = L.level >= SEA_LEVEL + 12 && rng.Chance(0.8f);
    L.spillX = std::cos(spillAngle);
    L.spillZ = std::sin(spillAngle);
    L.valid = true;
    return L;
}

LakeInfo WorldGen::Impl::Lake(LakeCache& cache, int gx, int gz) const
{
    for (const auto& e : cache.entries)
        if (e.gx == gx && e.gz == gz) return e.info;
    const uint64_t key = (static_cast<uint64_t>(static_cast<uint32_t>(gx)) << 32) | static_cast<uint32_t>(gz);
    {
        std::lock_guard<std::mutex> lock(lakeMutex);
        auto it = lakeCache.find(key);
        if (it != lakeCache.end())
        {
            cache.entries.push_back({gx, gz, it->second});
            return it->second;
        }
    }
    LakeInfo info = ComputeLake(gx, gz); // pure: a duplicate computation on another thread gives the same result
    {
        std::lock_guard<std::mutex> lock(lakeMutex);
        if (lakeCache.size() > 65536) lakeCache.clear();
        lakeCache.emplace(key, info);
    }
    cache.entries.push_back({gx, gz, info});
    return info;
}

float WorldGen::Impl::SeaStack(float x, float z) const
{
    // One candidate per STACK_CELL square, kept 8 columns inside it, so only the column's own cell matters.
    const int gx = FloorDiv(static_cast<int>(std::floor(x)), STACK_CELL), gz = FloorDiv(static_cast<int>(std::floor(z)), STACK_CELL);
    const uint32_t h = HashInts(seed, gx, gz, 0x57AC);
    if (Hash01(h) > 0.5f) return 0.0f;
    const float cx = static_cast<float>(gx * STACK_CELL + 8 + static_cast<int>((h >> 8) % (STACK_CELL - 16))) + 0.5f;
    const float cz = static_cast<float>(gz * STACK_CELL + 8 + static_cast<int>((h >> 16) % (STACK_CELL - 16))) + 0.5f;
    const float r = 2.0f + 2.6f * Hash01(Hash32(h ^ 0x51));
    const float top = static_cast<float>(SEA_LEVEL) + 4.0f + 11.0f * Hash01(Hash32(h ^ 0x52));
    const float dx = x + 0.5f - cx, dz = z + 0.5f - cz;
    const float d = std::sqrt(dx * dx + dz * dz) / (r * (1.0f + 0.2f * nDetail.Simplex2(x / 5.0f + 9.0f, z / 5.0f)));
    if (d < 1.0f) return top - 2.5f * d * d;                                     // sheer pillar, rounded cap
    if (d < 1.4f) return static_cast<float>(SEA_LEVEL) - 1.0f - 9.0f * (d - 1.0f); // rubble skirt under water
    return 0.0f;
}

float WorldGen::Impl::LakeDn(const LakeInfo& lake, float x, float z) const
{
    float dx = x - lake.cx, dz = z - lake.cz;
    float wobble = 1.0f + 0.22f * nLakeShore.Simplex2(x / 16.0f, z / 16.0f);
    return std::sqrt(dx * dx + dz * dz) / (lake.radius * wobble);
}

ColumnSample WorldGen::Impl::Sample(int x, int z, LakeCache& cache) const
{
    ColumnSample s = SampleRaw(x, z, cache);
    const int cx = FloorDiv(x, surface::StructureLayout::INDEX_CELL), cz = FloorDiv(z, surface::StructureLayout::INDEX_CELL);
    const surface::PlanList* plans = nullptr;
    for (const auto& e : cache.structs)
        if (e.cx == cx && e.cz == cz) plans = e.plans.get();
    if (!plans)
    {
        cache.structs.push_back({cx, cz, layout->CellPlans(cx, cz)});
        plans = cache.structs.back().plans.get();
    }
    for (const surface::PlanPtr& p : *plans)
        if (p->InInfluence(x, z))
            for (const surface::Terraform& t : p->terraform) surface::ApplyTerraform(t, x, z, s);
    return s;
}

ColumnSample WorldGen::Impl::RawColumn(int x, int z) const
{
    LakeCache cache;
    return SampleRaw(x, z, cache);
}

bool WorldGen::Impl::LakeNear(int minX, int minZ, int maxX, int maxZ) const
{
    // A lake (water, rim and shore blend) reaches at most radius * 1.22 + 11 columns from its centre, and lies inside
    // its cell with LAKE_MARGIN to spare, so only cells within LAKE_MARGIN of the rectangle can reach it.
    LakeCache cache;
    for (int gz = FloorDiv(minZ - LAKE_MARGIN, LAKE_CELL); gz <= FloorDiv(maxZ + LAKE_MARGIN, LAKE_CELL); ++gz)
        for (int gx = FloorDiv(minX - LAKE_MARGIN, LAKE_CELL); gx <= FloorDiv(maxX + LAKE_MARGIN, LAKE_CELL); ++gx)
        {
            const LakeInfo L = Lake(cache, gx, gz);
            if (!L.valid) continue;
            const float reach = L.radius * 1.25f + 13.0f;
            const float dx = std::max({static_cast<float>(minX) - L.cx, 0.0f, L.cx - static_cast<float>(maxX + 1)});
            const float dz = std::max({static_cast<float>(minZ) - L.cz, 0.0f, L.cz - static_cast<float>(maxZ + 1)});
            if (dx * dx + dz * dz < reach * reach) return true;
        }
    return false;
}

ColumnSample WorldGen::Impl::SampleRaw(int x, int z, LakeCache& cache) const
{
    Climate c;
    float fx = static_cast<float>(x), fz = static_cast<float>(z);
    float h = TerrainHeight(fx, fz, c);
    // Sea stacks: rock pillars standing in the shallows off the coasts.
    if (c.cont > -0.2f && c.cont < -0.05f && h < SEA_LEVEL - 1.0f && c.channel <= 0.0f) h = std::max(h, SeaStack(fx, fz));

    // Lakes: a bowl inside the shore line, and a rim at least at water level around it so the lake is
    // always contained (every water cell's neighbours are water or terrain >= the water level).
    LakeInfo L = Lake(cache, FloorDiv(x, LAKE_CELL), FloorDiv(z, LAKE_CELL));
    bool inLake = false;
    if (L.valid)
    {
        float dn = LakeDn(L, fx, fz);
        float rim = 4.0f / L.radius, blend = 7.0f / L.radius;
        float level = static_cast<float>(L.level);
        if (dn < 1.0f)
        {
            inLake = true;
            h = std::min(h, level + 0.4f - L.depth * (1.0f - dn * dn));
        }
        else if (dn < 1.0f + rim)
            h = std::max(h, level);
        else if (dn < 1.0f + rim + blend)
            h = std::max(h, Lerp(level, h, SmoothStep(0.0f, 1.0f, (dn - 1.0f - rim) / blend)));
    }

    ColumnSample s;
    s.height = std::clamp(static_cast<int>(std::floor(h + 0.5f)), 4, 240);
    s.temperature = c.temp;
    s.humidity = c.humid;
    s.mountain = c.mnt;
    bool lakeWater = inLake && s.height < L.level;
    if (lakeWater)
        s.waterTop = L.level;
    else if (s.height < SEA_LEVEL)
        s.waterTop = SEA_LEVEL;

    float snowLine = SNOW_LINE + 9.0f * nPatch.Simplex2(fx / 64.0f, fz / 64.0f) - 30.0f * SmoothStep(-0.15f, -0.5f, c.temp);
    if (lakeWater)
        s.biome = Biome::Lake;
    else if (s.waterTop >= 0)
        s.biome = (c.swamp > 0.5f && c.channel < 0.3f) ? Biome::Swamp
                  : (c.channel > 0.3f || c.cont > -0.02f) ? Biome::River
                                                          : Biome::Ocean;
    else if (s.height >= snowLine)
        s.biome = Biome::SnowyPeaks;
    else if (c.swamp > 0.5f)
        s.biome = Biome::Swamp;
    else if (s.height <= SEA_LEVEL + 3 && c.cont < 0.05f)
        s.biome = c.temp < -0.4f ? Biome::SnowyPlains : Biome::Beach; // wide sandy beaches along the coasts
    else if (c.mnt > 0.45f && s.height > 100)
        s.biome = Biome::Mountains;
    else if (c.temp < -0.36f)
        s.biome = c.humid < -0.05f ? Biome::SnowyPlains : Biome::SnowyTaiga;
    else if (c.temp < -0.16f)
        s.biome = Biome::Taiga;
    else if (c.temp > 0.26f && c.humid < -0.06f)
        s.biome = Biome::Desert;
    else if (c.temp > 0.22f && c.humid > 0.15f)
    {
        // Hot and wet: jungle, with bamboo thickets (panda country) where the meadow variant field is high.
        float v1, v2;
        Variants(fx, fz, v1, v2);
        s.biome = v2 > 0.2f ? Biome::BambooJungle : Biome::Jungle;
    }
    else if (c.humid > 0.1f)
    {
        s.biome = c.temp < 0.02f ? Biome::BirchForest : Biome::Forest;
        float v1, v2;
        Variants(fx, fz, v1, v2);
        if (v1 < -0.30f)
            s.biome = Biome::CherryGrove;
        else if (v1 > 0.34f)
            s.biome = Biome::AutumnForest;
    }
    else
    {
        s.biome = Biome::Plains;
        float v1, v2;
        Variants(fx, fz, v1, v2);
        if (c.temp > 0.14f)
            s.biome = Biome::Savanna;
        else if (v2 > 0.22f)
            s.biome = Biome::FlowerMeadow;
    }
    s.frozen = s.waterTop >= 0 && c.temp < -0.45f;
    return s;
}

void WorldGen::Impl::Variants(float x, float z, float& v1, float& v2) const
{
    float ragged = 0.1f * nDetail.Simplex2(x / 8.0f + 5.0f, z / 8.0f - 3.0f);
    v1 = nVar.Fbm2(x / 300.0f, z / 300.0f, 2) * 1.8f + ragged;
    v2 = nVar.Fbm2(x / 240.0f + 713.0f, z / 240.0f - 311.0f, 2) * 1.8f + ragged;
}

Surface WorldGen::Impl::ChooseSurface(const ColumnSample& s, int x, int z, int slope) const
{
    float patch = nPatch.Simplex2(static_cast<float>(x) / 11.0f + 300.0f, static_cast<float>(z) / 11.0f);
    Surface f;
    f.fillerDepth = patch > 0.0f ? 4 : 3;

    if (s.waterTop > s.height) // under water
    {
        if (s.biome == Biome::Swamp) // dark muddy bottoms make the shallow water look murky
        {
            f.top = patch < -0.45f ? BlockId::Clay : BlockId::Mud;
            f.filler = BlockId::Dirt;
            f.fillerDepth = 2;
        }
        else if (s.biome == Biome::Ocean)
        {
            if (s.height < SEA_LEVEL - 12)
                f.top = patch > 0.35f ? BlockId::Sand : BlockId::Gravel;
            else
                f.top = patch < -0.5f ? BlockId::Clay : BlockId::Sand;
            f.filler = BlockId::Sand;
            f.under = BlockId::Sandstone;
            f.underDepth = 2;
        }
        else
        {
            f.top = patch > 0.4f ? BlockId::Clay : (patch < -0.35f ? BlockId::Gravel : BlockId::Sand);
            f.filler = BlockId::Dirt;
            f.fillerDepth = 2;
        }
        return f;
    }

    switch (s.biome)
    {
    case Biome::Beach:
        if (slope >= 3) // sea stack walls and rocky points
        {
            f.top = f.filler = BlockId::Stone;
            return f;
        }
        f.top = f.filler = BlockId::Sand;
        f.under = BlockId::Sandstone;
        f.underDepth = 3;
        return f;
    case Biome::Desert:
        if (slope >= 4)
        {
            f.top = f.filler = BlockId::Sandstone;
            return f;
        }
        // Wind-scoured flats: patches of bare sandstone between the dunes.
        if (nPatch.Simplex2(static_cast<float>(x) / 37.0f - 90.0f, static_cast<float>(z) / 37.0f + 40.0f) > 0.55f && slope <= 1)
        {
            f.top = BlockId::Sandstone;
            f.filler = BlockId::Sandstone;
            return f;
        }
        f.top = f.filler = BlockId::Sand;
        f.under = BlockId::Sandstone;
        f.underDepth = 4;
        return f;
    case Biome::SnowyPeaks:
        if (slope >= 4)
            f.top = f.filler = patch > 0.55f ? BlockId::PackedIce : BlockId::Stone; // frozen falls in the rock faces
        else
        {
            f.top = f.filler = patch < -0.4f ? BlockId::PowderSnow : BlockId::Snow;
            if (patch > 0.6f) f.top = BlockId::PackedIce;
            f.fillerDepth = 2;
        }
        return f;
    case Biome::SnowyPlains:
        if (slope >= 4)
        {
            f.top = f.filler = BlockId::Stone;
            return f;
        }
        if (s.height <= SEA_LEVEL + 1 && patch > 0.0f)
        {
            f.top = f.filler = BlockId::Snow; // snow-covered shores
            return f;
        }
        f.top = patch < -0.5f ? BlockId::PowderSnow : BlockId::SnowyGrass;
        if (f.top == BlockId::PowderSnow) f.filler = BlockId::Snow;
        return f;
    case Biome::Mountains:
        if (slope >= 3)
        {
            f.top = patch > 0.45f ? BlockId::Gravel : BlockId::Stone;
            f.filler = BlockId::Stone;
            return f;
        }
        if (s.height > 128 && patch > -0.1f)
        {
            f.top = f.filler = BlockId::Stone;
            return f;
        }
        f.top = s.temperature < -0.1f ? BlockId::SnowyGrass : BlockId::Grass;
        f.fillerDepth = 2;
        return f;
    case Biome::SnowyTaiga:
        if (slope >= 4)
        {
            f.top = f.filler = BlockId::Stone;
            return f;
        }
        f.top = BlockId::SnowyGrass;
        return f;
    case Biome::Swamp:
        if (slope >= 4)
        {
            f.top = f.filler = BlockId::Stone;
            return f;
        }
        f.top = (s.height <= SEA_LEVEL + 1 || patch > 0.3f) ? BlockId::Mud : BlockId::SwampGrass;
        f.fillerDepth = 2;
        return f;
    default: break;
    }

    if (slope >= 4)
    {
        f.top = f.filler = BlockId::Stone;
        return f;
    }
    // Low banks along rivers and lakes.
    if (s.height <= SEA_LEVEL + 1)
    {
        f.top = f.filler = BlockId::Sand;
        return f;
    }
    f.top = s.biome == Biome::AutumnForest                                     ? BlockId::AutumnGrass
            : s.biome == Biome::Savanna                                        ? BlockId::DryGrass
            : (s.biome == Biome::Jungle || s.biome == Biome::BambooJungle) ? BlockId::JungleGrass
                                                                               : BlockId::Grass;
    return f;
}

float WorldGen::Impl::TreeDensity(const ColumnSample& s, int x, int z) const
{
    float forest = 0.5f + 0.5f * nForest.Simplex2(static_cast<float>(x) / 110.0f, static_cast<float>(z) / 110.0f);
    switch (s.biome)
    {
    case Biome::Forest: return 0.5f + 0.45f * forest;
    case Biome::BirchForest: return 0.45f + 0.45f * forest;
    case Biome::Taiga: return 0.4f + 0.45f * forest;
    case Biome::SnowyTaiga: return 0.22f + 0.3f * forest;
    case Biome::Plains: return forest > 0.8f ? 0.25f : 0.03f;
    case Biome::CherryGrove: return 0.36f + 0.3f * forest;
    case Biome::AutumnForest: return 0.5f + 0.4f * forest;
    case Biome::Swamp: return 0.14f + 0.22f * forest;
    case Biome::Savanna: return forest > 0.5f ? 0.07f : 0.015f;
    case Biome::FlowerMeadow: return forest > 0.85f ? 0.05f : 0.004f;
    case Biome::Jungle: return 0.55f + 0.35f * forest;
    case Biome::BambooJungle: return 0.12f + 0.1f * forest;
    case Biome::SnowyPlains: return forest > 0.75f ? 0.12f : 0.008f;
    case Biome::Beach: return 0.045f; // palms
    case Biome::Desert: return 0.0f;  // oasis palms are placed next to water (see the tree loop)
    case Biome::Mountains: return s.height < 140 ? 0.2f * forest : 0.0f;
    default: return 0.0f;
    }
}

// =============================================================================================
// CellSim: offline water simulation over one feature cell (FCELL x FCELL columns of heightfield and
// natural water, plus a SIM_BORDER ring of untouched natural terrain), using the exact runtime rules
// (WaterRules). All water features of a cell (lake spillways, cliff waterfalls, plunge pools) are
// simulated together, so their combined water is a fixed point of the rules and the runtime
// simulation finds nothing to change when it wakes up. Feature water and terrain mods stay
// FEATURE_MARGIN columns inside the cell; the rules read at most MAX_SLOPE_DISTANCE + 1 columns away,
// so features of neighbouring cells can never influence each other.
// Every feature is a journaled trial: committed when the water settles inside the cell and looks
// right, otherwise rolled back exactly.
// =============================================================================================
namespace
{
class CellSim
{
public:
    enum class Status
    {
        Ok,
        Overflow,
        Boundary
    };
    struct Landing
    {
        int x, y, z, fall; // y = ground block under the landing water
    };

    CellSim(const WorldGen::Impl& gen, LakeCache& lakes, int x0, int z0)
        : m_x0(x0), m_z0(z0), m_cols(SIM_W * SIM_W), m_h(SIM_W * SIM_W), m_modTop(SIM_W * SIM_W, BlockId::Gravel)
    {
        int minH = CHUNK_HEIGHT, maxTop = 0;
        for (int i = 0; i < SIM_W * SIM_W; ++i)
        {
            const ColumnSample s = gen.Sample(x0 - SIM_BORDER + i % SIM_W, z0 - SIM_BORDER + i / SIM_W, lakes);
            m_cols[i] = s;
            m_h[i] = static_cast<int16_t>(s.height);
            minH = std::min(minH, s.height);
            maxTop = std::max(maxTop, std::max(s.height, s.waterTop));
        }
        // Below yMin everything is terrain (plunge pools dig at most 3 blocks into the lowest ground);
        // above yMax nothing ever holds water (springs start at or below the terrain top).
        m_yMin = std::max(0, minH - 4);
        m_yMax = std::min(CHUNK_HEIGHT - 1, maxTop + 2);
        m_ny = m_yMax - m_yMin + 1;
        const size_t n = static_cast<size_t>(SIM_W) * SIM_W * static_cast<size_t>(m_ny);
        m_water.assign(n, -1);
        m_flags.assign(n, 0);
    }

    CellSim(const CellSim&) = delete;
    CellSim& operator=(const CellSim&) = delete;

    bool InRegion(int x, int z) const
    {
        int lx = x - m_x0, lz = z - m_z0;
        return lx >= -SIM_BORDER && lx < FCELL + SIM_BORDER && lz >= -SIM_BORDER && lz < FCELL + SIM_BORDER;
    }
    // Inside the cell itself, at least `margin` columns from its border.
    bool InInterior(int x, int z, int margin) const
    {
        int lx = x - m_x0, lz = z - m_z0;
        return lx >= margin && lx < FCELL - margin && lz >= margin && lz < FCELL - margin;
    }

    // Column queries; (x, z) must be InRegion.
    const ColumnSample& Col(int x, int z) const { return m_cols[Index(x, z)]; }
    bool Wet(int x, int z) const
    {
        const ColumnSample& c = Col(x, z);
        return c.waterTop > c.height;
    }
    int Height(int x, int z) const { return m_h[Index(x, z)]; }

    // WaterRules grid interface.
    int Cell(int x, int y, int z) const
    {
        if (y < 0 || !InRegion(x, z)) return WaterRules::SOLID;
        if (y > m_yMax) return WaterRules::OPEN;
        if (y < m_yMin) return WaterRules::SOLID;
        int w = m_water[Key(x, y, z)];
        if (w >= 0) return w;
        int i = Index(x, z);
        if (y <= m_h[i]) return WaterRules::SOLID;
        const ColumnSample& c = m_cols[i];
        if (y <= c.waterTop) return (c.frozen && y == c.waterTop) ? WaterRules::SOLID : 0;
        return WaterRules::OPEN;
    }
    int SpreadMask(int x, int y, int z) const
    {
        int k = Key(x, y, z);
        uint8_t f = m_flags[k];
        if (f & MASK_VALID) return f & MASK_BITS;
        int mask = WaterRules::ComputeSpreadMask(*this, x, y, z);
        m_flags[k] = static_cast<uint8_t>((f & QUEUED) | MASK_VALID | mask);
        m_maskKeys.push_back(k);
        return mask;
    }

    void BeginTrial()
    {
        m_journal.clear();
        m_modJournal.clear();
        m_trialCells = 0;
    }
    void Commit()
    {
        m_journal.clear();
        m_modJournal.clear();
    }
    // Restores the exact state before BeginTrial (which was a fixed point).
    void Rollback()
    {
        for (auto it = m_journal.rbegin(); it != m_journal.rend(); ++it) m_water[it->key] = it->prev;
        for (auto it = m_modJournal.rbegin(); it != m_modJournal.rend(); ++it)
        {
            m_h[it->index] = it->prevH;
            m_modTop[it->index] = it->prevTop;
        }
        for (int k : m_queue) m_flags[k] &= static_cast<uint8_t>(~QUEUED);
        m_queue.clear();
        for (int k : m_maskKeys) m_flags[k] &= static_cast<uint8_t>(~(MASK_VALID | MASK_BITS));
        m_maskKeys.clear();
        m_journal.clear();
        m_modJournal.clear();
        m_trialCells = 0;
    }

    // Lowers a column's terrain top (never raises it).
    void SetMod(int x, int z, int newH, BlockId top)
    {
        if (!InInterior(x, z, FEATURE_MARGIN)) return;
        newH = std::max(newH, m_yMin);
        int i = Index(x, z);
        int cur = m_h[i];
        if (newH >= cur) return;
        m_modJournal.push_back({i, m_h[i], m_modTop[i]});
        m_h[i] = static_cast<int16_t>(newH);
        m_modTop[i] = top;
        InvalidateMasks(x, z, newH + 1, cur + 2);
        for (int y = newH + 1; y <= cur + 1; ++y)
        {
            Push(x, y, z);
            PushDependents(x, y, z);
        }
    }

    void AddSource(int x, int y, int z)
    {
        if (!InInterior(x, z, FEATURE_MARGIN) || y < m_yMin || y > m_yMax) return;
        SetWater(x, y, z, 0);
        PushDependents(x, y, z);
    }

    // Simulates until nothing changes (Ok), the water would leave the cell interior (Boundary) or the
    // trial grows too large (Overflow).
    Status Run()
    {
        int steps = 0;
        while (!m_queue.empty())
        {
            if (++steps > FEATURE_MAX_STEPS) return Status::Overflow;
            int key = m_queue.front();
            m_queue.pop_front();
            m_flags[key] &= static_cast<uint8_t>(~QUEUED);
            int x, y, z;
            Decode(key, x, y, z);
            int c = Cell(x, y, z);
            if (c == WaterRules::SOLID || WaterRules::IsSourceCell(c)) continue;
            int ns = WaterRules::ComputeState(*this, x, y, z);
            int cur = c >= 0 ? c : WaterRules::OPEN;
            if (ns == cur) continue;
            if (ns >= 0 && !InInterior(x, z, FEATURE_MARGIN)) return Status::Boundary;
            SetWater(x, y, z, ns);
            if (m_trialCells > FEATURE_MAX_CELLS) return Status::Overflow;
            PushDependents(x, y, z);
        }
        return Status::Ok;
    }

    int TrialCells() const { return m_trialCells; }

    // Falling water cells that the current trial changed.
    int TrialFalling() const
    {
        int n = 0;
        for (int k : TrialKeys())
            if (m_water[k] >= 0 && WaterIsFalling(static_cast<uint8_t>(m_water[k]))) ++n;
        return n;
    }

    // Bottoms of the trial's falling columns that rest on solid ground, with their fall height; biggest
    // first, at most one per 7x7 area.
    std::vector<Landing> TrialLandings(int minFall) const
    {
        std::vector<Landing> out;
        for (int k : TrialKeys())
        {
            int w = m_water[k];
            if (w < 0 || !WaterIsFalling(static_cast<uint8_t>(w))) continue;
            int x, y, z;
            Decode(k, x, y, z);
            if (Cell(x, y - 1, z) != WaterRules::SOLID) continue;
            int fall = 0;
            for (int yy = y; yy <= m_yMax; ++yy)
            {
                int c = m_water[Key(x, yy, z)];
                if (c < 0 || !WaterIsFalling(static_cast<uint8_t>(c))) break;
                ++fall;
            }
            if (fall >= minFall) out.push_back({x, y - 1, z, fall});
        }
        std::stable_sort(out.begin(), out.end(), [](const Landing& a, const Landing& b) { return a.fall > b.fall; });
        std::vector<Landing> kept;
        for (const Landing& l : out)
        {
            bool near = false;
            for (const Landing& o : kept)
                if (std::abs(o.x - l.x) <= 3 && std::abs(o.z - l.z) <= 3) near = true;
            if (!near) kept.push_back(l);
        }
        return kept;
    }

    // Digs a plunge pool of source water where a waterfall lands.
    void DigPool(const Landing& l, Rng& rng)
    {
        float r = l.fall >= 14 ? 2.7f : (l.fall >= 7 ? 2.2f : 1.6f);
        int depthC = l.fall >= 20 ? 3 : 2;
        int ri = static_cast<int>(std::ceil(r));
        BlockId floor = rng.Chance(0.35f) ? BlockId::Sand : BlockId::Gravel;
        for (int dz = -ri; dz <= ri; ++dz)
            for (int dx = -ri; dx <= ri; ++dx)
            {
                float d = std::sqrt(static_cast<float>(dx * dx + dz * dz));
                if (d > r) continue;
                int x = l.x + dx, z = l.z + dz;
                if (!InInterior(x, z, FEATURE_MARGIN) || Wet(x, z)) continue;
                int H = Height(x, z);
                if (H < l.y || H > l.y + 3) continue;
                float f = d / r;
                int depth = std::max(1, static_cast<int>(std::lround(depthC * (1.0f - 0.7f * f * f))));
                int newH = l.y - depth;
                SetMod(x, z, newH, floor);
                for (int y = newH + 1; y <= l.y; ++y) AddSource(x, y, z);
            }
    }

    // Writes all committed mods and water, bucketed by chunk within the cell.
    void Export(CellFeatures& out)
    {
        auto bucket = [&](int x, int z) -> WaterFeature& {
            return out.chunks[((z - m_z0) / CHUNK_SIZE_Z) * FCELL_CHUNKS + (x - m_x0) / CHUNK_SIZE_X];
        };
        for (int lz = 0; lz < FCELL; ++lz)
            for (int lx = 0; lx < FCELL; ++lx)
            {
                int x = m_x0 + lx, z = m_z0 + lz, i = Index(x, z);
                if (m_h[i] < m_cols[i].height) bucket(x, z).mods.push_back({x, z, m_h[i], m_modTop[i]});
            }
        std::sort(m_everWater.begin(), m_everWater.end());
        m_everWater.erase(std::unique(m_everWater.begin(), m_everWater.end()), m_everWater.end());
        for (int k : m_everWater)
        {
            int w = m_water[k];
            if (w < 0) continue;
            int x, y, z;
            Decode(k, x, y, z);
            bucket(x, z).water.push_back({x, z, static_cast<int16_t>(y), static_cast<uint8_t>(w)});
        }
    }

private:
    static constexpr uint8_t QUEUED = 0x80;
    static constexpr uint8_t MASK_VALID = 0x40;
    static constexpr uint8_t MASK_BITS = 0x0F;

    struct JournalEntry
    {
        int key;
        int8_t prev;
    };
    struct ModJournalEntry
    {
        int index;
        int16_t prevH;
        BlockId prevTop;
    };

    int Index(int x, int z) const { return (z - m_z0 + SIM_BORDER) * SIM_W + (x - m_x0 + SIM_BORDER); }
    int Key(int x, int y, int z) const { return Index(x, z) * m_ny + (y - m_yMin); }
    void Decode(int key, int& x, int& y, int& z) const
    {
        y = key % m_ny + m_yMin;
        int i = key / m_ny;
        x = i % SIM_W + m_x0 - SIM_BORDER;
        z = i / SIM_W + m_z0 - SIM_BORDER;
    }
    std::vector<int> TrialKeys() const
    {
        std::vector<int> keys;
        keys.reserve(m_journal.size());
        for (const JournalEntry& e : m_journal) keys.push_back(e.key);
        std::sort(keys.begin(), keys.end());
        keys.erase(std::unique(keys.begin(), keys.end()), keys.end());
        return keys;
    }
    void Push(int x, int y, int z)
    {
        if (y < m_yMin || y > m_yMax || !InRegion(x, z)) return;
        int k = Key(x, y, z);
        if (m_flags[k] & QUEUED) return;
        m_flags[k] |= QUEUED;
        m_queue.push_back(k);
    }
    // Every cell whose ComputeState reads (x,y,z).
    void PushDependents(int x, int y, int z)
    {
        Push(x, y - 1, z);
        Push(x, y + 1, z);
        for (int d = 0; d < 4; ++d)
        {
            Push(x + DX4[d], y, z + DZ4[d]);
            Push(x + DX4[d], y + 1, z + DZ4[d]);
        }
    }
    void SetWater(int x, int y, int z, int state)
    {
        int k = Key(x, y, z);
        int prev = m_water[k];
        int next = state < 0 ? -1 : state;
        if (prev == next) return;
        m_journal.push_back({k, static_cast<int8_t>(prev)});
        if (next >= 0 && prev < 0)
        {
            ++m_trialCells;
            m_everWater.push_back(k);
        }
        else if (next < 0 && prev >= 0)
            --m_trialCells;
        m_water[k] = static_cast<int8_t>(next);
        // Spread masks only see solid / source / other; a source appearing or vanishing changes them.
        if (WaterRules::IsSourceCell(prev) != WaterRules::IsSourceCell(next)) InvalidateMasks(x, z, y, y + 1);
    }
    // Forgets cached spread masks that may read the column's cells at y in [yLo, yHi] (as the cell
    // itself or as the block below), and queues the cells that read those masks: the horizontal
    // neighbours of water whose spread direction may have changed.
    void InvalidateMasks(int x, int z, int yLo, int yHi)
    {
        yLo = std::max(yLo, m_yMin);
        yHi = std::min(yHi, m_yMax);
        if (yLo > yHi) return;
        constexpr int R = WaterRules::MAX_SLOPE_DISTANCE + 1;
        for (int dz = -R; dz <= R; ++dz)
            for (int dx = -R; dx <= R; ++dx)
            {
                if (std::abs(dx) + std::abs(dz) > R || !InRegion(x + dx, z + dz)) continue;
                int base = Index(x + dx, z + dz) * m_ny - m_yMin;
                for (int y = yLo; y <= yHi; ++y)
                {
                    m_flags[base + y] &= static_cast<uint8_t>(~(MASK_VALID | MASK_BITS));
                    if (Cell(x + dx, y, z + dz) >= 0)
                        for (int d = 0; d < 4; ++d) Push(x + dx + DX4[d], y, z + dz + DZ4[d]);
                }
            }
    }

    int m_x0, m_z0; // cell origin (world columns)
    int m_yMin = 0, m_yMax = 0, m_ny = 1;
    std::vector<ColumnSample> m_cols; // natural columns (SIM_W x SIM_W)
    std::vector<int16_t> m_h;         // current terrain top per column (mods applied)
    std::vector<BlockId> m_modTop;
    std::vector<int8_t> m_water;      // per cell: -1 = no feature water, else meta
    mutable std::vector<uint8_t> m_flags; // per cell: QUEUED | MASK_VALID | spread mask
    mutable std::vector<int> m_maskKeys;  // cells whose mask was computed (for Rollback)
    std::vector<int> m_everWater;     // cells that ever held feature water (may repeat)
    std::vector<JournalEntry> m_journal;
    std::vector<ModJournalEntry> m_modJournal;
    std::deque<int> m_queue;
    int m_trialCells = 0;
};

// Runs the trial's simulation, digs plunge pools where its waterfalls land and settles the water again.
bool FinishTrial(CellSim& sim, Rng& rng, int minFalling)
{
    if (sim.Run() != CellSim::Status::Ok) return false;
    std::vector<CellSim::Landing> landings = sim.TrialLandings(3);
    int pools = 0;
    for (const auto& l : landings)
    {
        if (pools >= 4) break;
        sim.DigPool(l, rng);
        ++pools;
    }
    if (pools > 0 && sim.Run() != CellSim::Status::Ok) return false;
    if (sim.TrialFalling() < minFalling) return false;
    return sim.TrialCells() > 0;
}

struct CliffCandidate
{
    int x, z, dir, drop;
    uint32_t tie;
};

// A spring in a cliff face (water gushing out of the rock) or a short channel carrying a stream over
// the cliff edge; 1-3 blocks wide.
bool BuildCliffFeature(CellSim& sim, const CliffCandidate& c, Rng& rng)
{
    const int dx = DX4[c.dir], dz = DZ4[c.dir];
    const int px = -dz, pz = dx; // perpendicular
    float wr = rng.Float();
    int width = wr < 0.35f ? 1 : (wr < 0.75f ? 2 : 3);
    int lane0 = -(width - 1) / 2;
    bool face = c.drop >= 10 && rng.Chance(0.5f);
    int placed = 0;

    if (face)
    {
        int Hs = sim.Height(c.x, c.z);
        int k = rng.Range(2, std::clamp(c.drop / 3, 2, 5));
        int ys = Hs - k;
        for (int l = lane0; l < lane0 + width; ++l)
        {
            int sx = c.x + px * l, sz = c.z + pz * l;
            if (!sim.InInterior(sx, sz, 4) || sim.Height(sx, sz) < ys + 1) continue; // must be inside rock
            int ex = sx + dx, ez = sz + dz;
            if (sim.Cell(ex, ys, ez) != WaterRules::OPEN) continue; // open cliff face in front
            const ColumnSample& e = sim.Col(ex, ez);
            if (ys - std::max(sim.Height(ex, ez), e.waterTop) < 4) continue;
            sim.AddSource(sx, ys, sz);
            ++placed;
        }
    }
    else
    {
        int k = rng.Range(2, 4);
        for (int l = lane0; l < lane0 + width; ++l)
        {
            int sx = c.x + px * l, sz = c.z + pz * l;
            if (!sim.InInterior(sx, sz, 6) || sim.Wet(sx, sz)) continue;
            int Hs = sim.Height(sx, sz);
            if (sim.Height(sx + dx, sz + dz) >= Hs - 2) continue; // needs the drop in front
            int len = -1;
            for (int t = 0; t <= k; ++t)
            {
                int cx = sx - dx * t, cz = sz - dz * t;
                if (!sim.InInterior(cx, cz, FEATURE_MARGIN) || sim.Wet(cx, cz)) break;
                int H = sim.Height(cx, cz);
                if (H < Hs || H > Hs + 2) break;
                len = t;
            }
            if (len < 1) continue;
            BlockId bed = rng.Chance(0.6f) ? BlockId::Gravel : BlockId::Sand;
            for (int t = 0; t <= len; ++t) sim.SetMod(sx - dx * t, sz - dz * t, Hs - 1, bed);
            sim.AddSource(sx - dx * len, Hs, sz - dz * len);
            ++placed;
        }
    }
    if (placed == 0) return false;
    return FinishTrial(sim, rng, 5);
}

// A tarn overflowing through a notch cut into its rim at the lowest point.
bool BuildSpillFeature(CellSim& sim, const LakeInfo& L, int rimX, int rimZ, Rng& rng)
{
    std::vector<std::pair<int, int>> notch;
    bool open = false;
    int prevX = rimX, prevZ = rimZ;
    auto addNotch = [&](int x, int z) {
        for (const auto& n : notch)
            if (n.first == x && n.second == z) return;
        notch.push_back({x, z});
    };
    for (float t = 0.0f; t <= 10.0f; t += 0.5f)
    {
        int x = static_cast<int>(std::floor(static_cast<float>(rimX) + 0.5f + L.spillX * t));
        int z = static_cast<int>(std::floor(static_cast<float>(rimZ) + 0.5f + L.spillZ * t));
        if (!sim.InInterior(x, z, 4)) return false;
        if (sim.Wet(x, z)) continue;
        if (sim.Height(x, z) < L.level - 1)
        {
            open = true;
            break;
        }
        if (x != prevX && z != prevZ) addNotch(x, prevZ); // keep the channel 4-connected
        addNotch(x, z);
        prevX = x;
        prevZ = z;
    }
    if (!open || notch.empty() || notch.size() > 8) return false;
    // Two blocks wide.
    int px = std::fabs(L.spillX) > std::fabs(L.spillZ) ? 0 : 1;
    int pz = 1 - px;
    BlockId bed = rng.Chance(0.5f) ? BlockId::Gravel : BlockId::Stone;
    for (const auto& n : notch)
    {
        sim.SetMod(n.first, n.second, L.level - 1, bed);
        if (!sim.Wet(n.first + px, n.second + pz)) sim.SetMod(n.first + px, n.second + pz, L.level - 1, bed);
    }
    return FinishTrial(sim, rng, 0);
}
} // namespace

std::shared_ptr<FeatureEntry> WorldGen::Impl::Features(const ChunkCoord& cell) const
{
    std::shared_ptr<FeatureEntry> e;
    {
        std::lock_guard<std::mutex> lock(cacheMutex);
        auto it = cacheCur.find(cell);
        if (it != cacheCur.end())
            e = it->second;
        else
        {
            auto jt = cachePrev.find(cell);
            if (jt != cachePrev.end())
            {
                e = jt->second;
                cachePrev.erase(jt);
            }
            else
                e = std::make_shared<FeatureEntry>();
            if (cacheCur.size() >= FEATURE_CACHE_GENERATION)
            {
                cachePrev = std::move(cacheCur);
                cacheCur.clear();
            }
            cacheCur.emplace(cell, e);
        }
    }
    // Computed outside the lock; other threads needing the same cell wait here instead of duplicating.
    std::call_once(e->once, [&] { ComputeCellFeatures(cell, e->data); });
    return e;
}

void WorldGen::Impl::ComputeCellFeatures(const ChunkCoord& cell, CellFeatures& out) const
{
    LakeCache lakes;
    const int x0 = cell.x * FCELL, z0 = cell.z * FCELL;
    CellSim sim(*this, lakes, x0, z0);
    std::vector<std::pair<int, int>> springs;
    // No streams in or near structures (they would run through houses and across plazas).
    surface::PlanList plans;
    layout->Query(x0, z0, x0 + FCELL - 1, z0 + FCELL - 1, 24, plans);
    auto nearStructure = [&](int x, int z) {
        for (const surface::PlanPtr& p : plans)
            if (p->InInfluence(x, z, 24)) return true;
        return false;
    };

    // ---- 1. Lake spillways whose outlet (first dry rim column) lies well inside this cell ----
    for (int gz = FloorDiv(z0, LAKE_CELL); gz <= FloorDiv(z0 + FCELL - 1, LAKE_CELL); ++gz)
        for (int gx = FloorDiv(x0, LAKE_CELL); gx <= FloorDiv(x0 + FCELL - 1, LAKE_CELL); ++gx)
        {
            LakeInfo L = Lake(lakes, gx, gz);
            if (!L.valid || !L.spill) continue;
            int rimX = 0, rimZ = 0;
            bool found = false;
            for (float t = 0.0f; t < L.radius * 1.7f; t += 0.5f)
            {
                int x = static_cast<int>(std::floor(L.cx + L.spillX * t));
                int z = static_cast<int>(std::floor(L.cz + L.spillZ * t));
                ColumnSample s = sim.InRegion(x, z) ? sim.Col(x, z) : Sample(x, z, lakes);
                if (!(s.waterTop == L.level && s.height < L.level))
                {
                    rimX = x;
                    rimZ = z;
                    found = true;
                    break;
                }
            }
            if (!found || !sim.InInterior(rimX, rimZ, 8) || nearStructure(rimX, rimZ)) continue;
            Rng rng(HashInts(seed, gx, gz, 0x5911));
            sim.BeginTrial();
            if (BuildSpillFeature(sim, L, rimX, rimZ, rng))
            {
                sim.Commit();
                springs.push_back({rimX, rimZ});
            }
            else
                sim.Rollback();
        }

    // ---- 2. Waterfalls at cliffs: a few slots per chunk, candidates biased toward big drops ----
    for (int cz = 0; cz < FCELL_CHUNKS; ++cz)
        for (int cx = 0; cx < FCELL_CHUNKS; ++cx)
        {
            const int ox = cell.x * FCELL_CHUNKS + cx, oz = cell.z * FCELL_CHUNKS + cz;
            const int bx = ox * CHUNK_SIZE_X, bz = oz * CHUNK_SIZE_Z;
            Rng rng(HashInts(seed, ox, oz, 0xFA11));
            float roll = rng.Float();
            int slots = roll < 0.3f ? 2 : (roll < 0.75f ? 1 : 0);
            if (sim.Col(bx + 8, bz + 8).biome == Biome::Desert) slots = roll < 0.12f ? 1 : 0; // springs are rare in deserts
            if (slots == 0) continue;

            std::vector<CliffCandidate> cands;
            for (int lz = 0; lz < CHUNK_SIZE_Z; ++lz)
                for (int lx = 0; lx < CHUNK_SIZE_X; ++lx)
                {
                    const int x = bx + lx, z = bz + lz;
                    if (!sim.InInterior(x, z, 6) || sim.Wet(x, z) || nearStructure(x, z)) continue;
                    const int H = sim.Height(x, z);
                    if (H < SEA_LEVEL + 4 || sim.Cell(x, H + 1, z) >= 0) continue; // low, or already a stream
                    for (int d = 0; d < 4; ++d)
                    {
                        const int nx = x + DX4[d], nz = z + DZ4[d];
                        int drop = H - std::max(sim.Height(nx, nz), sim.Col(nx, nz).waterTop);
                        if (drop >= 7) cands.push_back({x, z, d, drop, HashInts(seed, x, z, d)});
                    }
                }
            if (cands.empty()) continue;
            std::sort(cands.begin(), cands.end(), [](const CliffCandidate& a, const CliffCandidate& b) {
                return a.drop != b.drop ? a.drop > b.drop : a.tie < b.tie;
            });

            int made = 0;
            for (int attempt = 0; attempt < 6 && made < slots; ++attempt)
            {
                float r = rng.Float();
                const CliffCandidate& c = cands[static_cast<size_t>(r * r * static_cast<float>(cands.size()))];
                bool tooClose = false;
                for (const auto& sp : springs)
                    if (std::abs(sp.first - c.x) < 12 && std::abs(sp.second - c.z) < 12) tooClose = true;
                if (tooClose) continue;
                sim.BeginTrial();
                if (BuildCliffFeature(sim, c, rng))
                {
                    sim.Commit();
                    springs.push_back({c.x, c.z});
                    ++made;
                }
                else
                    sim.Rollback();
            }
        }

    sim.Export(out);
}

// =============================================================================================
// Trees and boulders
// =============================================================================================
namespace
{
float HashF(uint32_t h, int a, int b, int c) { return Hash01(HashInts(h, a, b, c)); }

// Leaf choice of a tree: one block type, or a per-block hashed mix (autumn maples, mostly one colour).
struct LeafPal
{
    BlockId b[5];
    int n;
};
LeafPal PalOf(BlockId l) { return {{l, l, l, l, l}, 1}; }
BlockId PickLeaf(const LeafPal& p, uint32_t h, int x, int y, int z)
{
    return p.n <= 1 ? p.b[0] : p.b[HashInts(h ^ 0x1EAF, x, y, z) % static_cast<uint32_t>(p.n)];
}
LeafPal MaplePal(uint32_t h)
{
    static const BlockId cols[3] = {BlockId::MapleLeavesOrange, BlockId::MapleLeavesRed, BlockId::MapleLeavesYellow};
    int m = static_cast<int>(Hash32(h ^ 0xAA7) % 3);
    BlockId a = cols[m];
    return {{a, a, a, cols[(m + 1) % 3], cols[(m + 2) % 3]}, 5};
}

// Vines hang from the lowest canopy layer of an oak-like tree (swamps).
void PlaceOakLike(Writer& w, int x, int y, int z, uint32_t h, BlockId log, const LeafPal& pal, int trunkMin, int trunkMax,
                  bool vines = false)
{
    int trunk = trunkMin + static_cast<int>(Hash32(h ^ 0x51) % static_cast<uint32_t>(trunkMax - trunkMin + 1));
    int top = y + trunk - 1;
    for (int yy = top - 2; yy <= top + 1; ++yy)
    {
        int layer = yy - (top - 2);
        int r = layer < 2 ? 2 : 1;
        for (int dz = -r; dz <= r; ++dz)
            for (int dx = -r; dx <= r; ++dx)
            {
                bool corner = std::abs(dx) == r && std::abs(dz) == r;
                if (corner && (layer == 3 || HashF(h, dx, yy - y, dz) < 0.5f)) continue;
                w.Leaf(x + dx, yy, z + dz, PickLeaf(pal, h, x + dx, yy, z + dz));
            }
    }
    if (vines)
    {
        // Only below the surely-present leaves of the lowest layer (radius 2 without its corners).
        for (int dz = -2; dz <= 2; ++dz)
            for (int dx = -2; dx <= 2; ++dx)
            {
                if (std::abs(dx) == 2 && std::abs(dz) == 2) continue;
                uint32_t vh = HashInts(h, dx, dz, 0x71E);
                if (Hash01(vh) >= 0.33f) continue;
                int len = 1 + static_cast<int>((vh >> 8) % 4);
                for (int k = 1; k <= len; ++k) w.Plant(x + dx, top - 2 - k, z + dz, BlockId::Vines);
            }
    }
    for (int yy = y; yy <= top; ++yy) w.Log(x, yy, z, log);
    w.Ground(x, y - 1, z);
}

void LeafBlob(Writer& w, float cx, float cy, float cz, float r, float ry, uint32_t h, const LeafPal& pal)
{
    int ri = static_cast<int>(r), ryi = static_cast<int>(ry);
    int bx = static_cast<int>(std::floor(cx)), by = static_cast<int>(std::floor(cy)), bz = static_cast<int>(std::floor(cz));
    for (int dy = -ryi; dy <= ryi; ++dy)
        for (int dz = -ri; dz <= ri; ++dz)
            for (int dx = -ri; dx <= ri; ++dx)
            {
                float d = static_cast<float>(dx * dx + dz * dz) / (r * r) + static_cast<float>(dy * dy) / (ry * ry);
                if (d > 1.0f + 0.25f * (HashF(h, bx + dx, by + dy, bz + dz) - 0.5f)) continue;
                w.Leaf(bx + dx, by + dy, bz + dz, PickLeaf(pal, h, bx + dx, by + dy, bz + dz));
            }
}

void PlaceBigOak(Writer& w, int x, int y, int z, uint32_t h, const LeafPal& pal, BlockId log = BlockId::OakLog)
{
    int trunk = 8 + static_cast<int>(Hash32(h ^ 0xB16) % 4);
    int top = y + trunk - 1;
    int branches = 3 + static_cast<int>(Hash32(h ^ 0xB2A) % 3);
    for (int b = 0; b < branches; ++b)
    {
        float a = Hash01(HashInts(h, b, 1)) * 2.0f * PI;
        int len = 2 + static_cast<int>(Hash32(HashInts(h, b, 2)) % 2);
        int by = y + trunk / 2 + static_cast<int>(Hash32(HashInts(h, b, 3)) % static_cast<uint32_t>(trunk / 2));
        int ex = x, ez = z, ey = by;
        for (int t = 1; t <= len; ++t)
        {
            ex = x + static_cast<int>(std::lround(std::cos(a) * t));
            ez = z + static_cast<int>(std::lround(std::sin(a) * t));
            ey = by + t / 2;
            w.Log(ex, ey, ez, log);
        }
        LeafBlob(w, ex + 0.5f, ey + 1.0f, ez + 0.5f, 2.2f, 1.6f, h + b, pal);
    }
    LeafBlob(w, x + 0.5f, top + 1.0f, z + 0.5f, 2.8f, 2.0f, h ^ 0x70B, pal);
    for (int yy = y; yy <= top; ++yy) w.Log(x, yy, z, log);
    w.Ground(x, y - 1, z);
}

void PlaceSpruce(Writer& w, int x, int y, int z, uint32_t h)
{
    int trunk = 7 + static_cast<int>(Hash32(h ^ 0x5B) % 5);
    if (Hash01(Hash32(h ^ 0x5C)) < 0.15f) trunk += 4;
    int top = y + trunk - 1;
    int leafStart = y + 1 + static_cast<int>(Hash32(h ^ 0x5D) % 2);
    w.Leaf(x, top + 1, z, BlockId::SpruceLeaves);
    int r = 1, maxR = 2;
    for (int yy = top; yy >= leafStart; --yy)
    {
        float lim = static_cast<float>(r * r) + 0.5f * static_cast<float>(r);
        for (int dz = -r; dz <= r; ++dz)
            for (int dx = -r; dx <= r; ++dx)
                if (static_cast<float>(dx * dx + dz * dz) <= lim) w.Leaf(x + dx, yy, z + dz, BlockId::SpruceLeaves);
        if (yy == top) continue; // the tip layer stays small
        if (++r > maxR)
        {
            r = std::max(1, maxR - 1);
            maxR = std::min(maxR + 1, 3);
        }
    }
    for (int yy = y; yy <= top; ++yy) w.Log(x, yy, z, BlockId::SpruceLog);
    w.Ground(x, y - 1, z);
}

// Tall layered conifer (15-19 blocks, widening to radius 4) with a ragged tier edge.
void PlaceGiantSpruce(Writer& w, int x, int y, int z, uint32_t h)
{
    int trunk = 15 + static_cast<int>(Hash32(h ^ 0x5E) % 5);
    int top = y + trunk - 1;
    int leafStart = y + 4 + static_cast<int>(Hash32(h ^ 0x5F) % 2);
    w.Leaf(x, top + 1, z, BlockId::SpruceLeaves);
    for (int yy = top; yy >= leafStart; --yy)
    {
        int k = top - yy;
        int r = std::min(4, 1 + k / 3);
        if (k % 3 == 2 && r > 1) r -= 1; // tier step
        float lim = static_cast<float>(r * r) + 0.5f * static_cast<float>(r);
        for (int dz = -r; dz <= r; ++dz)
            for (int dx = -r; dx <= r; ++dx)
            {
                float d2 = static_cast<float>(dx * dx + dz * dz);
                if (d2 > lim || (d2 > lim - 1.0f && r > 2 && HashF(h, dx, yy - y, dz) < 0.35f)) continue;
                w.Leaf(x + dx, yy, z + dz, BlockId::SpruceLeaves);
            }
    }
    for (int yy = y; yy <= top; ++yy) w.Log(x, yy, z, BlockId::SpruceLog);
    w.Ground(x, y - 1, z);
}

// Round-crowned tree with a big canopy and two side lobes (maples).
void PlaceRoundTree(Writer& w, int x, int y, int z, uint32_t h, BlockId log, const LeafPal& pal, int trunkMin, int trunkMax,
                    float radius)
{
    int trunk = trunkMin + static_cast<int>(Hash32(h ^ 0x52) % static_cast<uint32_t>(trunkMax - trunkMin + 1));
    int top = y + trunk - 1;
    LeafBlob(w, x + 0.5f, top + 1.0f, z + 0.5f, radius, 2.4f, h ^ 0x3A, pal);
    for (int b = 0; b < 2; ++b)
    {
        float a = Hash01(HashInts(h, b, 11)) * 2.0f * PI;
        int ox = static_cast<int>(std::lround(std::cos(a) * 2.0f)), oz = static_cast<int>(std::lround(std::sin(a) * 2.0f));
        w.Log(x + ox / 2, top - 1, z + oz / 2, log); // short limb under the lobe
        LeafBlob(w, x + ox + 0.5f, top - 0.5f, z + oz + 0.5f, 2.2f, 1.7f, h + b, pal);
    }
    for (int yy = y; yy <= top; ++yy) w.Log(x, yy, z, log);
    w.Ground(x, y - 1, z);
}

// Cherry: short trunk that forks into 2-3 limbs, each carrying a pink cloud, plus a wide crown.
void PlaceCherry(Writer& w, int x, int y, int z, uint32_t h)
{
    const LeafPal pal = PalOf(BlockId::CherryLeaves);
    int trunk = 4 + static_cast<int>(Hash32(h ^ 0x53) % 3);
    int forkY = y + trunk - 2, top = y + trunk - 1;
    int limbs = 2 + static_cast<int>(Hash32(h ^ 0x54) % 2);
    float a0 = Hash01(Hash32(h ^ 0x55)) * 2.0f * PI;
    for (int b = 0; b < limbs; ++b)
    {
        float a = a0 + static_cast<float>(b) * 2.0f * PI / static_cast<float>(limbs) + 0.5f * (HashF(h, b, 7, 7) - 0.5f);
        int ex = x, ez = z, ey = forkY;
        for (int t = 1; t <= 2; ++t)
        {
            ex = x + static_cast<int>(std::lround(std::cos(a) * t));
            ez = z + static_cast<int>(std::lround(std::sin(a) * t));
            ey = forkY + t;
            w.Log(ex, ey, ez, BlockId::CherryLog);
        }
        LeafBlob(w, ex + 0.5f, ey + 1.0f, ez + 0.5f, 2.6f, 1.8f, h + b, pal);
    }
    LeafBlob(w, x + 0.5f, top + 1.0f, z + 0.5f, 3.2f, 2.0f, h ^ 0xC4E, pal);
    for (int yy = y; yy <= top; ++yy) w.Log(x, yy, z, BlockId::CherryLog);
    w.Ground(x, y - 1, z);
}

// Willow: leaning-free trunk, a drooping dome and curtains of leaves / vines hanging from its rim.
void PlaceWillow(Writer& w, int x, int y, int z, uint32_t h)
{
    const LeafPal pal = PalOf(BlockId::WillowLeaves);
    int trunk = 6 + static_cast<int>(Hash32(h ^ 0x56) % 3);
    int top = y + trunk - 1;
    LeafBlob(w, x + 0.5f, top + 1.0f, z + 0.5f, 3.3f, 1.8f, h ^ 0x57, pal);
    // A solid disc below the dome anchors the hanging strands (radius <= 3 keeps the tree within TREE_REACH).
    for (int dz = -3; dz <= 3; ++dz)
        for (int dx = -3; dx <= 3; ++dx)
        {
            int d2 = dx * dx + dz * dz;
            if (d2 > 11) continue;
            w.Leaf(x + dx, top, z + dz, BlockId::WillowLeaves);
            if (d2 < 6) continue;
            uint32_t sh = HashInts(h, dx, dz, 0xC0);
            if (Hash01(sh) >= 0.36f) continue;
            int len = 2 + static_cast<int>((sh >> 8) % 5);
            for (int k = 1; k <= len; ++k)
            {
                int sx = x + dx, sy = top - k, sz = z + dz;
                if (w.In(sx, sy, sz))
                {
                    BlockId b = w.Get(sx, sy, sz);
                    if (b != BlockId::Air && !IsPlant(b)) break; // the column ends at whatever solid / water is below
                }
                w.Leaf(sx, sy, sz, (k == len && Hash01(sh >> 3) < 0.6f) ? BlockId::Vines : BlockId::WillowLeaves);
            }
        }
    for (int yy = y; yy <= top; ++yy) w.Log(x, yy, z, BlockId::OakLog);
    w.Ground(x, y - 1, z);
}

// Acacia: a trunk that bends sideways twice and ends in a flat umbrella canopy; sometimes a second limb.
void PlaceAcacia(Writer& w, int x, int y, int z, uint32_t h)
{
    const LeafPal pal = PalOf(BlockId::AcaciaLeaves);
    int trunk = 5 + static_cast<int>(Hash32(h ^ 0x58) % 3);
    int dir = static_cast<int>(Hash32(h ^ 0x59) % 4);
    int bendAt = 3 + static_cast<int>(Hash32(h ^ 0x5A) % 2);
    int cx = x, cz = z;
    for (int k = 0; k < trunk; ++k)
    {
        if (k >= bendAt && (k - bendAt) % 2 == 0)
        {
            cx += DX4[dir];
            cz += DZ4[dir];
        }
        w.Log(cx, y + k, cz, BlockId::AcaciaLog);
    }
    int top = y + trunk - 1;
    for (int dz = -3; dz <= 3; ++dz)
        for (int dx = -3; dx <= 3; ++dx)
        {
            int d2 = dx * dx + dz * dz;
            if (d2 <= 8) w.Leaf(cx + dx, top + 1, cz + dz, BlockId::AcaciaLeaves);
            if (d2 <= 4) w.Leaf(cx + dx, top + 2, cz + dz, BlockId::AcaciaLeaves);
            if (d2 <= 8 && d2 > 4 && HashF(h, dx, dz, 0xAC) < 0.5f) w.Leaf(cx + dx, top, cz + dz, BlockId::AcaciaLeaves);
        }
    if (Hash01(Hash32(h ^ 0x5B1)) < 0.45f) // second, lower limb the other way
    {
        int d2dir = dir ^ 1;
        int bx = x, bz = z, by = y + bendAt;
        for (int t = 1; t <= 2; ++t)
        {
            bx += DX4[d2dir];
            bz += DZ4[d2dir];
            by += 1;
            w.Log(bx, by, bz, BlockId::AcaciaLog);
        }
        for (int dz = -2; dz <= 2; ++dz)
            for (int dx = -2; dx <= 2; ++dx)
                if (dx * dx + dz * dz <= 5) w.Leaf(bx + dx, by + 1, bz + dz, BlockId::AcaciaLeaves);
    }
    w.Ground(x, y - 1, z);
}

// Palm: a slender trunk that leans once, topped by eight drooping fronds (reach 4).
void PlacePalm(Writer& w, int x, int y, int z, uint32_t h)
{
    const int trunk = 5 + static_cast<int>(Hash32(h ^ 0x9A1) % 4);
    const int dir = static_cast<int>(Hash32(h ^ 0x9A2) % 4);
    const bool lean = Hash01(Hash32(h ^ 0x9A3)) < 0.7f;
    int cx = x, cz = z;
    for (int k = 0; k < trunk; ++k)
    {
        if (lean && k == trunk / 2 + 1)
        {
            cx += DX4[dir];
            cz += DZ4[dir];
        }
        w.Log(cx, y + k, cz, BlockId::PalmLog);
    }
    const int top = y + trunk;
    w.Leaf(cx, top, cz, BlockId::PalmLeaves);
    w.Leaf(cx, top + 1, cz, BlockId::PalmLeaves);
    static const int FX[8] = {1, -1, 0, 0, 1, 1, -1, -1};
    static const int FZ[8] = {0, 0, 1, -1, 1, -1, 1, -1};
    for (int f = 0; f < 8; ++f)
    {
        const bool diag = f >= 4;
        const int len = diag ? 2 : 3;
        for (int t = 1; t <= len; ++t)
        {
            const int fy = t < len ? top : top - 1; // the frond tip droops
            w.Leaf(cx + FX[f] * t, fy, cz + FZ[f] * t, BlockId::PalmLeaves);
        }
        if (!diag && HashF(h, f, 1, 0x9A4) < 0.5f) w.Leaf(cx + FX[f] * 4, top - 2, cz + FZ[f] * 4, BlockId::PalmLeaves);
    }
    w.Ground(x, y - 1, z);
}

// Vines hanging from (x, yTop, z) downwards, 1..maxLen blocks, into empty air only.
void HangVines(Writer& w, int x, int yTop, int z, int maxLen, uint32_t h)
{
    const int len = 1 + static_cast<int>(Hash32(h) % static_cast<uint32_t>(maxLen));
    for (int k = 0; k < len; ++k)
    {
        if (w.In(x, yTop - k, z) && w.Get(x, yTop - k, z) != BlockId::Air) break;
        w.Plant(x, yTop - k, z, BlockId::Vines);
    }
}

// Jungle tree: tall bare trunk, a broad crown, often a side limb with its own cloud, vines hanging off the crown.
void PlaceJungleTree(Writer& w, int x, int y, int z, uint32_t h)
{
    const LeafPal pal = PalOf(BlockId::JungleLeaves);
    const int trunk = 7 + static_cast<int>(Hash32(h ^ 0x1A1) % 6);
    const int top = y + trunk - 1;
    LeafBlob(w, x + 0.5f, top + 1.0f, z + 0.5f, 3.0f, 1.8f, h ^ 0x1A2, pal);
    if (Hash01(Hash32(h ^ 0x1A3)) < 0.6f)
    {
        const int d = static_cast<int>(Hash32(h ^ 0x1A4) % 4);
        const int ly = y + trunk / 2;
        w.Log(x + DX4[d], ly, z + DZ4[d], BlockId::JungleLog);
        w.Log(x + 2 * DX4[d], ly + 1, z + 2 * DZ4[d], BlockId::JungleLog);
        LeafBlob(w, x + 2 * DX4[d] + 0.5f, ly + 2.0f, z + 2 * DZ4[d] + 0.5f, 1.9f, 1.2f, h ^ 0x1A5, pal);
    }
    for (int yy = y; yy <= top; ++yy) w.Log(x, yy, z, BlockId::JungleLog);
    for (int dz = -2; dz <= 2; ++dz)
        for (int dx = -2; dx <= 2; ++dx)
        {
            const int d2 = dx * dx + dz * dz;
            if (d2 < 2 || d2 > 6 || HashF(h, dx, dz, 0x1A6) >= 0.4f) continue;
            HangVines(w, x + dx, top - 1, z + dz, 6, HashInts(h, dx, dz, 0x1A7));
        }
    w.Ground(x, y - 1, z);
}

// Low leafy shrub on a stub of log (jungle undergrowth).
void PlaceShrub(Writer& w, int x, int y, int z, uint32_t h, BlockId log, BlockId leaves)
{
    LeafBlob(w, x + 0.5f, y + 1.0f, z + 0.5f, 1.8f, 1.3f, h ^ 0x5B5, PalOf(leaves));
    w.Log(x, y, z, log);
    w.Ground(x, y - 1, z);
}

// Mangrove: arched prop roots lift the trunk out of the mud; a wide flat crown trailing vines.
void PlaceMangrove(Writer& w, int x, int y, int z, uint32_t h)
{
    const int lift = 2 + static_cast<int>(Hash32(h ^ 0x3A1) % 2);
    for (int d = 0; d < 4; ++d)
    {
        // Root: down to the ground two columns out, up to the trunk base one column out.
        w.Log(x + 2 * DX4[d], y, z + 2 * DZ4[d], BlockId::MangroveRoots);
        for (int k = 0; k < lift; ++k) w.Log(x + DX4[d], y + k, z + DZ4[d], BlockId::MangroveRoots);
    }
    for (int k = 0; k < lift; ++k) w.Log(x, y + k, z, BlockId::MangroveRoots);
    const int trunk = 4 + static_cast<int>(Hash32(h ^ 0x3A2) % 3);
    const int top = y + lift + trunk - 1;
    LeafBlob(w, x + 0.5f, top + 1.0f, z + 0.5f, 3.1f, 1.4f, h ^ 0x3A3, PalOf(BlockId::OakLeaves));
    for (int yy = y + lift; yy <= top; ++yy) w.Log(x, yy, z, BlockId::OakLog);
    for (int dz = -2; dz <= 2; ++dz)
        for (int dx = -2; dx <= 2; ++dx)
            if ((dx || dz) && HashF(h, dx, dz, 0x3A4) < 0.35f) HangVines(w, x + dx, top - 1, z + dz, 4, HashInts(h, dx, dz, 0x3A5));
    w.Ground(x, y - 1, z);
}

// Giant tree: a 2x2 trunk (columns x..x+1, z..z+1) 16-23 blocks tall with buttress roots, four or five rising
// limbs carrying leaf clouds and a broad crown; jungle giants trail long vines. Reach GIANT_REACH from (x, z).
void PlaceGiantTree(Writer& w, int x, int y, int z, uint32_t h, bool jungle)
{
    const BlockId log = jungle ? BlockId::JungleLog : BlockId::OakLog;
    const LeafPal pal = PalOf(jungle ? BlockId::JungleLeaves : BlockId::OakLeaves);
    const int T = 16 + static_cast<int>(Hash32(h ^ 0x61A) % 8);
    const int top = y + T - 1;
    const float fx = static_cast<float>(x) + 1.0f, fz = static_cast<float>(z) + 1.0f;
    // Buttress roots: from one of the two trunk columns on each side, 1-2 blocks out.
    for (int d = 0; d < 4; ++d)
    {
        const int s = static_cast<int>(HashInts(h, d, 0x61B) & 1);
        const int bx = DX4[d] > 0 ? x + 1 : (DX4[d] < 0 ? x : x + s);
        const int bz = DZ4[d] > 0 ? z + 1 : (DZ4[d] < 0 ? z : z + s);
        const int len = 1 + static_cast<int>((HashInts(h, d, 0x61C) >> 4) % 2);
        for (int k = 1; k <= len; ++k)
            for (int yy = y; yy <= y + len - k; ++yy) w.Log(bx + DX4[d] * k, yy, bz + DZ4[d] * k, log);
    }
    const int limbs = 4 + static_cast<int>(Hash32(h ^ 0x61D) % 2);
    const float a0 = Hash01(Hash32(h ^ 0x61E)) * 2.0f * PI;
    for (int b = 0; b < limbs; ++b)
    {
        const float a = a0 + static_cast<float>(b) * 2.0f * PI / static_cast<float>(limbs) + 0.6f * (HashF(h, b, 5, 0x61F) - 0.5f);
        const int by = y + T / 2 + 1 + (b * (T / 2 - 3)) / limbs;
        int ex = x, ey = by, ez = z;
        for (int t = 1; t <= 3; ++t)
        {
            ex = static_cast<int>(std::floor(fx + std::cos(a) * static_cast<float>(t)));
            ez = static_cast<int>(std::floor(fz + std::sin(a) * static_cast<float>(t)));
            ey = by + (t + 1) / 2;
            w.Log(ex, ey, ez, log);
        }
        LeafBlob(w, ex + 0.5f, ey + 1.0f, ez + 0.5f, 2.6f, 1.7f, h + static_cast<uint32_t>(b) * 7919u, pal);
        if (jungle)
            for (int v = 0; v < 5; ++v)
            {
                const uint32_t vh = HashInts(h, b, v, 0x620);
                HangVines(w, ex - 2 + static_cast<int>(vh % 5), ey - 1, ez - 2 + static_cast<int>((vh >> 4) % 5), 8, vh >> 8);
            }
    }
    LeafBlob(w, fx, top + 1.5f, fz, 3.8f, 2.4f, h ^ 0x621, pal);
    for (int yy = y; yy <= top; ++yy)
        for (int k = 0; k < 4; ++k) w.Log(x + (k & 1), yy, z + (k >> 1), log);
    for (int k = 0; k < 4; ++k) w.Ground(x + (k & 1), y - 1, z + (k >> 1));
}

// The natural tree of a biome (shared by the tree scatter and by structures planting trees).
void PlaceBiomeTree(Writer& w, int x, int y, int z, Biome biome, uint32_t h)
{
    static const LeafPal oakPal = PalOf(BlockId::OakLeaves);
    static const LeafPal birchPal = PalOf(BlockId::BirchLeaves);
    const float r = Hash01(Hash32(h ^ 0x7E1));
    switch (biome)
    {
    case Biome::Forest:
        if (r < 0.3f)
            PlaceOakLike(w, x, y, z, h, BlockId::BirchLog, birchPal, 5, 7);
        else if (r < 0.42f)
            PlaceBigOak(w, x, y, z, h, oakPal);
        else
            PlaceOakLike(w, x, y, z, h, BlockId::OakLog, oakPal, 4, 6);
        break;
    case Biome::BirchForest:
        if (r < 0.85f)
            PlaceOakLike(w, x, y, z, h, BlockId::BirchLog, birchPal, 5, 7);
        else
            PlaceOakLike(w, x, y, z, h, BlockId::OakLog, oakPal, 4, 6);
        break;
    case Biome::Plains:
        if (r < 0.3f)
            PlaceBigOak(w, x, y, z, h, oakPal);
        else
            PlaceOakLike(w, x, y, z, h, BlockId::OakLog, oakPal, 4, 6);
        break;
    case Biome::FlowerMeadow:
        if (r < 0.5f)
            PlaceOakLike(w, x, y, z, h, BlockId::BirchLog, birchPal, 5, 7);
        else
            PlaceOakLike(w, x, y, z, h, BlockId::OakLog, oakPal, 4, 6);
        break;
    case Biome::CherryGrove: PlaceCherry(w, x, y, z, h); break;
    case Biome::AutumnForest:
    {
        const LeafPal maple = MaplePal(h);
        if (r < 0.2f)
            PlaceBigOak(w, x, y, z, h, maple);
        else if (r < 0.6f)
            PlaceRoundTree(w, x, y, z, h, BlockId::OakLog, maple, 5, 7, 3.2f);
        else if (r < 0.85f)
            PlaceOakLike(w, x, y, z, h, BlockId::OakLog, maple, 4, 6);
        else
            PlaceOakLike(w, x, y, z, h, BlockId::BirchLog, PalOf(BlockId::MapleLeavesYellow), 5, 7);
        break;
    }
    case Biome::Swamp:
        if (r < 0.3f)
            PlaceMangrove(w, x, y, z, h);
        else if (r < 0.65f)
            PlaceWillow(w, x, y, z, h);
        else
            PlaceOakLike(w, x, y, z, h, BlockId::OakLog, oakPal, 4, 6, true);
        break;
    case Biome::Savanna: PlaceAcacia(w, x, y, z, h); break;
    case Biome::Jungle:
        if (r < 0.25f)
            PlaceShrub(w, x, y, z, h, BlockId::JungleLog, BlockId::JungleLeaves);
        else
            PlaceJungleTree(w, x, y, z, h);
        break;
    case Biome::BambooJungle:
        if (r < 0.6f)
            PlaceShrub(w, x, y, z, h, BlockId::JungleLog, BlockId::JungleLeaves);
        else
            PlaceJungleTree(w, x, y, z, h);
        break;
    case Biome::Beach:
    case Biome::Desert: PlacePalm(w, x, y, z, h); break;
    case Biome::Taiga:
    case Biome::SnowyTaiga:
        if (r < 0.1f)
            PlaceGiantSpruce(w, x, y, z, h);
        else
            PlaceSpruce(w, x, y, z, h);
        break;
    default: PlaceSpruce(w, x, y, z, h); break;
    }
}
} // namespace

void WorldGen::Impl::PlaceTree(Chunk& chunk, int x, int y, int z, Biome biome, uint32_t hash) const
{
    Writer w{chunk, chunk.WorldX(), chunk.WorldZ()};
    PlaceBiomeTree(w, x, y, z, biome, hash);
}

// =============================================================================================
// Chunk generation
// =============================================================================================
void WorldGen::Impl::Generate(Chunk& chunk) const
{
    const ChunkCoord cc = chunk.coord;
    const int x0 = chunk.WorldX(), z0 = chunk.WorldZ();
    chunk.blocks.fill(BlockId::Air);
    chunk.meta.fill(0);

    // ---- Terrain columns for the chunk plus a border (features reaching in, slopes) ----
    LakeCache lakes;
    std::vector<ColumnSample> cols(GRID * GRID);
    for (int lz = -PAD; lz < CHUNK_SIZE_Z + PAD; ++lz)
        for (int lx = -PAD; lx < CHUNK_SIZE_X + PAD; ++lx)
            cols[(lz + PAD) * GRID + lx + PAD] = Sample(x0 + lx, z0 + lz, lakes);
    auto C = [&](int lx, int lz) -> ColumnSample& { return cols[(lz + PAD) * GRID + lx + PAD]; };
    auto inPad = [](int lx, int lz) { return lx >= -PAD && lx < CHUNK_SIZE_X + PAD && lz >= -PAD && lz < CHUNK_SIZE_Z + PAD; };
    // Structures reaching this chunk (or close enough that natural features must keep clear of them).
    surface::PlanList plans;
    layout->Query(x0 - 24, z0 - 24, x0 + CHUNK_SIZE_X + 23, z0 + CHUNK_SIZE_Z + 23, 0, plans);
    auto cleared = [&](int x, int z, int pad) {
        for (const surface::PlanPtr& p : plans)
            if (p->InClear(x, z, pad)) return true;
        return false;
    };
    auto inChunk = [](int lx, int lz) { return lx >= 0 && lx < CHUNK_SIZE_X && lz >= 0 && lz < CHUNK_SIZE_Z; };

    // ---- Water features reaching the padded area: the buckets of the 3x3 chunks around this one ----
    std::vector<std::pair<ChunkCoord, std::shared_ptr<FeatureEntry>>> entries;
    std::vector<const WaterFeature*> feats;
    for (int dz = -1; dz <= 1; ++dz)
        for (int dx = -1; dx <= 1; ++dx)
        {
            const ChunkCoord n{cc.x + dx, cc.z + dz};
            const ChunkCoord cell{FloorDiv(n.x, FCELL_CHUNKS), FloorDiv(n.z, FCELL_CHUNKS)};
            const FeatureEntry* e = nullptr;
            for (const auto& en : entries)
                if (en.first == cell) e = en.second.get();
            if (!e)
            {
                entries.push_back({cell, Features(cell)});
                e = entries.back().second.get();
            }
            const WaterFeature& f =
                e->data.chunks[(n.z - cell.z * FCELL_CHUNKS) * FCELL_CHUNKS + (n.x - cell.x * FCELL_CHUNKS)];
            if (!f.mods.empty() || !f.water.empty()) feats.push_back(&f);
        }
    // Columns near feature water or mods: no trees, boulders or cacti there (solid blocks near a stream would
    // change where the water rules send it, so the pre-simulated water would no longer be a fixed point).
    constexpr int FOOTPRINT_R = 3;
    std::vector<uint8_t> footprint(GRID * GRID, 0);
    std::array<BlockId, CHUNK_SIZE_X * CHUNK_SIZE_Z> modTop;
    modTop.fill(BlockId::Air);
    auto markFootprint = [&](int x, int z) {
        for (int dz = -FOOTPRINT_R; dz <= FOOTPRINT_R; ++dz)
            for (int dx = -FOOTPRINT_R; dx <= FOOTPRINT_R; ++dx)
            {
                int lx = x - x0 + dx, lz = z - z0 + dz;
                if (inPad(lx, lz)) footprint[(lz + PAD) * GRID + lx + PAD] = 1;
            }
    };
    // Caves stay below the feature water around them (openings next to a stream would drain or divert it).
    constexpr int CAVE_GUARD_R = WaterRules::MAX_SLOPE_DISTANCE + 2;
    std::array<int, CHUNK_SIZE_X * CHUNK_SIZE_Z> caveCeil;
    caveCeil.fill(CHUNK_HEIGHT);
    for (const WaterFeature* f : feats)
        for (const WaterCell& w : f->water)
            for (int dz = -CAVE_GUARD_R; dz <= CAVE_GUARD_R; ++dz)
                for (int dx = -CAVE_GUARD_R; dx <= CAVE_GUARD_R; ++dx)
                {
                    int lx = w.x - x0 + dx, lz = w.z - z0 + dz;
                    if (inChunk(lx, lz)) caveCeil[lz * CHUNK_SIZE_X + lx] = std::min(caveCeil[lz * CHUNK_SIZE_X + lx], w.y - 2);
                }
    // Whether feature water lies within Chebyshev distance r of column (x, z) at a height in [yLo, yHi].
    // Solid blocks (trees, boulders, cacti) are only placed where no feature water could see them; the
    // feature buckets of the 3x3 neighbouring chunks cover r up to CHUNK_SIZE_X beyond this chunk.
    auto waterNear = [&](int x, int z, int r, int yLo, int yHi) {
        for (const WaterFeature* f : feats)
            for (const WaterCell& c : f->water)
                if (c.y >= yLo && c.y <= yHi && std::abs(c.x - x) <= r && std::abs(c.z - z) <= r) return true;
        return false;
    };
    constexpr int SEE_R = WaterRules::MAX_SLOPE_DISTANCE + 1; // how far the water rules look sideways
    for (const WaterFeature* f : feats)
    {
        for (const ColumnMod& m : f->mods)
        {
            int lx = m.x - x0, lz = m.z - z0;
            markFootprint(m.x, m.z);
            if (!inPad(lx, lz)) continue;
            ColumnSample& s = C(lx, lz);
            if (m.newH < s.height)
            {
                s.height = m.newH;
                if (inChunk(lx, lz)) modTop[lz * CHUNK_SIZE_X + lx] = m.top;
            }
        }
        for (const WaterCell& w : f->water) markFootprint(w.x, w.z);
    }

    // ---- Fill terrain ----
    int maxH = 0;
    for (int lz = 0; lz < CHUNK_SIZE_Z; ++lz)
        for (int lx = 0; lx < CHUNK_SIZE_X; ++lx)
        {
            const ColumnSample& s = C(lx, lz);
            const int H = s.height;
            int slope = 0;
            for (int d = 0; d < 4; ++d) slope = std::max(slope, std::abs(H - C(lx + DX4[d], lz + DZ4[d]).height));
            Surface surf = ChooseSurface(s, x0 + lx, z0 + lz, slope);
            BlockId mt = modTop[lz * CHUNK_SIZE_X + lx];
            if (mt != BlockId::Air)
            {
                surf.top = mt;
                if (surf.filler == BlockId::Snow || surf.filler == BlockId::Sand) surf.filler = BlockId::Dirt;
            }
            uint32_t bh = HashInts(seed, x0 + lx, z0 + lz, 0xBED);
            for (int y = 0; y <= H; ++y)
            {
                BlockId b = BlockId::Stone;
                int depth = H - y;
                if (depth == 0)
                    b = surf.top;
                else if (depth <= surf.fillerDepth)
                    b = surf.filler;
                else if (depth <= surf.fillerDepth + surf.underDepth)
                    b = surf.under;
                if (y == 0 || (y == 1 && (bh & 0xFF) < 166) || (y == 2 && ((bh >> 8) & 0xFF) < 77)) b = BlockId::Bedrock;
                chunk.blocks[ChunkIndex(lx, y, lz)] = b;
            }
            for (int y = H + 1; y <= s.waterTop; ++y)
                chunk.blocks[ChunkIndex(lx, y, lz)] = (s.frozen && y == s.waterTop) ? BlockId::Ice : BlockId::Water;
            maxH = std::max(maxH, H);
        }

    // ---- Caves: spaghetti tunnels, cheese caverns and cliff undercuts (3D noise on a coarse lattice,
    //      trilinearly interpolated; lattice is world-aligned so caves continue across chunks) ----
    {
        const int NY = maxH / 4 + 2;
        const int NXZ = 5;
        std::vector<float> fA(NXZ * NXZ * NY), fB(NXZ * NXZ * NY), fC(NXZ * NXZ * NY), fO(NXZ * NXZ * NY);
        auto FI = [&](int i, int j, int k) { return (j * NXZ + k) * NXZ + i; };
        for (int j = 0; j < NY; ++j)
            for (int k = 0; k < NXZ; ++k)
                for (int i = 0; i < NXZ; ++i)
                {
                    float wx = static_cast<float>(x0 + 4 * i), wy = static_cast<float>(4 * j), wz = static_cast<float>(z0 + 4 * k);
                    int fi = FI(i, j, k);
                    fA[fi] = nCaveA.Simplex3(wx / 56.0f, wy / 36.0f, wz / 56.0f);
                    fB[fi] = nCaveB.Simplex3(wx / 56.0f, wy / 36.0f, wz / 56.0f);
                    fC[fi] = wy < 72.0f ? nCheese.Fbm3(wx / 90.0f, wy / 48.0f, wz / 90.0f, 2) : -1.0f;
                    fO[fi] = nOver.Simplex3(wx / 28.0f, wy / 18.0f, wz / 28.0f);
                }
        std::vector<float> vA(NY), vB(NY), vC(NY), vO(NY);
        for (int lz = 0; lz < CHUNK_SIZE_Z; ++lz)
            for (int lx = 0; lx < CHUNK_SIZE_X; ++lx)
            {
                const ColumnSample& s = C(lx, lz);
                // Never within 3 blocks of the surface, nor near feature water.
                const int top = std::min(s.height - 4, caveCeil[lz * CHUNK_SIZE_X + lx] - 1);
                if (top < 5) continue;
                int i0 = lx >> 2, k0 = lz >> 2;
                float tx = static_cast<float>(lx & 3) * 0.25f, tz = static_cast<float>(lz & 3) * 0.25f;
                auto bilerp = [&](const std::vector<float>& f, int j) {
                    float a = Lerp(f[FI(i0, j, k0)], f[FI(i0 + 1, j, k0)], tx);
                    float b = Lerp(f[FI(i0, j, k0 + 1)], f[FI(i0 + 1, j, k0 + 1)], tx);
                    return Lerp(a, b, tz);
                };
                int jmax = std::min(NY - 1, top / 4 + 1);
                for (int j = 0; j <= jmax; ++j)
                {
                    vA[j] = bilerp(fA, j);
                    vB[j] = bilerp(fB, j);
                    vC[j] = bilerp(fC, j);
                    vO[j] = bilerp(fO, j);
                }
                const ColumnSample* nb[4];
                for (int d = 0; d < 4; ++d) nb[d] = &C(lx + DX4[d], lz + DZ4[d]);
                const bool undercut = s.mountain > 0.25f;
                for (int y = 5; y <= top; ++y)
                {
                    int j = y >> 2;
                    float ty = static_cast<float>(y & 3) * 0.25f;
                    float a = Lerp(vA[j], vA[j + 1], ty);
                    float b = Lerp(vB[j], vB[j + 1], ty);
                    bool carve = a * a + b * b < 0.0085f;
                    if (!carve && y < 64)
                    {
                        float c = Lerp(vC[j], vC[j + 1], ty);
                        carve = c > 0.42f + 0.006f * static_cast<float>(std::max(0, y - 24));
                    }
                    if (!carve && undercut && y > s.height - 24)
                        carve = Lerp(vO[j], vO[j + 1], ty) > 0.72f - 0.3f * s.mountain;
                    if (!carve) continue;
                    // Never open a cave next to static water (it would flood when the sim wakes up).
                    bool wet = false;
                    for (int d = 0; d < 4 && !wet; ++d) wet = y > nb[d]->height && y <= nb[d]->waterTop;
                    if (wet) continue;
                    BlockId& blk = chunk.blocks[ChunkIndex(lx, y, lz)];
                    if (blk != BlockId::Bedrock && blk != BlockId::Water) blk = BlockId::Air;
                }
            }
    }

    // ---- Ores ----
    {
        Rng rng(HashInts(seed, cc.x, cc.z, 0x0E5));
        auto veins = [&](BlockId ore, int count, int maxSize, int ymin, int ymax) {
            for (int v = 0; v < count; ++v)
            {
                float px = rng.Float() * 16.0f, py = static_cast<float>(ymin) + rng.Float() * static_cast<float>(ymax - ymin);
                float pz = rng.Float() * 16.0f;
                int n = rng.Range(maxSize / 2, maxSize);
                for (int s = 0; s < n; ++s)
                {
                    int bx = static_cast<int>(px), by = static_cast<int>(py), bz = static_cast<int>(pz);
                    for (int e = 0; e < 2; ++e)
                    {
                        int ex = bx + (e ? (static_cast<int>(rng.Next() & 1) * 2 - 1) : 0);
                        if (ex >= 0 && ex < 16 && bz >= 0 && bz < 16 && by > 0 && by < CHUNK_HEIGHT)
                        {
                            BlockId& blk = chunk.blocks[ChunkIndex(ex, by, bz)];
                            if (blk == BlockId::Stone) blk = ore;
                        }
                    }
                    px += rng.Float() * 2.0f - 1.0f;
                    py += rng.Float() * 1.4f - 0.7f;
                    pz += rng.Float() * 2.0f - 1.0f;
                }
            }
        };
        veins(BlockId::CoalOre, 20, 12, 5, std::min(140, maxH));
        veins(BlockId::IronOre, 10, 8, 5, 64);
        // Copper: common and shallow (the first metal); gold: rare and deep.
        veins(BlockId::CopperOre, 12, 9, 30, std::max(31, std::min(110, maxH)));
        veins(BlockId::GoldOre, 3, 6, 5, 32);
    }

    // ---- Feature water, and seal cave openings next to it ----
    for (const WaterFeature* f : feats)
        for (const WaterCell& w : f->water)
        {
            int lx = w.x - x0, lz = w.z - z0;
            if (inChunk(lx, lz)) chunk.Set(lx, w.y, lz, BlockId::Water, w.meta);
        }
    for (const WaterFeature* f : feats)
        for (const WaterCell& w : f->water)
        {
            int lx = w.x - x0, lz = w.z - z0;
            if (!inPad(lx, lz)) continue; // water in a neighbouring chunk may border this one
            const int nx[5] = {lx, lx + 1, lx - 1, lx, lx};
            const int ny[5] = {w.y - 1, w.y, w.y, w.y, w.y};
            const int nz[5] = {lz, lz, lz, lz + 1, lz - 1};
            for (int n = 0; n < 5; ++n)
            {
                if (!inChunk(nx[n], nz[n]) || ny[n] < 0) continue;
                BlockId& blk = chunk.blocks[ChunkIndex(nx[n], ny[n], nz[n])];
                if (blk == BlockId::Air && ny[n] <= C(nx[n], nz[n]).height) blk = BlockId::Stone;
            }
        }

    // ---- Cave decoration: moss patches, mushrooms and glowing mushrooms on cave floors. Plants are "open" cells for
    //      the water rules, and caves never reach feature water, so this cannot disturb the pre-simulated streams. ----
    for (int lz = 0; lz < CHUNK_SIZE_Z; ++lz)
        for (int lx = 0; lx < CHUNK_SIZE_X; ++lx)
        {
            const int yMax = std::min(C(lx, lz).height - 4, caveCeil[lz * CHUNK_SIZE_X + lx] - 1);
            for (int y = 6; y <= yMax; ++y)
            {
                if (chunk.Get(lx, y, lz) != BlockId::Air) continue;
                // Glow worms: threads of blue light hanging from the ceilings of deep caves.
                if (y < 50 && chunk.Get(lx, y + 1, lz) == BlockId::Stone)
                {
                    const uint32_t gh = HashInts(seed, x0 + lx, y, (z0 + lz) ^ 0x6A0);
                    const float clump = nPatch.Simplex2(static_cast<float>(x0 + lx) / 9.0f - 50.0f, static_cast<float>(z0 + lz + y) / 9.0f);
                    if (clump > 0.25f && Hash01(gh) < 0.22f)
                    {
                        const int len = 1 + static_cast<int>((gh >> 8) % 3);
                        for (int k = 0; k < len && chunk.Get(lx, y - k, lz) == BlockId::Air && y - k > 6; ++k)
                            chunk.Set(lx, y - k, lz, BlockId::GlowWorms);
                        continue;
                    }
                }
                BlockId below = chunk.Get(lx, y - 1, lz);
                if (below != BlockId::Stone && below != BlockId::MossyStone) continue;
                const int x = x0 + lx, z = z0 + lz;
                const uint32_t ch = HashInts(seed, x, y, z ^ 0xCA7E);
                if (below == BlockId::Stone &&
                    nPatch.Simplex2(static_cast<float>(x + y * 3) / 7.0f + 21.0f, static_cast<float>(z - y * 2) / 7.0f) > 0.3f)
                {
                    chunk.Set(lx, y - 1, lz, BlockId::MossyStone);
                    below = BlockId::MossyStone;
                }
                const bool mossy = below == BlockId::MossyStone;
                const float r = Hash01(ch);
                const float pGlow = (mossy ? 0.06f : 0.012f) * (y < 60 ? 1.5f : 0.6f);
                const float pShroom = mossy ? 0.08f : 0.02f;
                if (r < pGlow)
                    chunk.Set(lx, y, lz, BlockId::GlowMushroom);
                else if (r < pGlow + pShroom)
                    chunk.Set(lx, y, lz, Hash01(Hash32(ch)) < 0.5f ? BlockId::MushroomRed : BlockId::MushroomBrown);
            }
        }

    // ---- Trees (cross-chunk: candidates from the padded area, blocks clipped to this chunk) ----
    Writer w{chunk, x0, z0};
    auto slopeAt = [&](int lx, int lz) {
        int H = C(lx, lz).height, sl = 0;
        for (int d = 0; d < 4; ++d) sl = std::max(sl, std::abs(H - C(lx + DX4[d], lz + DZ4[d]).height));
        return sl;
    };
    auto treeGround = [](BlockId g, Biome b) {
        if (g == BlockId::Sand) return b == Biome::Beach || b == Biome::Desert; // palms
        return IsGrassy(g) || g == BlockId::SnowyGrass || g == BlockId::Dirt || g == BlockId::Mud;
    };
    for (int gz = FloorDiv(z0 - TREE_REACH, TREE_CELL); gz <= FloorDiv(z0 + 15 + TREE_REACH, TREE_CELL); ++gz)
        for (int gx = FloorDiv(x0 - TREE_REACH, TREE_CELL); gx <= FloorDiv(x0 + 15 + TREE_REACH, TREE_CELL); ++gx)
        {
            uint32_t h = HashInts(seed, gx, gz, 0x7EE5);
            int ox = gx * TREE_CELL + static_cast<int>(h % TREE_CELL);
            int oz = gz * TREE_CELL + static_cast<int>((h >> 8) % TREE_CELL);
            int lx = ox - x0, lz = oz - z0;
            if (lx < -TREE_REACH || lx > 15 + TREE_REACH || lz < -TREE_REACH || lz > 15 + TREE_REACH) continue;
            const ColumnSample& s = C(lx, lz);
            float density = TreeDensity(s, ox, oz);
            if (s.biome == Biome::Desert) // oasis palms around desert water
                for (int dz = -2; dz <= 2 && density == 0.0f; ++dz)
                    for (int dx = -2; dx <= 2; ++dx)
                        if (C(lx + dx, lz + dz).waterTop >= 0) density = 0.4f;
            if (Hash01(Hash32(h ^ 0xA53)) >= density) continue;
            // Swamp land lies right at sea level; elsewhere low banks stay treeless.
            if (s.waterTop >= 0 || s.height <= (s.biome == Biome::Swamp ? SEA_LEVEL : SEA_LEVEL + 1) || s.height > 200) continue;
            if (footprint[(lz + PAD) * GRID + lx + PAD] || cleared(ox, oz, TREE_REACH + 1)) continue;
            // Trunk from H+1, leaves from H+2 out to TREE_REACH, everything below H+21.
            if (waterNear(ox, oz, SEE_R, s.height + 1, s.height + 21) ||
                waterNear(ox, oz, TREE_REACH + SEE_R, s.height + 2, s.height + 21))
                continue;
            int slope = slopeAt(lx, lz);
            if (slope > 2) continue;
            if (!treeGround(ChooseSurface(s, ox, oz, slope).top, s.biome)) continue;
            PlaceBiomeTree(w, ox, s.height + 1, oz, s.biome, h);
        }

    // ---- Giant trees: ancient oaks in deep forests, towering jungle giants (2x2 trunks, same cross-chunk scheme) ----
    for (int gz = FloorDiv(z0 - GIANT_REACH, GIANT_CELL); gz <= FloorDiv(z0 + 15 + GIANT_REACH, GIANT_CELL); ++gz)
        for (int gx = FloorDiv(x0 - GIANT_REACH, GIANT_CELL); gx <= FloorDiv(x0 + 15 + GIANT_REACH, GIANT_CELL); ++gx)
        {
            const uint32_t h = HashInts(seed, gx, gz, 0x61A7);
            const int ox = gx * GIANT_CELL + 3 + static_cast<int>(h % (GIANT_CELL - 6));
            const int oz = gz * GIANT_CELL + 3 + static_cast<int>((h >> 8) % (GIANT_CELL - 6));
            const int lx = ox - x0, lz = oz - z0;
            if (lx < -GIANT_REACH || lx > 15 + GIANT_REACH || lz < -GIANT_REACH || lz > 15 + GIANT_REACH) continue;
            const ColumnSample& s = C(lx, lz);
            const float deep = 0.5f + 0.5f * nForest.Simplex2(static_cast<float>(ox) / 110.0f, static_cast<float>(oz) / 110.0f);
            float p = 0.0f;
            switch (s.biome)
            {
            case Biome::Forest: p = deep > 0.55f ? 0.4f : 0.1f; break;
            case Biome::AutumnForest: p = 0.1f; break;
            case Biome::Jungle: p = 0.55f; break;
            case Biome::BambooJungle: p = 0.1f; break;
            default: break;
            }
            if (Hash01(Hash32(h ^ 0x61B1)) >= p) continue;
            if (s.height <= SEA_LEVEL + 1 || s.height > 190 || cleared(ox, oz, GIANT_REACH + 1)) continue;
            bool ok = true;
            int minH = s.height;
            for (int k = 0; k < 4 && ok; ++k)
            {
                const int tlx = lx + (k & 1), tlz = lz + (k >> 1);
                const ColumnSample& t = C(tlx, tlz);
                ok = t.waterTop < 0 && std::abs(t.height - s.height) <= 1 && !footprint[(tlz + PAD) * GRID + tlx + PAD];
                minH = std::min(minH, t.height);
            }
            if (!ok || !treeGround(ChooseSurface(s, ox, oz, slopeAt(lx, lz)).top, Biome::Plains)) continue;
            if (waterNear(ox, oz, GIANT_REACH + SEE_R + 1, minH + 1, minH + 30)) continue;
            PlaceGiantTree(w, ox, minH + 1, oz, h, s.biome == Biome::Jungle || s.biome == Biome::BambooJungle);
        }

    // ---- Fallen logs: 3-5 oak logs lying along X or Z that follow the ground (all-or-nothing, decided from the
    //      padded columns so every chunk the log touches agrees) ----
    constexpr int LOG_CELL = 13;
    constexpr int LOG_REACH = 2;
    for (int gz = FloorDiv(z0 - LOG_REACH, LOG_CELL); gz <= FloorDiv(z0 + 15 + LOG_REACH, LOG_CELL); ++gz)
        for (int gx = FloorDiv(x0 - LOG_REACH, LOG_CELL); gx <= FloorDiv(x0 + 15 + LOG_REACH, LOG_CELL); ++gx)
        {
            uint32_t h = HashInts(seed, gx, gz, 0x106);
            int ox = gx * LOG_CELL + static_cast<int>(h % LOG_CELL);
            int oz = gz * LOG_CELL + static_cast<int>((h >> 8) % LOG_CELL);
            int lx = ox - x0, lz = oz - z0;
            if (lx < -LOG_REACH || lx > 15 + LOG_REACH || lz < -LOG_REACH || lz > 15 + LOG_REACH) continue;
            float p = 0.0f;
            switch (C(lx, lz).biome)
            {
            case Biome::Forest:
            case Biome::BirchForest:
            case Biome::Taiga:
            case Biome::Jungle:
            case Biome::Swamp: p = 0.3f; break;
            case Biome::AutumnForest: p = 0.35f; break;
            case Biome::CherryGrove: p = 0.15f; break;
            default: break;
            }
            if (Hash01(Hash32(h ^ 0xF01)) >= p) continue;
            const bool alongX = ((h >> 20) & 1) != 0;
            const int len = 3 + static_cast<int>((h >> 21) % 3);
            bool ok = true;
            int prevH = -1000;
            for (int i = 0; i < len && ok; ++i)
            {
                const int cx = ox + (alongX ? i - len / 2 : 0), cz = oz + (alongX ? 0 : i - len / 2);
                const int clx = cx - x0, clz = cz - z0;
                const ColumnSample& cs = C(clx, clz);
                const int sl = slopeAt(clx, clz);
                ok = cs.waterTop < 0 && cs.height >= (cs.biome == Biome::Swamp ? SEA_LEVEL : SEA_LEVEL + 2) &&
                     !footprint[(clz + PAD) * GRID + clx + PAD] && sl <= 2 && !cleared(cx, cz, 1) &&
                     treeGround(ChooseSurface(cs, cx, cz, sl).top, Biome::Plains) &&
                     std::abs(cs.height - prevH) <= 1 && !waterNear(cx, cz, SEE_R, cs.height + 1, cs.height + 3);
                prevH = cs.height;
            }
            if (!ok) continue;
            for (int i = 0; i < len; ++i)
            {
                const int cx = ox + (alongX ? i - len / 2 : 0), cz = oz + (alongX ? 0 : i - len / 2);
                const int gy = C(cx - x0, cz - z0).height + 1;
                w.Log(cx, gy, cz, alongX ? BlockId::FallenLogX : BlockId::FallenLogZ);
                if (Hash01(HashInts(h, i, 3)) < 0.3f)
                    w.Plant(cx, gy + 1, cz, Hash01(HashInts(h, i, 4)) < 0.5f ? BlockId::MushroomBrown : BlockId::MushroomRed);
            }
        }

    // ---- Boulders ----
    for (int gz = FloorDiv(z0 - BOULDER_REACH, BOULDER_CELL); gz <= FloorDiv(z0 + 15 + BOULDER_REACH, BOULDER_CELL); ++gz)
        for (int gx = FloorDiv(x0 - BOULDER_REACH, BOULDER_CELL); gx <= FloorDiv(x0 + 15 + BOULDER_REACH, BOULDER_CELL); ++gx)
        {
            uint32_t h = HashInts(seed, gx, gz, 0xB0D);
            int ox = gx * BOULDER_CELL + static_cast<int>(h % BOULDER_CELL);
            int oz = gz * BOULDER_CELL + static_cast<int>((h >> 8) % BOULDER_CELL);
            int lx = ox - x0, lz = oz - z0;
            if (lx < -BOULDER_REACH || lx > 15 + BOULDER_REACH || lz < -BOULDER_REACH || lz > 15 + BOULDER_REACH) continue;
            const ColumnSample& s = C(lx, lz);
            float p = 0.0f;
            switch (s.biome)
            {
            case Biome::Forest:
            case Biome::BirchForest:
            case Biome::Taiga:
            case Biome::SnowyTaiga:
            case Biome::AutumnForest:
            case Biome::Mountains: p = 0.35f; break;
            case Biome::Plains: p = 0.12f; break;
            case Biome::Savanna: p = 0.1f; break;
            default: break;
            }
            if (Hash01(Hash32(h ^ 0xB01)) >= p) continue;
            if (s.waterTop >= 0 || footprint[(lz + PAD) * GRID + lx + PAD] || slopeAt(lx, lz) > 3) continue;
            if (cleared(ox, oz, BOULDER_REACH + 1)) continue;
            if (waterNear(ox, oz, BOULDER_REACH + SEE_R, s.height + 1, s.height + BOULDER_REACH + 1)) continue;
            float r = 1.3f + 1.1f * Hash01(Hash32(h ^ 0xB02));
            float cy = static_cast<float>(s.height) + (r > 1.9f ? 0.6f : 1.0f);
            for (int dy = -BOULDER_REACH; dy <= BOULDER_REACH; ++dy)
                for (int dz = -BOULDER_REACH; dz <= BOULDER_REACH; ++dz)
                    for (int dx = -BOULDER_REACH; dx <= BOULDER_REACH; ++dx)
                    {
                        float fy = static_cast<float>(s.height + dy) + 0.5f - cy;
                        float d2 = static_cast<float>(dx * dx + dz * dz) + fy * fy * 1.3f;
                        float j = 0.6f * (HashF(h, ox + dx, s.height + dy, oz + dz) - 0.5f);
                        if (d2 > (r + j) * (r + j)) continue;
                        bool mossy = HashF(h ^ 0x3, ox + dx, s.height + dy, oz + dz) < 0.55f;
                        w.Rock(ox + dx, s.height + dy, oz + dz, mossy ? BlockId::MossyStone : BlockId::Cobblestone);
                    }
        }

    // ---- Ice spikes: tapering pillars of packed ice on the snowy plains ----
    for (int gz = FloorDiv(z0 - SPIKE_REACH, SPIKE_CELL); gz <= FloorDiv(z0 + 15 + SPIKE_REACH, SPIKE_CELL); ++gz)
        for (int gx = FloorDiv(x0 - SPIKE_REACH, SPIKE_CELL); gx <= FloorDiv(x0 + 15 + SPIKE_REACH, SPIKE_CELL); ++gx)
        {
            const uint32_t h = HashInts(seed, gx, gz, 0x1CE5);
            const int ox = gx * SPIKE_CELL + static_cast<int>(h % SPIKE_CELL);
            const int oz = gz * SPIKE_CELL + static_cast<int>((h >> 8) % SPIKE_CELL);
            const int lx = ox - x0, lz = oz - z0;
            if (lx < -SPIKE_REACH || lx > 15 + SPIKE_REACH || lz < -SPIKE_REACH || lz > 15 + SPIKE_REACH) continue;
            const ColumnSample& s = C(lx, lz);
            if (s.biome != Biome::SnowyPlains || Hash01(Hash32(h ^ 0x1CE)) >= 0.35f) continue;
            if (s.waterTop >= 0 || footprint[(lz + PAD) * GRID + lx + PAD] || slopeAt(lx, lz) > 2) continue;
            const int H = 5 + static_cast<int>((h >> 16) % 11);
            if (s.height + H > 220 || cleared(ox, oz, SPIKE_REACH + 1)) continue;
            if (waterNear(ox, oz, SPIKE_REACH + SEE_R, s.height + 1, s.height + H + 1)) continue;
            const float base = H > 10 ? 2.3f : 1.5f;
            for (int k = -1; k < H; ++k) // sunk one block into the ground
            {
                const float t = static_cast<float>(std::max(k, 0)) / static_cast<float>(H);
                const float rad = base * (1.0f - t) * (1.0f - t) + 0.45f;
                const int ri = std::min(SPIKE_REACH, static_cast<int>(rad));
                for (int dz = -ri; dz <= ri; ++dz)
                    for (int dx = -ri; dx <= ri; ++dx)
                        if (static_cast<float>(dx * dx + dz * dz) <= rad * rad)
                            w.Rock(ox + dx, s.height + 1 + k, oz + dz, BlockId::PackedIce);
            }
        }

    // ---- Ground cover (single column, this chunk only). Everything here is a cross plant or a flat quad, i.e. an
    //      "open" cell for the water rules, and only goes into empty air, so streams are never touched. ----
    // Bank column (top at y) with water within two columns that is at most one block below its top.
    auto nearWater = [&](int lx, int lz, int y) {
        for (int dz = -2; dz <= 2; ++dz)
            for (int dx = -2; dx <= 2; ++dx)
            {
                if (dx == 0 && dz == 0) continue;
                const ColumnSample& n = C(lx + dx, lz + dz);
                if (n.waterTop > n.height && n.waterTop >= y - 1) return true;
            }
        return false;
    };
    for (int lz = 0; lz < CHUNK_SIZE_Z; ++lz)
        for (int lx = 0; lx < CHUNK_SIZE_X; ++lx)
        {
            const ColumnSample& s = C(lx, lz);
            const int x = x0 + lx, z = z0 + lz;
            const float fx = static_cast<float>(x), fz = static_cast<float>(z);
            const uint32_t h = HashInts(seed, x, z, 0x9A55);
            const float r = Hash01(h);

            if (s.waterTop >= 0) // lily pads on calm lakes and swamp pools (never on flowing feature water)
            {
                const int wy = s.waterTop;
                if (s.frozen || wy - s.height < 1 || wy + 1 >= CHUNK_HEIGHT - 4) continue;
                // Coral reefs in warm shallow seas: coral replaces the sandy floor and grows up in knobbly heads.
                if (s.biome == Biome::Ocean && s.temperature > 0.15f && wy - s.height >= 2 && wy - s.height <= 10)
                {
                    const float reef = nPatch.Simplex2(fx / 15.0f - 120.0f, fz / 15.0f + 75.0f);
                    const BlockId floor = chunk.Get(lx, s.height, lz);
                    if (reef > 0.05f && r < 0.6f && (floor == BlockId::Sand || floor == BlockId::Clay || floor == BlockId::Gravel))
                    {
                        static const BlockId corals[3] = {BlockId::CoralPink, BlockId::CoralOrange, BlockId::CoralBlue};
                        const float kind = nPatch.Simplex2(fx / 6.0f + 33.0f, fz / 6.0f - 71.0f);
                        int idx = std::clamp(static_cast<int>((0.5f + 0.5f * kind) * 3.0f), 0, 2);
                        if (Hash01(Hash32(h ^ 0xC07)) < 0.2f) idx = static_cast<int>((h >> 20) % 3);
                        chunk.Set(lx, s.height, lz, corals[idx]);
                        const int heads = r < 0.12f ? 2 : (r < 0.3f ? 1 : 0);
                        for (int k = 1; k <= heads && wy - (s.height + k) >= 1; ++k)
                            if (chunk.Get(lx, s.height + k, lz) == BlockId::Water) chunk.Set(lx, s.height + k, lz, corals[idx]);
                    }
                    continue;
                }
                if (s.biome != Biome::Lake && s.biome != Biome::Swamp) continue;
                if (chunk.Get(lx, wy, lz) != BlockId::Water || chunk.GetMeta(lx, wy, lz) != 0 ||
                    chunk.Get(lx, wy + 1, lz) != BlockId::Air)
                    continue;
                float patch = nPatch.Simplex2(fx / 13.0f + 70.0f, fz / 13.0f - 20.0f);
                float p = patch > 0.2f ? (s.biome == Biome::Swamp ? 0.3f : 0.2f) : 0.01f;
                if (r < p) chunk.Set(lx, wy + 1, lz, BlockId::LilyPad);
                continue;
            }

            const int y = s.height + 1;
            if (y >= CHUNK_HEIGHT - 4 || chunk.Get(lx, y, lz) != BlockId::Air) continue;
            const BlockId top = chunk.Get(lx, s.height, lz);
            auto put = [&](BlockId b) { chunk.Set(lx, y, lz, b); };
            const bool grassy = IsGrassy(top);

            // Reed beds on river / lake / swamp banks.
            if ((grassy || top == BlockId::Sand || top == BlockId::Mud || top == BlockId::Dirt || top == BlockId::Clay) &&
                s.biome != Biome::Beach)
            {
                float clump = nPatch.Simplex2(fx / 7.0f + 130.0f, fz / 7.0f + 31.0f);
                if (clump > -0.1f && r < (s.biome == Biome::Swamp ? 0.38f : 0.26f) && nearWater(lx, lz, s.height))
                {
                    const int n = 1 + static_cast<int>((h >> 12) % 3);
                    for (int k = 0; k < n; ++k)
                    {
                        if (chunk.Get(lx, y + k, lz) != BlockId::Air) break;
                        chunk.Set(lx, y + k, lz, k == n - 1 ? BlockId::ReedsTop : BlockId::Reeds);
                    }
                    continue;
                }
            }

            if (grassy)
            {
                const float forest01 = 0.5f + 0.5f * nForest.Simplex2(fx / 110.0f, fz / 110.0f); // dark, dense woods
                float pGrass = 0.1f, pFern = 0.0f, pBush = 0.0f, pMush = 0.0f;
                BlockId grassBlock = BlockId::TallGrass;
                bool flowers = true;
                switch (s.biome)
                {
                case Biome::Plains: pGrass = 0.32f; break;
                case Biome::FlowerMeadow: pGrass = 0.12f; break;
                case Biome::Forest:
                    pGrass = 0.18f;
                    pFern = 0.05f;
                    pBush = 0.015f;
                    pMush = 0.004f + 0.012f * forest01 * forest01;
                    break;
                case Biome::BirchForest:
                    pGrass = 0.22f;
                    pFern = 0.03f;
                    pBush = 0.012f;
                    pMush = 0.004f;
                    break;
                case Biome::Taiga:
                    pGrass = 0.12f;
                    pFern = 0.12f;
                    pBush = 0.02f;
                    pMush = 0.008f;
                    break;
                case Biome::Mountains:
                    pGrass = 0.08f;
                    pFern = 0.03f;
                    break;
                case Biome::CherryGrove:
                    pGrass = 0.08f;
                    pFern = 0.02f;
                    break;
                case Biome::AutumnForest:
                    pGrass = 0.08f;
                    pFern = 0.05f;
                    pBush = 0.03f;
                    pMush = 0.012f;
                    break;
                case Biome::Swamp:
                    pGrass = 0.25f;
                    pFern = 0.1f;
                    pBush = 0.03f;
                    pMush = 0.02f;
                    flowers = false;
                    break;
                case Biome::Jungle:
                case Biome::BambooJungle:
                {
                    // Bamboo thickets (dense in the bamboo jungle, a few stands in the jungle).
                    const float clump = nPatch.Simplex2(fx / 6.0f + 44.0f, fz / 6.0f - 12.0f);
                    const float pBamboo = s.biome == Biome::BambooJungle ? (clump > 0.0f ? 0.45f : 0.05f) : (clump > 0.55f ? 0.2f : 0.0f);
                    if (Hash01(Hash32(h ^ 0xBA3)) < pBamboo)
                    {
                        const int n = 4 + static_cast<int>((h >> 16) % 9);
                        for (int k = 0; k < n && y + k < CHUNK_HEIGHT - 4 && chunk.Get(lx, y + k, lz) == BlockId::Air; ++k)
                            chunk.Set(lx, y + k, lz, BlockId::Bamboo);
                        continue;
                    }
                    pGrass = 0.3f;
                    pFern = 0.22f;
                    pBush = 0.05f;
                    pMush = 0.004f;
                    break;
                }
                case Biome::Savanna:
                    grassBlock = BlockId::DryTallGrass;
                    pGrass = 0.42f;
                    flowers = false;
                    break;
                default: break;
                }
                const bool meadow = s.biome == Biome::FlowerMeadow;
                const float patch = nPatch.Simplex2(fx / 19.0f - 40.0f, fz / 19.0f);
                if (flowers && (meadow ? r < 0.3f + 0.25f * (0.5f + 0.5f * patch) : (patch > 0.4f && r < 0.16f)))
                {
                    // Flower type follows a clumpy field (one kind per patch), with some random strays.
                    static const BlockId kinds[6] = {BlockId::FlowerRed, BlockId::FlowerYellow, BlockId::Cornflower,
                                                     BlockId::Daisy,     BlockId::Allium,       BlockId::Tulip};
                    float n = nPatch.Simplex2(fx / 28.0f, fz / 28.0f + 90.0f);
                    int idx = std::clamp(static_cast<int>((0.5f + 0.5f * n) * 6.0f), 0, 5);
                    uint32_t fh = Hash32(h ^ 0xF1);
                    if (Hash01(fh) < (meadow ? 0.45f : 0.2f)) idx = static_cast<int>((fh >> 8) % 6);
                    put(kinds[idx]);
                }
                else if (s.biome == Biome::CherryGrove && Hash01(Hash32(h ^ 0x9E7)) < 0.2f + 0.2f * patch)
                    put(BlockId::PinkPetals);
                else if (r < pGrass)
                    put(grassBlock);
                else if (r < pGrass + pFern)
                    put(BlockId::Fern);
                else if (r < pGrass + pFern + pBush)
                    put(BlockId::Bush);
                else if (r < pGrass + pFern + pBush + pMush)
                    put(Hash01(Hash32(h ^ 0x3E)) < 0.5f ? BlockId::MushroomRed : BlockId::MushroomBrown);
            }
            else if (top == BlockId::Mud && s.biome == Biome::Swamp && r < 0.05f)
                put(Hash01(Hash32(h ^ 0x3E)) < 0.5f ? BlockId::MushroomRed : BlockId::MushroomBrown);
            else if (top == BlockId::Sand && s.biome == Biome::Desert && nearWater(lx, lz, s.height))
            {
                // Oasis: a ring of grass and ferns around desert water.
                chunk.Set(lx, s.height, lz, BlockId::Grass);
                if (r < 0.35f) put(BlockId::TallGrass);
                else if (r < 0.5f) put(BlockId::Fern);
            }
            else if (top == BlockId::Sand && s.biome == Biome::Desert && r < 0.006f &&
                     !footprint[(lz + PAD) * GRID + lx + PAD] && !cleared(x, z, 1) && !waterNear(x, z, SEE_R, y, y + 4))
            {
                bool clear = true;
                int height = 1 + static_cast<int>((h >> 12) % 3);
                for (int d = 0; d < 4 && clear; ++d)
                {
                    int nx = lx + DX4[d], nz = lz + DZ4[d];
                    if (!inChunk(nx, nz)) continue;
                    for (int k = 0; k < height; ++k)
                        if (chunk.Get(nx, y + k, nz) != BlockId::Air) clear = false;
                }
                if (clear)
                    for (int k = 0; k < height; ++k) chunk.Set(lx, y + k, lz, BlockId::Cactus);
            }
            else if ((top == BlockId::Sand || top == BlockId::Sandstone) && s.biome == Biome::Desert && r < 0.02f)
                put(BlockId::DeadBush);
            else if (top == BlockId::Sand && s.biome == Biome::Beach && r < 0.025f)
                put(BlockId::Seashells);
        }

    // ---- Vines hanging down cliff faces in wet biomes (many more next to waterfalls). The vine goes into the air
    //      cells of the low column next to the wall, hanging from the lip. ----
    for (int lz = 0; lz < CHUNK_SIZE_Z; ++lz)
        for (int lx = 0; lx < CHUNK_SIZE_X; ++lx)
        {
            const ColumnSample& s = C(lx, lz);
            if (s.waterTop >= 0 || cleared(x0 + lx, z0 + lz, 1)) continue;
            for (int d = 0; d < 4; ++d)
            {
                const int wlx = lx + DX4[d], wlz = lz + DZ4[d];
                const ColumnSample& wall = C(wlx, wlz);
                const int drop = wall.height - s.height;
                if (drop < 4 || wall.waterTop >= 0 || wall.height > 130 || wall.humidity < 0.0f) continue;
                switch (wall.biome)
                {
                case Biome::Forest:
                case Biome::BirchForest:
                case Biome::CherryGrove:
                case Biome::AutumnForest:
                case Biome::Swamp:
                case Biome::Taiga:
                case Biome::Jungle:
                case Biome::BambooJungle:
                case Biome::Mountains: break;
                default: continue;
                }
                const int wx = x0 + wlx, wz = z0 + wlz;
                const uint32_t vh = HashInts(seed, wx, wz, 0x71E5 + d);
                const float roll = Hash01(vh);
                if (roll >= 0.4f) continue;
                if (roll >= 0.06f && !waterNear(wx, wz, 10, wall.height - 30, wall.height + 4)) continue;
                const int len = 2 + static_cast<int>((vh >> 8) % static_cast<uint32_t>(std::min(8, drop - 1)));
                for (int k = 0; k < len; ++k)
                {
                    const int yy = wall.height - k;
                    if (yy <= s.height) break;
                    if (chunk.Get(lx, yy, lz) == BlockId::Air) chunk.Set(lx, yy, lz, BlockId::Vines);
                }
            }
        }

    // ---- Structures: villages, the player's home, monuments, rifts (each chunk writes its own part) ----
    for (const surface::PlanPtr& p : plans) surface::BuildIntoChunk(*p, chunk, *this);
}

// =============================================================================================
// Public API
// =============================================================================================
WorldGen::WorldGen(uint32_t seed) : m(std::make_unique<Impl>(seed)) {}
WorldGen::~WorldGen() = default;

void WorldGen::Generate(Chunk& chunk) const { m->Generate(chunk); }

ColumnSample WorldGen::SampleColumn(int x, int z) const
{
    LakeCache cache;
    return m->Sample(x, z, cache);
}

uint32_t WorldGen::Seed() const { return m->seed; }

Region BiomeToRegion(Biome b)
{
    switch (b)
    {
    case Biome::Ocean: return Region::Ocean;
    case Biome::Beach: return Region::Beach;
    case Biome::Plains: return Region::Plains;
    case Biome::Forest: return Region::Forest;
    case Biome::BirchForest: return Region::BirchForest;
    case Biome::Desert: return Region::Desert;
    case Biome::Taiga: return Region::Taiga;
    case Biome::SnowyTaiga: return Region::Snow;
    case Biome::Mountains: return Region::Mountains;
    case Biome::SnowyPeaks: return Region::SnowyPeaks;
    case Biome::River: return Region::River;
    case Biome::Lake: return Region::Lake;
    case Biome::CherryGrove: return Region::CherryGrove;
    case Biome::AutumnForest: return Region::AutumnForest;
    case Biome::FlowerMeadow: return Region::Meadow;
    case Biome::Swamp: return Region::Swamp;
    case Biome::Savanna: return Region::Savanna;
    case Biome::Jungle: return Region::Jungle;
    case Biome::BambooJungle: return Region::BambooJungle;
    case Biome::SnowyPlains: return Region::Snow;
    default: return Region::Plains;
    }
}

const char* WorldGen::BiomeName(int x, int z) const { return ::BiomeName(SampleColumn(x, z).biome); }

Region WorldGen::GetRegion(int x, int y, int z) const
{
    const ColumnSample s = SampleColumn(x, z);
    if (y < s.height - 10) return Region::Caves;
    return BiomeToRegion(s.biome);
}

void WorldGen::FindStructures(int minX, int minZ, int maxX, int maxZ, std::vector<StructureInfo>& out) const
{
    surface::PlanList plans;
    m->layout->Query(minX, minZ, maxX, maxZ, 0, plans);
    for (const surface::PlanPtr& p : plans)
    {
        const StructureInfo& info = p->info;
        if (info.maxX < minX || info.minX > maxX || info.maxZ < minZ || info.minZ > maxZ) continue;
        out.push_back(info);
    }
}

Vec3 WorldGen::FindArrival(int x, int z, bool) const
{
    // Search outward for a dry column; the caller refines the exact standing height once chunks load.
    for (int r = 0; r <= 64; r += 4)
        for (int dz = -r; dz <= r; dz += 4)
            for (int dx = -r; dx <= r; dx += 4)
            {
                const ColumnSample s = SampleColumn(x + dx, z + dz);
                if (s.waterTop < 0 && s.height > SEA_LEVEL)
                    return Vec3(x + dx + 0.5f, static_cast<float>(s.height + 1), z + dz + 0.5f);
            }
    const ColumnSample s = SampleColumn(x, z);
    return Vec3(x + 0.5f, static_cast<float>(std::max(s.height, s.waterTop) + 1), z + 0.5f);
}
