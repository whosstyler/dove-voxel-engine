// Surface structure layout: placement grids, site selection, caching, terraforming and per-chunk building.
#include "world/gen/surface/SurfaceStructures.h"

#include <algorithm>
#include <cmath>

#include "world/Noise.h"

namespace surface
{
namespace
{
// ---- Placement grids ----
constexpr int VILLAGE_GRID = 560;  // cell (0, 0) is centred on the origin
constexpr int VILLAGE_JITTER = 130;
constexpr int VILLAGE_HALF = 46;   // platform half size
constexpr int VILLAGE_BLEND = 16;
constexpr int VILLAGE_REACH = VILLAGE_JITTER + VILLAGE_HALF + VILLAGE_BLEND + 8;
constexpr int FIRST_VILLAGE_MAX = 150; // the first village lies within this distance of the origin
constexpr int HOME_HALF = 12;
constexpr int HOME_BLEND = 10;
constexpr int HOME_DIST = VILLAGE_HALF + VILLAGE_BLEND + HOME_HALF + HOME_BLEND + 6;
constexpr int RIFT_GRID = 800;     // cell (0, 0) is centred on the origin
constexpr int RIFT_JITTER = 250;
constexpr int RIFT_REACH = RIFT_JITTER + 30;
constexpr int MONUMENT_GRID = 250;
constexpr int MONUMENT_MARGIN = 34; // candidates stay this far inside their cell
constexpr int MONUMENT_BLEND = 10;
constexpr int MONUMENT_REACH = 34;

enum Kind : uint64_t
{
    K_VILLAGE = 1,
    K_HOME = 2,
    K_RIFT = 3,
    K_MONUMENT = 4
};

uint64_t Key(uint64_t kind, int gx, int gz)
{
    return (kind << 56) ^ (static_cast<uint64_t>(static_cast<uint32_t>(gx) & 0xFFFFFFF) << 28) ^
           static_cast<uint64_t>(static_cast<uint32_t>(gz) & 0xFFFFFFF);
}

bool IsWaterBiome(Biome b) { return b == Biome::Ocean || b == Biome::River || b == Biome::Lake; }

const char* PickName(const char* const* names, int n, uint32_t h) { return names[h % static_cast<uint32_t>(n)]; }

std::string VillageName(VillageTheme t, uint32_t h)
{
    static const char* meadow[] = {"Willowbrook", "Clover Hollow", "Honeymead", "Thistledown", "Bramblewick", "Applecross",
                                   "Fernwood Green", "Buttercup Vale"};
    static const char* cherry[] = {"Sakura Hollow", "Petalfall", "Blossom Ridge", "Hanami Glen", "Pinkwater", "Lanternbloom"};
    static const char* snow[] = {"Frostvale", "Pinecrest", "Snowmantle", "Hollyhearth", "Winterbrook", "Glimmerdrift"};
    static const char* beach[] = {"Seabreeze Cove", "Shellharbor", "Coral Bay", "Gullsong", "Saltmeadow", "Driftwood Point"};
    static const char* desert[] = {"Sunspire", "Dunewell", "Mirage Rest", "Amberwind", "Palmshade Oasis"};
    static const char* jungle[] = {"Fernhaven", "Canopy Rest", "Mossbloom", "Parrot's Perch", "Vinehollow"};
    switch (t)
    {
    case VillageTheme::Cherry: return PickName(cherry, 6, h);
    case VillageTheme::Snow: return PickName(snow, 6, h);
    case VillageTheme::Beach: return PickName(beach, 6, h);
    case VillageTheme::Desert: return PickName(desert, 5, h);
    case VillageTheme::Jungle: return PickName(jungle, 5, h);
    default: return PickName(meadow, 8, h);
    }
}

std::string MonumentName(StructureType t, uint32_t h)
{
    static const char* temple[] = {"Temple of the Dawn", "Temple of the Fading Star", "Sanctum of Embers", "The Sunken Ziggurat"};
    static const char* tree[] = {"The Elder Oak", "Grandmother Tree", "The Lantern Tree", "Heartwood Giant"};
    static const char* spire[] = {"Starfall Spire", "The Singing Crystals", "Moonshard Spire", "Spire of Echoes"};
    static const char* tower[] = {"Watchtower of Ash", "The Lonely Tower", "Old Beacon Keep", "Tower of the Last Watch"};
    static const char* shrine[] = {"Shrine of Still Water", "Petal Shrine", "Shrine of the Quiet Moon", "Lantern Shrine"};
    static const char* statue[] = {"The Wayfarer", "The Star-Keeper", "Statue of the Lantern Bearer", "The Dreaming Sentinel"};
    static const char* light[] = {"Gullrock Lighthouse", "Saltlight Beacon", "Lighthouse of the Lost Fleet", "Seaglass Light"};
    switch (t)
    {
    case StructureType::Temple: return PickName(temple, 4, h);
    case StructureType::GiantTree: return PickName(tree, 4, h);
    case StructureType::CrystalSpire: return PickName(spire, 4, h);
    case StructureType::RuinedTower: return PickName(tower, 4, h);
    case StructureType::Shrine: return PickName(shrine, 4, h);
    case StructureType::Statue: return PickName(statue, 4, h);
    case StructureType::Lighthouse: return PickName(light, 4, h);
    default: return StructureTypeName(t);
    }
}

struct SiteEval
{
    bool ok = false;
    float score = 1e9f;
    Site site;
};
} // namespace

// =============================================================================================
// Terraform and building
// =============================================================================================
bool ApplyTerraform(const Terraform& t, int x, int z, ColumnSample& s)
{
    if (s.biome == Biome::Lake) return false; // sites keep away from lakes; never break a lake's rim
    const float fx = static_cast<float>(x), fz = static_cast<float>(z);
    float newH;
    bool paint = false;
    if (t.kind == Terraform::Flat)
    {
        const int dx = std::max({t.minX - x, 0, x - t.maxX}), dz = std::max({t.minZ - z, 0, z - t.maxZ});
        const float d = std::sqrt(static_cast<float>(dx * dx + dz * dz));
        if (d >= static_cast<float>(t.blend)) return false;
        const float w = 1.0f - SmoothStep(0.0f, static_cast<float>(t.blend), d);
        newH = Lerp(static_cast<float>(s.height), static_cast<float>(t.y), w);
        // Ground repaint fades out over the inner half of the blend ring with a per-column dither (no straight seam).
        paint = t.groundBiome != Biome::Count &&
                Hash01(HashInts(0x96A1u, x, z)) * 0.5f * static_cast<float>(t.blend) >= d;
    }
    else
    {
        const float dx = fx + 0.5f - t.cx, dz = fz + 0.5f - t.cz;
        const float r = std::sqrt(dx * dx + dz * dz);
        const float a = std::atan2(dz, dx);
        const float phase = t.cx * 0.137f + t.cz * 0.071f;
        const float R = t.radius * (1.0f + 0.1f * std::sin(a * 5.0f + phase) + 0.06f * std::sin(a * 9.0f - phase));
        if (r >= R + static_cast<float>(t.blend)) return false;
        if (r < R)
            newH = static_cast<float>(t.y);
        else
        {
            const float k = 1.0f - (r - R) / static_cast<float>(t.blend);
            const float depth = std::min(7.0f, std::max(0.0f, static_cast<float>(s.height - t.y - 6)));
            newH = static_cast<float>(s.height) - depth * k * k;
        }
    }
    s.height = std::clamp(static_cast<int>(std::floor(newH + 0.5f)), 4, 240);
    // Sea-level water (oceans, rivers, swamp pools) follows the new ground; lakes were excluded above.
    if (s.height < SEA_LEVEL)
    {
        if (s.waterTop < 0 && !IsWaterBiome(s.biome)) s.biome = Biome::River;
        s.waterTop = SEA_LEVEL;
    }
    else
    {
        if (s.waterTop >= 0 && IsWaterBiome(s.biome)) s.biome = t.landBiome;
        s.waterTop = -1;
        s.frozen = false;
        if (paint) s.biome = t.groundBiome;
    }
    return true;
}

namespace
{
bool IsPlantBlock(BlockId b)
{
    const RenderType r = GetBlockInfo(b).render;
    return r == RenderType::Cross || r == RenderType::Flat;
}

BlockId PickBlock(const BuildOp& op, int x, int y, int z)
{
    if (op.holes == 0 && op.mix == 0) return op.id;
    const uint32_t h = HashInts(op.param ^ 0x5EED5u, x, y, z);
    if (op.holes && (h & 0xFF) < op.holes) return BlockId::Count; // skip
    if (op.mix && ((h >> 8) & 0xFF) < op.mix) return op.id2;
    return op.id;
}
} // namespace

void BuildIntoChunk(const StructurePlan& plan, Chunk& chunk, const TerrainSource& terrain)
{
    const int cx0 = chunk.WorldX(), cz0 = chunk.WorldZ();
    const int cx1 = cx0 + CHUNK_SIZE_X - 1, cz1 = cz0 + CHUNK_SIZE_Z - 1;
    if (plan.info.maxX < cx0 || plan.info.minX > cx1 || plan.info.maxZ < cz0 || plan.info.minZ > cz1) return;
    auto put = [&](const BuildOp& op, int x, int y, int z, bool soft) {
        const BlockId id = PickBlock(op, x, y, z);
        if (id == BlockId::Count) return;
        const int i = ChunkIndex(x - cx0, y, z - cz0);
        if (soft)
        {
            const BlockId cur = chunk.blocks[i];
            if (cur != BlockId::Air && !IsPlantBlock(cur)) return;
        }
        chunk.blocks[i] = id;
        chunk.meta[i] = 0;
    };
    for (const BuildOp& op : plan.ops)
    {
        if (op.kind == OP_TREE)
        {
            if (op.x0 + 7 < cx0 || op.x0 - 7 > cx1 || op.z0 + 7 < cz0 || op.z0 - 7 > cz1) continue;
            terrain.PlaceTree(chunk, op.x0, op.y0, op.z0, static_cast<Biome>(op.id2), op.param);
            continue;
        }
        int bx0 = op.x0, bx1 = op.x1, bz0 = op.z0, bz1 = op.z1;
        float rad = 0.0f;
        if (op.kind == OP_DISC)
        {
            rad = static_cast<float>(op.param) / 16.0f;
            const int ri = static_cast<int>(std::ceil(rad));
            bx0 = op.x0 - ri, bx1 = op.x0 + ri, bz0 = op.z0 - ri, bz1 = op.z0 + ri;
        }
        const int xa = std::max(bx0, cx0), xb = std::min(bx1, cx1), za = std::max(bz0, cz0), zb = std::min(bz1, cz1);
        if (xa > xb || za > zb) continue;
        const int ya = std::max(op.y0, 0), yb = std::min(op.y1, CHUNK_HEIGHT - 1);
        switch (op.kind)
        {
        case OP_BOX:
        case OP_BOX_SOFT:
            for (int y = ya; y <= yb; ++y)
                for (int z = za; z <= zb; ++z)
                    for (int x = xa; x <= xb; ++x) put(op, x, y, z, op.kind == OP_BOX_SOFT);
            break;
        case OP_CLEAR_PLANTS:
            for (int y = ya; y <= yb; ++y)
                for (int z = za; z <= zb; ++z)
                    for (int x = xa; x <= xb; ++x)
                    {
                        BlockId& b = chunk.blocks[ChunkIndex(x - cx0, y, z - cz0)];
                        if (IsPlantBlock(b)) b = BlockId::Air;
                    }
            break;
        case OP_DISC:
        {
            const float r2 = rad * rad;
            for (int z = za; z <= zb; ++z)
                for (int x = xa; x <= xb; ++x)
                {
                    const float dx = static_cast<float>(x - op.x0), dz = static_cast<float>(z - op.z0);
                    if (dx * dx + dz * dz > r2) continue;
                    for (int y = ya; y <= yb; ++y) put(op, x, y, z, false);
                }
            break;
        }
        case OP_ELLIPSOID:
        case OP_ELLIPSOID_SOFT:
        {
            const float ecx = 0.5f * static_cast<float>(op.x0 + op.x1 + 1), ecy = 0.5f * static_cast<float>(op.y0 + op.y1 + 1),
                        ecz = 0.5f * static_cast<float>(op.z0 + op.z1 + 1);
            const float rx = 0.5f * static_cast<float>(op.x1 - op.x0 + 1), ry = 0.5f * static_cast<float>(op.y1 - op.y0 + 1),
                        rz = 0.5f * static_cast<float>(op.z1 - op.z0 + 1);
            for (int y = ya; y <= yb; ++y)
                for (int z = za; z <= zb; ++z)
                    for (int x = xa; x <= xb; ++x)
                    {
                        const float dx = (static_cast<float>(x) + 0.5f - ecx) / rx, dy = (static_cast<float>(y) + 0.5f - ecy) / ry,
                                    dz = (static_cast<float>(z) + 0.5f - ecz) / rz;
                        const float jag = 0.22f * (Hash01(HashInts(op.param, x, y, z)) - 0.5f);
                        if (dx * dx + dy * dy + dz * dz > 1.0f + jag) continue;
                        put(op, x, y, z, op.kind == OP_ELLIPSOID_SOFT);
                    }
            break;
        }
        default: break;
        }
    }
}

// =============================================================================================
// Blueprint / Frame helpers
// =============================================================================================
void Blueprint::Box(int x0, int y0, int z0, int x1, int y1, int z1, BlockId id, BlockId id2, uint8_t mix, uint8_t holes)
{
    BuildOp op;
    op.x0 = std::min(x0, x1), op.x1 = std::max(x0, x1);
    op.y0 = std::min(y0, y1), op.y1 = std::max(y0, y1);
    op.z0 = std::min(z0, z1), op.z1 = std::max(z0, z1);
    op.id = id, op.id2 = id2, op.mix = mix, op.holes = holes;
    op.kind = OP_BOX;
    op.param = plan.seed + static_cast<uint32_t>(plan.ops.size()) * 0x9E37u;
    plan.ops.push_back(op);
}

void Blueprint::Soft(int x0, int y0, int z0, int x1, int y1, int z1, BlockId id)
{
    Box(x0, y0, z0, x1, y1, z1, id);
    plan.ops.back().kind = OP_BOX_SOFT;
}

void Blueprint::ClearPlants(int x0, int y0, int z0, int x1, int y1, int z1)
{
    Box(x0, y0, z0, x1, y1, z1, BlockId::Air);
    plan.ops.back().kind = OP_CLEAR_PLANTS;
}

void Blueprint::Disc(int cx, int cz, int y0, int y1, float radius, BlockId id, BlockId id2, uint8_t mix, uint8_t holes)
{
    Box(cx, y0, cz, cx, y1, cz, id, id2, mix, holes);
    BuildOp& op = plan.ops.back();
    op.kind = OP_DISC;
    // The hash seed doubles as the radius for discs: keep mixing deterministic through the position hash.
    op.param = static_cast<uint32_t>(std::max(0.0f, radius) * 16.0f + 0.5f);
}

void Blueprint::Ellipsoid(float cx, float cy, float cz, float rx, float ry, float rz, BlockId id, bool soft, uint32_t hash,
                          BlockId id2, uint8_t mix)
{
    const int x0 = static_cast<int>(std::floor(cx - rx)), x1 = static_cast<int>(std::ceil(cx + rx)) - 1;
    const int y0 = static_cast<int>(std::floor(cy - ry)), y1 = static_cast<int>(std::ceil(cy + ry)) - 1;
    const int z0 = static_cast<int>(std::floor(cz - rz)), z1 = static_cast<int>(std::ceil(cz + rz)) - 1;
    Box(x0, y0, z0, x1, y1, z1, id, id2, mix);
    BuildOp& op = plan.ops.back();
    op.kind = soft ? OP_ELLIPSOID_SOFT : OP_ELLIPSOID;
    op.param = hash;
}

void Blueprint::Tree(int x, int y, int z, Biome biome, uint32_t hash)
{
    BuildOp op;
    op.kind = OP_TREE;
    op.x0 = op.x1 = x, op.y0 = y, op.y1 = y + 24, op.z0 = op.z1 = z;
    op.id2 = static_cast<BlockId>(biome);
    op.param = hash;
    plan.ops.push_back(op);
}

void Blueprint::Anchor(const std::string& name, int x, int y, int z, int param)
{
    plan.info.anchors.push_back({name, x, y, z, param});
}

Frame Frame::Centered(int cx, int y, int cz, int w, int d, int rot)
{
    Frame f;
    f.rot = rot & 3;
    f.oy = y;
    int x = 0, z = 0;
    f.W(w / 2, d / 2, x, z);
    f.ox = cx - x;
    f.oz = cz - z;
    return f;
}

void Frame::Box(Blueprint& bp, int lx0, int ly0, int lz0, int lx1, int ly1, int lz1, BlockId id, BlockId id2, uint8_t mix) const
{
    int ax, az, bx, bz;
    W(lx0, lz0, ax, az);
    W(lx1, lz1, bx, bz);
    bp.Box(ax, oy + ly0, az, bx, oy + ly1, bz, id, id2, mix);
}

void Frame::Anchor(Blueprint& bp, const std::string& name, int lx, int ly, int lz, int param) const
{
    int x, z;
    W(lx, lz, x, z);
    bp.Anchor(name, x, oy + ly, z, param);
}

void Frame::Bounds(int lx0, int lz0, int lx1, int lz1, int& minX, int& minZ, int& maxX, int& maxZ) const
{
    int ax, az, bx, bz;
    W(lx0, lz0, ax, az);
    W(lx1, lz1, bx, bz);
    minX = std::min(ax, bx), maxX = std::max(ax, bx), minZ = std::min(az, bz), maxZ = std::max(az, bz);
}

int RotFacing(int dx, int dz)
{
    if (std::abs(dx) > std::abs(dz)) return dx > 0 ? 1 : 3;
    return dz > 0 ? 2 : 0;
}

uint32_t StructureId(StructureType type, int x, int z)
{
    return HashInts(static_cast<uint32_t>(Dimension::Surface) * 0x51u + static_cast<uint32_t>(type), x, z, 0x57C7);
}

void FinishPlan(StructurePlan& plan, int clearPad)
{
    StructureInfo& in = plan.info;
    in.id = StructureId(in.type, in.x, in.z);
    int minX = in.x, minY = in.y, minZ = in.z, maxX = in.x, maxY = in.y, maxZ = in.z;
    auto grow = [&](int x0, int y0, int z0, int x1, int y1, int z1) {
        minX = std::min(minX, x0), minY = std::min(minY, y0), minZ = std::min(minZ, z0);
        maxX = std::max(maxX, x1), maxY = std::max(maxY, y1), maxZ = std::max(maxZ, z1);
    };
    for (const BuildOp& op : plan.ops)
    {
        if (op.kind == OP_TREE)
            grow(op.x0 - 7, op.y0, op.z0 - 7, op.x0 + 7, op.y1, op.z0 + 7);
        else if (op.kind == OP_DISC)
        {
            const int r = static_cast<int>(std::ceil(static_cast<float>(op.param) / 16.0f));
            grow(op.x0 - r, op.y0, op.z0 - r, op.x0 + r, op.y1, op.z0 + r);
        }
        else
            grow(op.x0, op.y0, op.z0, op.x1, op.y1, op.z1);
    }
    for (const StructureAnchor& a : in.anchors) grow(a.x, a.y, a.z, a.x, a.y, a.z);

    int infMinX = minX, infMinZ = minZ, infMaxX = maxX, infMaxZ = maxZ;
    int clrMinX = minX, clrMinZ = minZ, clrMaxX = maxX, clrMaxZ = maxZ;
    bool firstClear = true;
    for (const Terraform& t : plan.terraform)
    {
        int ax, az, bx, bz;
        if (t.kind == Terraform::Flat)
            ax = t.minX, az = t.minZ, bx = t.maxX, bz = t.maxZ;
        else
        {
            const int r = static_cast<int>(std::ceil(t.radius * 1.17f));
            ax = static_cast<int>(t.cx) - r, az = static_cast<int>(t.cz) - r, bx = static_cast<int>(t.cx) + r,
            bz = static_cast<int>(t.cz) + r;
        }
        infMinX = std::min(infMinX, ax - t.blend), infMinZ = std::min(infMinZ, az - t.blend);
        infMaxX = std::max(infMaxX, bx + t.blend), infMaxZ = std::max(infMaxZ, bz + t.blend);
        const int pad = t.kind == Terraform::Shaft ? t.blend : 0;
        if (firstClear)
            clrMinX = ax - pad, clrMinZ = az - pad, clrMaxX = bx + pad, clrMaxZ = bz + pad, firstClear = false;
        else
        {
            clrMinX = std::min(clrMinX, ax - pad), clrMinZ = std::min(clrMinZ, az - pad);
            clrMaxX = std::max(clrMaxX, bx + pad), clrMaxZ = std::max(clrMaxZ, bz + pad);
        }
    }
    in.minX = minX, in.minY = std::max(0, minY), in.minZ = minZ, in.maxX = maxX, in.maxY = std::min(CHUNK_HEIGHT - 1, maxY),
    in.maxZ = maxZ;
    plan.infMinX = infMinX, plan.infMinZ = infMinZ, plan.infMaxX = infMaxX, plan.infMaxZ = infMaxZ;
    plan.clearMinX = clrMinX - clearPad, plan.clearMinZ = clrMinZ - clearPad;
    plan.clearMaxX = clrMaxX + clearPad, plan.clearMaxZ = clrMaxZ + clearPad;
}

// =============================================================================================
// StructureLayout
// =============================================================================================
struct StructureLayout::Impl
{
    Impl(uint32_t s, const TerrainSource& t) : seed(s), terrain(t) {}

    uint32_t seed;
    const TerrainSource& terrain;

    struct Entry
    {
        std::once_flag once;
        PlanList plans; // 0 or 1
    };
    struct IndexEntry
    {
        std::once_flag once;
        std::shared_ptr<const PlanList> list;
    };
    mutable std::mutex mtx;
    mutable std::unordered_map<uint64_t, std::shared_ptr<Entry>> cache;
    mutable std::unordered_map<uint64_t, std::shared_ptr<IndexEntry>> index;

    PlanList Get(Kind kind, int gx, int gz) const;
    void Compute(Kind kind, int gx, int gz, PlanList& out) const;
    void Collect(int minX, int minZ, int maxX, int maxZ, int pad, PlanList& out) const;

    SiteEval Evaluate(int cx, int cz, int half, int blend, int maxRange, float maxWater) const;
    bool ClearOf(const PlanList& plans, int cx, int cz, int reach) const;
    PlanList Nearby(Kind kind, int x, int z, int radius) const;

    void ComputeVillage(int gx, int gz, PlanList& out) const;
    void ComputeHome(PlanList& out) const;
    void ComputeRift(int gx, int gz, PlanList& out) const;
    void ComputeMonument(int gx, int gz, PlanList& out) const;
};

PlanList StructureLayout::Impl::Get(Kind kind, int gx, int gz) const
{
    std::shared_ptr<Entry> e;
    {
        std::lock_guard<std::mutex> lock(mtx);
        auto& slot = cache[Key(kind, gx, gz)];
        if (!slot) slot = std::make_shared<Entry>();
        e = slot;
        if (cache.size() > 4096) // plans are deterministic: dropping them only costs a recompute
        {
            cache.clear();
            cache[Key(kind, gx, gz)] = e;
        }
    }
    std::call_once(e->once, [&] { Compute(kind, gx, gz, e->plans); });
    return e->plans; // a copy (0 or 1 shared pointers): the cache may drop the entry later
}

void StructureLayout::Impl::Compute(Kind kind, int gx, int gz, PlanList& out) const
{
    switch (kind)
    {
    case K_VILLAGE: ComputeVillage(gx, gz, out); break;
    case K_HOME: ComputeHome(out); break;
    case K_RIFT: ComputeRift(gx, gz, out); break;
    case K_MONUMENT: ComputeMonument(gx, gz, out); break;
    }
}

SiteEval StructureLayout::Impl::Evaluate(int cx, int cz, int half, int blend, int maxRange, float maxWater) const
{
    SiteEval ev;
    ev.site.cx = cx, ev.site.cz = cz;
    const int reach = half + blend;
    if (terrain.LakeNear(cx - reach, cz - reach, cx + reach, cz + reach)) return ev;
    const int step = std::max(4, half / 4);
    int land = 0, water = 0, minH = 1000, maxH = -1000;
    float sum = 0.0f;
    const ColumnSample centre = terrain.RawColumn(cx, cz);
    Biome biome = centre.biome;
    bool haveBiome = centre.waterTop < 0;
    float mountain = 0.0f;
    for (int dz = -half; dz <= half; dz += step)
        for (int dx = -half; dx <= half; dx += step)
        {
            const ColumnSample s = terrain.RawColumn(cx + dx, cz + dz);
            if (s.biome == Biome::Lake) return ev;
            if (s.waterTop >= 0)
            {
                ++water;
                continue;
            }
            ++land;
            sum += static_cast<float>(s.height);
            minH = std::min(minH, s.height), maxH = std::max(maxH, s.height);
            mountain = std::max(mountain, s.mountain);
            if (!haveBiome)
            {
                biome = s.biome;
                haveBiome = true;
            }
        }
    const int total = land + water;
    if (land == 0 || static_cast<float>(water) > maxWater * static_cast<float>(total)) return ev;
    const int range = maxH - minH;
    if (range > maxRange || maxH > 165) return ev;
    // The blend ring must not hold anything the flattening could break (lakes were checked above).
    int coast = 0, cdx = 0, cdz = 0;
    const int ringR = reach + 18;
    for (int i = 0; i < 16; ++i)
    {
        const float a = static_cast<float>(i) * (2.0f * PI / 16.0f);
        const int ox = static_cast<int>(std::cos(a) * static_cast<float>(ringR)), oz = static_cast<int>(std::sin(a) * static_cast<float>(ringR));
        const ColumnSample s = terrain.RawColumn(cx + ox, cz + oz);
        if (s.waterTop == SEA_LEVEL && (s.biome == Biome::Ocean || s.biome == Biome::River))
        {
            ++coast;
            cdx += ox, cdz += oz;
        }
    }
    ev.site.y = std::max(SEA_LEVEL + 2, static_cast<int>(std::floor(sum / static_cast<float>(land) + 0.5f)));
    ev.site.biome = biome;
    ev.site.coastal = coast >= 2;
    ev.site.coastDx = cdx, ev.site.coastDz = cdz;
    ev.score = static_cast<float>(range) + 12.0f * static_cast<float>(water) / static_cast<float>(total) + 4.0f * mountain;
    ev.ok = true;
    return ev;
}

PlanList StructureLayout::Impl::Nearby(Kind kind, int x, int z, int radius) const
{
    PlanList out;
    int grid = 0, off = 0, reach = 0;
    switch (kind)
    {
    case K_VILLAGE: grid = VILLAGE_GRID, off = VILLAGE_GRID / 2, reach = VILLAGE_REACH + FIRST_VILLAGE_MAX; break;
    case K_RIFT: grid = RIFT_GRID, off = RIFT_GRID / 2, reach = RIFT_REACH; break;
    case K_HOME:
        if (std::abs(x) - radius < FIRST_VILLAGE_MAX + HOME_DIST + 40 && std::abs(z) - radius < FIRST_VILLAGE_MAX + HOME_DIST + 40)
            for (const PlanPtr& p : Get(K_HOME, 0, 0)) out.push_back(p);
        return out;
    default: grid = MONUMENT_GRID, off = 0, reach = MONUMENT_REACH; break;
    }
    const int r = radius + reach;
    for (int gz = FloorDiv(z - r + off, grid); gz <= FloorDiv(z + r + off, grid); ++gz)
        for (int gx = FloorDiv(x - r + off, grid); gx <= FloorDiv(x + r + off, grid); ++gx)
            for (const PlanPtr& p : Get(kind, gx, gz)) out.push_back(p);
    return out;
}

bool StructureLayout::Impl::ClearOf(const PlanList& plans, int cx, int cz, int reach) const
{
    for (const PlanPtr& p : plans)
        if (cx + reach >= p->infMinX && cx - reach <= p->infMaxX && cz + reach >= p->infMinZ && cz - reach <= p->infMaxZ)
            return false;
    return true;
}

void StructureLayout::Impl::ComputeVillage(int gx, int gz, PlanList& out) const
{
    Rng rng(HashInts(seed, gx, gz, 0x1A7E));
    const bool first = gx == 0 && gz == 0;
    SiteEval best;
    auto consider = [&](int x, int z, int maxRange, float maxWater, float bias) {
        SiteEval ev = Evaluate(x, z, VILLAGE_HALF, VILLAGE_BLEND, maxRange, maxWater);
        if (!ev.ok) return;
        ev.score += bias + rng.Float() * 2.0f;
        if (!best.ok || ev.score < best.score) best = ev;
    };
    if (first)
    {
        // The first village is close to spawn: try rings around the origin, relaxing the flatness limit. It prefers
        // low, gentle temperate ground (a meadow by the river rather than a mountain shelf, which would also flatten
        // the cliffs and waterfalls around spawn).
        auto lowland = [&](int x, int z, int maxRange, float maxWater, float bias) {
            SiteEval ev = Evaluate(x, z, VILLAGE_HALF, VILLAGE_BLEND, maxRange, maxWater);
            if (!ev.ok) return;
            const Biome b = ev.site.biome;
            const bool temperate = b == Biome::Plains || b == Biome::FlowerMeadow || b == Biome::CherryGrove ||
                                   b == Biome::Forest || b == Biome::BirchForest || b == Biome::AutumnForest;
            ev.score += bias + rng.Float() * 2.0f + 0.25f * static_cast<float>(std::max(0, ev.site.y - (SEA_LEVEL + 10))) +
                        (temperate ? 0.0f : 8.0f);
            if (!best.ok || ev.score < best.score) best = ev;
        };
        // All passes compete (a slightly rougher lowland beats a flat mountain shelf); the range term in the score
        // still favours the flattest of them.
        for (int pass = 0; pass < 3; ++pass)
            for (int i = 0; i < 28; ++i)
            {
                const float a = rng.Float() * 2.0f * PI, d = 50.0f + rng.Float() * static_cast<float>(FIRST_VILLAGE_MAX - 50);
                lowland(static_cast<int>(std::cos(a) * d), static_cast<int>(std::sin(a) * d), 16 + pass * 14,
                        0.12f + 0.1f * static_cast<float>(pass), d / 60.0f + 3.0f * static_cast<float>(pass));
            }
        if (!best.ok)
        {
            best = Evaluate(80, 0, VILLAGE_HALF, VILLAGE_BLEND, 1000, 1.0f);
            if (!best.ok) return;
        }
    }
    else
    {
        // Two passes: gentle sites first, then rougher ones (the platform and its blend ring absorb ~26 blocks).
        for (int pass = 0; pass < 2 && !best.ok; ++pass)
            for (int i = 0; i < 10; ++i)
            {
                const int x = gx * VILLAGE_GRID + rng.Range(-VILLAGE_JITTER, VILLAGE_JITTER);
                const int z = gz * VILLAGE_GRID + rng.Range(-VILLAGE_JITTER, VILLAGE_JITTER);
                consider(x, z, pass == 0 ? 18 : 26, pass == 0 ? 0.12f : 0.2f, 0.0f);
            }
        if (!best.ok) return;
    }
    auto plan = std::make_shared<StructurePlan>();
    // The first village is the cozy home town: always a meadow (or cherry) village, whatever biome edge it sits on.
    const VillageTheme theme = !first ? ThemeForSite(best.site)
                                      : (best.site.biome == Biome::CherryGrove ? VillageTheme::Cherry : VillageTheme::Meadow);
    const uint32_t h = HashInts(seed, gx, gz, 0x7111);
    plan->seed = h;
    plan->info.name = VillageName(theme, h);
    PlanVillage(*plan, best.site, theme, VILLAGE_HALF, h);
    for (Terraform& t : plan->terraform) t.blend = VILLAGE_BLEND;
    FinishPlan(*plan, 2);
    out.push_back(plan);
}

void StructureLayout::Impl::ComputeHome(PlanList& out) const
{
    const PlanList villages = Get(K_VILLAGE, 0, 0);
    int vx = 0, vz = 0;
    bool haveVillage = !villages.empty();
    if (haveVillage) vx = villages[0]->info.x, vz = villages[0]->info.z;
    Rng rng(HashInts(seed, 0x40AE));
    SiteEval best;
    float bestScore = 1e9f;
    for (int pass = 0; pass < 2 && !best.ok; ++pass)
        for (int i = 0; i < 24; ++i)
        {
            const float a = static_cast<float>(i) * (2.0f * PI / 24.0f) + rng.Float() * 0.2f;
            const float d = haveVillage ? static_cast<float>(HOME_DIST + pass * 20) : 20.0f + 10.0f * static_cast<float>(pass);
            const int x = vx + static_cast<int>(std::cos(a) * d), z = vz + static_cast<int>(std::sin(a) * d);
            SiteEval ev = Evaluate(x, z, HOME_HALF, HOME_BLEND, pass == 0 ? 10 : 30, pass == 0 ? 0.0f : 0.3f);
            if (!ev.ok) continue;
            // Prefer the side facing the world origin (spawn).
            const float score = ev.score + std::sqrt(static_cast<float>(x * x + z * z)) / 25.0f;
            if (score < bestScore)
            {
                bestScore = score;
                best = ev;
            }
        }
    if (!best.ok) best = Evaluate(vx + HOME_DIST, vz, HOME_HALF, HOME_BLEND, 1000, 1.0f);
    if (!best.ok) return;
    auto plan = std::make_shared<StructurePlan>();
    plan->seed = HashInts(seed, 0x40AF);
    plan->info.name = "Your Cottage";
    int fdx = vx - best.site.cx, fdz = vz - best.site.cz;
    if (!haveVillage) fdx = -best.site.cx, fdz = -best.site.cz;
    if (fdx == 0 && fdz == 0) fdz = -1;
    PlanPlayerHome(*plan, best.site, fdx, fdz, plan->seed);
    for (Terraform& t : plan->terraform) t.blend = HOME_BLEND;
    FinishPlan(*plan, 1);
    out.push_back(plan);
}

void StructureLayout::Impl::ComputeRift(int gx, int gz, PlanList& out) const
{
    Rng rng(HashInts(seed, gx, gz, 0x41F7));
    const bool first = gx == 0 && gz == 0;
    const int n = first ? 24 : 8;
    SiteEval best;
    for (int i = 0; i < n; ++i)
    {
        int x, z;
        if (first)
        {
            const float a = rng.Float() * 2.0f * PI, d = 140.0f + rng.Float() * 90.0f;
            x = static_cast<int>(std::cos(a) * d), z = static_cast<int>(std::sin(a) * d);
        }
        else
        {
            x = gx * RIFT_GRID + rng.Range(-RIFT_JITTER, RIFT_JITTER);
            z = gz * RIFT_GRID + rng.Range(-RIFT_JITTER, RIFT_JITTER);
        }
        SiteEval ev = Evaluate(x, z, 12, 10, 14, 0.0f);
        if (!ev.ok || ev.site.y < SEA_LEVEL + 8) continue;
        if (!ClearOf(Nearby(K_VILLAGE, x, z, 40), x, z, 30) || !ClearOf(Nearby(K_HOME, x, z, 40), x, z, 30)) continue;
        ev.score += rng.Float();
        if (!best.ok || ev.score < best.score) best = ev;
    }
    if (!best.ok) return;
    auto plan = std::make_shared<StructurePlan>();
    static const char* names[] = {"The Whispering Rift", "Starfall Hollow", "The Deep Lantern", "Rift of the Sunken Star",
                                  "The Yawning Gate"};
    plan->seed = HashInts(seed, gx, gz, 0x41F8);
    plan->info.name = names[plan->seed % 5];
    PlanRift(*plan, best.site, terrain, plan->seed);
    FinishPlan(*plan, 0);
    out.push_back(plan);
}

void StructureLayout::Impl::ComputeMonument(int gx, int gz, PlanList& out) const
{
    Rng rng(HashInts(seed, gx, gz, 0x307E));
    if (!rng.Chance(0.8f)) return;
    const int half = 16;
    SiteEval best;
    for (int i = 0; i < 5; ++i)
    {
        const int x = gx * MONUMENT_GRID + rng.Range(MONUMENT_MARGIN, MONUMENT_GRID - MONUMENT_MARGIN);
        const int z = gz * MONUMENT_GRID + rng.Range(MONUMENT_MARGIN, MONUMENT_GRID - MONUMENT_MARGIN);
        SiteEval ev = Evaluate(x, z, half, MONUMENT_BLEND, 14, 0.3f);
        if (!ev.ok) continue;
        const int reach = half + MONUMENT_BLEND + 12;
        if (!ClearOf(Nearby(K_VILLAGE, x, z, reach), x, z, reach) || !ClearOf(Nearby(K_HOME, x, z, reach), x, z, reach) ||
            !ClearOf(Nearby(K_RIFT, x, z, reach), x, z, reach))
            continue;
        ev.score += rng.Float() * 3.0f;
        if (!best.ok || ev.score < best.score) best = ev;
    }
    if (!best.ok) return;

    // Type from the site's biome (lighthouses on coasts).
    StructureType type = StructureType::RuinedTower;
    const float r = rng.Float();
    switch (best.site.biome)
    {
    case Biome::Beach: type = r < 0.6f ? StructureType::Lighthouse : StructureType::Statue; break;
    case Biome::Desert:
    case Biome::Savanna:
        type = r < 0.45f ? StructureType::Temple : (r < 0.8f ? StructureType::Statue : StructureType::RuinedTower);
        break;
    case Biome::Jungle:
    case Biome::BambooJungle: type = r < 0.45f ? StructureType::Temple : StructureType::GiantTree; break;
    case Biome::Forest:
    case Biome::BirchForest:
    case Biome::AutumnForest:
    case Biome::Swamp:
        type = r < 0.55f ? StructureType::GiantTree : (r < 0.8f ? StructureType::Shrine : StructureType::RuinedTower);
        break;
    case Biome::CherryGrove:
        type = r < 0.6f ? StructureType::Shrine : (r < 0.8f ? StructureType::Statue : StructureType::GiantTree);
        break;
    case Biome::Plains:
    case Biome::FlowerMeadow:
        type = r < 0.25f ? StructureType::Statue
                         : (r < 0.5f ? StructureType::RuinedTower : (r < 0.75f ? StructureType::Shrine : StructureType::GiantTree));
        break;
    case Biome::Taiga:
    case Biome::SnowyTaiga:
    case Biome::SnowyPlains:
    case Biome::Mountains:
    case Biome::SnowyPeaks:
        type = r < 0.45f ? StructureType::CrystalSpire : (r < 0.75f ? StructureType::RuinedTower : StructureType::Shrine);
        break;
    default: break;
    }
    if (best.site.coastal && type != StructureType::Lighthouse && rng.Chance(0.25f)) type = StructureType::Lighthouse;

    auto plan = std::make_shared<StructurePlan>();
    plan->seed = HashInts(seed, gx, gz, 0x307F);
    plan->info.name = MonumentName(type, plan->seed);
    PlanMonument(*plan, type, best.site, plan->seed);
    FinishPlan(*plan, 2);
    out.push_back(plan);
}

void StructureLayout::Impl::Collect(int minX, int minZ, int maxX, int maxZ, int pad, PlanList& out) const
{
    auto add = [&](const PlanList& plans) {
        for (const PlanPtr& p : plans)
        {
            if (p->infMaxX + pad < minX || p->infMinX - pad > maxX || p->infMaxZ + pad < minZ || p->infMinZ - pad > maxZ) continue;
            bool dup = false;
            for (const PlanPtr& q : out) dup |= q == p;
            if (!dup) out.push_back(p);
        }
    };
    auto grid = [&](Kind kind, int size, int off, int reach) {
        const int r = reach + pad;
        for (int gz = FloorDiv(minZ - r + off, size); gz <= FloorDiv(maxZ + r + off, size); ++gz)
            for (int gx = FloorDiv(minX - r + off, size); gx <= FloorDiv(maxX + r + off, size); ++gx) add(Get(kind, gx, gz));
    };
    grid(K_VILLAGE, VILLAGE_GRID, VILLAGE_GRID / 2, VILLAGE_REACH);
    grid(K_RIFT, RIFT_GRID, RIFT_GRID / 2, RIFT_REACH);
    grid(K_MONUMENT, MONUMENT_GRID, 0, MONUMENT_REACH);
    const int homeR = FIRST_VILLAGE_MAX + HOME_DIST + 60 + pad;
    if (minX <= homeR && maxX >= -homeR && minZ <= homeR && maxZ >= -homeR) add(Get(K_HOME, 0, 0));
}

StructureLayout::StructureLayout(uint32_t seed, const TerrainSource& terrain) : m(std::make_unique<Impl>(seed, terrain)) {}
StructureLayout::~StructureLayout() = default;

std::shared_ptr<const PlanList> StructureLayout::CellPlans(int cx, int cz) const
{
    std::shared_ptr<Impl::IndexEntry> e;
    {
        std::lock_guard<std::mutex> lock(m->mtx);
        auto& slot = m->index[Key(7, cx, cz)];
        if (!slot) slot = std::make_shared<Impl::IndexEntry>();
        e = slot;
        if (m->index.size() > 8192)
        {
            m->index.clear();
            m->index[Key(7, cx, cz)] = e;
        }
    }
    std::call_once(e->once, [&] {
        auto list = std::make_shared<PlanList>();
        m->Collect(cx * INDEX_CELL, cz * INDEX_CELL, cx * INDEX_CELL + INDEX_CELL - 1, cz * INDEX_CELL + INDEX_CELL - 1, 0, *list);
        e->list = list;
    });
    return e->list;
}

void StructureLayout::Query(int minX, int minZ, int maxX, int maxZ, int pad, PlanList& out) const
{
    m->Collect(minX, minZ, maxX, maxZ, pad, out);
}
} // namespace surface
